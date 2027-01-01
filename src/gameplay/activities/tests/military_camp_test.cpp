// Hoạt động "military_camp" (KiemTheMobile#396, AGENTS.md mục "Quân doanh") với Mover, Hunter, Squad giả. Mã map, NPC, quái, tên nhiệm vụ chỉ là dữ liệu test.
#include "../contract/military_camp.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;
namespace a = ktmbot::gameplay::activities;
using K = c::CampTaskKind;
namespace {
constexpr I kHour = 3600000, kDay = 24 * kHour;
constexpr int kTown = 5, kInside = 556, kOther = 560, kNpc = 4038, kActor = 900, kBoss = 4110, kFoe = 4131, kItem = 700, kTalker = 4120, kDoctor = 3698, kWalker = 4170;
constexpr std::uint64_t kMeet = 6600000;

// Hai nửa map ngăn bằng tường ở x 1000; nửa phải chỉ tới được bằng cổng hiện ra sau tầng 1.
c::CampEvent event_of(int map, std::int64_t exp) {
    c::CampEvent e;
    e.name = "Phó bản " + std::to_string(map); e.selections = {map == kInside ? 1 : 2}; e.map = map; e.enter = {100, 100}; e.duration_ms = 5400000; e.exp = exp;
    e.leave_npc = kDoctor; e.leave_at = {200, 100}; e.leave = {101, 23};
    const auto add = [&](int id, K kind, const char* name) { c::CampTask t; t.id = id; t.kind = kind; t.name = name; return t; };
    auto herb = add(1, K::collect, "Hái thuốc"); herb.items = {{kItem, 2}}; herb.triggers = {{10, "Cây thuốc", 1000}}; herb.spots = {{300, 300}, {300, 900}, {800, 300}};
    auto give = add(2, K::give, "Giao thuốc"); give.after = {1}; give.items = {{kItem, 2}}; give.npc = kTalker; give.at = {600, 600};
    auto boss = add(3, K::boss, "Hạ thủ lĩnh"); boss.foes = {{kBoss, {1500, 500}, 600000, 0, true}};
    auto gong = add(4, K::summon, "Gõ chiêng"); gong.triggers = {{11, "Chiêng", 1000}}; gong.spots = {{1300, 1300}}; gong.foes = {{kFoe, {1350, 1300}, 100, 0, false}, {kFoe, {1300, 1350}, 100, 0, false}};
    auto walk = add(5, K::escort, "Hộ tống"); walk.npc = kWalker; walk.at = {1200, 1200}; walk.to = {1800, 1800}; walk.radius = 1000;
    auto order = add(6, K::ordered, "Bấm theo thứ tự"); order.triggers = {{12, "Cột 1", 500, 1}, {12, "Cột 2", 500, 2}, {12, "Cột 3", 500, 3}}; order.spots = {{1200, 300}, {1500, 300}, {1800, 300}, {1800, 900}};
    auto lamp = add(7, K::open, "Mở đèn"); lamp.triggers = {{13, "Đèn", 500}}; lamp.spots = {{1400, 1400}};
    auto riddle = add(8, K::guess, "Đoán số"); riddle.npc = kTalker; riddle.at = {1600, 600};
    auto both = add(9, K::together, "Cùng mở"); both.triggers = {{14, "Máy", 500}, {14, "Máy", 500}}; both.spots = {{1300, 500}, {1400, 500}, {1500, 500}};
    auto altar = add(10, K::protect, "Giữ đàn"); altar.triggers = {{15, "Đàn A", 500}, {15, "Đàn B", 500}}; altar.spots = {{1300, 700}, {1500, 700}}; altar.fire = {16, "Lửa thánh", 1000};
    e.stages.push_back({{herb, give}, {{{900, 1000}, {1100, 1000}, false}}, {}, {{kFoe, {350, 300}, 100, 0, false}}});
    e.stages.push_back({{boss, gong, walk, order, lamp}, {}, {{{1700, 1700}, 60, 0}}, {}});
    e.stages.push_back({{riddle, both, altar}, {}, {}, {}});
    return e;
}
struct Realm final : c::GameData {
    Data base;
    std::optional<c::MilitaryCampDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int npc) const override { return base.npcs(npc); }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::MilitaryCampDef> military_camp() const override { return def; }
};
std::shared_ptr<Realm> realm() {
    auto d = std::make_shared<Realm>();
    for (int id : {kTown, kInside, kOther}) {
        auto& m = d->base.add_map(id);
        m.team = {true, true, true, true, true, true, true};
        if (id == kTown) continue;
        m.width = m.height = 2000; m.cols = m.rows = 100; m.walkable.assign(100 * 100, 1);
        for (int y = 0; y < 100; ++y) m.walkable[std::size_t(50 * 100 + y)] = 0;
    }
    c::MilitaryCampDef x;
    x.min_level = 90; x.min_members = 1; x.rounds_per_week = 2; x.gate_map = kTown; x.gate_npc = kNpc; x.gate = {200, 200};
    x.events = {event_of(kInside, 1000), event_of(kOther, 2000)};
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
    double usual = 500, boss = 0;
    int normal = 0;
    bool accept = true, cut = false;   // cut: như Hunter thật sau CUT-OFF, từ chối tới khi stop
    bool hunt(const g::HuntGoal& x) override { if (accept && !cut) goals.push_back(x); return accept && !cut; }
    void stop() override { cut = false; }
    double usual_rate() const override { return usual; }
    double boss_rate() const override { return boss; }
    g::HuntTally tally() const override { g::HuntTally t; t.normal = normal; return t; }
    std::uint64_t fight_ms(std::uint64_t) const override { return 0; }
    c::TickResult tick(c::GameIo&) override { return c::TickResult::working; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {false, "hunter"}; }
};
struct FakeSquad final : g::Squad {
    std::vector<g::SquadGoal> goals;
    std::vector<I> promoted;
    unsigned leaves = 0;
    g::SquadView seen;
    bool gather(const g::SquadGoal& x) override { goals.push_back(x); return true; }
    g::SquadView view(const c::GameIo&) const override { return seen; }
    void leave() override { ++leaves; seen = {}; }
    bool promote(I role) override { promoted.push_back(role); return true; }
    c::TickResult tick(c::GameIo&) override { return c::TickResult::idle; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {}; }
};
struct Log {
    std::ostringstream text;
    std::streambuf* old;
    Log() : old(std::cout.rdbuf(text.rdbuf())) {}
    ~Log() { std::cout.rdbuf(old); }
    bool has(const std::string& what) const { return text.str().find(what) != std::string::npos; }
};
struct CampMover final : g::Mover {
    MockMover base;
    std::vector<g::MoveGoal> goals;
    std::vector<c::SpawnArea> walls;
    bool go(const g::MoveGoal& x) override { goals.push_back(x); return true; }
    void cancel() override {}
    bool walking() const override { return false; }
    bool arrived() const override { return false; }
    std::optional<c::RegionEntry> region_entry() const override { return {}; }
    bool region_entered(const c::GameIo&) override { return false; }
    void avoid(int, std::vector<c::SpawnArea> areas) override { walls = std::move(areas); }
    c::TickResult tick(c::GameIo&) override { return c::TickResult::idle; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {false, "mock"}; }
};
struct Rig {
    CampMover mover;
    FakeHunter hunter;
    FakeSquad squad;
    ktmcore::session::Receiver receiver;
    s::Schema sch = schema();
    c::SessionIdentity id{"bot", "qa", 17, 2, 3};
    std::vector<int> sent;
    std::vector<s::Bytes> bodies;
    int open = 0;
    I talker = kActor;   // NPC đang mở hội thoại
    std::uint64_t now = kMeet + 1000;
    Log log;
    std::unique_ptr<g::Activity> act;
    int least = 5;
    explicit Rig(bool on = true, int map = kTown, I me = 17, int people = 5) : least(people) {
        id.role_id = me;
        receiver.context.active = true;
        receiver.world.bind({{1, {I(me)}}, {2, {std::string("Tôi")}}, {4, {I(3)}}, {5, {I(95)}}, {12, {I(map)}}, {13, {I(200)}}, {14, {I(200)}},
                             {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}});
        resident(kActor, kNpc, 200, 200);
        act = a::make_military_camp(realm(), {mover, hunter, squad});
        config(on);
        act->set_active(on);
        heart(100);
    }
    void config(bool on) {
        act->set_behavior_config(fixture::behavior(std::string(R"({"activity_military_camp":)") + (on ? "true" : "false") +
                                                   R"(,"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"gather_reach":50,"revive":true,"revive_per_hour":2,"military_camp_min_people":)" + std::to_string(least) + "}"));
    }
    void resident(I actor, int npc, I x, I y) {
        receiver.world.population.residents[actor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {actor}}, {2, {I(npc)}}, {5, {x}}, {6, {y}}});
    }
    void stand(I x, I y) { receiver.world.character.role.set(13, x); receiver.world.character.role.set(14, y); }
    void monster(I actor, int code, I x, I y, I hp) {
        receiver.world.population.monsters[actor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {actor}}, {6, {x}}, {7, {y}}, {9, {hp}}, {10, {I(600000)}}, {11, {I(code)}}});
        event(400);
    }
    void plant(I actor, int code, const std::string& name, I x, I y) {
        receiver.world.population.plants.live[actor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {actor}}, {2, {I(code)}}, {3, {name}}, {4, {x}}, {5, {y}}});
    }
    void bag(I count) {
        std::vector<s::Object> rows;
        if (count > 0) rows.push_back({{1, {I(1)}}, {2, {I(kItem)}}, {3, {I(-1)}}, {4, {I(0)}}, {7, {I(0)}}, {9, {count}}, {11, {I(0)}}});
        check(receiver.world.goods.storage.replace(0, std::move(rows)), "túi giả");
    }
    void board(int stage, const std::vector<std::string>& tasks) {
        s::List lines{s::Value{std::string("Tầng ") + std::to_string(stage) + "/3"}};
        for (const auto& t : tasks) lines.push_back(s::Value{t});
        raw_board(std::move(lines));
    }
    void raw_board(s::List lines) {
        ktmcore::session::WorldEvent ev;
        ev.activity.board = s::Object{{1, {std::string("Quân doanh")}}, {2, {std::string("TIME|5000")}}, {3, {std::move(lines)}}};
        event(50061, ev);
    }
    void bar(I type) { ktmcore::session::WorldEvent ev; ev.scene.data = s::Object{{1, {type}}}; event(50042, ev); }
    void box(I n) { ktmcore::session::WorldEvent ev; ev.profile.row = s::Object{{1, {n}}, {2, {I(1)}}}; event(50060, ev); }
    [[nodiscard]] std::string last() const { return std::string(bodies.back().begin(), bodies.back().end()); }
    // Đi theo đích của Mover tới khi bot gửi gói; trả lời đã gửi chưa.
    bool walk(int n = 12) {
        const auto before = sent.size();
        for (int i = 0; i < n && sent.size() == before; ++i) {
            const auto goals = mover.goals.size();
            (void)tick();
            if (mover.goals.size() > goals) stand(mover.goals.back().at.x, mover.goals.back().at.y);
        }
        return sent.size() > before;
    }
    // Bấm đúng vật actor, server chạy hết thanh.
    void pressed(I actor, std::uint64_t ms) {
        check(walk() && sent.back() == 50041 && last() == std::to_string(actor), "bấm vật " + std::to_string(actor) + ", đã gửi " + (bodies.empty() ? "" : last()));
        bar(1); now += ms; bar(2); (void)tick();
        check(open == 0, "bấm xong thì đóng ý định");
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
    bool ready() { return with([&](c::GameIo& io) { return act->ready(io); }); }
    bool meeting() { return with([&](c::GameIo& io) { return act->meeting(io); }); }
    int count(int command) const { return int(std::count(sent.begin(), sent.end(), command)); }
    std::string reason() const { return act->status().reason; }
    void feed(int command, const s::Bytes& body) {
        auto ev = receiver.world.receive({command, body}, sch, true, I(now));
        with([&](c::GameIo& io) { act->observe({command, body}, ev, io); return 0; });
    }
    void event(int command, const ktmcore::session::WorldEvent& ev = {}) { with([&](c::GameIo& io) { act->observe({command, {}}, ev, io); return 0; }); }
    void heart(I day) {
        s::Bytes body{0x18};
        for (auto v = std::uint64_t(day * kDay + kHour); ; v >>= 7) { if (v < 128) { body.push_back(std::uint8_t(v)); break; } body.push_back(std::uint8_t(v | 128)); }
        with([&](c::GameIo& io) { act->observe({23, body}, {}, io); return 0; });
    }
    void dialog(std::vector<I> choices, const std::string& words = "Quan Quân Nhu") {
        s::Object options;
        for (auto ch : choices) options.push_back({int(-ch), {std::string("lựa chọn")}});   // server gửi số âm của số trong script Lua
        auto body = s::encode_message(sch, "g2_c_lua_npcdialog", {{1, {I(50)}}, {2, {talker}}, {3, {words}}, {4, {options}}});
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
        land(map);
        for (auto& m : squad.seen.members) m.map = map;
        check(open == 0, "ý định đã đóng");
    }
    void team(int n, bool leader) {
        squad.seen = {true, leader, true, {}};
        for (int i = 0; i < n; ++i) squad.seen.members.push_back({17 + i, 95, int(receiver.world.character.role.number(12)), {200, 200}, 100, 100});
        receiver.world.team.bind(5, leader ? 17 : 18);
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
        (void)tick(2); check(!squad.goals.empty() && squad.goals.back().need == 5 && squad.goals.back().min_level == 90 && squad.goals.back().title == "Quân doanh", "gom đội");
        team(5, true);
        check(asked() && sent.back() == 50004, "đội trưởng bấm NPC");
        dialog({1, 2, 3, 5}); check(asked() && sent.back() == 50006 && last_choice() == -2, "xin phó bản nhiều kinh nghiệm trước");
    }
    // Đang ở trong phó bản, đứng ở chỗ vào; people người cùng trong đó.
    void inside(int people = 1, I x = 100, I y = 100) { team(people, true); stand(x, y); }
};

void switched_off() {
    Rig r(false);
    (void)r.tick(40);
    check(!r.meeting() && r.sent.empty() && r.squad.goals.empty() && r.mover.goals.empty() && !r.act->status().busy, "công tắc tắt, đang giờ hẹn: không hẹn, không làm gì");
}
void conditions() {
    { Rig r; check(r.ready() && r.meeting(), "đủ điều kiện, đang giờ hẹn: " + r.reason()); r.now += 600000; check(!r.ready(), "hết giờ hẹn"); }
    { Rig r; r.receiver.world.character.role.set(5, I(89)); check(!r.ready(), "thiếu cấp"); }
    { Rig r; r.hunter.usual = 0; check(!r.ready(), "chưa đo sức"); r.hunter.usual = 100; check(r.ready(), "đủ sức cho đội 5 người");
      r.hunter.usual = 40; check(!r.ready(), "quá sức đội 5 người"); }
    { Rig r; r.receiver.world.team.bind(9, 40); check(!r.ready(), "đang ở đội khác"); }
    { auto none = realm(); none->def.reset(); Rig r; r.act = a::make_military_camp(none, {r.mover, r.hunter, r.squad}); r.config(true); r.act->set_active(true); r.heart(100); (void)r.tick(5);
      check(!r.ready() && r.sent.empty(), "server không có Quân doanh: không làm gì, không lỗi"); }
}
// Đội ít nhất 5 người (khóa military_camp_min_people); ai đứng trong đội cũng tính.
void headcount() {
    Rig r;
    (void)r.tick(2); check(r.reason() == "đang lập đội đi Quân doanh, có 1/5 người", "một mình: " + r.reason());
    r.team(4, true); r.squad.seen.complete = false; (void)r.tick(20);
    check(r.count(50004) == 0 && r.reason() == "đang lập đội đi Quân doanh, có 4/5 người", "4 người: chưa xin vào: " + r.reason());
    r.now = kMeet + 600000; (void)r.tick();
    check(r.count(50004) == 0 && r.log.has("DISBAND reason=not-enough-people") && r.squad.leaves == 1 && r.reason() == "thôi chuyến này: chưa đủ người, có 4/5 người", "hết giờ hẹn: tan đội: " + r.reason());
    Rig left;
    (void)left.tick(2); left.team(5, true); (void)left.tick(2); left.team(4, true); (void)left.tick(2);
    check(left.count(50004) == 0 && left.log.has("DISBAND reason=too-few"), "đủ rồi có người rời: không đi");
    Rig two(true, kTown, 17, 2);
    (void)two.tick(2); check(two.squad.goals.back().need == 2, "khóa đổi số người");
    two.team(2, true); check(two.asked() && two.sent.back() == 50004, "đặt 2 thì 2 người đi");
}
void enter() {
    Rig r;
    r.ask();
    r.dialog({5}, "Tổ đội có người hết lượt"); (void)r.tick(2);
    check(r.log.has("military_camp=REFUSED text=Tổ đội có người hết lượt"), "NPC từ chối phó bản này");
    check((r.sent.back() == 50004 || r.asked()) && r.sent.back() == 50004, "xin phó bản kế");
    r.dialog({1, 2, 3, 5}); check(r.asked() && r.last_choice() == -1, "chọn phó bản kế");
    r.go_to(kInside);
    check(r.log.has("military_camp=ENTER event=Phó bản 556 round=1 size=5") && r.act->memory() == "1 14 100 0 1 556 1 0", "vào, đếm một lượt: " + r.act->memory());
    (void)r.tick(3);
    r.config(false); r.act->set_active(false);
    check(r.meeting() && r.act->status().busy, "tắt giữa lượt: chơi nốt");
    r.raw_board({s::Value{std::string("Đã hoàn thành, sắp rời phụ bản.")}}); (void)r.tick(2);
    check(r.reason() == "xong phó bản, chờ server đưa ra", "xong: chờ trong map để nhận thưởng");
    r.go_to(kTown);
    check(r.log.has("military_camp=END done=1") && r.squad.leaves == 1 && r.mover.walls.empty(), "server đưa ra: ghi kết quả, rời đội, thôi tránh cổng");
}
void refused() {
    Rig r;
    r.ask();
    r.dialog({5}, "hết lượt"); check(r.asked() && r.sent.back() == 50004, "xin phó bản kế");
    r.dialog({1, 2, 3, 5}); check(r.asked() && r.last_choice() == -1, "chọn phó bản kế");
    r.dialog({5}, "hết lượt"); (void)r.tick(2);
    check(r.log.has("military_camp=DISBAND reason=refused") && r.act->memory() == "1 14 100 1 0 0" && r.open == 0 && r.squad.leaves == 1, "không phó bản nào nhận: hỏng một lần, tan đội");
}
void restart() {
    Rig r(true, kInside);
    check(r.meeting() && r.act->memory() == "1 14 100 0 0 0", "bật lên thấy mình ở trong: chơi tiếp, không đếm lượt");
    Rig other;
    check(other.with([&](c::GameIo& io) { return other.act->recall("1 14 100 0 2 556 2 560 1 1 560", io); }) && !other.ready(), "nhớ đã hết lượt và đã thua");
    other.heart(105); check(other.ready(), "sang tuần thì đi lại");
    check(!other.with([&](c::GameIo& io) { return other.act->recall("9 x", io); }), "trí nhớ lạ thì bỏ");
}
void collect() {
    Rig r(true, kInside);
    r.inside(2, 100, 600); r.bag(0);
    r.board(1, {"Hái thuốc: cả đội Cây 0/2"});
    (void)r.tick();
    check(r.mover.goals.back().at.x == 300 && r.mover.goals.back().at.y == 300, "chưa thấy cây: tới chỗ phần mình trước");
    r.plant(41, 10, "Cây thuốc", 300, 300); r.plant(42, 10, "Cây khác", 110, 100);
    r.monster(70, kFoe, 320, 300, 50); r.stand(300, 300); (void)r.tick(2);
    check(!r.hunter.goals.empty() && r.hunter.goals.back().monster == kFoe && r.sent.empty(), "hạ quái đứng cạnh trước khi hái");
    r.receiver.world.population.monsters.clear();
    check(r.walk() && r.sent.back() == 50041 && r.last() == "41", "hái cây đúng tên");
    r.bar(1); r.now += 200; r.bar(2); (void)r.tick();
    check(r.open == 0 && r.walk() && r.last() == "41", "bị đánh ngắt giữa chừng: hái lại");
    r.bar(1); r.now += 1000; r.bar(2); r.receiver.world.population.plants.live.erase(41); r.bag(1); (void)r.tick(2);
    // Đủ rồi: nhiệm vụ sau là giao.
    r.resident(901, kTalker, 600, 600); r.bag(2);
    r.board(1, {"Giao thuốc: cả đội Cây 2/2"});
    check(r.walk(60) && r.sent.back() == 50004 && r.last() == "901", "tới lượt mình thì nộp");
    r.talker = 901; r.dialog({1, 1000}); check(r.asked() && r.last_choice() == -1, "bấm Giao");
    r.board(2, {"Hạ thủ lĩnh"}); (void)r.tick();
    check(r.open == 0 && r.log.has("military_camp=STAGE index=2"), "bảng đổi là câu trả lời, sang tầng");
}
void portal_and_boss() {
    Rig r(true, kInside);
    r.inside(2);
    r.board(2, {"Hạ thủ lĩnh"});
    check(r.mover.walls.size() == 2, "tránh cổng và bẫy");
    (void)r.tick();
    check(r.mover.goals.back().at.x == 900 && r.mover.goals.back().at.y == 1000, "trùm ở nửa kia: đi vào cổng");
    r.stand(1100, 1000); (void)r.tick(2);
    check(!r.hunter.goals.empty(), "qua cổng rồi thì đánh");
    const auto goal = r.hunter.goals.back();
    check(goal.monster == kBoss && goal.special && goal.party == 2 && goal.areas.size() == 1, "đánh trùm cùng đội");
}
void summon() {
    Rig r(true, kInside);
    r.inside(1, 1200, 1200);
    r.plant(43, 11, "Chiêng", 1300, 1300);
    r.board(2, {"Gõ chiêng"});
    r.pressed(43, 1000);
    r.board(2, {"Gõ chiêng: còn 2 quái"}); r.monster(71, kFoe, 1350, 1300, 90);
    r.receiver.world.population.plants.live.clear(); (void)r.tick(2);
    check(r.hunter.goals.back().monster == kFoe && r.hunter.goals.back().actor == 71 && !r.hunter.goals.back().special, "hạ quái vừa hiện");
}
void escort() {
    Rig r(true, kInside);
    r.inside(1, 1200, 1200);
    r.board(2, {"Hộ tống"});
    r.monster(72, kWalker, 1600, 1500, 100); (void)r.tick();
    check(r.mover.goals.back().at.x == 1600, "theo người được hộ tống");
    r.stand(1580, 1500); r.monster(73, kFoe, 1650, 1500, 80); (void)r.tick(2);
    check(r.hunter.goals.back().actor == 73, "hạ quái quanh người đó");
}
void ordered() {
    Rig r(true, kInside);
    r.inside(1, 1200, 500);
    r.plant(44, 12, "Cột 2", 1800, 900); r.plant(45, 12, "Cột 1", 1500, 300);
    r.board(2, {"Bấm theo thứ tự: 0/3"}); r.pressed(45, 500);
    r.receiver.world.population.plants.live.erase(44); (void)r.tick();   // đi khỏi tầm nhìn: vẫn nhớ chỗ
    r.board(2, {"Bấm theo thứ tự: 1/3"});
    r.plant(44, 12, "Cột 2", 1800, 900); r.pressed(44, 500);
    r.board(2, {"Bấm theo thứ tự: 2/3"}); (void)r.tick(2);
    check(r.reason().find("Bấm theo thứ tự") != std::string::npos, "đi tìm cột còn lại");
    r.board(2, {"Mở đèn"}); r.plant(46, 13, "Đèn", 1400, 1400); r.pressed(46, 500);
}
void guess() {
    Rig r(true, kInside);
    r.inside(1, 1600, 500); r.resident(902, kTalker, 1600, 600);
    r.board(3, {"Đoán số: từ 1 đến 100, lượt của [Người khác], đã đoán 0/6"}); r.stand(1600, 600); (void)r.tick(5);
    check(r.sent.empty(), "chưa tới lượt mình");
    r.board(3, {"Đoán số: từ 26 đến 50, lượt của [Tôi], đã đoán 2/6"});
    check(r.asked() && r.sent.back() == 50004, "tới lượt thì nói chuyện");
    r.talker = 902; r.dialog({1, 1000}); check(r.asked() && r.last_choice() == -1, "bấm Đoán");
    r.box(88); check(r.asked() && r.sent.back() == 50060 && r.last() == "88:1:OK:38", "đoán số giữa");
    r.board(3, {"Đoán số: từ 39 đến 50, lượt của [Người khác], đã đoán 3/6"}); (void)r.tick(3);
    check(r.open == 0, "bảng đổi thì đóng ý định");
}
void together() {
    Rig r(true, kInside, 18);
    r.inside(2, 1400, 600); r.squad.seen.leader = false;
    r.board(3, {"Cùng mở"});
    r.plant(47, 14, "Máy", 1500, 500); r.plant(48, 14, "Máy", 1300, 500);
    r.pressed(47, 500);   // người thứ hai theo role ID nhận máy thứ hai theo tọa độ
}
void protect() {
    Rig r(true, kInside);
    r.inside(2, 1300, 600);
    r.board(3, {"Giữ đàn: 0/2"});
    r.plant(49, 15, "Đàn A", 1300, 700); r.plant(50, 15, "Đàn B", 1500, 700); r.pressed(49, 500);
    r.plant(51, 16, "Lửa thánh", 1350, 700); r.pressed(51, 1000);
    r.receiver.world.population.plants.live.erase(51);
    r.pressed(50, 500);
    r.board(3, {"Giữ đàn: 1/2"}); r.board(3, {"Giữ đàn: 0/2"}); r.pressed(49, 500);   // nổ: mở lại từ đầu
}
void death_and_loss() {
    Rig r(true, kInside);
    r.inside(1); r.board(1, {"Hái thuốc: cả đội Cây 0/2"}); (void)r.tick();
    r.resident(903, kDoctor, 200, 100);
    for (int i = 0; i < 2; ++i) {
        r.receiver.world.character.role.set(16, I(0)); r.event(50010); (void)r.tick(3, 200);
        check(r.count(50011) == i + 1, "ngã: bấm hồi sinh đúng một lần");
        r.receiver.world.character.role.set(16, I(20)); r.event(400); (void)r.tick();
        check(r.open == 0, "sống lại: đóng ý định");
    }
    r.now += 5400000 / 4; (void)r.tick();
    check(r.log.has("military_camp=LOSE why=stuck") && r.act->memory() == "1 14 100 0 0 1 556", "kẹt quá lâu: thôi phó bản này tới tuần sau");
    check(r.walk() && r.sent.back() == 50004 && r.last() == "903", "ra bằng Xa Phu trong phó bản");
    r.talker = 903; r.dialog({101}); check(r.asked() && r.last_choice() == -101, "chọn về thành");
    r.dialog({23}); check(r.asked() && r.last_choice() == -23, "chọn thành");
    r.go_to(kTown);
    check(r.log.has("military_camp=END done=0") && r.squad.leaves == 1, "ra ngoài: rời đội");
}
} // namespace

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"off", &switched_off}, {"conditions", &conditions}, {"headcount", &headcount}, {"enter", &enter}, {"refused", &refused}, {"restart", &restart}, {"collect", &collect}, {"portal", &portal_and_boss},
                             {"summon", &summon}, {"escort", &escort}, {"ordered", &ordered}, {"guess", &guess}, {"together", &together}, {"protect", &protect}, {"death", &death_and_loss}})
        try { run(); std::cout << "military-camp " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "military-camp " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "military-camp checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
