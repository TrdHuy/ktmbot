// Cài đặt kênh xem (#228) theo contract/viewer.hpp.
// Chạy trên một luồng: worker gọi frame(), disconnected() và poll() trong cùng vòng lặp.
// frame() chỉ dựng bản ghi trong bộ nhớ và nối vào hàng đợi; mọi thao tác socket nằm ở poll().
#include "contract/viewer.hpp"
#include "snapshot.hpp"
#include "testing.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>

namespace ktmbot::viewer {
namespace {
using Bytes = std::vector<std::uint8_t>;
using Record = detail::Record;

constexpr std::size_t kMaxLine = 256;          // "WATCH <bot>\n"
constexpr std::size_t kMaxBotId = 128;
constexpr std::size_t kMaxConnections = 256;   // mọi kết nối loopback của một hub
constexpr std::uint64_t kLineTimeoutMs = 5000; // chưa gửi WATCH sau 5 giây thì đóng
constexpr std::uint64_t kCloseGraceMs = 2000;  // thời gian chờ đẩy bản ghi kết thúc
// Bot mất kết nối thì người xem được giữ, chờ phiên mới (người vận hành tắt rồi bật bot) tối đa chừng này.
constexpr std::uint64_t kReconnectWaitMs = 120000;
const std::string kStopReason = "bot dừng";  // lý do duy nhất kết thúc người xem ngay

// Lệnh đăng nhập và chọn role. Thấy chúng giữa phiên nghĩa là worker đã vào lại mà chưa báo
// disconnected(): coi như phiên cũ kết thúc và bỏ khung đó, để gói đăng nhập không bao giờ lọt ra.
bool login_command(int command) { return command == 20 || (command >= 100 && command <= 103); }

std::function<std::uint64_t()>& clock_override() {
    static std::function<std::uint64_t()> clock;
    return clock;
}

std::uint64_t now_ms() {
    if (clock_override()) return clock_override()();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

void put_u32(Bytes& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}

Record frame_record(std::uint8_t type, int command, std::span<const std::uint8_t> body) {
    auto out = std::make_shared<Bytes>();
    out->reserve(11 + body.size());
    out->push_back(type);
    put_u32(*out, static_cast<std::uint32_t>(body.size() + 6));
    put_u32(*out, static_cast<std::uint32_t>(body.size() + 2));
    out->push_back(static_cast<std::uint8_t>(command));
    out->push_back(static_cast<std::uint8_t>(command >> 8));
    out->insert(out->end(), body.begin(), body.end());
    return out;
}

Record text_record(std::uint8_t type, const std::string& text) {
    auto out = std::make_shared<Bytes>();
    out->reserve(5 + text.size());
    out->push_back(type);
    put_u32(*out, static_cast<std::uint32_t>(text.size()));
    out->insert(out->end(), text.begin(), text.end());
    return out;
}

struct Session;

struct Viewer {
    int fd = -1;
    std::string line;          // dòng WATCH đang nhận
    Session* session = nullptr; // khác null khi đang xem
    struct Item { Record data; bool live; };
    std::deque<Item> queue;
    std::size_t offset = 0;     // số byte đã gửi của queue.front()
    std::size_t live_bytes = 0; // byte live còn chờ gửi; ảnh chụp không tính
    bool closing = false, shut = false;
    bool awaiting = false;      // vào lúc bot đang chờ phiên mới: nhận ảnh chụp khi có 104
    std::uint64_t deadline = 0;
};

// Trạng thái phiên của một BotFeed.
struct Session {
    bool registered = true, active = false;
    // Khoảng trống giữa hai phiên: người xem được giữ, mọi khung trước 104 vẫn bị bỏ.
    bool gap = false;
    std::uint64_t gap_deadline = 0;
    std::string gap_reason;
    detail::Snapshot snapshot;  // 104, khung trạng thái của cả phiên, khung vào map gần nhất (123 hoặc 162) và các khung sau, đã gộp
    std::set<std::uint64_t> viewers;
};

struct State {
    FeedOptions options;
    std::set<int> allowed;
    int listen_fd = -1;
    std::uint16_t port = 0;
    bool closed = false;
    std::map<std::uint64_t, Viewer> viewers;
    std::uint64_t next_id = 1;
    std::map<std::string, Session*> bots;

    ~State() { shutdown(); }

    void shutdown() {
        if (listen_fd >= 0) ::close(listen_fd);
        listen_fd = -1;
        for (auto& [id, v] : viewers) {
            if (v.fd >= 0) ::close(v.fd);
            if (v.session) v.session->viewers.erase(id);
        }
        viewers.clear();
        closed = true;
    }

    void end_viewer(std::uint64_t id, const std::string& reason) {
        auto it = viewers.find(id);
        if (it == viewers.end() || it->second.closing) return;
        auto& v = it->second;
        // Giữ phần đầu đã gửi dở để không cắt ngang bản ghi; bỏ mọi thứ còn lại.
        while (v.queue.size() > (v.offset > 0 ? 1u : 0u)) v.queue.pop_back();
        v.live_bytes = 0;
        v.queue.push_back({text_record(kRecordEnd, reason), false});
        v.closing = true;
        v.deadline = now_ms() + kCloseGraceMs;
        if (v.session) v.session->viewers.erase(id);
        v.session = nullptr;
    }

    void end_session(Session& s, const std::string& reason) {
        const auto ids = s.viewers;
        for (auto id : ids) end_viewer(id, reason);
        s.viewers.clear();
        s.active = false;
        s.gap = false;
        s.snapshot.clear();
    }

    // Mất phiên nhưng bot sẽ vào lại: xóa ảnh chụp, giữ người xem. Hạn chờ tính từ lúc mất phiên đầu tiên.
    void pause_session(Session& s, const std::string& reason) {
        if (!s.active && !s.gap) return;
        if (!s.gap) s.gap_deadline = now_ms() + kReconnectWaitMs;
        s.gap = true;
        s.gap_reason = reason;
        s.active = false;
        s.snapshot.clear();
    }

    // Khung 104: người xem đang theo dõi nhận nó như khung live; người vào trong khoảng trống nhận
    // ảnh chụp (chính khung 104) rồi bản ghi loại 2.
    void begin_session(Session& s, Record role) {
        s.active = true;
        s.gap = false;
        s.snapshot.begin(role);
        publish(s, role);  // bỏ qua người đang chờ ảnh chụp
        for (auto id : s.viewers) {
            auto& v = viewers.at(id);
            if (!v.awaiting) continue;
            v.queue.push_back({role, false});
            v.queue.push_back({text_record(kRecordLive, {}), false});
            v.awaiting = false;
        }
    }

    void publish(Session& s, const Record& r) {
        const auto ids = s.viewers;
        for (auto id : ids) {
            auto& v = viewers.at(id);
            if (v.awaiting) continue;
            if (v.live_bytes + r->size() > options.max_viewer_backlog_bytes) {
                end_viewer(id, "chậm");
                continue;
            }
            v.queue.push_back({r, true});
            v.live_bytes += r->size();
        }
    }

    void close_viewer(std::map<std::uint64_t, Viewer>::iterator it) {
        if (it->second.fd >= 0) ::close(it->second.fd);
        if (it->second.session) it->second.session->viewers.erase(it->first);
        viewers.erase(it);
    }

    void watch(std::uint64_t id, Viewer& v, std::string line) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        static const std::string prefix = "WATCH ";
        if (line.rfind(prefix, 0) != 0 || line.size() == prefix.size() || line.size() - prefix.size() > kMaxBotId) {
            end_viewer(id, "lệnh không hợp lệ");
            return;
        }
        const auto bot = line.substr(prefix.size());
        auto found = bots.find(bot);
        if (found == bots.end() || (!found->second->active && !found->second->gap)) {
            end_viewer(id, "bot không online");
            return;
        }
        auto& s = *found->second;
        if (s.viewers.size() >= options.max_viewers_per_bot) {
            end_viewer(id, "quá nhiều người xem");
            return;
        }
        v.session = &s;
        s.viewers.insert(id);
        if (!s.active) {
            v.awaiting = true;
            return;
        }
        s.snapshot.for_each([&](const Record& r) { v.queue.push_back({r, false}); });
        v.queue.push_back({text_record(kRecordLive, {}), false});
    }

    void read(std::map<std::uint64_t, Viewer>::iterator it) {
        auto& v = it->second;
        char buf[4096];
        for (int round = 0; round < 4; ++round) {
            const auto n = ::recv(v.fd, buf, sizeof buf, MSG_DONTWAIT);
            if (n == 0) { close_viewer(it); return; }
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) return;
                close_viewer(it);
                return;
            }
            if (v.closing || v.session) continue; // sau WATCH thì bỏ qua dữ liệu thừa
            v.line.append(buf, static_cast<std::size_t>(n));
            const auto newline = v.line.find('\n');
            if (newline != std::string::npos) {
                auto line = v.line.substr(0, newline);
                v.line.clear();
                watch(it->first, v, std::move(line));
            } else if (v.line.size() > kMaxLine) {
                v.line.clear();
                end_viewer(it->first, "lệnh không hợp lệ");
            }
        }
    }

    // Trả false nếu kết nối đã bị đóng.
    bool write(std::map<std::uint64_t, Viewer>::iterator it) {
        auto& v = it->second;
        while (!v.queue.empty()) {
            const auto& item = v.queue.front();
            const auto n = ::send(v.fd, item.data->data() + v.offset, item.data->size() - v.offset,
                                  MSG_NOSIGNAL | MSG_DONTWAIT);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break;
                close_viewer(it);
                return false;
            }
            v.offset += static_cast<std::size_t>(n);
            if (v.offset < item.data->size()) break;
            if (item.live) v.live_bytes -= std::min(v.live_bytes, item.data->size());
            v.queue.pop_front();
            v.offset = 0;
        }
        if (v.closing && v.queue.empty() && !v.shut) {
            // Đóng chiều gửi rồi chờ phía kia đóng, để bản ghi kết thúc không bị RST cắt mất.
            ::shutdown(v.fd, SHUT_WR);
            v.shut = true;
        }
        return true;
    }

    void accept_all() {
        for (int round = 0; round < 16; ++round) {
            const int fd = ::accept4(listen_fd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (fd < 0) return;
            if (viewers.size() >= kMaxConnections) { ::close(fd); continue; }
            auto& v = viewers[next_id++];
            v.fd = fd;
            v.deadline = now_ms() + kLineTimeoutMs;
        }
    }

    void poll(int timeout_ms) {
        if (closed) return;
        const auto now = now_ms();
        for (auto& [bot, session] : bots)
            if (session->gap && now >= session->gap_deadline) end_session(*session, session->gap_reason);
        for (auto it = viewers.begin(); it != viewers.end();) {
            auto& v = it->second;
            const bool waiting_line = !v.session && !v.closing;
            if ((waiting_line || v.closing) && now >= v.deadline) {
                auto next = std::next(it);
                close_viewer(it);
                it = next;
            } else ++it;
        }
        std::vector<pollfd> fds;
        std::vector<std::uint64_t> ids;
        fds.reserve(viewers.size() + 1);
        fds.push_back({listen_fd, POLLIN, 0});
        for (auto& [id, v] : viewers) {
            short events = POLLIN;
            if (!v.queue.empty()) events |= POLLOUT;
            fds.push_back({v.fd, events, 0});
            ids.push_back(id);
        }
        const int rc = ::poll(fds.data(), fds.size(), std::max(0, timeout_ms));
        if (rc <= 0) return;
        for (std::size_t i = 1; i < fds.size(); ++i) {
            if (!fds[i].revents) continue;
            auto it = viewers.find(ids[i - 1]);
            if (it == viewers.end()) continue;
            if (fds[i].revents & (POLLERR | POLLNVAL)) { close_viewer(it); continue; }
            if (fds[i].revents & POLLOUT) {
                if (!write(it)) continue;
            }
            if (fds[i].revents & (POLLIN | POLLHUP)) {
                read(it);
                it = viewers.find(ids[i - 1]);
                if (it == viewers.end()) continue;
            }
            // Bản ghi vừa thêm khi đọc WATCH thì gửi luôn, không chờ lượt sau.
            if (!it->second.queue.empty() || (it->second.closing && !it->second.shut)) (void)write(it);
        }
        if (fds[0].revents & POLLIN) accept_all();
    }
};

class Feed final : public BotFeed {
    std::shared_ptr<State> state_;
    std::string bot_;
    Session session_;

public:
    Feed(std::shared_ptr<State> state, std::string bot) : state_(std::move(state)), bot_(std::move(bot)) {
        session_.snapshot.set_limits(state_->options.max_snapshot_bytes, detail::kMaxSnapshotFrames);
        session_.snapshot.set_state_commands({state_->options.state_commands.begin(), state_->options.state_commands.end()});
        if (state_->closed) { session_.registered = false; return; }
        auto& slot = state_->bots[bot_];
        if (slot && slot != &session_) {
            // Mở lại cùng bot: feed cũ thôi phát, người xem của nó nhận bản ghi kết thúc.
            state_->end_session(*slot, "bot mất kết nối");
            slot->registered = false;
        }
        slot = &session_;
    }

    ~Feed() override {
        try {
            if (!state_->closed) state_->end_session(session_, "bot dừng");
            auto it = state_->bots.find(bot_);
            if (it != state_->bots.end() && it->second == &session_) state_->bots.erase(it);
        } catch (...) {
        }
    }

    void frame(Direction direction, int command, std::span<const std::uint8_t> body) override {
        try {
            if (state_->closed || !session_.registered || command < 0 || command > 65535) return;
            auto& s = session_;
            if (direction == Direction::server_to_bot) {
                if (command == 104) {
                    state_->begin_session(s, frame_record(kRecordServer, command, body));
                    return;
                }
                if (!s.active) return;
                if (login_command(command)) {
                    state_->pause_session(s, "bot mất kết nối");
                    return;
                }
                auto record = frame_record(kRecordServer, command, body);
                if (command == 123 || command == 162) s.snapshot.enter_map(record);
                else s.snapshot.add(direction, command, body, record);
                state_->publish(s, record);
                return;
            }
            // Chỉ command trong danh sách cho phép; gói đăng nhập, chọn role luôn bị chặn dù cấu hình có ghi.
            if (direction != Direction::bot_to_server || !s.active || !state_->allowed.contains(command) ||
                login_command(command) || command == 104 || command == 105)
                return;
            auto record = frame_record(kRecordBot, command, body);
            s.snapshot.add(direction, command, body, record);
            state_->publish(s, record);
        } catch (...) {
            // Kênh xem không bao giờ làm hỏng bot; thiếu bộ nhớ thì bỏ khung.
        }
    }

    void disconnected(const std::string& reason) override {
        try {
            if (state_->closed || !session_.registered) return;
            if (reason == kStopReason) state_->end_session(session_, reason);
            else state_->pause_session(session_, reason.empty() ? "bot mất kết nối" : reason);
        } catch (...) {
        }
    }
};

class Hub final : public FeedHub {
    std::shared_ptr<State> state_;

public:
    explicit Hub(std::shared_ptr<State> state) : state_(std::move(state)) {}
    ~Hub() override {
        for (auto& [bot, session] : state_->bots) {
            state_->end_session(*session, "kênh xem dừng");
            session->registered = false;
        }
        state_->bots.clear();
        state_->shutdown();
    }
    std::unique_ptr<BotFeed> open(const std::string& bot_id) override {
        return std::make_unique<Feed>(state_, bot_id);
    }
    void poll(int timeout_ms) override {
        try {
            state_->poll(timeout_ms);
        } catch (...) {
        }
    }
    std::uint16_t port() const override { return state_->port; }
};
} // namespace

namespace testing {
void set_clock(std::function<std::uint64_t()> now) { clock_override() = std::move(now); }
} // namespace testing

std::unique_ptr<FeedHub> make_feed_hub(const FeedOptions& options, const std::string& bind, std::uint16_t port) {
    sockaddr_storage address{};
    socklen_t length = 0;
    int family = AF_INET;
    in_addr v4{};
    in6_addr v6{};
    if (::inet_pton(AF_INET, bind.c_str(), &v4) == 1) {
        if ((ntohl(v4.s_addr) >> 24) != 127) throw std::runtime_error("viewer bind must be a loopback address");
        auto* a = reinterpret_cast<sockaddr_in*>(&address);
        a->sin_family = AF_INET;
        a->sin_addr = v4;
        a->sin_port = htons(port);
        length = sizeof(sockaddr_in);
    } else if (::inet_pton(AF_INET6, bind.c_str(), &v6) == 1) {
        if (!IN6_IS_ADDR_LOOPBACK(&v6)) throw std::runtime_error("viewer bind must be a loopback address");
        family = AF_INET6;
        auto* a = reinterpret_cast<sockaddr_in6*>(&address);
        a->sin6_family = AF_INET6;
        a->sin6_addr = v6;
        a->sin6_port = htons(port);
        length = sizeof(sockaddr_in6);
    } else {
        throw std::runtime_error("viewer bind must be a loopback address");
    }
    auto state = std::make_shared<State>();
    state->options = options;
    state->allowed.insert(options.bot_commands.begin(), options.bot_commands.end());
    state->listen_fd = ::socket(family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (state->listen_fd < 0) throw std::runtime_error("viewer socket failed");
    const int yes = 1;
    ::setsockopt(state->listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    if (::bind(state->listen_fd, reinterpret_cast<sockaddr*>(&address), length) != 0)
        throw std::runtime_error(std::string("viewer bind failed: ") + std::strerror(errno));
    if (::listen(state->listen_fd, 16) != 0) throw std::runtime_error("viewer listen failed");
    sockaddr_storage bound{};
    socklen_t bound_length = sizeof bound;
    if (::getsockname(state->listen_fd, reinterpret_cast<sockaddr*>(&bound), &bound_length) != 0)
        throw std::runtime_error("viewer getsockname failed");
    state->port = ntohs(family == AF_INET ? reinterpret_cast<sockaddr_in*>(&bound)->sin_port
                                          : reinterpret_cast<sockaddr_in6*>(&bound)->sin6_port);
    return std::make_unique<Hub>(std::move(state));
}

} // namespace ktmbot::viewer
