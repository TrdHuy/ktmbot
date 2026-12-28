// Cài đặt kênh xem (#228) theo contract/viewer.hpp.
// Chạy trên một luồng: worker gọi frame(), disconnected() và poll() trong cùng vòng lặp.
// frame() chỉ dựng bản ghi trong bộ nhớ và nối vào hàng đợi; mọi thao tác socket nằm ở poll().
// Người điều khiển bot (#294): đọc bản ghi loại 16..19 của người xem, đưa yêu cầu cho worker, báo loại 4 theo thứ tự luồng.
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
#include <string_view>
#include <utility>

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

namespace c = contracts;
constexpr std::uint64_t kDropNoticeMs = 1000;  // báo gói bị bỏ tối đa một lần mỗi giây cho mỗi lý do

// Từ chối yêu cầu: chỉ người xin cần biết lý do.
bool refusal(c::ControlCode code) {
    return code >= c::ControlCode::taken && code <= c::ControlCode::disabled;
}
bool plain(std::string_view text, std::string_view extra, std::size_t limit) {
    return !text.empty() && text.size() <= limit && std::all_of(text.begin(), text.end(), [&](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || extra.find(ch) != std::string_view::npos;
    });
}
// So khóa không lộ độ dài phần đúng qua thời gian.
bool same_secret(std::string_view a, std::string_view b) {
    unsigned diff = a.size() == b.size() ? 0u : 1u;
    for (std::size_t i = 0; i < a.size(); ++i) diff |= unsigned(std::uint8_t(a[i]) ^ std::uint8_t(b.empty() ? 0 : b[i % b.size()]));
    return diff == 0 && !b.empty();
}
// by chỉ gồm ký tự của một địa chỉ IP (kiểm lúc nhận TAKE), tên và câu báo là hằng trong contract: không cần thoát ký tự JSON.
std::string state_json(const c::ControlNotice& n, bool mine, bool quiet) {
    const auto code = quiet ? c::ControlCode::none : n.code;
    const auto number = [](std::int64_t v) { return std::to_string(v); };
    const auto flag = [](bool v) { return std::string(v ? "true" : "false"); };
    std::string out = "{\"event\":\"state\",\"state\":\"";
    out.append(c::control_state_name(n.state));
    out += "\",\"mine\":" + flag(mine) + ",\"linked\":" + flag(n.linked) + ",\"by\":\"" + (plain(n.by, ".:%-", 64) ? n.by : "") + "\",\"code\":\"";
    out.append(c::control_code_name(code));
    out += "\",\"text\":\"";
    out.append(c::control_code_text(code));
    out += "\",\"map\":" + number(n.map) + ",\"x\":" + number(n.x) + ",\"y\":" + number(n.y) + ",\"yield_ms\":" + number(n.yield_ms) +
           ",\"link_grace_ms\":" + number(n.link_grace_ms) + ",\"idle_ms\":" + number(n.idle_ms) + "}";
    return out;
}
std::string dropped_json(int command, c::ControlCode code) {
    std::string out = "{\"event\":\"dropped\",\"command\":" + std::to_string(command) + ",\"code\":\"";
    out.append(c::control_code_name(code));
    out += "\",\"text\":\"";
    out.append(c::control_code_text(code));
    return out + "\"}";
}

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
    // Người điều khiển bot (#294).
    Bytes input;                // bản ghi loại 16..19 đang nhận dở
    bool hello = false;         // hiểu loại 4
    std::string key;            // lượt điều khiển kết nối này xin hoặc đang giữ; không gửi đi, không ghi log
    bool driving = false;       // đang điều khiển: client tự vẽ gói của mình nên không nhận loại 1
    double tokens = double(c::kControlPacketBurst);
    std::uint64_t filled = 0;
    std::map<c::ControlCode, std::uint64_t> told;  // lần báo bỏ gói gần nhất theo lý do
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
    c::ControlNotice control;                  // thông báo chung mới nhất của worker
    std::vector<c::ControlRequest> requests;   // chờ worker lấy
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
            detach(id, v);
        }
        viewers.clear();
        closed = true;
    }

    // Người xem rời phiên. Đang giữ hoặc đang xin quyền thì worker phải biết.
    void detach(std::uint64_t id, Viewer& v) {
        if (!v.session) return;
        if (!v.key.empty()) v.session->requests.push_back({c::ControlRequest::Kind::lost, v.key, {}, {}});
        v.key.clear();
        v.driving = false;
        v.session->viewers.erase(id);
        v.session = nullptr;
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
        detach(id, v);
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
            if (v.hello) tell_state(id, v, s.control);
        }
    }

    void push(std::uint64_t id, Viewer& v, const Record& r) {
        if (v.live_bytes + r->size() > options.max_viewer_backlog_bytes) return end_viewer(id, "chậm");
        v.queue.push_back({r, true});
        v.live_bytes += r->size();
    }

    void publish(Session& s, const Record& r) {
        const auto ids = s.viewers;
        for (auto id : ids) {
            auto& v = viewers.at(id);
            if (v.awaiting || (v.driving && r->front() == kRecordBot)) continue;
            push(id, v, r);
        }
    }

    // ----- Người điều khiển bot (#294) -----
    void tell_state(std::uint64_t id, Viewer& v, const c::ControlNotice& n, bool quiet = false) {
        if (!v.hello || v.awaiting || v.closing) return;
        push(id, v, text_record(kRecordControl, state_json(n, !v.key.empty() && v.key == n.holder, quiet)));
    }
    void tell_dropped(std::uint64_t id, Viewer& v, int command, c::ControlCode code) {
        if (!v.hello || v.awaiting || v.closing) return;
        const auto now = now_ms();
        const auto [at, first] = v.told.try_emplace(code, now);
        if (!first && now - at->second < kDropNoticeMs) return;
        at->second = now;
        push(id, v, text_record(kRecordControl, dropped_json(command, code)));
    }
    void notice(Session& s, const c::ControlNotice& n) {
        const auto ids = s.viewers;
        if (!n.key.empty()) {   // chỉ kết nối giữ key đó
            for (auto id : ids) {
                auto& v = viewers.at(id);
                if (v.key != n.key) continue;
                if (n.packet) { tell_dropped(id, v, n.command, n.code); continue; }
                tell_state(id, v, n);
                if (!v.closing && v.key != n.holder) v.key.clear();   // bị từ chối: lại là người chỉ xem
            }
            return;
        }
        s.control = n;
        s.control.code = c::ControlCode::none;   // lý do là của lúc này; người HELLO sau đọc nhầm thành câu trả lời cho mình
        for (auto id : ids) {
            auto& v = viewers.at(id);
            // Yêu cầu hỏng giữa chừng (hết giờ chờ): lý do chỉ cho người đã xin.
            tell_state(id, v, n, refusal(n.code) && v.key.empty());
            if (v.closing) continue;
            v.driving = n.state == c::ControlState::human && !v.key.empty() && v.key == n.holder;
            if (n.state == c::ControlState::bot) v.key.clear();
        }
    }
    void take(std::uint64_t id, Viewer& v, std::string_view content) {
        const auto first = content.find('\n'), second = first == std::string_view::npos ? first : content.find('\n', first + 1);
        if (!v.hello || second == std::string_view::npos) return end_viewer(id, "lệnh không hợp lệ");
        const std::string key(content.substr(first + 1, second - first - 1)), by(content.substr(second + 1));
        if (!plain(key, "_-", 128) || !plain(by, ".:%-", 64)) return end_viewer(id, "lệnh không hợp lệ");
        auto& s = *v.session;
        if (!same_secret(content.substr(0, first), options.control_key)) {
            auto refused = s.control;
            refused.code = c::ControlCode::disabled;
            return tell_state(id, v, refused);
        }
        // Cùng key ở kết nối khác (mạng rớt mà hub chưa biết): kết nối cũ thành người chỉ xem.
        for (auto other : s.viewers) {
            auto& old = viewers.at(other);
            if (other == id || old.key != key) continue;
            old.key.clear();
            old.driving = false;
        }
        if (!v.key.empty() && v.key != key) s.requests.push_back({c::ControlRequest::Kind::lost, v.key, {}, {}});
        v.key = key;
        s.requests.push_back({c::ControlRequest::Kind::take, key, by, {}});
    }
    void packet(std::uint64_t id, Viewer& v, std::span<const std::uint8_t> content) {
        auto& s = *v.session;
        const int command = content.size() >= 2 ? content[0] | (content[1] << 8) : -1;
        if (v.key.empty() || v.key != s.control.holder) return tell_dropped(id, v, command, c::ControlCode::not_controller);
        const auto now = now_ms();
        v.tokens = std::min(double(c::kControlPacketBurst), v.tokens + double(now - (v.filled ? v.filled : now)) * double(c::kControlPacketsPerSecond) / 1000);
        v.filled = now;
        if (v.tokens < 1) return tell_dropped(id, v, command, c::ControlCode::too_fast);
        v.tokens -= 1;
        s.requests.push_back({c::ControlRequest::Kind::packet, v.key, {}, {content.begin(), content.end()}});
    }
    // Bản ghi người xem gửi sau dòng WATCH: [u8 loại][u32 LE độ dài][nội dung].
    void input(std::uint64_t id, Viewer& v, const char* data, std::size_t size) {
        v.input.insert(v.input.end(), data, data + size);
        std::size_t at = 0;
        while (v.session && !v.closing && v.input.size() - at >= 5) {
            const auto* head = v.input.data() + at;
            const std::size_t length = head[1] | (std::size_t(head[2]) << 8) | (std::size_t(head[3]) << 16) | (std::size_t(head[4]) << 24);
            const std::size_t limit = head[0] == kInputTake ? kMaxTakeRecord : head[0] == kInputPacket ? c::kMaxControlPacket : 0;
            if (head[0] < kInputHello || head[0] > kInputReturn || length > limit) return end_viewer(id, "lệnh không hợp lệ");
            if (v.input.size() - at < 5 + length) break;
            const std::span<const std::uint8_t> content(head + 5, length);
            switch (head[0]) {
            case kInputHello:
                v.hello = true;
                tell_state(id, v, v.session->control);
                break;
            case kInputTake: take(id, v, {reinterpret_cast<const char*>(content.data()), content.size()}); break;
            case kInputPacket: packet(id, v, content); break;
            case kInputReturn:
                if (!v.key.empty()) v.session->requests.push_back({c::ControlRequest::Kind::give_back, v.key, {}, {}});
                break;
            }
            at += 5 + length;
        }
        if (v.closing) v.input.clear();
        else v.input.erase(v.input.begin(), v.input.begin() + std::ptrdiff_t(at));
    }

    void close_viewer(std::map<std::uint64_t, Viewer>::iterator it) {
        if (it->second.fd >= 0) ::close(it->second.fd);
        detach(it->first, it->second);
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
            if (v.closing) continue;
            if (v.session) { input(it->first, v, buf, static_cast<std::size_t>(n)); continue; }
            v.line.append(buf, static_cast<std::size_t>(n));
            const auto newline = v.line.find('\n');
            if (newline != std::string::npos) {
                auto line = v.line.substr(0, newline);
                const auto rest = std::exchange(v.line, {}).substr(newline + 1);
                watch(it->first, v, std::move(line));
                if (v.session && !rest.empty()) input(it->first, v, rest.data(), rest.size());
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
        session_.snapshot.set_own_commands({state_->options.control_state_commands.begin(), state_->options.control_state_commands.end()});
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
                // Cổng từ chối: bot vẫn ở map cũ, ảnh chụp giữ nguyên; người đang xem vẫn nhận gói này.
                if (command == 123 && detail::map_refused(body)) {}
                else if (command == 123 || command == 162) s.snapshot.enter_map(record);
                else s.snapshot.add(direction, command, body, record);
                state_->publish(s, record);
                return;
            }
            // Thanh kỹ năng của bot hay của người điều khiển: không phát, chỉ sửa 104 để người mở trang sau thấy đúng.
            if (direction == Direction::bot_to_server && s.active && command == 45002) s.snapshot.set_skill_bar(body);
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

    std::vector<c::ControlRequest> take_control_requests() override { return std::exchange(session_.requests, {}); }
    void control_notice(const c::ControlNotice& notice) override {
        try {
            if (!state_->closed && session_.registered) state_->notice(session_, notice);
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
