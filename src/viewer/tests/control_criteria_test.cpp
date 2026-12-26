// Tiêu chí xong của contract người điều khiển bot (KiemTheMobile#294) cho kênh xem: AGENTS.md, mục cùng tên.
// Socket thật vào hub trên loopback; test đóng vai worker.
#include "../contract/viewer.hpp"
#include <ktmcore/session/world.hpp>
#include <ktmcore/state/abilities.hpp>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ktmbot::viewer;
namespace c = ktmbot::contracts;
namespace s = ktmcore::serialization;
using Bytes = std::vector<std::uint8_t>;
using Kind = c::ControlRequest::Kind;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
const std::string kKey(64, 'k');
Bytes text(const std::string& s) { return {s.begin(), s.end()}; }

struct Client {
    int fd;
    Bytes raw;
    bool eof = false;
    std::vector<std::pair<int, std::string>> records;
    explicit Client(std::uint16_t port) : fd(::socket(AF_INET, SOCK_STREAM, 0)) {
        sockaddr_in a{};
        a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) throw std::runtime_error("connect");
        (void)::send(fd, "WATCH b1\n", 9, MSG_NOSIGNAL);
    }
    ~Client() { ::close(fd); }
    void put(std::uint8_t type, const std::string& content = "") {
        const auto n = std::uint32_t(content.size());
        std::string out{char(type), char(n), char(n >> 8), char(n >> 16), char(n >> 24)};
        out += content;
        (void)::send(fd, out.data(), out.size(), MSG_NOSIGNAL);
    }
    void take(const std::string& key, const std::string& secret = kKey) { put(kInputTake, secret + "\n" + key + "\n10.0.0.5"); }
    void packet(int command) { put(kInputPacket, std::string{char(command), char(command >> 8), 'x'}); }
    void pump() {
        std::uint8_t buf[65536];
        for (;;) {
            const auto n = ::recv(fd, buf, sizeof buf, MSG_DONTWAIT);
            if (n == 0) eof = true;
            if (n <= 0) break;
            raw.insert(raw.end(), buf, buf + n);
        }
        while (raw.size() >= 5) {
            const std::size_t n = raw[1] | (raw[2] << 8) | (raw[3] << 16) | (std::size_t(raw[4]) << 24);
            if (raw.size() < 5 + n) break;
            records.emplace_back(raw[0], std::string(raw.begin() + 5, raw.begin() + 5 + std::ptrdiff_t(n)));
            raw.erase(raw.begin(), raw.begin() + 5 + std::ptrdiff_t(n));
        }
    }
    int count(int type) const { return int(std::count_if(records.begin(), records.end(), [&](const auto& r) { return r.first == type; })); }
    // Có bản ghi loại 4 chứa đủ các mảnh.
    bool told(std::initializer_list<const char*> parts) const {
        return std::any_of(records.begin(), records.end(), [&](const auto& r) {
            return r.first == kRecordControl && std::all_of(parts.begin(), parts.end(), [&](const char* p) { return r.second.find(p) != std::string::npos; });
        });
    }
    std::string last(int type) const {
        for (auto it = records.rbegin(); it != records.rend(); ++it) if (it->first == type) return it->second;
        return {};
    }
};

struct Rig {
    std::unique_ptr<FeedHub> hub;
    std::unique_ptr<BotFeed> feed;
    std::vector<Client*> clients;
    std::vector<c::ControlRequest> requests;
    explicit Rig(const std::string& key = kKey) {
        FeedOptions o;
        o.control_key = key;
        hub = make_feed_hub(o);
        feed = hub->open("b1");
        feed->frame(Direction::server_to_bot, 104, Bytes{0x08, 0x07});     // role_data, trường 1 = role 7
        feed->frame(Direction::server_to_bot, 123, text("map"));
    }
    bool until(const std::function<bool()>& done, int ms = 1500) {
        const auto stop = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        do {
            hub->poll(5);
            for (auto& r : feed->take_control_requests()) requests.push_back(std::move(r));
            for (auto* one : clients) one->pump();
            if (done()) return true;
        } while (std::chrono::steady_clock::now() < stop);
        return false;
    }
    void idle(int ms = 80) { (void)until([] { return false; }, ms); }
    bool asked(Kind kind, const std::string& key) const {
        return std::any_of(requests.begin(), requests.end(), [&](const auto& r) { return r.kind == kind && r.key == key; });
    }
    void state(c::ControlState s, const std::string& holder, c::ControlCode code = c::ControlCode::none) {
        c::ControlNotice n;
        n.state = s; n.holder = holder; n.code = code; n.by = "10.0.0.5"; n.linked = true; n.map = 38; n.x = 4254; n.y = 4307;
        n.yield_ms = 15000; n.link_grace_ms = 30000; n.idle_ms = 300000;
        feed->control_notice(n);
    }
};

void controller_and_viewers() {
    Rig r;
    Client driver(r.hub->port()), viewer(r.hub->port()), old(r.hub->port());
    r.clients = {&driver, &viewer, &old};
    driver.put(kInputHello); viewer.put(kInputHello);
    CHECK(r.until([&] { return driver.told({"\"event\":\"state\"", "\"state\":\"bot\"", "\"mine\":false"}) && viewer.count(4) == 1; }));
    driver.take("key-A");
    CHECK(r.until([&] { return r.asked(Kind::take, "key-A"); }));
    if (r.requests.empty()) return;
    CHECK(r.requests[0].by == "10.0.0.5");
    r.state(c::ControlState::human, "key-A");
    CHECK(r.until([&] { return driver.told({"\"state\":\"human\"", "\"mine\":true", "\"map\":38", "\"x\":4254", "\"idle_ms\":300000"}) &&
                               viewer.told({"\"state\":\"human\"", "\"mine\":false"}); }));
    // Người điều khiển không nhận lại khung của chính mình, người xem khác thì có; khung server ai cũng nhận.
    const int driver_before = driver.count(1), viewer_before = viewer.count(1), old_before = old.count(1);
    r.feed->frame(Direction::bot_to_server, 107, text("move"));
    r.feed->frame(Direction::server_to_bot, 600, text("world"));
    CHECK(r.until([&] { return viewer.count(1) == viewer_before + 1 && old.count(1) == old_before + 1 && driver.last(0).find("world") != std::string::npos; }));
    CHECK(driver.count(1) == driver_before);
    // Gói của người điều khiển tới worker đúng thứ tự; người chỉ xem thì không.
    viewer.packet(128); old.packet(128); driver.packet(107); driver.packet(45009);
    CHECK(r.until([&] { return std::count_if(r.requests.begin(), r.requests.end(), [](const auto& q) { return q.kind == Kind::packet; }) >= 2; }));
    r.idle();
    std::vector<int> commands;
    for (const auto& q : r.requests) if (q.kind == Kind::packet) { CHECK(q.key == "key-A" && q.packet.size() == 3); commands.push_back(q.packet[0] | (q.packet[1] << 8)); }
    CHECK((commands == std::vector<int>{107, 45009}));
    CHECK(viewer.told({"\"event\":\"dropped\"", "\"command\":128", "\"code\":\"not_controller\""}));
    // Báo riêng một người thì người khác không thấy.
    c::ControlNotice one;
    one.key = "key-A"; one.packet = true; one.command = 1141; one.code = c::ControlCode::forbidden;
    r.feed->control_notice(one);
    CHECK(r.until([&] { return driver.told({"\"dropped\"", "\"command\":1141", "Không dùng được lệnh này khi đang điều khiển bot."}); }));
    CHECK(!viewer.told({"1141"}));
    // Trả lại: từ thông báo state bot, khung của bot lại tới người vừa trả.
    driver.put(kInputReturn);
    CHECK(r.until([&] { return r.asked(Kind::give_back, "key-A"); }));
    r.state(c::ControlState::bot, "", c::ControlCode::released);
    r.feed->frame(Direction::bot_to_server, 107, text("bot-move"));
    CHECK(r.until([&] { return driver.last(1).find("bot-move") != std::string::npos; }));
    CHECK(driver.told({"\"state\":\"bot\"", "\"code\":\"released\"", "Đã trả nhân vật lại cho bot."}));
    // Client cũ chỉ biết loại 0..3 và không bao giờ thấy loại 4; khóa không lọt ra người xem nào.
    CHECK(old.count(4) == 0 && !old.eof);
    for (auto* one_client : r.clients)
        for (const auto& [type, content] : one_client->records) CHECK(content.find("key-A") == std::string::npos && content.find(kKey) == std::string::npos);
}

// Trả lời HELLO chỉ có trạng thái. Lý do của lượt trước mà lọt vào thì client TAKE ngay sau HELLO tưởng mình bị từ chối.
void hello_answer_has_no_old_reason() {
    using S = c::ControlState;
    for (const auto& [state, code] : {std::pair{S::bot, c::ControlCode::released}, {S::bot, c::ControlCode::link_lost}, {S::bot, c::ControlCode::idle},
                                      {S::bot, c::ControlCode::busy}, {S::returning, c::ControlCode::idle}}) {
        Rig r;
        Client before(r.hub->port());
        r.clients = {&before};
        before.put(kInputHello);
        CHECK(r.until([&] { return before.count(kRecordControl) == 1; }));
        r.state(state, state == S::bot ? "" : "key-A", code);
        CHECK(r.until([&] { return before.count(kRecordControl) == 2; }));
        Client next(r.hub->port());
        r.clients = {&before, &next};
        next.put(kInputHello); next.take("key-B");
        CHECK(r.until([&] { return next.count(kRecordControl) == 1 && r.asked(Kind::take, "key-B"); }));
        CHECK(next.told({state == S::bot ? "\"state\":\"bot\"" : "\"state\":\"returning\"", "\"mine\":false", "\"code\":\"\"", "\"text\":\"\""}));
    }
}

void lost_link_is_reported_once() {
    Rig r;
    {
        Client driver(r.hub->port());
        r.clients = {&driver};
        driver.put(kInputHello); driver.take("key-A");
        CHECK(r.until([&] { return r.asked(Kind::take, "key-A"); }));
        r.state(c::ControlState::human, "key-A");
        CHECK(r.until([&] { return driver.told({"\"mine\":true"}); }));
        r.clients.clear();
    }
    CHECK(r.until([&] { return r.asked(Kind::lost, "key-A"); }));
    r.idle();
    CHECK(std::count_if(r.requests.begin(), r.requests.end(), [](const auto& q) { return q.kind == Kind::lost; }) == 1);
}

// Loại 4 đúng chỗ giữa loại 0 và 1, kể cả khi client không đọc gì suốt một lượt; nối lại thì human nằm sau LIVE.
void notices_keep_stream_order() {
    Rig r;
    Client driver(r.hub->port());
    r.clients = {&driver};
    driver.put(kInputHello); driver.take("key-A");
    CHECK(r.until([&] { return r.asked(Kind::take, "key-A"); }));
    r.clients.clear();                         // client đang tải map: không đọc
    const auto server = [&](const char* s) { r.feed->frame(Direction::server_to_bot, 600, text(s)); };
    const auto own = [&](const char* s) { r.feed->frame(Direction::bot_to_server, 107, text(s)); };
    r.state(c::ControlState::yielding, "key-A");
    server("S1"); own("B1"); r.state(c::ControlState::human, "key-A"); server("S2"); own("H1"); r.idle();
    r.state(c::ControlState::returning, "key-A", c::ControlCode::idle); own("B2"); server("S3");
    r.state(c::ControlState::bot, "", c::ControlCode::idle); own("B3"); r.idle();
    r.clients = {&driver};
    CHECK(r.until([&] { return driver.last(kRecordBot).ends_with("B3"); }));
    std::string order;
    for (const auto& [type, content] : driver.records) {
        if (type == kRecordControl) for (const char* s : {"yielding", "human", "returning"}) if (content.find("\"state\":\"" + std::string(s) + "\"") != std::string::npos) order += std::string(s) + " ";
        if (type == kRecordControl && content.find("\"code\":\"idle\"") != std::string::npos && content.find("\"state\":\"bot\"") != std::string::npos) order += "bot ";
        if ((type == kRecordServer || type == kRecordBot) && content.size() == 8 && content[6] != 8)   // trừ 104
            order += content.substr(6) + " ";
    }
    if (order != "yielding S1 B1 human S2 returning B2 S3 bot B3 ") std::fprintf(stderr, "thứ tự: %s\n", order.c_str());
    CHECK(order == "yielding S1 B1 human S2 returning B2 S3 bot B3 ");
}

void reconnect_takes_before_loading() {
    Rig r;
    Client old(r.hub->port());
    r.clients = {&old};
    old.put(kInputHello); old.take("key-A");
    CHECK(r.until([&] { return r.asked(Kind::take, "key-A"); }));
    r.state(c::ControlState::human, "key-A");
    CHECK(r.until([&] { return old.told({"\"mine\":true"}); }));
    r.requests.clear();
    Client again(r.hub->port());               // mạng rớt mà hub chưa biết kết nối cũ đã chết
    r.clients = {&old, &again};
    again.put(kInputHello); again.take("key-A");
    CHECK(r.until([&] { return r.asked(Kind::take, "key-A"); }));
    r.state(c::ControlState::human, "key-A");
    CHECK(r.until([&] { return again.told({"\"mine\":true"}); }));
    std::size_t live = 0, human = 0;
    for (std::size_t i = 0; i < again.records.size(); ++i) {
        if (again.records[i].first == kRecordLive) live = i;
        if (!human && again.records[i].first == kRecordControl && again.records[i].second.find("\"mine\":true") != std::string::npos) human = i;
    }
    CHECK(live > 0 && human > live);
    r.requests.clear();
    old.packet(107); again.packet(45009);
    CHECK(r.until([&] { return r.asked(Kind::packet, "key-A"); }));
    r.idle();
    CHECK(r.requests.size() == 1 && r.requests[0].packet.size() == 3 && r.requests[0].packet[0] == (45009 & 0xff));
    CHECK(old.last(kRecordControl).find("\"mine\":false") != std::string::npos || old.told({"not_controller"}));
    ::shutdown(old.fd, SHUT_RDWR);
    r.idle();
    CHECK(!r.asked(Kind::lost, "key-A"));
}

void bad_input() {
    {   // Sai khóa chung, hoặc hub không có khóa: từ chối, không tới worker, kênh xem vẫn mở.
        for (const auto& hub_key : {kKey, std::string{}}) {
            Rig r(hub_key);
            Client one(r.hub->port());
            r.clients = {&one};
            one.put(kInputHello); one.take("key-A", std::string(64, 'z'));
            CHECK(r.until([&] { return one.told({"\"code\":\"disabled\""}); }));
            CHECK(r.requests.empty() && !one.eof);
        }
    }
    const std::vector<std::function<void(Client&)>> broken{
        [](Client& x) { x.take("key-A"); },                                                             // TAKE trước HELLO
        [](Client& x) { x.put(kInputHello); x.put(99); },                                               // loại lạ
        [](Client& x) { x.put(kInputHello); x.put(kInputTake, "khong-co-dong"); },                      // TAKE sai dạng
        [](Client& x) { x.put(kInputHello); x.put(kInputPacket, std::string(c::kMaxControlPacket + 1, 'x')); }};
    for (const auto& send : broken) {
        Rig r;
        Client one(r.hub->port()), other(r.hub->port());
        r.clients = {&one, &other};
        send(one);
        CHECK(r.until([&] { return one.eof; }));
        CHECK(one.last(kRecordEnd) == "lệnh không hợp lệ");
        CHECK(r.requests.empty() && !other.eof);
    }
}

void flood_is_dropped() {
    Rig r;
    Client driver(r.hub->port());
    r.clients = {&driver};
    driver.put(kInputHello); driver.take("key-A");
    CHECK(r.until([&] { return r.asked(Kind::take, "key-A"); }));
    r.state(c::ControlState::human, "key-A");
    CHECK(r.until([&] { return driver.told({"\"mine\":true"}); }));
    for (int i = 0; i < 1000; ++i) driver.packet(107);
    CHECK(r.until([&] { return driver.told({"\"code\":\"too_fast\""}); }));
    r.idle(200);
    const auto passed = std::count_if(r.requests.begin(), r.requests.end(), [](const auto& q) { return q.kind == Kind::packet; });
    CHECK(passed >= long(c::kControlPacketBurst) && passed <= long(c::kControlPacketBurst + 2 * c::kControlPacketsPerSecond));
    CHECK(!driver.eof);
}

// Người xem vào sau khi bot đổi map vẫn biết hồi chiêu, buff, PK, ngựa của nhân vật, bản mới nhất.
void snapshot_keeps_own_state() {
    Rig r;
    r.feed->frame(Direction::server_to_bot, 151, text("7:1:0"));
    r.feed->frame(Direction::server_to_bot, 151, text("7:3:0"));
    r.feed->frame(Direction::server_to_bot, 50046, text("7:1"));
    r.feed->frame(Direction::server_to_bot, 123, text("map-2"));
    Client late(r.hub->port());
    r.clients = {&late};
    CHECK(r.until([&] { return late.count(kRecordLive) == 1; }));
    long pk = -1, horse = -1, map = -1;
    for (std::size_t i = 0; i < late.records.size(); ++i) {
        const auto& body = late.records[i].second;
        CHECK(body.find("7:1:0") == std::string::npos);
        if (body.ends_with("7:3:0")) pk = long(i);
        if (body.ends_with("7:1")) horse = long(i);
        if (body.ends_with("map-2")) map = long(i);
    }
    CHECK(pk > 0 && horse > 0 && pk < map && horse < map);
}

// Phát lại ảnh chụp và phát lại cả phiên bằng đúng luật client (ktmcore World) phải cho cùng hồi chiêu, hiệu ứng, PK, ngựa.
using I = std::int64_t;
const s::Schema& layouts() {
    static const s::Schema all = [] {
        s::Schema x;
        ktmcore::session::install_world_layouts(x);
        x.insert_or_assign("g2_c_skill_cooldown", s::Layout{{"int", "long", "int"}, {}});
        x.insert_or_assign("g2_c_sprite_buff", s::Layout{{"int", "int", "int", "long", "long", "int", "int", "text"}, {}});
        return x;
    }();
    return all;
}
std::string dump(const s::Value& v) {
    std::string out;
    if (const auto* n = std::get_if<I>(&v.data)) out = std::to_string(*n);
    else if (const auto* list = std::get_if<s::List>(&v.data)) for (const auto& one : *list) out += "[" + dump(one) + "]";
    else if (const auto* row = std::get_if<s::Object>(&v.data)) for (const auto& [k, one] : *row) out += std::to_string(k) + "=" + dump(one) + ";";
    return out;
}
std::string replay(const std::vector<s::Frame>& frames) {
    ktmcore::session::World world;
    s::List skills;
    for (I id = 1; id <= 4; ++id) skills.push_back(s::Value{s::Object{{2, {id}}, {3, {I(1)}}, {4, {id == 4 ? I(500) : I(0)}}, {5, {id == 4 ? I(900) : I(0)}}}});
    // Vào game đã có sẵn hồi chiêu của kỹ năng 4 và hiệu ứng 14.
    s::List buffs{s::Value{s::Object{{1, {I(14)}}, {2, {I(1)}}, {3, {I(9)}}, {4, {I(1)}}, {5, {I(0)}}, {6, s::Value{}}}}};
    world.bind({{1, {I(7)}}, {5, {I(5)}}, {10, {I(0)}}, {11, {I(0)}}, {12, {I(38)}}, {28, {skills}}, {36, {buffs}}, {51, {I(0)}}, {54, {I(0)}}});
    for (const auto& f : frames) (void)world.receive(f, layouts(), true, 0);
    for (auto& [tag, skills_now] : world.character.role.fields) if (tag == 28)   // chưa hồi chiêu thì thời lượng không có nghĩa
        for (auto& one : std::get<s::List>(skills_now.data)) {
            auto& row = std::get<s::Object>(one.data);
            const auto idle = std::any_of(row.begin(), row.end(), [](const auto& f) { return f.first == 4 && f.second == s::Value{I(0)}; });
            if (idle) for (auto& [k, v] : row) if (k == 5) v = s::Value{I(0)};
        }
    std::string out;
    for (int tag : {10, 11, 28, 51, 54}) for (const auto& [k, v] : world.character.role.fields) if (k == tag) out += std::to_string(tag) + ":" + dump(v) + "\n";
    // Thứ tự hiệu ứng trong danh sách không có nghĩa.
    std::vector<std::string> on;
    for (const auto& b : ktmcore::state::effects(world.character.role, 36)) on.push_back(std::to_string(b.id) + "/" + std::to_string(b.start) + " ");
    std::sort(on.begin(), on.end());
    for (const auto& b : on) out += b;
    return out;
}
void snapshot_replays_to_the_same_state() {
    std::mt19937 random(294);
    const auto pick = [&](int n) { return I(random() % unsigned(n)); };
    for (int round = 0; round < 40; ++round) {
        Rig r;
        std::vector<s::Frame> all;
        const auto put = [&](int command, const char* layout, s::Object row, const std::string& plain_text = {}) {
            s::Frame f{command, text(plain_text)};
            if (layout) f.body = *s::encode_message(layouts(), layout, row);
            r.feed->frame(Direction::server_to_bot, command, f.body);
            all.push_back(std::move(f));
        };
        for (int i = 0; i < 60; ++i) {
            const I now = 1000 + i, id = 1 + pick(4);
            switch (pick(8)) {
            case 0: case 1: put(45011, "g2_c_skill_cooldown", {{1, {id}}, {2, {now}}, {3, {I(3000)}}}); break;
            case 2: put(45024, nullptr, {}, id < 3 ? std::to_string(id) + ":4" : "4"); break;
            case 3: case 4: put(45015, "g2_c_sprite_buff", {{1, {I(7)}}, {2, {10 + id}}, {3, {I(1)}}, {4, {now}}, {5, {I(60)}}, {6, {I(1)}}, {7, {pick(2)}}, {8, {std::string{}}}}); break;
            case 5: put(151, nullptr, {}, "7:" + std::to_string(pick(5)) + ":1"); break;
            case 6: put(50046, nullptr, {}, "7:" + std::to_string(pick(2))); break;
            default: put(152, nullptr, {}, "7:" + std::to_string(pick(9))); r.feed->frame(Direction::server_to_bot, 123, text("map")); break;
            }
        }
        // Hiệu ứng, PK của người khác không lẫn vào trạng thái nhân vật và mất theo map như trước.
        r.feed->frame(Direction::server_to_bot, 151, text("9:4:1"));
        r.feed->frame(Direction::server_to_bot, 123, text("map-cuoi"));
        Client late(r.hub->port());
        r.clients = {&late};
        CHECK(r.until([&] { return late.count(kRecordLive) == 1; }));
        std::vector<s::Frame> kept;
        for (const auto& [type, content] : late.records) {
            if (type != kRecordServer) continue;
            const int command = std::uint8_t(content[4]) | (std::uint8_t(content[5]) << 8);
            CHECK(!content.ends_with("9:4:1"));
            if (command != 104 && command != 123) kept.push_back({command, text(content.substr(6))});
        }
        CHECK(kept.size() <= 4 + 1 + 4 + 3);
        CHECK(replay(kept) == replay(all));
        if (replay(kept) != replay(all)) { std::fprintf(stderr, "vòng %d\n--- ảnh chụp\n%s\n--- cả phiên\n%s\n", round, replay(kept).c_str(), replay(all).c_str()); return; }
    }
}
} // namespace

int main() {
    controller_and_viewers();
    hello_answer_has_no_old_reason();
    lost_link_is_reported_once();
    notices_keep_stream_order();
    reconnect_takes_before_loading();
    bad_input();
    flood_is_dropped();
    snapshot_keeps_own_state();
    snapshot_replays_to_the_same_state();
    if (failures) return 1;
    std::puts("viewer-control-criteria=PASS");
    return 0;
}
