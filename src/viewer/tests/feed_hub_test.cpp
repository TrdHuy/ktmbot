// Test cài đặt kênh xem (#228): nối socket thật vào hub trên loopback, một luồng như worker.
#include "../contract/viewer.hpp"
#include "../testing.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <zlib.h>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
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
Bytes filled(std::size_t n, std::uint8_t value) { return Bytes(n, value); }

struct Rec {
    std::uint8_t type = 0;
    Bytes content;
    int command() const { return content.size() >= 6 ? content[4] | (content[5] << 8) : -1; }
    Bytes body() const { return content.size() >= 6 ? Bytes(content.begin() + 6, content.end()) : Bytes{}; }
    std::string reason() const { return std::string(content.begin(), content.end()); }
};

std::uint32_t u32(const std::uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (std::uint32_t(p[3]) << 24); }

struct Client {
    int fd = -1;
    Bytes raw;      // mọi byte nhận được, để dò chuỗi bí mật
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
        if (!line.empty()) (void)::send(fd, line.data(), line.size(), MSG_NOSIGNAL);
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
    bool ended() const { return !records.empty() && records.back().type == kRecordEnd; }
    bool live() const {
        return std::any_of(records.begin(), records.end(), [](const Rec& r) { return r.type == kRecordLive; });
    }
    bool contains(const std::string& needle) const {
        return std::search(raw.begin(), raw.end(), needle.begin(), needle.end()) != raw.end();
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

void test_pre_104_and_secrets() {
    const std::string user = "qa_user_7f3a", pass = "S3cr3t-Pass-91", token = "tok-ABCDEF-123456";
    auto hub = make_feed_hub(FeedOptions{});
    auto feed = hub->open("bot-a");
    // Phiên mới: đăng nhập, roster, chọn role. Mọi khung ở đây phải bị bỏ.
    feed->frame(Direction::bot_to_server, 20, text(user + ":" + token));
    feed->frame(Direction::server_to_bot, 20, text("1:" + token));
    feed->frame(Direction::bot_to_server, 100, text(user + ":" + pass));
    feed->frame(Direction::server_to_bot, 100, text("ok:" + user));
    feed->frame(Direction::server_to_bot, 101, text("1:" + user));
    feed->frame(Direction::bot_to_server, 107, text("pre-move"));
    feed->frame(Direction::server_to_bot, 600, text("pre-world"));
    feed->frame(Direction::bot_to_server, 104, text(user + ":42:" + token));
    feed->frame(Direction::server_to_bot, 104, text("role-data"));
    feed->frame(Direction::bot_to_server, 105, text("42:" + token));
    feed->frame(Direction::server_to_bot, 600, text("world"));
    feed->frame(Direction::bot_to_server, 107, text("move"));
    feed->frame(Direction::bot_to_server, 20, text(token));
    feed->frame(Direction::bot_to_server, 100, text(pass));

    Client c(hub->port(), "WATCH bot-a\n");
    CHECK(run(*hub, [&] { return c.live(); }, {&c}));
    CHECK(c.records.size() == 4);
    if (c.records.size() == 4) {
        CHECK(c.records[0].type == kRecordServer && c.records[0].command() == 104 && c.records[0].body() == text("role-data"));
        // Dạng khung như trên dây: [u32 độ dài = body + 2][u16 command][body].
        CHECK(u32(c.records[0].content.data()) == 2 + 9);
        CHECK(c.records[1].type == kRecordServer && c.records[1].command() == 600 && c.records[1].body() == text("world"));
        // Khung bot gửi: không có lớp XOR, không có ticks hay checksum.
        CHECK(c.records[2].type == kRecordBot && c.records[2].command() == 107 && c.records[2].body() == text("move"));
        CHECK(c.records[3].type == kRecordLive && c.records[3].content.empty());
    }
    feed->frame(Direction::server_to_bot, 601, text("live"));
    CHECK(run(*hub, [&] { return c.records.size() >= 5; }, {&c}));
    // Vào lại mà không báo disconnected: gói đăng nhập giữa phiên đóng phiên cũ, không lọt ra,
    // người xem được giữ và nhận 104 mới như khung live.
    feed->frame(Direction::server_to_bot, 100, text("ok:" + user + ":" + token));
    feed->frame(Direction::server_to_bot, 101, text("1:" + user));
    feed->frame(Direction::bot_to_server, 107, text("gap-move"));
    feed->frame(Direction::server_to_bot, 104, text("role-2"));
    CHECK(run(*hub, [&] { return c.records.size() >= 6; }, {&c}));
    feed->disconnected("bot dừng");
    CHECK(run(*hub, [&] { return c.eof; }, {&c}));
    CHECK(c.ended() && c.records.back().reason() == "bot dừng");
    CHECK(c.records.size() == 7);
    if (c.records.size() == 7) {
        CHECK(c.records[4].command() == 601);
        CHECK(c.records[5].type == kRecordServer && c.records[5].command() == 104 && c.records[5].body() == text("role-2"));
    }
    CHECK(!c.contains("gap-move"));
    for (const auto& secret : {user, pass, token}) CHECK(!c.contains(secret));
    CHECK(!c.contains("pre-move") && !c.contains("pre-world"));
    // Sau khi kết thúc, chưa có 104 mới thì bot coi như không online.
    Client after(hub->port(), "WATCH bot-a\n");
    CHECK(run(*hub, [&] { return after.eof; }, {&after}));
    CHECK(after.ended() && after.records.back().reason() == "bot không online" && after.records.size() == 1);
}

void test_allowlist() {
    auto hub = make_feed_hub(FeedOptions{});
    auto feed = hub->open("bot-a");
    feed->frame(Direction::server_to_bot, 104, text("role"));
    // Kiểm trên luồng live: ảnh chụp còn gộp khung nên không dùng để đếm ở đây.
    Client c(hub->port(), "WATCH bot-a\n");
    CHECK(run(*hub, [&] { return c.live(); }, {&c}));
    const std::vector<int> sent{20, 23, 100, 101, 102, 104, 105, 106, 107, 124, 413, 999, 45009, 50008, 112, 70000, -1};
    for (int cmd : sent) feed->frame(Direction::bot_to_server, cmd, text("b" + std::to_string(cmd)));
    feed->frame(Direction::server_to_bot, 900, text("end-marker"));
    CHECK(run(*hub, [&] { return !c.records.empty() && c.records.back().command() == 900; }, {&c}));
    std::vector<int> got;
    for (const auto& r : c.records) if (r.type == kRecordBot) got.push_back(r.command());
    CHECK((got == std::vector<int>{107, 413, 45009, 50008, 112}));
    for (const auto& r : c.records)
        if (r.type == kRecordBot) CHECK(r.body() == text("b" + std::to_string(r.command())));

    // Danh sách tùy chỉnh vẫn không chép được gói đăng nhập hay chọn role.
    FeedOptions custom;
    custom.bot_commands = {500, 20, 100, 104};
    auto hub2 = make_feed_hub(custom);
    auto feed2 = hub2->open("bot-b");
    feed2->frame(Direction::server_to_bot, 104, text("role"));
    for (int cmd : {20, 100, 104, 107, 500}) feed2->frame(Direction::bot_to_server, cmd, text("x"));
    Client c2(hub2->port(), "WATCH bot-b\n");
    CHECK(run(*hub2, [&] { return c2.live(); }, {&c2}));
    got.clear();
    for (const auto& r : c2.records) if (r.type == kRecordBot) got.push_back(r.command());
    CHECK((got == std::vector<int>{500}));
}

std::vector<Rec> snapshot_of(FeedHub& hub, const std::string& bot) {
    Client c(hub.port(), "WATCH " + bot + "\n");
    CHECK(run(hub, [&] { return c.live() || c.eof; }, {&c}));
    auto out = c.records;
    if (!out.empty() && out.back().type == kRecordLive) out.pop_back();
    return out;
}

std::size_t wire_size(const std::vector<Rec>& records) {
    std::size_t n = 0;
    for (const auto& r : records) n += 5 + r.content.size();
    return n;
}

void test_snapshot_limit() {
    FeedOptions o;
    o.max_snapshot_bytes = 2000;
    auto hub = make_feed_hub(o);
    auto feed = hub->open("bot-a");
    feed->frame(Direction::server_to_bot, 104, filled(100, 1));
    for (int i = 0; i < 30; ++i) feed->frame(Direction::server_to_bot, 700, filled(100, 2));
    // Vào map: phần trước đó (trừ 104) không còn trong ảnh chụp.
    feed->frame(Direction::server_to_bot, 123, filled(50, 3));
    for (int i = 0; i < 100; ++i) {
        Bytes body = filled(100, 4);
        body[0] = static_cast<std::uint8_t>(i);
        feed->frame(i % 3 ? Direction::server_to_bot : Direction::bot_to_server, i % 3 ? 701 : 45009, body);
    }
    auto snap = snapshot_of(*hub, "bot-a");
    CHECK(wire_size(snap) <= o.max_snapshot_bytes);
    CHECK(wire_size(snap) > o.max_snapshot_bytes - 111);  // chỉ bỏ vừa đủ
    CHECK(snap.size() >= 3);
    if (snap.size() >= 3) {
        CHECK(snap[0].command() == 104 && snap[0].body() == filled(100, 1));
        CHECK(snap[1].command() == 123);
        // Phần còn lại là đoạn cuối liên tiếp, đúng thứ tự, kết thúc ở khung cuối cùng.
        for (std::size_t i = 2; i < snap.size(); ++i) {
            const int index = 100 - int(snap.size() - i);
            CHECK(snap[i].body()[0] == index);
            CHECK(snap[i].type == (index % 3 ? kRecordServer : kRecordBot));
            CHECK(snap[i].command() == (index % 3 ? 701 : 45009));
        }
        for (const auto& r : snap) CHECK(r.command() != 700);
    }
    // 162 cũng là mốc vào map.
    feed->frame(Direction::server_to_bot, 162, filled(10, 5));
    feed->frame(Direction::server_to_bot, 702, filled(10, 6));
    snap = snapshot_of(*hub, "bot-a");
    CHECK(snap.size() == 3);
    if (snap.size() == 3) CHECK(snap[0].command() == 104 && snap[1].command() == 162 && snap[2].command() == 702);
    // 104 và khung vào map lớn hơn giới hạn thì vẫn giữ hai khung đó.
    feed->frame(Direction::server_to_bot, 123, filled(3000, 7));
    feed->frame(Direction::server_to_bot, 703, filled(10, 8));
    snap = snapshot_of(*hub, "bot-a");
    CHECK(snap.size() == 2);
    if (snap.size() == 2) CHECK(snap[0].command() == 104 && snap[1].command() == 123);
}

// Ca 175 ngày 26/12/2026: đăng nhập ở map 89, qua map 90, rồi cổng của map 90 từ chối liên tục. Người vào xem sau phải thấy map 90.
void test_refused_portal_keeps_map() {
    const auto map_change = [](int map, int error) {   // SCMapChange; ErrorCode 0 thì protobuf-net không ghi trường 7
        Bytes b{8, 42, 24, std::uint8_t(map)};
        if (error) {
            b.push_back(56);
            for (auto v = std::uint64_t(std::int64_t(error)); ; v >>= 7) {
                b.push_back(std::uint8_t(v < 128 ? v : (v & 127) | 128));
                if (v < 128) break;
            }
        }
        return b;
    };
    auto hub = make_feed_hub(FeedOptions{});
    auto feed = hub->open("bot-a");
    feed->frame(Direction::server_to_bot, 104, filled(100, 1));
    feed->frame(Direction::server_to_bot, 123, map_change(90, -1));
    feed->frame(Direction::server_to_bot, 700, text("npc"));
    const auto kept = snapshot_of(*hub, "bot-a");
    CHECK(kept.size() == 3);
    Client watching(hub->port(), "WATCH bot-a\n");
    CHECK(run(*hub, [&] { return watching.live(); }, {&watching}));
    const auto before = watching.records.size();
    for (const int error : {5, 5, 5, 0, 1, 2, 3, 4}) feed->frame(Direction::server_to_bot, 123, map_change(27, error));
    auto snap = snapshot_of(*hub, "bot-a");
    CHECK(snap.size() == 3);
    if (snap.size() == 3) CHECK(snap[1].command() == 123 && snap[1].body() == map_change(90, -1) && snap[2].command() == 700);
    CHECK(run(*hub, [&] { return watching.records.size() >= before + 8; }, {&watching}));   // người đang xem vẫn nhận đủ
    feed->frame(Direction::server_to_bot, 123, map_change(27, -1));
    snap = snapshot_of(*hub, "bot-a");
    CHECK(snap.size() == 2 && snap.back().body() == map_change(27, -1));                      // qua cổng thật thì sang map mới
}

// KiemTheMobile#336: server không báo lại 45002. Bot học chiêu mới rồi xếp thanh, người mở trang sau phải thấy thanh mới dù bot chưa đăng nhập lại.
void test_skill_bar_updates_role() {
    const auto field = [](int number, const std::string& value) {
        Bytes b;
        for (unsigned v = unsigned(number) << 3 | 2; ; v >>= 7) { b.push_back(std::uint8_t(v < 128 ? v : (v & 127) | 128)); if (v < 128) break; }
        b.push_back(std::uint8_t(value.size()));
        b.insert(b.end(), value.begin(), value.end());
        return b;
    };
    const auto join = [](std::vector<Bytes> parts) { Bytes b; for (auto& p : parts) b.insert(b.end(), p.begin(), p.end()); return b; };
    const Bytes id{8, 42}, name = field(2, "bot"), quest = field(26, std::string(100, 'q'));
    const auto old_bar = field(30, "59|-1"), new_bar = field(30, "59|62"), human = field(30, "62|-1|59");
    const auto packed = [](const Bytes& b) {
        uLongf n = compressBound(uLong(b.size())); Bytes out(n);
        if (compress(out.data(), &n, b.data(), uLong(b.size())) != Z_OK) throw std::runtime_error("nén");
        out.resize(n); return out;
    };
    const auto unpacked = [](const Bytes& b) {
        uLongf n = 65536; Bytes out(n);
        if (uncompress(out.data(), &n, b.data(), uLong(b.size())) != Z_OK) throw std::runtime_error("giải nén");
        out.resize(n); return out;
    };
    for (const bool zip : {false, true}) {
        auto hub = make_feed_hub(FeedOptions{});
        auto feed = hub->open("bot-a");
        const auto role = join({id, name, old_bar, quest});
        const auto body = [&] { const auto snap = snapshot_of(*hub, "bot-a"); return snap.empty() ? Bytes{} : zip ? unpacked(snap[0].body()) : snap[0].body(); };
        feed->frame(Direction::server_to_bot, 104, zip ? packed(role) : role);
        feed->frame(Direction::server_to_bot, 700, text("npc"));
        CHECK(body() == role);
        Client watching(hub->port(), "WATCH bot-a\n");
        CHECK(run(*hub, [&] { return watching.live(); }, {&watching}));
        const auto before = watching.records.size();
        feed->frame(Direction::bot_to_server, 45002, text("59|62"));
        CHECK(body() == join({id, name, quest, new_bar}));
        CHECK(watching.records.size() == before);                       // gói này không phát cho ai
        feed->frame(Direction::bot_to_server, 45002, text("62|-1|59"));   // người điều khiển tự xếp
        CHECK(body() == join({id, name, quest, human}));
        const auto snap = snapshot_of(*hub, "bot-a");
        CHECK(snap.size() == 2 && snap[0].command() == 104 && snap[1].command() == 700);
        feed->frame(Direction::bot_to_server, 45002, filled(5000, 'x'));   // quá dài: giữ thanh cũ
        CHECK(body() == join({id, name, quest, human}));
    }
    // 104 lạ thì giữ nguyên, không hỏng kênh xem.
    auto hub = make_feed_hub(FeedOptions{});
    auto feed = hub->open("bot-a");
    feed->frame(Direction::server_to_bot, 104, filled(100, 1));
    feed->frame(Direction::bot_to_server, 45002, text("59|62"));
    const auto snap = snapshot_of(*hub, "bot-a");
    CHECK(snap.size() == 1 && snap[0].body() == filled(100, 1));
}

void test_slow_viewer() {
    FeedOptions o;
    o.max_viewer_backlog_bytes = 64 * 1024;
    o.max_snapshot_bytes = 32 * 1024;
    auto hub = make_feed_hub(o);
    auto feed = hub->open("bot-a");
    feed->frame(Direction::server_to_bot, 104, text("role"));
    Client slow(hub->port(), "WATCH bot-a\n");
    Client fast(hub->port(), "WATCH bot-a\n");
    CHECK(run(*hub, [&] { return slow.live() && fast.live(); }, {&slow, &fast}));
    const Bytes body = filled(4096, 9);
    double worst = 0, total = 0;
    std::size_t fast_frames = 0;
    for (int i = 0; i < 4000; ++i) {
        const auto start = Clock::now();
        feed->frame(Direction::server_to_bot, 800, body);
        const double spent = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        worst = std::max(worst, spent);
        total += spent;
        hub->poll(0);
        fast.pump();  // người xem nhanh đọc đều, người xem chậm không đọc
    }
    std::printf("slow-viewer frame() worst=%.3fms total=%.1fms for 4000 frames\n", worst, total);
    CHECK(worst < 20.0);
    CHECK(total < 2000.0);
    CHECK(run(*hub, [&] { return slow.eof; }, {&slow, &fast}));
    CHECK(slow.ended() && slow.records.back().reason() == "chậm");
    for (const auto& r : fast.records) if (r.type == kRecordServer && r.command() == 800) ++fast_frames;
    CHECK(!fast.ended());
    CHECK(fast_frames > 0);
    feed->disconnected("bot dừng");
    CHECK(run(*hub, [&] { return fast.eof; }, {&fast}));
    CHECK(fast.ended() && fast.records.back().reason() == "bot dừng");
    fast_frames = 0;
    for (const auto& r : fast.records) if (r.type == kRecordServer && r.command() == 800) ++fast_frames;
    CHECK(fast_frames == 4000);
}

void test_offline_and_other_bot() {
    FeedOptions o;
    o.max_viewers_per_bot = 1;
    auto hub = make_feed_hub(o);
    auto online = hub->open("bot-a");
    auto waiting = hub->open("bot-b");  // chưa có 104
    online->frame(Direction::server_to_bot, 104, text("role"));
    waiting->frame(Direction::server_to_bot, 101, text("roster"));
    auto expect_end = [&](const std::string& line, const std::string& reason) {
        Client c(hub->port(), line);
        CHECK(run(*hub, [&] { return c.eof; }, {&c}));
        CHECK(c.records.size() == 1 && c.ended() && c.records.back().reason() == reason);
    };
    expect_end("WATCH bot-zz\n", "bot không online");
    expect_end("WATCH bot-b\n", "bot không online");
    expect_end("HELLO\n", "lệnh không hợp lệ");
    expect_end("WATCH \n", "lệnh không hợp lệ");
    Client first(hub->port(), "WATCH bot-a\r\n");
    CHECK(run(*hub, [&] { return first.live(); }, {&first}));
    expect_end("WATCH bot-a\n", "quá nhiều người xem");
    online->disconnected("bot dừng");
    CHECK(run(*hub, [&] { return first.eof; }, {&first}));
    CHECK(first.ended() && first.records.back().reason() == "bot dừng");
    expect_end("WATCH bot-a\n", "bot không online");
    // Feed chưa từng có phiên mà báo mất kết nối: vẫn là bot không online.
    waiting->disconnected("bot mất kết nối");
    expect_end("WATCH bot-b\n", "bot không online");
    // Phiên mới bắt đầu lại từ 104.
    online->frame(Direction::server_to_bot, 900, text("before"));
    online->frame(Direction::server_to_bot, 104, text("role2"));
    auto snap = snapshot_of(*hub, "bot-a");
    CHECK(snap.size() == 1 && snap[0].body() == text("role2"));
    // Hủy feed: người xem nhận "bot dừng".
    Client last(hub->port(), "WATCH bot-a\n");
    CHECK(run(*hub, [&] { return last.live(); }, {&last}));
    online.reset();
    CHECK(run(*hub, [&] { return last.eof; }, {&last}));
    CHECK(last.ended() && last.records.back().reason() == "bot dừng");
    expect_end("WATCH bot-a\n", "bot không online");
}

std::size_t count(const Client& c, std::uint8_t type, int command = -1) {
    return std::count_if(c.records.begin(), c.records.end(),
                         [&](const Rec& r) { return r.type == type && (command < 0 || r.command() == command); });
}

// Bot vào lại phiên (di chuyển dài, retry sau lỗi mạng): người xem được giữ qua khoảng trống.
void test_reconnect_gap() {
    std::uint64_t fake = 1'000'000;
    ktmbot::viewer::testing::set_clock([&] { return fake; });
    const std::string user = "qa_gap_user", pass = "Gap-Pass-551", token = "gap-token-9988";
    auto login = [&](BotFeed& f) {
        f.frame(Direction::bot_to_server, 20, text(user + ":" + token));
        f.frame(Direction::server_to_bot, 20, text("1:" + token));
        f.frame(Direction::bot_to_server, 100, text(user + ":" + pass));
        f.frame(Direction::server_to_bot, 100, text("ok:" + user));
        f.frame(Direction::server_to_bot, 101, text("1:" + user));
        f.frame(Direction::bot_to_server, 107, text("gap-move"));
        f.frame(Direction::server_to_bot, 600, text("gap-world"));
        f.frame(Direction::bot_to_server, 104, text(user + ":42:" + token));
    };
    auto hub = make_feed_hub(FeedOptions{});
    auto feed = hub->open("bot-a");
    login(*feed);
    feed->frame(Direction::server_to_bot, 104, text("r1"));
    Client a(hub->port(), "WATCH bot-a\n");
    CHECK(run(*hub, [&] { return a.live(); }, {&a}));

    // Lần 1: vào lại phiên theo kế hoạch.
    feed->disconnected("bot vào lại phiên");
    login(*feed);
    feed->frame(Direction::server_to_bot, 104, text("r2"));
    feed->frame(Direction::server_to_bot, 610, text("after-r2"));
    CHECK(run(*hub, [&] { return count(a, kRecordServer, 610) == 1; }, {&a}));

    // Lần 2: mất kết nối; người xem mới vào trong khoảng trống thì chờ, chưa nhận gì.
    feed->disconnected("bot mất kết nối");
    Client b(hub->port(), "WATCH bot-a\n");
    (void)run(*hub, [] { return false; }, {&a, &b}, 100);
    CHECK(b.records.empty() && !b.eof);
    fake += 60'000;
    login(*feed);
    feed->frame(Direction::server_to_bot, 104, text("r3"));
    feed->frame(Direction::server_to_bot, 611, text("after-r3"));
    CHECK(run(*hub, [&] { return count(a, kRecordServer, 611) == 1 && count(b, kRecordServer, 611) == 1; }, {&a, &b}));
    CHECK(!a.ended() && !b.ended());
    // Người xem cũ: 104 r1 (ảnh chụp), loại 2, rồi mọi thứ live, gồm 104 của hai phiên sau.
    std::vector<std::string> a_roles;
    for (const auto& r : a.records)
        if (r.command() == 104) {
            const auto body = r.body();
            a_roles.emplace_back(body.begin(), body.end());
        }
    CHECK((a_roles == std::vector<std::string>{"r1", "r2", "r3"}));
    CHECK(count(a, kRecordLive) == 1);
    // Người xem mới: ảnh chụp chỉ có 104 r3, rồi loại 2, rồi live.
    CHECK(b.records.size() == 3);
    if (b.records.size() == 3) {
        CHECK(b.records[0].command() == 104 && b.records[0].body() == text("r3"));
        CHECK(b.records[1].type == kRecordLive);
        CHECK(b.records[2].command() == 611);
    }
    for (const Client* c : {&a, &b}) {
        for (const auto& secret : {user, pass, token}) CHECK(!c->contains(secret));
        CHECK(!c->contains("gap-move") && !c->contains("gap-world"));
    }

    // Quá 120 giây không có phiên mới: kết thúc với lý do cuối. Hạn tính từ lần mất phiên đầu.
    feed->disconnected("bot vào lại phiên");
    fake += 100'000;
    feed->disconnected("bot mất kết nối");  // retry thất bại, chưa có 104
    fake += 19'000;
    (void)run(*hub, [] { return false; }, {&a, &b}, 100);
    CHECK(!a.ended() && !b.ended());
    fake += 2'000;
    CHECK(run(*hub, [&] { return a.eof && b.eof; }, {&a, &b}));
    CHECK(a.ended() && a.records.back().reason() == "bot mất kết nối");
    CHECK(b.ended() && b.records.back().reason() == "bot mất kết nối");
    {
        Client c(hub->port(), "WATCH bot-a\n");
        CHECK(run(*hub, [&] { return c.eof; }, {&c}));
        CHECK(c.records.size() == 1 && c.ended() && c.records.back().reason() == "bot không online");
    }

    // "bot dừng" kết thúc ngay, kể cả người đang chờ trong khoảng trống.
    feed->frame(Direction::server_to_bot, 104, text("r4"));
    Client d(hub->port(), "WATCH bot-a\n");
    CHECK(run(*hub, [&] { return d.live(); }, {&d}));
    feed->disconnected("bot mất kết nối");
    Client e(hub->port(), "WATCH bot-a\n");
    (void)run(*hub, [] { return false; }, {&d, &e}, 100);
    feed->disconnected("bot dừng");
    CHECK(run(*hub, [&] { return d.eof && e.eof; }, {&d, &e}));
    CHECK(d.ended() && d.records.back().reason() == "bot dừng");
    CHECK(e.records.size() == 1 && e.ended() && e.records.back().reason() == "bot dừng");
    ktmbot::viewer::testing::set_clock({});
}

// Body protobuf: mỗi phần tử (field, số) là varint; số âm của field là chuỗi độ dài -số byte 'x'.
Bytes pb(std::initializer_list<std::pair<int, std::int64_t>> fields) {
    Bytes out;
    auto varint = [&](std::uint64_t v) {
        do {
            std::uint8_t b = v & 0x7f;
            v >>= 7;
            out.push_back(v ? b | 0x80 : b);
        } while (v);
    };
    for (auto [field, value] : fields) {
        if (value >= 0) {
            varint(std::uint64_t(field) << 3);
            varint(std::uint64_t(value));
        } else {
            varint(std::uint64_t(field) << 3 | 2);
            varint(std::uint64_t(-value));
            out.insert(out.end(), std::size_t(-value), 'x');
        }
    }
    return out;
}

Bytes zipped(const Bytes& raw) {
    uLongf size = compressBound(raw.size());
    Bytes out(size);
    if (compress(out.data(), &size, raw.data(), raw.size()) != Z_OK) throw std::runtime_error("compress");
    out.resize(size);
    return out;
}

// Phiên dài đứng yên một map (lỗi khi owner nghiệm thu: 170.891 khung, 3,3 MB): ảnh chụp gộp theo nghĩa.
void test_semantic_snapshot() {
    auto hub = make_feed_hub(FeedOptions{});
    auto feed = hub->open("bot-a");
    auto server = [&](int cmd, const Bytes& body) { feed->frame(Direction::server_to_bot, cmd, body); };
    server(104, text("role"));
    server(123, text("enter"));
    server(999, text("keep-A"));
    const Bytes monster = zipped(pb({{1, 50}, {2, -400}, {4, 7}}));  // >256 byte thì server nén zlib
    CHECK(monster.size() > 2 && monster[0] == 0x78);
    server(122, monster);
    server(110, pb({{1, 5}, {2, 60}, {3, -20}}));
    const auto start = Clock::now();
    for (int i = 0; i < 100000; ++i) {
        server(166, pb({{1, 11 + i % 3}, {2, i}, {5, 100}}));
        if (i % 10 < 3) feed->frame(Direction::bot_to_server, 112, text("pos-" + std::to_string(i)));
        if (i == 50000) {
            server(999, text("keep-B"));
            server(166, pb({{1, 50}, {2, 1}}));
            server(107, pb({{1, 50}, {2, 1}, {3, 2}}));
        }
    }
    const double spent = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    std::printf("semantic snapshot: 130000 frame() in %.1fms\n", spent);
    for (const char* t : {"a", "b", "c"}) server(23, text(t));
    server(613, text("p1"));
    server(613, text("p2"));
    server(107, pb({{1, 11}, {2, 1}}));
    server(107, pb({{1, 11}, {2, 2}}));
    server(413, pb({{1, 11}, {2, 3}}));
    server(127, text("50:6"));  // cặp 122/127 rời ảnh chụp cùng 166, 107 của id 50
    server(127, text("60:6"));  // cặp 110/127
    server(127, text("77:6"));  // không có xuất hiện tương ứng: giữ nguyên
    server(999, text("keep-C"));

    auto snap = snapshot_of(*hub, "bot-a");
    std::vector<std::string> got;
    for (const auto& r : snap) {
        const auto body = r.body();
        std::string label = (r.type == kRecordBot ? "B" : "S") + std::to_string(r.command());
        if (r.command() == 166 || r.command() == 413) label += ":" + std::to_string(body[1]) + ":" + std::to_string(body.size());
        else label += ":" + std::string(body.begin(), body.end());
        got.push_back(label);
    }
    const auto life = [](int id, int hp) { return "S166:" + std::to_string(id) + ":" + std::to_string(pb({{1, id}, {2, hp}, {5, 100}}).size()); };
    const std::vector<std::string> expected{
        "S104:role", "S123:enter", "S999:keep-A", "S999:keep-B", "B112:pos-99992",
        life(12, 99997), life(13, 99998), life(11, 99999),
        "S23:c", "S613:p2", "S413:11:" + std::to_string(pb({{1, 11}, {2, 3}}).size()),
        "S127:77:6", "S999:keep-C"};
    CHECK(got == expected);
    if (got != expected)
        for (const auto& g : got) std::fprintf(stderr, "  got %s\n", g.c_str());
    // Giá trị máu cuối đúng của từng đối tượng.
    for (const auto& r : snap)
        if (r.command() == 166) {
            const auto body = r.body();
            const int id = body[1];
            CHECK(Bytes(body.begin(), body.end()) == pb({{1, id}, {2, id == 11 ? 99999 : id == 12 ? 99997 : 99998}, {5, 100}}));
        }
    std::printf("semantic snapshot: %zu frames, %zu bytes\n", snap.size(), wire_size(snap));

    // Giới hạn số khung: khung không gộp được vẫn bị chặn ở 20.000, giữ 104 và khung vào map.
    for (int i = 0; i < 25000; ++i) server(998, text(std::to_string(i)));
    snap = snapshot_of(*hub, "bot-a");
    CHECK(snap.size() == 20000);
    if (snap.size() == 20000) {
        CHECK(snap[0].command() == 104 && snap[1].command() == 123);
        CHECK(snap.back().command() == 998 && snap.back().body() == text("24999"));
        CHECK(snap[2].command() == 998 && snap[2].body() == text(std::to_string(25000 - 19998)));
    }
}

void test_loopback_only() {
    for (const char* bind : {"0.0.0.0", "10.0.0.1", "::", "localhost-x"}) {
        bool threw = false;
        try {
            (void)make_feed_hub(FeedOptions{}, bind);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        CHECK(threw);
    }
    auto hub = make_feed_hub(FeedOptions{}, "127.0.0.1");
    CHECK(hub->port() != 0);
    // Feed sống lâu hơn hub vẫn an toàn.
    auto feed = hub->open("bot-a");
    hub.reset();
    feed->frame(Direction::server_to_bot, 104, text("role"));
    feed->disconnected("x");
}
} // namespace

int main() {
    test_pre_104_and_secrets();
    test_allowlist();
    test_snapshot_limit();
    test_refused_portal_keeps_map();
    test_skill_bar_updates_role();
    test_slow_viewer();
    test_offline_and_other_bot();
    test_reconnect_gap();
    test_semantic_snapshot();
    test_loopback_only();
    if (failures) {
        std::fprintf(stderr, "viewer feed hub: %d failure(s)\n", failures);
        return 1;
    }
    std::puts("viewer feed hub: PASS");
    return 0;
}
