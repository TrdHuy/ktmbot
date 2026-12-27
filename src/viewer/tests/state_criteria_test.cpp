// Tiêu chí xong của contract #237 (cờ KTMBOT_VIEWER_STATE_CRITERIA): người xem vào giữa chừng nhận đủ
// trạng thái nhân vật của cả phiên (trang bị, túi, tiền, cấp, kỹ năng, chỉ số, danh vọng), bản mới nhất,
// đặt trước khung vào map, dù bot đã đổi map nhiều lần và phần sau khi vào map đã bị cắt.
// Nối socket thật vào hub trên loopback, một luồng như worker.
#include "../contract/viewer.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ktmbot::viewer;
using Bytes = std::vector<std::uint8_t>;
using Clock = std::chrono::steady_clock;

namespace {
int failures = 0;
#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
            ++failures;                                                                \
        }                                                                              \
    } while (0)

Bytes text(const std::string& s) { return Bytes(s.begin(), s.end()); }

void varint(Bytes& out, std::uint64_t v) {
    while (v >= 0x80) {
        out.push_back(static_cast<std::uint8_t>(v | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<std::uint8_t>(v));
}

// Message protobuf chỉ gồm field số nguyên (wire varint), như server gửi.
Bytes proto(std::vector<std::pair<int, std::int64_t>> fields) {
    Bytes out;
    for (auto [field, value] : fields) {
        varint(out, static_cast<std::uint64_t>(field) << 3);
        varint(out, static_cast<std::uint64_t>(value));
    }
    return out;
}

std::uint32_t u32(const std::uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (std::uint32_t(p[3]) << 24); }

struct Rec {
    std::uint8_t type = 0;
    Bytes content;
    int command() const { return content.size() >= 6 ? content[4] | (content[5] << 8) : -1; }
    Bytes body() const { return content.size() >= 6 ? Bytes(content.begin() + 6, content.end()) : Bytes{}; }
};

struct Client {
    int fd = -1;
    Bytes raw;
    std::size_t parsed = 0;
    bool eof = false;
    std::vector<Rec> records;

    Client(std::uint16_t port, const std::string& line) {
        fd = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) throw std::runtime_error("connect");
        (void)::send(fd, line.data(), line.size(), MSG_NOSIGNAL);
    }
    ~Client() { if (fd >= 0) ::close(fd); }

    void pump() {
        std::uint8_t buf[65536];
        while (!eof) {
            const auto n = ::recv(fd, buf, sizeof buf, MSG_DONTWAIT);
            if (n == 0) { eof = true; break; }
            if (n < 0) break;
            raw.insert(raw.end(), buf, buf + n);
        }
        while (raw.size() - parsed >= 5) {
            const auto len = u32(raw.data() + parsed + 1);
            if (raw.size() - parsed < 5 + len) break;
            Rec r;
            r.type = raw[parsed];
            r.content.assign(raw.begin() + parsed + 5, raw.begin() + parsed + 5 + len);
            records.push_back(std::move(r));
            parsed += 5 + len;
        }
    }
    bool live() const {
        return std::any_of(records.begin(), records.end(), [](const Rec& r) { return r.type == kRecordLive; });
    }
};

template <class Done> bool run(FeedHub& hub, Done done, std::vector<Client*> clients, int ms = 3000) {
    const auto stop = Clock::now() + std::chrono::milliseconds(ms);
    while (Clock::now() < stop) {
        hub.poll(5);
        for (auto* c : clients) c->pump();
        if (done()) return true;
    }
    return false;
}

std::vector<Rec> snapshot_of(FeedHub& hub, const std::string& bot) {
    Client c(hub.port(), "WATCH " + bot + "\n");
    CHECK(run(hub, [&] { return c.live() || c.eof; }, {&c}));
    auto out = c.records;
    if (!out.empty() && out.back().type == kRecordLive) out.pop_back();
    return out;
}

bool is_state(const FeedOptions& o, int command) {
    return std::find(o.state_commands.begin(), o.state_commands.end(), command) != o.state_commands.end();
}

// Khung trạng thái của ảnh chụp, theo thứ tự: (command, body).
std::vector<std::pair<int, Bytes>> state_part(const FeedOptions& o, const std::vector<Rec>& snap) {
    std::vector<std::pair<int, Bytes>> out;
    for (const auto& r : snap)
        if (r.type == kRecordServer && is_state(o, r.command())) out.emplace_back(r.command(), r.body());
    return out;
}

std::size_t index_of(const std::vector<Rec>& snap, int command) {
    for (std::size_t i = 0; i < snap.size(); ++i)
        if (snap[i].type == kRecordServer && snap[i].command() == command) return i;
    return snap.size();
}

constexpr int kRole = 42;

// Bot online lâu: đổi đồ, lên cấp, học kỹ năng, cộng điểm qua nhiều map; ảnh chụp phần sau bị cắt.
void test_late_viewer_after_maps() {
    FeedOptions options;
    options.max_snapshot_bytes = 64u << 10;
    auto hub = make_feed_hub(options);
    auto feed = hub->open("bot-a");
    const auto skills1 = proto({{1, 5}, {3, 1}}), skills2 = proto({{1, 4}, {3, 2}});
    const auto attrs1 = proto({{1, 10}}), attrs2 = proto({{1, 0}});
    const auto add_sword = proto({{1, kRole}, {2, 9001}, {3, 100}});
    const auto add_potion = proto({{1, kRole}, {2, 9002}, {3, 200}});
    const auto wear_sword = proto({{2, 1}, {3, 9001}, {4, 3}, {6, 1}});
    const auto store_sword = proto({{2, 2}, {3, 9001}, {4, -1}, {6, 1}});

    feed->frame(Direction::server_to_bot, 104, text("role-data"));
    feed->frame(Direction::server_to_bot, 45000, skills1);
    feed->frame(Direction::server_to_bot, 50001, attrs1);
    feed->frame(Direction::server_to_bot, 130, add_sword);
    feed->frame(Direction::server_to_bot, 130, add_potion);
    feed->frame(Direction::server_to_bot, 131, wear_sword);
    feed->frame(Direction::server_to_bot, 138, text("42:100:5"));
    feed->frame(Direction::server_to_bot, 141, text("42:10:500:900:0"));
    feed->frame(Direction::server_to_bot, 123, text("map-a"));
    feed->frame(Direction::server_to_bot, 45000, skills2);
    feed->frame(Direction::server_to_bot, 131, store_sword);
    feed->frame(Direction::server_to_bot, 174, text("42:9002"));  // bình máu vừa nhặt đã rời túi
    feed->frame(Direction::server_to_bot, 174, text("42:7000"));  // món có từ 104 rời túi
    feed->frame(Direction::server_to_bot, 162, text("map-b"));
    feed->frame(Direction::server_to_bot, 50001, attrs2);
    feed->frame(Direction::server_to_bot, 138, text("42:200:5"));
    // Bot đứng lâu ở map b: phần sau khi vào map vượt giới hạn và bị cắt.
    for (int i = 0; i < 4000; ++i)
        feed->frame(Direction::server_to_bot, 600, text("filler-" + std::to_string(i) + std::string(40, 'x')));

    const auto snap = snapshot_of(*hub, "bot-a");
    CHECK(!snap.empty() && snap.front().command() == 104);
    const auto state = state_part(options, snap);
    const std::vector<std::pair<int, Bytes>> want{
        {130, add_sword}, {141, text("42:10:500:900:0")}, {45000, skills2}, {131, store_sword},
        {174, text("42:7000")}, {50001, attrs2}, {138, text("42:200:5")}};
    CHECK(state == want);
    // Phần trạng thái nằm trước khung vào map gần nhất; khung vào map cũ không còn.
    const auto entry = index_of(snap, 162);
    CHECK(entry < snap.size());
    CHECK(index_of(snap, 123) == snap.size());
    for (std::size_t i = entry; i < snap.size(); ++i) CHECK(!is_state(options, snap[i].command()));
    for (std::size_t i = 1; i < entry; ++i) CHECK(is_state(options, snap[i].command()));
    // Phần sau khi vào map đã bị cắt mà ảnh chụp vẫn trong giới hạn.
    CHECK(std::count_if(snap.begin(), snap.end(), [](const Rec& r) { return r.command() == 600; }) < 4000);
    std::size_t bytes = 0;
    for (const auto& r : snap) bytes += r.content.size() + 5;
    CHECK(bytes <= options.max_snapshot_bytes);
}

// 237 thay cả túi: mọi khung đồ trước nó bỏ đi. Vứt món vừa nhặt thì cả cặp rời ảnh chụp.
void test_bag_reset_and_drop() {
    FeedOptions options;
    auto hub = make_feed_hub(options);
    auto feed = hub->open("bot-b");
    const auto bag = proto({{1, 1}});
    feed->frame(Direction::server_to_bot, 104, text("role"));
    feed->frame(Direction::server_to_bot, 130, proto({{1, kRole}, {2, 1}, {3, 10}}));
    feed->frame(Direction::server_to_bot, 131, proto({{2, 3}, {3, 1}, {6, 5}}));
    feed->frame(Direction::server_to_bot, 428, proto({{1, 1}, {2, 10}}));
    feed->frame(Direction::server_to_bot, 174, text("42:5"));
    feed->frame(Direction::server_to_bot, 237, bag);
    feed->frame(Direction::server_to_bot, 131, proto({{2, 3}, {3, 2}, {6, 7}}));
    feed->frame(Direction::server_to_bot, 130, proto({{1, kRole}, {2, 3}, {3, 30}}));
    feed->frame(Direction::server_to_bot, 131, proto({{3, 3}, {6, -1}}));      // vứt (ModType 0) món vừa nhặt
    feed->frame(Direction::server_to_bot, 131, proto({{2, 4}, {3, 4}}));       // hủy món có từ trước
    feed->frame(Direction::server_to_bot, 131, proto({{2, 5}, {3, 2}}));       // bán cho NPC món đã đổi
    auto state = state_part(options, snapshot_of(*hub, "bot-b"));
    const std::vector<std::pair<int, Bytes>> want{
        {237, bag}, {131, proto({{2, 4}, {3, 4}})}, {131, proto({{2, 5}, {3, 2}})}};
    CHECK(state == want);
}

// Danh vọng theo loại, phái theo role; giá trị tuyệt đối giữ bản mới nhất.
void test_keys() {
    FeedOptions options;
    auto hub = make_feed_hub(options);
    auto feed = hub->open("bot-c");
    feed->frame(Direction::server_to_bot, 104, text("role"));
    feed->frame(Direction::server_to_bot, 50069, proto({{1, 1}, {2, 1}, {3, 10}}));
    feed->frame(Direction::server_to_bot, 50069, proto({{1, 2}, {2, 1}, {3, 5}}));
    feed->frame(Direction::server_to_bot, 50003, proto({{1, kRole}, {2, 1}, {3, 0}}));
    feed->frame(Direction::server_to_bot, 50003, proto({{1, 77}, {2, 3}, {3, 1}}));
    feed->frame(Direction::server_to_bot, 50069, proto({{1, 1}, {2, 2}, {3, 0}}));
    feed->frame(Direction::server_to_bot, 50003, proto({{1, kRole}, {2, 1}, {3, 2}}));
    feed->frame(Direction::server_to_bot, 50133, text("10:0:0:0"));
    feed->frame(Direction::server_to_bot, 50056, text("5:6"));
    feed->frame(Direction::server_to_bot, 170, text("42:1:2"));
    feed->frame(Direction::server_to_bot, 50133, text("11:0:0:0"));
    feed->frame(Direction::server_to_bot, 50056, text("7:8"));
    feed->frame(Direction::server_to_bot, 170, text("42:3:4"));
    const auto state = state_part(options, snapshot_of(*hub, "bot-c"));
    const std::vector<std::pair<int, Bytes>> want{
        {50069, proto({{1, 2}, {2, 1}, {3, 5}})}, {50003, proto({{1, 77}, {2, 3}, {3, 1}})},
        {50069, proto({{1, 1}, {2, 2}, {3, 0}})}, {50003, proto({{1, kRole}, {2, 1}, {3, 2}})},
        {50133, text("11:0:0:0")}, {50056, text("7:8")}, {170, text("42:3:4")}};
    CHECK(state == want);
}

// Người xem đang nối nhận mọi khung live đúng thứ tự, kể cả bản sau đè bản trước.
// 104 mới (bot được bật lại) bắt đầu ảnh chụp mới, không còn trạng thái phiên trước.
void test_live_and_new_session() {
    FeedOptions options;
    auto hub = make_feed_hub(options);
    auto feed = hub->open("bot-d");
    feed->frame(Direction::server_to_bot, 104, text("role-1"));
    Client c(hub->port(), "WATCH bot-d\n");
    CHECK(run(*hub, [&] { return c.live(); }, {&c}));
    const std::vector<std::pair<int, std::string>> sent{
        {45000, "s1"}, {123, "map"}, {45000, "s2"}, {138, "42:1:1"}, {138, "42:2:2"}};
    for (const auto& [cmd, body] : sent) feed->frame(Direction::server_to_bot, cmd, text(body));
    CHECK(run(*hub, [&] { return c.records.size() >= 2 + sent.size(); }, {&c}));
    std::vector<std::pair<int, std::string>> got;
    for (std::size_t i = 2; i < c.records.size(); ++i) {
        const auto b = c.records[i].body();
        got.emplace_back(c.records[i].command(), std::string(b.begin(), b.end()));
    }
    CHECK(got == sent);

    feed->disconnected("bot mất kết nối");
    feed->frame(Direction::server_to_bot, 104, text("role-2"));
    const auto snap = snapshot_of(*hub, "bot-d");
    CHECK(snap.size() == 1 && snap[0].command() == 104 && snap[0].body() == text("role-2"));
}

// Phần trạng thái quá lớn: cắt bản cũ nhất của nó, không bao giờ bỏ 104 hay khung vào map.
void test_state_over_limit() {
    FeedOptions options;
    options.max_snapshot_bytes = 4096;
    auto hub = make_feed_hub(options);
    auto feed = hub->open("bot-e");
    feed->frame(Direction::server_to_bot, 104, text("role"));
    for (int id = 1; id <= 400; ++id) feed->frame(Direction::server_to_bot, 130, proto({{1, kRole}, {2, id}, {3, id}}));
    feed->frame(Direction::server_to_bot, 123, text("map"));
    const auto snap = snapshot_of(*hub, "bot-e");
    CHECK(!snap.empty() && snap.front().command() == 104 && snap.back().command() == 123);
    const auto state = state_part(options, snap);
    CHECK(!state.empty() && state.size() < 400);
    if (!state.empty()) CHECK(state.back().second == proto({{1, kRole}, {2, 400}, {3, 400}}));
    std::size_t bytes = 0;
    for (const auto& r : snap) bytes += r.content.size() + 5;
    CHECK(bytes <= options.max_snapshot_bytes);
}
} // namespace

int main() {
    test_late_viewer_after_maps();
    test_bag_reset_and_drop();
    test_keys();
    test_live_and_new_session();
    test_state_over_limit();
    if (failures) {
        std::fprintf(stderr, "%d lỗi\n", failures);
        return 1;
    }
    std::puts("PASS viewer_state_criteria");
    return 0;
}
