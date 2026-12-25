// Tiêu chí xong của contract #242 và #237 (cờ KTMBOT_VIEWER_QUEST_FORGE_CRITERIA): người xem vào giữa chừng thấy
// đúng nhiệm vụ đang làm, tiến độ, lịch sử đã trả và cấp cường hóa của món, dù bot đã đổi map sau đó.
// Cách chấm: phát lại ảnh chụp và phát lại cả phiên bằng đúng luật client (ktmcore gameplay::Tasks, forge_notice)
// phải cho cùng kết quả. Nối socket thật vào hub trên loopback, một luồng như worker.
#include "../contract/viewer.hpp"

#include <ktmcore/gameplay/tasks.hpp>
#include <ktmcore/protocol/forge.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <random>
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

constexpr int kRole = 42;
using Frame = std::pair<int, Bytes>;

// Khung như server gửi: TaskData (125, 156), chuỗi NotifyUpdateTask (139), chuỗi SetEquipForgeLevel (163).
Frame accept(int db, int task) { return {125, proto({{1, db}, {2, task}, {5, 1}, {8, 1}})}; }
Frame abandon(int db, int task) { return {156, proto({{1, db}, {2, task}})}; }
Frame progress(int db, int task, int value) {
    return {139, text(std::to_string(db) + ":" + std::to_string(task) + ":" + std::to_string(value) + ":0:1")};
}
Frame turn_in(int db, int task) { return progress(db, task, -2); }
Frame cancel(int db, int task) { return progress(db, task, -1); }
Frame forge(int item, int level, int result = 1) {
    return {163, text(std::to_string(result) + ":" + std::to_string(kRole) + ":" + std::to_string(item) + ":" +
                      std::to_string(level) + ":1")};
}
Frame add_item(int id) { return {130, proto({{1, kRole}, {2, id}, {3, 3759}})}; }
Frame map_enter(const std::string& name) { return {123, text(name)}; }

std::int64_t field(const Bytes& body, int wanted) {
    std::size_t at = 0;
    auto read = [&] {
        std::uint64_t v = 0;
        for (int shift = 0; at < body.size(); shift += 7) {
            const auto b = body[at++];
            v |= std::uint64_t(b & 0x7f) << shift;
            if (!(b & 0x80)) break;
        }
        return v;
    };
    while (at < body.size()) {
        const auto tag = read(), value = read();
        if (int(tag >> 3) == wanted) return static_cast<std::int64_t>(value);
    }
    return 0;
}

// Phần client đọc được từ một chuỗi khung, bắt đầu từ 104 có sẵn nhiệm vụ `initial`.
struct World {
    ktmcore::gameplay::Tasks tasks;
    std::map<std::int64_t, std::int64_t> forged;  // món có trong túi -> cấp cường hóa

    World(const std::vector<ktmcore::gameplay::ActiveTask>& initial, const std::vector<std::int64_t>& items) {
        std::vector<ktmcore::gameplay::Task> rows;
        for (int id = 100; id < 400; ++id) {
            ktmcore::gameplay::Task row;
            row.id = id;
            row.category = id < 300 ? 0 : 2;  // 300 trở đi: nhiệm vụ lặp lại, loại khác
            row.prev = id == 100 || id == 300 ? -1 : id - 1;
            row.next = id == 299 || id == 399 ? -1 : id + 1;
            row.kind = 1;
            row.count = 9;
            rows.push_back(row);
        }
        const std::vector<std::pair<int, int>> history{{0, 200}, {2, 300}};
        tasks.start(rows, initial, history);
        for (auto id : items) forged[id] = 0;
    }

    void apply(const Frame& f) {
        const auto& [command, body] = f;
        const std::string s(body.begin(), body.end());
        if (command == 125 || command == 156) {
            tasks.receive(command, {field(body, 1), int(field(body, 2)), int(field(body, 3)), int(field(body, 4)),
                                    int(field(body, 5))});
        } else if (command == 139) {
            int v[5];
            if (std::sscanf(s.c_str(), "%d:%d:%d:%d:%d", v, v + 1, v + 2, v + 3, v + 4) == 5)
                tasks.receive(command, {v[0], v[1], v[2], v[3], v[4]});
        } else if (command == 130) {
            forged.try_emplace(field(body, 2), 0);
        } else if (command == 174) {
            forged.erase(std::stoll(s.substr(s.find(':') + 1)));
        } else if (command == 163) {
            const auto notice = ktmcore::protocol::forge_notice(s, kRole);
            if (notice && forged.contains(notice->db)) forged[notice->db] = notice->forge;
        }
    }

    std::vector<std::vector<std::int64_t>> active() const {
        std::vector<std::vector<std::int64_t>> out;
        for (const auto& t : tasks.active) out.push_back({t.db, t.id, t.progress, t.fourth, t.fifth});
        return out;
    }
    bool same(const World& o) const {
        return active() == o.active() && tasks.completed == o.tasks.completed && tasks.latest == o.tasks.latest &&
               forged == o.forged;
    }
};

struct Case {
    std::vector<ktmcore::gameplay::ActiveTask> initial;  // nhiệm vụ trong 104
    std::vector<std::int64_t> items;                     // món trong 104
    std::vector<Frame> frames;
};

struct Result {
    World full, late;
    std::vector<Rec> snap;
    std::size_t count(std::vector<int> commands) const {
        return std::count_if(snap.begin(), snap.end(), [&](const Rec& r) {
            return std::find(commands.begin(), commands.end(), r.command()) != commands.end();
        });
    }
};

Result play(const Case& c, FeedOptions options = {}) {
    auto hub = make_feed_hub(options);
    auto feed = hub->open("bot");
    Result r{World(c.initial, c.items), World(c.initial, c.items), {}};
    feed->frame(Direction::server_to_bot, 104, text("role"));
    for (const auto& f : c.frames) {
        feed->frame(Direction::server_to_bot, f.first, f.second);
        r.full.apply(f);
    }
    r.snap = snapshot_of(*hub, "bot");
    for (const auto& rec : r.snap)
        if (rec.type == kRecordServer) r.late.apply({rec.command(), rec.body()});
    return r;
}

// Đúng ca của ticket: 236 có từ 104, trả rồi nhận 237... rồi đổi map; 243 nhận trước lần đổi map gần nhất.
void test_turned_in_then_map() {
    const auto r = play({{{1, 236, 3, 0, 1}}, {}, {
        map_enter("63"), turn_in(1, 236), accept(2, 237), progress(2, 237, 9), turn_in(2, 237),
        accept(3, 238), progress(3, 238, 4), map_enter("53"), map_enter("18")}});
    CHECK(r.full.same(r.late));
    CHECK(r.late.tasks.active.size() == 1 && r.late.tasks.active[0].id == 238 && r.late.tasks.active[0].progress == 4);
    CHECK(r.late.tasks.completed.contains(236) && r.late.tasks.completed.contains(237));
    CHECK(r.late.tasks.next(0) && r.late.tasks.next(0)->id == 238);
}

// Nhiều nhiệm vụ song song: mỗi nhiệm vụ giữ tiến độ riêng qua lần đổi map.
void test_many_tasks() {
    const auto r = play({{{1, 210, 0, 0, 1}, {2, 310, 5, 0, 1}}, {}, {
        accept(3, 320), progress(1, 210, 2), progress(3, 320, 1), map_enter("a"), progress(2, 310, 6),
        accept(4, 330), progress(4, 330, 7), progress(1, 210, 3), map_enter("b"), progress(3, 320, 8), map_enter("c")}});
    CHECK(r.full.same(r.late));
    CHECK(r.late.tasks.active.size() == 4);
}

// Hủy: nhiệm vụ nhận trong phiên rời hẳn ảnh chụp, nhiệm vụ của 104 phải giữ khung hủy. Nhận thất bại không đổi gì.
void test_cancel() {
    const auto r = play({{{1, 210, 0, 0, 1}, {2, 310, 0, 0, 1}}, {}, {
        accept(3, 320), progress(3, 320, 1), cancel(3, 320), accept(4, 330), abandon(4, 330),
        cancel(1, 210), abandon(2, 310), accept(-1000, 340), map_enter("a")}});
    CHECK(r.full.same(r.late));
    CHECK(r.late.tasks.active.empty());
    CHECK(r.count({125, 139, 156}) == 2);
}

// Tiến độ cập nhật hàng nghìn lần và nhiệm vụ lặp lại cả ngày: số khung chỉ theo số nhiệm vụ.
void test_bounded() {
    Case c{{{1, 210, 0, 0, 1}}, {900}, {}};
    int db = 10;
    for (int round = 0; round < 500; ++round) {
        ++db;
        c.frames.push_back(accept(db, 350 + round % 5));
        for (int i = 1; i <= 9; ++i) c.frames.push_back(progress(db, 350 + round % 5, i));
        c.frames.push_back(turn_in(db, 350 + round % 5));
        c.frames.push_back(progress(1, 210, round % 9));
        c.frames.push_back(forge(900, round % 12));
        if (round % 7 == 0) c.frames.push_back(map_enter("m" + std::to_string(round)));
    }
    FeedOptions options;
    options.max_snapshot_bytes = 4096;
    const auto r = play(c, options);
    CHECK(r.full.same(r.late));
    CHECK(r.count({125, 139, 156}) <= 2 * 5 + 1);
    CHECK(r.count({163}) == 1);
    std::size_t bytes = 0;
    for (const auto& rec : r.snap) bytes += rec.content.size() + 5;
    CHECK(bytes <= options.max_snapshot_bytes);
}

// Quá nhiều nhiệm vụ cho giới hạn byte: cắt bản cũ nhất, vẫn trong giới hạn, không làm nhiệm vụ đã trả sống lại.
void test_over_limit() {
    Case c;
    for (int i = 0; i < 90; ++i) {
        c.frames.push_back(accept(1000 + i, 201 + i));
        c.frames.push_back(turn_in(1000 + i, 201 + i));
    }
    c.frames.push_back(accept(2000, 350));
    c.frames.push_back(map_enter("m"));
    FeedOptions options;
    options.max_snapshot_bytes = 2048;
    const auto r = play(c, options);
    std::size_t bytes = 0;
    for (const auto& rec : r.snap) bytes += rec.content.size() + 5;
    CHECK(bytes <= options.max_snapshot_bytes);
    CHECK(r.late.active() == r.full.active() && r.late.tasks.active.size() == 1);
    CHECK(!r.snap.empty() && r.snap.front().command() == 104 && r.snap.back().command() == 123);
}

// Đúng ca của #237: mua vũ khí, mặc, cường hóa ba lần rồi đổi map. Lần cường hóa hỏng gửi lại cấp hiện tại.
void test_forge_then_map() {
    const auto r = play({{}, {500}, {
        add_item(11347490), {131, proto({{2, 1}, {3, 11347490}, {4, 3}, {6, 1}})}, map_enter("5"), forge(11347490, 1),
        forge(500, 4), forge(11347490, 2), forge(11347490, 3), forge(500, 4, -1), map_enter("18"), map_enter("53")}});
    CHECK(r.full.same(r.late));
    CHECK(r.late.forged.at(11347490) == 3 && r.late.forged.at(500) == 4);
    CHECK(r.count({163}) == 2);
}

// Món đã cường hóa rời túi, hoặc cả túi được gửi lại: khung cường hóa cũ đi theo.
void test_forge_leaves_with_item() {
    const auto r = play({{}, {}, {add_item(7), forge(7, 2), {174, text("42:7")}, map_enter("a")}});
    CHECK(r.full.same(r.late));
    CHECK(r.count({130, 163, 174}) == 0);
    const auto bag = play({{}, {8}, {forge(8, 2), {237, proto({{1, 1}})}, map_enter("a")}});
    CHECK(bag.count({163}) == 0 && bag.count({237}) == 1);
}

// Chuỗi ngẫu nhiên (hạt giống cố định) như server gửi: ở mọi ca, vào sau phải thấy như xem từ đầu.
void test_random() {
    std::mt19937 random(242);
    auto pick = [&](int n) { return int(random() % unsigned(n)); };
    for (int round = 0; round < 60; ++round) {
        Case c{{{1, 210, 0, 0, 1}, {2, 310, 0, 0, 1}}, {500}, {}};
        std::vector<std::pair<int, int>> open{{1, 210}, {2, 310}};
        int db = 2;
        for (int step = 0; step < 80; ++step) {
            const int what = pick(10);
            if (what < 2) {
                const int task = 320 + pick(6);
                if (std::any_of(open.begin(), open.end(), [&](auto& o) { return o.second == task; })) continue;
                open.emplace_back(++db, task);
                c.frames.push_back(accept(db, task));
            } else if (what < 8 && !open.empty()) {
                const auto at = pick(int(open.size()));
                const auto [id, task] = open[at];
                if (what < 5) { c.frames.push_back(progress(id, task, pick(10))); continue; }
                c.frames.push_back(what == 5 ? turn_in(id, task) : what == 6 ? cancel(id, task) : abandon(id, task));
                open.erase(open.begin() + at);
            } else {
                c.frames.push_back(what == 8 ? map_enter("m" + std::to_string(step)) : forge(500, pick(12)));
            }
        }
        const auto r = play(c);
        CHECK(r.full.same(r.late));
    }
}
} // namespace

int main() {
    test_turned_in_then_map();
    test_many_tasks();
    test_cancel();
    test_bounded();
    test_over_limit();
    test_forge_then_map();
    test_forge_leaves_with_item();
    test_random();
    if (failures) {
        std::fprintf(stderr, "%d lỗi\n", failures);
        return 1;
    }
    std::puts("PASS viewer_quest_forge_criteria");
    return 0;
}
