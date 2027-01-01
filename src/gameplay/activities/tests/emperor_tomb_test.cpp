// Hoạt động "emperor_tomb" (KiemTheMobile#397, AGENTS.md mục "Tần Lăng") với Mover, Hunter giả. Mã map, NPC, quái, giờ chỉ là dữ liệu test.
#include "../contract/emperor_tomb.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;
namespace a = ktmbot::gameplay::activities;
namespace {
constexpr I kMinute = 60000, kHour = 60 * kMinute, kDay = 24 * kHour;
constexpr int kTown = 5, kFar = 6, kTomb = 1536, kSecond = 1537, kThird = 1538, kIn = 2441, kOut = 3698, kInActor = 900, kOutActor = 901;
constexpr int kFirst = 2270, kMob = 2427, kBoss = 2429, kUpper = 2430, kUpperBoss = 2432, kPearl = 796;

struct Realm final : c::GameData {
    Data base;
    std::optional<c::EmperorTombDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int npc) const override { return base.npcs(npc); }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    std::optional<int> seek_range(int) const override { return 600; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::EmperorTombDef> emperor_tomb() const override { return def; }
};
std::shared_ptr<Realm> realm() {
    auto d = std::make_shared<Realm>();
    for (int id : {kTown, kFar}) d->base.add_map(id);
    for (int id : {kTomb, kSecond, kThird}) { auto& m = d->base.add_map(id); m.width = 6800; m.height = 2000; m.cols = 340; m.rows = 100; m.walkable.assign(34000, 1); }
    c::EmperorTombDef x;
    x.min_level = 100; x.duration_ms = 2 * kHour; x.monster_level = 10; x.map = kTomb; x.enter = {100, 100};
    x.opens_at = 18 * 60; x.open_ms = 22 * kHour;
    x.safe = {{{100, 100}, 300, 0}};
    x.pearl = kPearl;
    x.stages.resize(3);
    x.stages[0] = {kTomb, 0, 40000, {{kFirst, {2000, 100}, 99000, 100, false}, {kMob, {2300, 100}, 99000, 100, false}, {kMob, {2400, 100}, 99000, 100, false},
                                     {kMob, {5300, 100}, 99000, 100, false}, {kBoss, {6000, 100}, 9000000, 0, true}}, {{{3300, 1500}, kSecond, {200, 200}}}};
    x.stages[1] = {kSecond, 1, 40000, {{kUpper, {1500, 300}, 99000, 100, false}, {kUpper, {1600, 300}, 99000, 100, false}, {kUpper, {6000, 300}, 99000, 100, false},
                                       {kUpperBoss, {3500, 1000}, 9000000, 0, true}}, {{{6000, 1500}, kThird, {200, 200}}, {{700, 200}, kTomb, {3000, 1500}}}};
    x.stages[2] = {kThird, 2, 40000, {{kUpper, {1500, 300}, 99000, 100, false}}, {{{700, 200}, kSecond, {5500, 1500}}}};
    x.doors = {{kFar, kIn, {200, 200}, {1}, kTomb}, {kTown, kIn, {200, 200}, {1}, kTomb}};
    x.exit = {kTomb, kOut, {120, 100}, {101, 5}, kTown};
    d->def = x;
    return d;
}
s::Schema schema() {
    auto out = s::build_schema({{"gift", "int int int", {}},
        {"g2_c_lua_npcdialog", "int int text %text *gift bool %text", {}},
        {"c2_g_lua_npcdialog", "int int int gift %text", {}},
        {"c2_g_client_revive", "int", {}},
        {"scmap_change", "int int int int int int int uint", {}}});
    if (!out) throw std::runtime_error("schema");
    return *out;
}
struct FakeHunter final : g::Hunter {
    std::vector<g::HuntGoal> goals;
    double rate = 1000;                         // 100.000 máu mỗi con: 100 giây
    int normal = 0;
    unsigned stops = 0;
    bool accept = true;
    g::PowerMark mark{100, {}, {}};
    bool hunt(const g::HuntGoal& x) override { if (accept) goals.push_back(x); return accept; }
    void stop() override { ++stops; }
    double boss_rate() const override { return rate; }
    g::PowerMark power_mark(const c::GameIo&) const override { return mark; }
    g::HuntTally tally() const override { g::HuntTally t; t.normal = normal; return t; }
    std::uint64_t fight_ms(std::uint64_t) const override { return 0; }
    c::TickResult tick(c::GameIo&) override { return c::TickResult::working; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {false, "hunter"}; }
};
struct Log {
    std::ostringstream text;
    std::streambuf* old;
    Log() : old(std::cout.rdbuf(text.rdbuf())) {}
    ~Log() { std::cout.rdbuf(old); }
    bool has(const std::string& what) const { return text.str().find(what) != std::string::npos; }
};
struct Rig {
    MockMover mover;
    FakeHunter hunter;
    ktmcore::session::Receiver receiver;
    s::Schema sch = schema();
    c::SessionIdentity id{"bot", "qa", 17, 2, 3};
    std::vector<int> sent;
    std::vector<s::Bytes> bodies;
    int open = 0;
    std::uint64_t now = 1000;
    Log log;
    std::unique_ptr<g::Activity> act;
    explicit Rig(bool on = true, int map = kTown, I at = 100 * kDay + 19 * kHour, double rate = 1000) {
        receiver.context.active = true;
        receiver.world.bind({{1, {I(17)}}, {4, {I(3)}}, {5, {I(100)}}, {12, {I(map)}}, {13, {I(200)}}, {14, {I(200)}},
                             {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}, {25, {I(100)}}, {50, {I(20)}}});
        residents();
        hunter.rate = rate;
        act = a::make_emperor_tomb(realm(), {mover, hunter});
        config(on);
        act->set_active(on);
        heart(at);
    }
    void config(bool on, int minutes = 0, bool revive = true) {
        act->set_behavior_config(fixture::behavior(std::string(R"({"activity_emperor_tomb":)") + (on ? "true" : "false") + R"(,"emperor_tomb_minutes":)" + std::to_string(minutes) +
                                                   R"(,"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"hunt_max_kill_ms":120000,"hunt_kill_slack_percent":10,"revive":)" +
                                                   (revive ? "true" : "false") + "}"));
    }
    template<class F> auto with(F&& f) {
        const c::CoreStateView view{id, &receiver.world, now, false};
        const c::WorkerBudget budget{id, 1, 0, 4096, 1, true, true, true};
        const c::StartIntent start = [&](const c::ProtocolRequest&, const std::string&) { if (open) return false; ++open; return true; };
        const c::FinishIntent finish = [&](const c::ProtocolOutcome&, const c::SessionIdentity&, const std::string&, bool) { --open; return true; };
        const c::Send send = [&](int command, std::span<const std::uint8_t> body) { sent.push_back(command); bodies.emplace_back(body.begin(), body.end()); return true; };
        c::GameIo io{view, budget, receiver, sch, now, start, finish, send};
        return f(io);
    }
    c::TickResult tick(int n = 1, std::uint64_t step = 700) {
        auto r = c::TickResult::idle;
        for (int i = 0; i < n; ++i) { now += step; r = with([&](c::GameIo& io) { return act->tick(io); }); }
        return r;
    }
    void residents() {                          // server gửi lại sau mỗi lần đổi map
        for (const auto& [actor, npc, x, y] : {std::tuple{kInActor, kIn, 200, 200}, {kOutActor, kOut, 120, 100}})
            receiver.world.population.residents[actor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {I(actor)}}, {2, {I(npc)}}, {5, {I(x)}}, {6, {I(y)}}});
    }
    bool ready() { return with([&](c::GameIo& io) { return act->ready(io); }); }
    int count(int command) const { return int(std::count(sent.begin(), sent.end(), command)); }
    std::string reason() const { return act->status().reason; }
    void at(int x, int y) { receiver.world.character.role.set(13, I(x)); receiver.world.character.role.set(14, I(y)); }
    void hp(I n) { receiver.world.character.role.set(16, n); event(400); }
    void mob(I actor, int code, int x, int y, I hp = 100) {
        receiver.world.population.monsters[actor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {actor}}, {6, {I(x)}}, {7, {I(y)}}, {9, {hp}}, {11, {I(code)}}, {17, {I(code == kBoss ? 3 : 5)}}});
    }
    void feed(int command, const s::Bytes& body) {
        auto ev = receiver.world.receive({command, body}, sch, true, I(now));
        with([&](c::GameIo& io) { act->observe({command, body}, ev, io); return 0; });
    }
    void event(int command, const ktmcore::session::WorldEvent& ev = {}) { with([&](c::GameIo& io) { act->observe({command, {}}, ev, io); return 0; }); }
    void heart(I at) {
        s::Bytes body{0x18};
        for (auto v = std::uint64_t(at); ; v >>= 7) { if (v < 128) { body.push_back(std::uint8_t(v)); break; } body.push_back(std::uint8_t(v | 128)); }
        with([&](c::GameIo& io) { act->observe({23, body}, {}, io); return 0; });
    }
    // Server mở bảng cho riêng mình: 50063 rồi 50061. Người khác vào thì chỉ có 50061.
    void board(int seconds, bool mine = true) {
        if (mine) event(50063);
        ktmcore::session::WorldEvent ev;
        ev.activity.board = s::Object{{1, {std::string("Thời gian còn lại")}}, {2, {"TIME|" + std::to_string(seconds)}}};
        event(50061, ev);
    }
    void dialog(int actor, std::vector<I> choices, const std::string& words = "Lương Tiếu Tiếu") {
        s::Object options;
        for (auto ch : choices) options.push_back({int(-ch), {std::string("lựa chọn")}});   // server gửi số âm của số trong script Lua
        auto body = s::encode_message(sch, "g2_c_lua_npcdialog", {{1, {I(50)}}, {2, {I(actor)}}, {3, {words}}, {4, {options}}});
        check(body.has_value(), "mã hóa 50005");
        feed(50005, *body);
    }
    void push(int map) {
        const auto text = "17:" + std::to_string(map) + ":100:100:0:0";
        feed(162, s::Bytes(text.begin(), text.end()));
    }
    void land(int map) {
        auto body = s::encode_message(sch, "scmap_change", {{1, {I(17)}}, {2, {I(-1)}}, {3, {I(map)}}, {4, {I(100)}}, {5, {I(100)}}, {6, {I(0)}}, {7, {I(-1)}}, {8, {I(0)}}});
        check(body.has_value(), "mã hóa 123");
        feed(123, *body);
    }
    void go_to(int map) {
        const auto before = count(123);
        push(map); (void)tick();
        check(count(123) == before + 1, "trả lời 162 trong một nhịp");
        land(map); residents();
        check(open == 0, "ý định đã đóng");
    }
    I last_choice() {
        auto row = s::decode_message(sch, "c2_g_lua_npcdialog", bodies.back());
        check(row.has_value(), "giải mã trả lời hội thoại");
        for (auto& [k, v] : *row) if (k == 3) if (auto n = std::get_if<I>(&v.data)) return *n;
        return 0;
    }
    bool asked(int n = 14) {
        const auto before = sent.size();
        for (int i = 0; i < n && sent.size() == before; ++i) (void)tick();
        return sent.size() > before;
    }
    void ask() {
        check(asked() && sent.back() == 50004, "bấm NPC vào");
        dialog(kInActor, {1, 100}); check(asked() && sent.back() == 50006 && last_choice() == -1, "chọn vào");
    }
    void bag(int pearls) {
        std::vector<s::Object> rows;
        if (pearls) rows.push_back({{1, {I(1)}}, {2, {I(kPearl)}}, {3, {I(-1)}}, {7, {I(0)}}, {9, {I(pearls)}}});
        check(receiver.world.goods.storage.replace(0, std::move(rows)), "túi giả");
    }
    // Đánh ms mili giây, cứ every mili giây hạ một con.
    void fight(std::uint64_t ms, std::uint64_t every) {
        (void)tick();
        for (std::uint64_t spent = 0; spent < ms; spent += every) { now += every; ++hunter.normal; event(400); (void)tick(1, 1); }
    }
    // Mover giả không đi: đặt bot vào đích nó vừa nhận, tới khi thôi đi.
    void walk(int most = 40) {
        for (int i = 0; i < most; ++i) {
            const auto before = mover.goals.size();
            (void)tick();
            if (mover.goals.size() == before) return;
            at(mover.goals.back().at.x, mover.goals.back().at.y);
        }
    }
    bool near(int x, int y, int far = 100) const { const auto& r = receiver.world.character.role; return std::hypot(double(r.number(13) - x), double(r.number(14) - y)) <= far; }
    // Dọn nhanh tầng đang đứng rồi lên tầng map.
    void climb(int map, int gate_x, int gate_y) {
        fight(121000, 10000); walk();
        check(near(gate_x, gate_y), "đi tới cổng lên");
        go_to(map); at(200, 200); (void)tick();
    }
    void enter(int seconds = 7200) { ask(); go_to(kTomb); at(100, 100); board(seconds); }
    // Đứng cạnh Xa Phu: bấm, chọn hai bước, server đưa về thành.
    void leave() {
        at(120, 100);
        check(asked() && sent.back() == 50004, "bấm NPC ra");
        dialog(kOutActor, {101, 102, 100}); check(asked() && last_choice() == -101, "chọn thành thị");
        dialog(kOutActor, {5, 6}); check(asked() && last_choice() == -5, "chọn thành");
        go_to(kTown); at(200, 200);
    }
    void pass(std::uint64_t ms) { now += ms; event(400); }
    const g::HuntGoal& goal() const { return hunter.goals.back(); }
};

void switched_off() {
    Rig r(false);
    (void)r.tick(40);
    check(!r.ready() && r.sent.empty() && r.mover.goals.empty() && !r.act->status().busy && !r.log.has("SKIP"), "công tắc tắt: không làm gì, không log");
}
void conditions() {
    { Rig r; check(r.ready(), "đủ điều kiện"); check(!r.with([&](c::GameIo& io) { return r.act->meeting(io); }), "không bao giờ có hẹn"); }
    { Rig r; r.receiver.world.character.role.set(5, I(99)); check(!r.ready(), "thiếu cấp"); }
    { Rig r(true, kTown, 100 * kDay + 17 * kHour); check(!r.ready(), "chưa mở"); r.heart(100 * kDay + 18 * kHour); check(r.ready(), "mở"); }
    { Rig r(true, kTown, 100 * kDay + 16 * kHour - 4 * kMinute); check(!r.ready(), "sắp đóng"); }
    { Rig r(true, kTown, 100 * kDay + 19 * kHour, 0); r.pass(1000); check(!r.ready() && r.log.has("emperor_tomb=SKIP reason=chưa đo được sức"), "chưa đo: không đi, nói lý do"); (void)r.tick(20); check(r.sent.empty(), "không gửi gì"); }
    { Rig r; r.hunter.rate = 830; r.pass(1000); check(!r.ready() && r.log.has("không đủ sức: quái 100000 máu"), "quá sức"); }
    { Rig r; r.receiver.world.team.bind(9, 40); check(!r.ready(), "đang ở trong đội"); }
    { Rig r; r.act->set_power({{}, true, false, 0, false}); check(!r.ready(), "thiếu bình"); }
    { Rig r; r.config(true, 4); check(!r.ready(), "cho ít hơn mức đáng đi"); }
}
void nearest_door() {
    Rig r;
    r.at(900, 900);
    (void)r.tick(3);
    check(!r.mover.goals.empty() && r.mover.goals.front().map == kTown && r.log.has("emperor_tomb=SEEK map=5"), "NPC ở map đang đứng gần hơn NPC đứng trước trong dữ liệu");
    r.mover.accept = false; (void)r.tick(3); r.mover.accept = true;
    check(!r.ready() && r.reason().starts_with("không tới được NPC Tần Lăng"), "không tới được: việc khác làm trước");
    r.now += 300000;
    check(r.ready(), "lát sau thử lại");
}
void full_bag() {       // KiemTheMobile#490
    { Rig r; r.receiver.world.character.role.set(25, I(4)); r.now += 5000; r.event(400);
      check(!r.ready() && r.act->bag_slots() == 10 && r.log.has("SKIP reason=túi cần trống 5 ô"), "túi gần đầy: chưa vào, đòi dọn 10 ô"); }
    { Rig r; r.receiver.world.character.role.set(25, I(7)); r.now += 5000; r.event(400); (void)r.tick();
      check(r.act->bag_slots() == 10 && r.mover.goals.empty() && r.sent.empty(), "còn 7 ô: đợi dọn một lát");
      (void)r.tick(20); check(!r.mover.goals.empty() || !r.sent.empty(), "không dọn thêm được: vẫn đi");
      r.act->set_active(false); r.now += 5000; r.event(400); check(r.act->bag_slots() == 0, "chưa tới lượt: không đòi"); }
    { Rig r; r.enter(); (void)r.tick(2); check(r.act->bag_slots() == 0, "ở trong: không đòi");
      r.receiver.world.character.role.set(25, I(0)); (void)r.tick(2); check(r.log.has("OUT reason=túi đầy"), "túi hết ô ở tầng một: ra dọn"); }
}
void round() {
    Rig r;
    r.enter();
    check(r.log.has("emperor_tomb=ENTER left=120") && r.log.has("emperor_tomb=TIME left=120 from=board") && r.act->focus() && r.act->status().busy, "vào, đọc giờ");
    (void)r.tick(2);
    check(r.goal().map == kTomb && r.goal().monster == kFirst && r.goal().special && r.goal().areas.size() == 1, "chưa thấy quái: tới chỗ gần nhất");
    r.at(2000, 100); r.mob(1, kFirst, 2010, 100); r.mob(2, kMob, 2300, 100); (void)r.tick();
    check(r.goal().monster == kFirst, "đang đánh mã này");
    r.at(2290, 100); (void)r.tick();
    check(r.goal().monster == kFirst, "chưa hạ thì không đổi sang con gần hơn");
    r.receiver.world.population.monsters.erase(1); r.hunter.normal = 1; r.event(400); (void)r.tick();
    check(r.goal().monster == kMob && r.goal().areas.size() == 2, "hạ xong thì sang mã của con gần nhất, bỏ chỗ gần trùm");
    r.board(60, false);
    check(!r.log.has("left=1 from=board"), "bảng của người vào sau không phải giờ của mình");
    ktmcore::session::WorldEvent xp; xp.changes.gains.push_back({ktmcore::state::Gain::experience, 800});
    r.event(157, xp);
    r.pass(118 * kMinute); (void)r.tick(2);
    check(r.reason().starts_with("đánh quái"), "còn giờ thì còn đánh");
    r.pass(kMinute); (void)r.tick(2);
    check(r.log.has("emperor_tomb=OUT reason=hết giờ") && r.hunter.stops > 0 && r.mover.goals.back().at.x == 120, "gần hết giờ: thôi đánh, tới NPC đưa ra");
    r.leave();
    check(r.log.has("exp=800 kills=1") && r.log.has("reason=hết giờ") && !r.act->status().busy && !r.act->focus(), "ra, ghi kết quả, nhả việc");
    (void)r.tick(30);
    check(!r.ready() && r.open == 0, "hết giờ của chu kỳ này");
    r.heart(101 * kDay + 18 * kHour + kMinute);
    check(r.ready(), "chu kỳ sau thì đi lại");
}
void short_stay() {
    Rig r;
    r.config(true, 30);
    r.enter(); r.pass(20 * kMinute); (void)r.tick();
    check(r.reason() == "đánh quái trong Tần Lăng, còn 10 phút", "theo số phút người vận hành cho (" + r.reason() + ")");
    r.pass(9 * kMinute + 10000); (void)r.tick();
    check(r.log.has("OUT reason=hết giờ"), "đủ số phút thì ra");
}
void dead() {
    Rig r;
    r.enter(); (void)r.tick(2);
    r.hp(0); r.event(50010); (void)r.tick(3, 200);
    check(r.count(50011) == 1 && r.log.has("emperor_tomb=DOWN") && r.log.has("LOSE why=dead"), "ngã: bấm hồi sinh đúng một lần");
    r.hp(100);
    check(r.open == 0, "sống lại: đóng ý định");
    const auto hunts = r.hunter.goals.size();
    r.leave();
    check(r.hunter.goals.size() == hunts && r.log.has("reason=đã ngã") && !r.ready(), "thua một lần: không đánh nữa, ra, không vào lại");
    const auto saved = r.act->memory();
    Rig next;
    check(next.with([&](c::GameIo& io) { return next.act->recall(saved, io); }) && !next.ready(), "khởi động lại vẫn nhớ");
    next.hunter.mark.level = 101;
    check(next.ready(), "mạnh lên thì đi lại");
    r.heart(101 * kDay + 18 * kHour + kMinute);
    check(r.ready(), "sang chu kỳ thì đi lại");
    Rig off;
    off.config(true, 0, false);
    off.enter(); off.hp(0); off.event(50010); (void)off.tick(5);
    check(off.count(50011) == 0 && off.log.has("WAIT reason=đã ngã"), "revive tắt: nằm chờ, nói lý do");
}
void too_slow() {
    Rig r;
    r.enter(); (void)r.tick(2);
    r.hunter.rate = 780; (void)r.tick();
    check(!r.log.has("OUT"), "lố trong mức cho phép thì đánh nốt");
    // Đang thử chiêu yếu nên số đo tụt, vẫn hạ được quái: không thua, không nhớ số đó (QA 175, 01/01/2027 18:55, KiemTheMobile#397).
    r.hunter.rate = 700; (void)r.tick();
    check(!r.log.has("LOSE"), "số đo vừa tụt: chưa kết luận");
    for (int i = 0; i < 4; ++i) { r.now += 90 * 1000; ++r.hunter.normal; r.event(400); (void)r.tick(); }
    check(!r.log.has("LOSE"), "vẫn hạ được quái đều: không thua");
    r.now += 200 * 1000; (void)r.tick();
    check(r.log.has("LOSE why=slow rate=700") && r.log.has("OUT reason=quái quá sức"), "đo lại thấy quá sức: ra");
    r.leave(); r.hunter.rate = 1000;
    check(!r.ready(), "chưa mạnh lên thì không vào lại");
}
void boss() {
    Rig r;
    r.enter(); r.at(2300, 100); (void)r.tick(2);
    r.mob(7, kBoss, 3500, 100); r.event(400); (void)r.tick();
    check(r.log.has("emperor_tomb=BOSS monster=2429 distance=1200") && !r.log.has("OUT"), "thấy trùm ở xa: biết, đánh tiếp");
    r.mob(7, kBoss, 2800, 100); r.event(400); (void)r.tick();
    check(r.mover.goals.back().at.x == 100 && r.reason() == "tránh trùm, về khu an toàn", "trong tầm trùm: chạy về khu an toàn");
    r.at(100, 100); const auto hunts = r.hunter.goals.size(); (void)r.tick(5);
    check(r.hunter.goals.size() == hunts, "chờ yên");
    r.now += 10000; (void)r.tick(2);
    check(r.hunter.goals.size() == hunts && r.log.has("WAIT reason=mọi chỗ quái đều gần trùm"), "trùm còn đứng đó: không vào chỗ nào gần nó");
    r.mob(7, kBoss, 2800, 100, 0); r.event(400); (void)r.tick(2);
    check(r.hunter.goals.size() > hunts, "trùm chết: đánh tiếp");
    for (const auto& x : r.hunter.goals) check(x.monster != kBoss, "không bao giờ giao trùm cho Hunter");
}
void appointment() {
    Rig r;
    r.enter(); r.pass(30 * kMinute); (void)r.tick(2);
    r.act->set_active(false); (void)r.tick();
    check(r.log.has("OUT reason=nhường việc khác") && r.act->status().busy, "có hẹn khác: ra");
    r.leave();
    check(!r.act->status().busy && r.ready(), "ra rồi, còn giờ");
    r.pass(3 * kHour); r.act->set_active(true);
    r.ask(); r.go_to(kTomb);
    check(r.log.has("emperor_tomb=ENTER left=90"), "ở ngoài đồng hồ không chạy");
    r.act->set_power({{}, true, false, 0, false}); (void)r.tick(2); r.act->set_power({}); (void)r.tick(80);
    check(r.reason().starts_with("đánh quái"), "vừa lên cấp, còn điểm chưa cộng một lát: không ra");
    r.act->set_power({{}, true, false, 0, false}); (void)r.tick(60);
    check(r.log.has("OUT reason=thiếu bình"), "thiếu bình lâu: ra");
}
void kicked() {
    Rig r;
    r.enter(); r.pass(10 * kMinute); (void)r.tick(2);
    r.go_to(kTown); r.at(200, 200);
    check(r.log.has("reason=server đưa ra sớm") && !r.act->status().busy && !r.ready(), "bị đuổi khi còn giờ: thôi tới chu kỳ sau");
    Rig end;
    end.enter(); end.pass(2 * kHour); end.go_to(kTown);
    check(end.log.has("END minutes=120") && end.log.has("reason=hết giờ"), "server đưa ra vì hết giờ");
}
void refused() {
    Rig r;
    r.ask();
    r.dialog(kInActor, {}, "Hoạt động chưa mở"); (void)r.tick(2);
    check(r.log.has("emperor_tomb=REFUSED text=Hoạt động chưa mở") && r.open == 0 && !r.ready() && !r.act->status().busy, "NPC từ chối: thôi tới chu kỳ sau");
    Rig quiet;
    check(quiet.asked(), "bấm"); (void)quiet.tick(8);
    check(quiet.open == 0 && quiet.sent.size() == 1 && !quiet.ready() && quiet.reason() == "NPC Tần Lăng không trả lời", "NPC im: nhả, lát sau thử lại (" + quiet.reason() + ")");
    Rig stop;
    check(stop.asked(), "bấm"); stop.act->set_active(false); (void)stop.tick(8);
    check(stop.open == 0 && !stop.act->status().busy && stop.sent.size() == 1, "tắt lúc đang chờ NPC: đóng ý định, không bấm nữa");
}
void field_shut() {
    Rig r;
    r.enter(); r.hunter.accept = false; (void)r.tick(100);
    check(!r.log.has("OUT"), "Hunter chưa nhận: chờ"); (void)r.tick(100);
    check(r.log.has("OUT reason=không đánh được"), "hai phút không đánh được: ra");
    r.leave();
    check(!r.ready(), "không vào lại trong chu kỳ");
}
void climbs() {
    Rig r;
    r.bag(3);
    r.enter(); r.at(2000, 100); r.fight(110000, 10000);
    check(!r.log.has("CLIMB") && !r.log.has("STAY"), "chưa đủ 3 lượt hồi sinh: chưa xét");
    r.fight(11000, 10000); (void)r.tick(8);
    check(r.log.has("emperor_tomb=CLIMB floor=2 pearls=1 have=3") && r.reason() == "đang lên tầng 2 Tần Lăng", "đủ châu, dọn nhanh: lên (" + r.reason() + ")");
    r.walk();
    check(r.near(3300, 1500) && !r.log.has("OUT"), "đứng trong cổng chờ server");
    r.go_to(kSecond); r.at(200, 200); r.bag(2); r.board(7000); (void)r.tick(2);
    check(r.log.has("emperor_tomb=FLOOR floor=2") && r.goal().map == kSecond && r.goal().monster == kUpper && r.goal().areas.size() == 3 && r.reason().starts_with("đánh quái ở tầng 2"), "đánh ở tầng hai");
    r.climb(kThird, 6000, 1500);
    check(r.log.has("emperor_tomb=CLIMB floor=3 pearls=2 have=2") && r.log.has("emperor_tomb=FLOOR floor=3") && r.goal().map == kThird, "đủ châu thì lên tiếp tầng ba");
    r.bag(0); r.fight(200000, 10000);
    check(!r.log.has("floor=4"), "hết tầng thì ở lại đánh");
    // Có hẹn: xuống từng tầng qua cổng, rồi ra bằng NPC. Đã trả trong ngày nên không đòi châu.
    r.act->set_active(false); r.walk();
    check(r.near(700, 200) && r.log.has("OUT reason=nhường việc khác"), "xuống tầng hai");
    r.go_to(kSecond); r.at(5500, 1500); r.walk();
    check(r.near(700, 200), "xuống tầng một");
    r.go_to(kTomb); r.at(3000, 1500); (void)r.tick(2);
    check(r.mover.goals.back().map == kTomb && r.mover.goals.back().at.x == 120, "tới NPC đưa ra");
    r.leave();
    check(!r.act->status().busy && r.ready(), "ra rồi, còn giờ");
    // Vào lại trong ngày, cả khi vừa khởi động lại: không tốn thêm.
    const auto saved = r.act->memory();
    Rig again;
    check(again.with([&](c::GameIo& io) { return again.act->recall(saved, io); }), "đọc lại trí nhớ");
    again.enter(); again.at(2000, 100); again.fight(121000, 10000); (void)again.tick(8);
    check(again.log.has("emperor_tomb=CLIMB floor=2 pearls=0 have=0"), "đã trả trong ngày: lên lại không cần châu");
    Rig next(true, kTown, 101 * kDay + 1 * kHour);
    check(next.with([&](c::GameIo& io) { return next.act->recall(saved, io); }), "đọc lại trí nhớ");
    next.enter(); next.at(2000, 100); next.fight(121000, 10000); (void)next.tick(8);
    check(next.log.has("emperor_tomb=STAY floor=1 reason=thiếu Dạ Minh Châu: có 0, cần 1"), "qua nửa đêm, cùng chu kỳ: phải trả lại");
}
void stays() {
    const auto after = [](int pearls, std::uint64_t every, int seconds, auto prepare) {
        auto r = std::make_unique<Rig>();
        r->enter(seconds); r->bag(pearls); r->at(2000, 100); prepare(*r); r->fight(130000, every); (void)r->tick(10);
        check(!r->log.has("CLIMB") && r->reason().starts_with("đánh quái"), "ở lại đánh (" + r->reason() + ")");
        return r;
    };
    const auto nothing = [](Rig&) {};
    check(after(3, 20000, 7200, nothing)->log.has("STAY floor=1 reason=chưa dọn nhanh tầng đang đứng kills=6 need=9"), "chậm: ở lại, nói lý do");
    check(after(0, 10000, 7200, nothing)->log.has("reason=thiếu Dạ Minh Châu: có 0, cần 1"), "không có châu");
    check(after(1, 10000, 7200, [](Rig& r) { r.receiver.world.character.role.set(60, 24000LL * 10000); })->log.has("có 1, cần 2"), "tài phú cao thì cần nhiều hơn");
    check(after(3, 10000, 420, nothing)->log.has("reason=không còn đủ giờ"), "sắp hết giờ");
    // Trùm đứng ngay cổng: không có đường, hết trùm thì lên.
    auto r = after(3, 10000, 7200, [](Rig& x) { x.mob(7, kBoss, 3300, 1500); });
    check(r->log.has("reason=không có đường tới cổng mà tránh được trùm"), "trùm đứng ở cổng");
    r->mob(7, kBoss, 3300, 1500, 0); r->event(400); (void)r->tick(10);
    check(r->log.has("CLIMB floor=2"), "trùm chết thì lên");
    // Tới cổng mà server không đưa đi.
    r->walk(); (void)r->tick(20);
    check(r->log.has("reason=cổng không đưa lên tầng trên") && r->reason().starts_with("đánh quái"), "server không đưa lên: quay lại đánh");
    r->fight(130000, 10000); (void)r->tick(10);
    check(!r->near(3300, 1500) || r->reason().starts_with("đánh quái"), "chuyến này không thử nữa");
}
void upstairs() {
    Rig r;
    r.bag(1); r.enter(); r.at(2000, 100); r.climb(kSecond, 3300, 1500); r.bag(0);
    // Trùm tới gần: chạy tới chỗ đi được ngoài tầm nó, rồi đánh ở chỗ xa nó.
    r.at(1500, 300); r.mob(7, kUpperBoss, 1900, 300); r.event(400); r.walk();
    check(!r.near(1900, 300, 999) && !r.near(200, 200, 50) && !r.log.has("OUT"), "ra khỏi tầm trùm, không tìm khu an toàn của tầng một");
    check(r.goal().map == kSecond && r.goal().areas.size() == 1 && r.goal().areas[0].at.x == 6000, "đánh ở chỗ xa trùm");
    r.mob(7, kUpperBoss, 1900, 300, 0); r.event(400); (void)r.tick(2);
    check(r.goal().areas.size() == 3, "trùm chết thì đánh lại mọi chỗ");
    // Chết ở tầng trên: server hồi sinh ở tầng một, rồi ra như cũ.
    r.hp(0); r.event(50010); (void)r.tick(3, 200);
    check(r.count(50011) == 1 && r.log.has("LOSE why=dead"), "ngã: thua");
    r.receiver.world.character.role.set(16, I(100)); r.go_to(kTomb); r.at(100, 100); (void)r.tick(2);
    check(r.log.has("FLOOR floor=1") && r.mover.goals.back().map == kTomb && r.mover.goals.back().at.x == 120, "từ tầng một đi ra");
    r.leave();
    check(!r.ready() && r.open == 0, "thua thì không vào lại");
    // Hết giờ ở tầng trên: đánh tới khi server đưa ra, không phải bị đuổi.
    Rig end;
    end.bag(1); end.enter(); end.at(2000, 100); end.climb(kSecond, 3300, 1500); end.board(30); (void)end.tick(3);
    check(!end.log.has("OUT") && end.reason().starts_with("đánh quái"), "không bỏ về giữa chừng");
    end.pass(30000); end.go_to(kTown);
    check(end.log.has("reason=hết giờ") && !end.log.has("sớm") && !end.act->status().busy, "server đưa ra vì hết giờ");
    // Số phút người vận hành cho: tự đi xuống, trừ sẵn đường về.
    Rig cap;
    cap.config(true, 20); cap.bag(1); cap.enter(); cap.at(2000, 100); cap.climb(kSecond, 3300, 1500); cap.pass(16 * kMinute); (void)cap.tick(2);
    check(!cap.log.has("OUT"), "còn phút thì còn đánh"); cap.pass(2 * kMinute); cap.walk();
    check(cap.log.has("OUT reason=hết giờ") && cap.near(700, 200), "hết phút: xuống");
    (void)cap.tick(20);
    check(cap.near(700, 200) && cap.mover.goals.back().at.x == 200, "cổng không đưa xuống: bước ra rồi vào lại");
}
void midnight() {
    Rig r(true, kTown, 100 * kDay + 23 * kHour);
    r.bag(3); r.enter(); r.at(2000, 100); r.climb(kSecond, 3300, 1500); r.climb(kThird, 6000, 1500); r.bag(0);
    check(r.log.has("FLOOR floor=3"), "lên tầng ba lúc 23 giờ");
    r.pass(54 * kMinute); (void)r.tick(2);
    check(r.log.has("DOWN-FLOOR floor=3") && !r.log.has("OUT"), "sắp nửa đêm: xuống trước khi cổng đòi châu lại");
    r.walk(); r.go_to(kSecond); r.at(5500, 1500); (void)r.tick(2);
    check(r.reason().starts_with("đánh quái ở tầng 2"), "đánh tiếp ở tầng hai");
    r.pass(10 * kMinute); (void)r.tick(2); r.act->set_active(false); r.walk();
    check(r.near(700, 200), "xuống tầng một không tốn dù đã qua nửa đêm");
    // Kẹt ở tầng ba qua nửa đêm, hết châu: chờ, không đứng ở cổng.
    Rig late(true, kThird, 100 * kDay + 1 * kHour);
    (void)late.tick(2); late.act->set_active(false); (void)late.tick(3);
    check(late.log.has("WAIT reason=cổng xuống tầng 2 đòi 1 Dạ Minh Châu, không đủ"), "không đủ châu để xuống: nói lý do");
}
void restart() {
    Rig r(true, kTomb);
    check(r.ready() && r.act->status().busy, "bộ não dựng lại khi đang ở trong: làm tiếp");
    Rig inside;
    inside.enter(); inside.pass(50 * kMinute);
    inside.with([&](c::GameIo& io) { inside.act->interrupted(io.finish); return 0; });
    check(!inside.act->status().busy, "mất kết nối: không giữ gì");
    Rig other;
    check(other.with([&](c::GameIo& io) { return other.act->recall(inside.act->memory(), io); }), "đọc lại trí nhớ");
    check(other.act->memory() == inside.act->memory(), "nhớ đủ");
    other.config(true, 52); check(!other.ready(), "nhớ đã dùng 50 phút");
    other.config(true, 60); check(other.ready(), "còn 10 phút");
    for (const char* bad : {"9 x", "", "1 5 2", "1 5 -2 0 0 0 .", "1 5 2 0 0 0 . thừa", "2 5 2 0 0 0 .", "2 5 2 0 0 0 7 1 ."})
        check(!other.with([&](c::GameIo& io) { return other.act->recall(bad, io); }), std::string("trí nhớ lạ thì bỏ: ") + bad);
}
} // namespace

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"off", &switched_off}, {"conditions", &conditions}, {"nearest-door", &nearest_door}, {"full-bag", &full_bag}, {"round", &round}, {"short-stay", &short_stay}, {"dead", &dead},
                             {"too-slow", &too_slow}, {"boss", &boss}, {"appointment", &appointment}, {"kicked", &kicked}, {"refused", &refused}, {"field-shut", &field_shut}, {"climbs", &climbs}, {"stays", &stays}, {"upstairs", &upstairs}, {"midnight", &midnight}, {"restart", &restart}})
        try { run(); std::cout << "emperor-tomb " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "emperor-tomb " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "emperor-tomb checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
