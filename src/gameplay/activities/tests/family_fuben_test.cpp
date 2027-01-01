// Hoạt động "family_fuben" (KiemTheMobile#395, AGENTS.md mục "Vượt ải gia tộc") với Mover, Hunter, Squad, Looter giả. Mã map, NPC, trùm chỉ là dữ liệu test.
#include "../contract/family_fuben.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;
namespace a = ktmbot::gameplay::activities;
namespace {
constexpr I kHour = 3600000, kDay = 24 * kHour;
constexpr int kTown = 5, kInside = 273, kNpc = 2955, kActor = 900, kCoin = 371, kBoss = 6754, kFamily = 77;
constexpr std::uint64_t kMeet = 3000000;

struct Realm final : c::GameData {
    Data base;
    std::optional<c::FamilyFubenDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int npc) const override { return base.npcs(npc); }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::FamilyFubenDef> family_fuben() const override { return def; }
};
std::shared_ptr<Realm> realm() {
    auto d = std::make_shared<Realm>();
    for (int id : {kTown, kInside}) d->base.add_map(id).team = {true, true, true, true, true, true, true};
    d->base.npc_spots.push_back({kTown, kNpc, {200, 200}});
    c::FamilyFubenDef x;
    x.min_level = 80; x.rounds_per_week = 2; x.prepare_ms = 60000; x.duration_ms = 7200000; x.map = kInside; x.enter = {100, 100};
    x.gate_map = kTown; x.gate_npc = kNpc; x.gate = {200, 200}; x.selections = {4};
    x.bosses = {{kBoss, {3000, 100}, 600000, 0, true}, {kBoss, {6000, 100}, 600000, 0, true}};
    x.exit = c::Point{7000, 100}; x.coin = kCoin; x.coin_per_boss = 4;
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
struct FakeLooter final : g::Looter {
    bool waiting = false;
    int coins = 0;
    bool has_pending_drop() const override { return waiting; }
    int dropped(int item) const override { return item == kCoin ? coins : 0; }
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
struct Rig {
    MockMover mover;
    FakeHunter hunter;
    FakeSquad squad;
    FakeLooter looter;
    ktmcore::session::Receiver receiver;
    s::Schema sch = schema();
    c::SessionIdentity id{"bot", "qa", 17, 2, 3};
    std::vector<int> sent;
    std::vector<s::Bytes> bodies;
    int open = 0;
    std::uint64_t now = kMeet + 1000;
    Log log;
    std::unique_ptr<g::Activity> act;
    explicit Rig(bool on = true, int map = kTown, I rank = 1) {
        receiver.context.active = true;
        receiver.world.bind({{1, {I(17)}}, {4, {I(3)}}, {5, {I(80)}}, {8, {I(kFamily)}}, {39, {rank}}, {12, {I(map)}}, {13, {I(200)}}, {14, {I(200)}},
                             {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}, {25, {I(100)}}});
        receiver.world.population.residents[kActor] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {I(kActor)}}, {2, {I(kNpc)}}, {5, {I(200)}}, {6, {I(200)}}});
        act = a::make_family_fuben(realm(), {mover, hunter, squad, looter});
        config(on);
        act->set_active(on);
        heart(100);
    }
    void config(bool on) {
        act->set_behavior_config(fixture::behavior(std::string(R"({"activity_family_fuben":)") + (on ? "true" : "false") +
                                                   R"(,"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"revive":true})"));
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
        auto body = s::encode_message(sch, "g2_c_lua_npcdialog", {{1, {I(50)}}, {2, {I(kActor)}}, {3, {words}}, {4, {options}}});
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
    // n người cùng gia tộc đứng cạnh, ID từ 40; master: người đầu là tộc trưởng.
    void kin(int n, int map = kTown, bool master = false, I x = 210) {
        auto& peers = receiver.world.character.peers;
        peers.clear();
        for (int i = 0; i < n; ++i)
            peers[40 + i] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {I(40 + i)}}, {2, {std::string("P")}}, {5, {I(85)}}, {8, {I(kFamily)}}, {12, {I(map)}}, {13, {x}}, {14, {I(200)}},
                                                                               {39, {I(master && !i ? 1 : 0)}}});
    }
    void stand(I x, I y = 100) { receiver.world.character.role.set(13, x); receiver.world.character.role.set(14, y); }
    void monster(I actor, I x, I hp) {
        receiver.world.population.monsters[actor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {actor}}, {6, {x}}, {7, {I(100)}}, {9, {hp}}, {10, {I(600000)}}, {11, {I(kBoss)}}});
        event(400);
    }
    void until() { now = kMeet + 600000; }   // family_fuben_party_wait_ms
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
    // Tới giờ, đủ người: tộc trưởng bấm hết chuỗi lựa chọn.
    void ask() {
        kin(4); (void)tick(2); check(sent.empty(), "chưa hết giờ gom: đủ người cũng chưa mở");
        until();
        check(asked() && sent.back() == 50004, "tộc trưởng bấm NPC");
        dialog({1, 2, 3, 4, 5, 1000}); check(asked() && sent.back() == 50006 && last_choice() == -4, "chọn Bắt đầu");
    }
    void enter() { ask(); go_to(kInside); stand(100); receiver.world.character.peers.clear(); }
};

void switched_off() {
    Rig r(false);
    r.kin(4); (void)r.tick(40);
    check(!r.meeting() && r.sent.empty() && r.squad.goals.empty() && r.mover.goals.empty() && !r.act->status().busy, "công tắc tắt, đang giờ hẹn: không hẹn, không làm gì");
}
void conditions() {
    { Rig r; check(r.ready() && r.meeting(), "đủ điều kiện, đang giờ hẹn"); r.now += 600000; check(!r.ready(), "hết giờ hẹn"); }
    { Rig r; r.receiver.world.character.role.set(5, I(79)); check(!r.ready(), "thiếu cấp"); }
    { Rig r; r.receiver.world.character.role.set(5, I(100)); r.now += 5000; r.event(400); check(!r.ready() && r.log.has("family_fuben=SKIP reason=quá cấp 99"), "cấp 100: bỏ qua, có lý do"); }
    { Rig r; r.receiver.world.character.role.set(5, I(100));
      r.act->set_behavior_config(fixture::behavior(R"({"activity_family_fuben":true,"family_fuben_max_level":0})")); check(r.ready(), "0: không giới hạn cấp"); }
    { Rig r; r.receiver.world.character.role.set(8, I(0)); check(!r.ready(), "chưa có gia tộc"); }
    { Rig r; r.hunter.usual = 0; check(!r.ready(), "chưa đo sức"); r.hunter.boss = 200; check(r.ready(), "đủ sức"); r.hunter.usual = 9000; r.hunter.boss = 199; check(!r.ready(), "có số đo với trùm thì dùng số đó"); }
    { Rig r; r.receiver.world.team.bind(9, 40); check(!r.ready(), "đang ở đội khác"); }
}
void full_bag() {       // KiemTheMobile#490
    { Rig r; r.receiver.world.character.role.set(25, I(3)); r.now += 5000; r.event(400);
      check(!r.ready() && r.act->bag_slots() == 10 && r.log.has("SKIP reason=túi cần trống 4 ô"), "túi gần đầy: chưa đi, đòi dọn 10 ô"); }
    { Rig r; r.receiver.world.character.role.set(25, I(6)); r.kin(4); r.now += 5000; r.event(400); (void)r.tick();
      check(r.ready() && r.act->bag_slots() == 10 && r.squad.goals.empty() && r.mover.goals.empty(), "còn 6 ô: đợi dọn một lát");
      (void)r.tick(20);
      check(!r.squad.goals.empty(), "không dọn thêm được: vẫn đi");
      r.receiver.world.character.role.set(25, I(1)); (void)r.tick(3);
      check(!r.log.has("DISBAND"), "đã hẹn rồi mà túi đầy: vẫn vào cho đủ người"); }
    { Rig r; r.now += 5000; r.event(400); check(r.act->bag_slots() == 0, "túi đủ ô: không đòi"); r.now += 600000; r.receiver.world.character.role.set(25, I(3)); r.event(400);
      check(r.act->bag_slots() == 0, "chưa tới giờ hẹn: không đòi"); }
}
void few_people() {
    Rig r;
    r.kin(3); (void)r.tick(3);
    check(!r.squad.goals.empty() && r.squad.goals.back().family == kFamily && r.squad.goals.back().need == 2 && r.squad.goals.back().title == "Vượt ải gia tộc" &&
              r.squad.goals.back().any_size && r.squad.goals.back().leave_server_ms > 0, "gom đội trong gia tộc");
    r.until(); (void)r.tick(8);
    check(r.sent.empty() && r.log.has("family_fuben=DISBAND reason=not-enough-people near=4 misses=1") && r.squad.leaves == 1, "bốn người: không bấm, về làm việc khác");
    check(!r.ready(), "không hẹn lại trong cùng giờ");
    r.now = kMeet + 4 * kHour + 1000;
    check(r.ready(), "giờ sau thử lại");
    r.kin(4, kTown, false, 2000); (void)r.tick(2); r.now = kMeet + 4 * kHour + 600000; (void)r.tick(8);
    check(r.log.has("near=1 misses=2"), "người đứng xa hơn 1500 không tính");
    r.now = kMeet + 8 * kHour + 1000; r.event(400);
    check(!r.ready() && r.reason() == "hôm nay hẹn 2 lần không vào được", "hai lần thì thôi tới mai");
    r.heart(101); check(r.ready(), "sang ngày thì đi lại");
}
void member() {
    {
        Rig r(true, kTown, 0);
        r.kin(4, kTown, true); r.until(); r.now -= 5000; (void)r.tick(2); r.until(); (void)r.tick(20);
        check(r.sent.empty() && r.act->status().reason == "chờ tộc trưởng mở Vượt ải", "không phải tộc trưởng: đứng chờ, không bấm");
        r.go_to(kInside);
        check(r.log.has("family_fuben=ENTER round=1"), "tộc trưởng mở: được đưa vào thì chơi");
    }
    {
        Rig r(true, kTown, 0);
        r.kin(4, kTown, true); (void)r.tick(2); r.until(); (void)r.tick(3); r.now += 600000; (void)r.tick(2);
        check(r.log.has("DISBAND reason=nobody-starts"), "không ai mở: thôi");
    }
    {
        Rig r(true, kTown, 0);
        r.kin(4); (void)r.tick(2); r.until(); (void)r.tick(8);
        check(r.log.has("DISBAND reason=no-master"), "không có tộc trưởng: thôi");
    }
}
void refused() {
    Rig r;
    r.ask();
    r.dialog({1000}, "Gia tộc đã hết lượt"); (void)r.tick(2);
    check(r.log.has("family_fuben=REFUSED text=Gia tộc đã hết lượt") && r.open == 0 && r.squad.leaves == 1 && !r.ready(), "NPC từ chối: hỏng một lần, về làm việc khác");
}
void round() {
    Rig r;
    r.enter();
    const auto week = std::to_string(a::family_fuben_week(100 * kDay));
    check(r.log.has("family_fuben=ENTER round=1") && r.act->memory() == "2 " + week + " 1 100 0 -1 0", "vào, đếm một lượt");
    r.kin(4, kInside); (void)r.tick();
    const auto& goal = r.hunter.goals.back();
    check(goal.map == kInside && goal.monster == kBoss && goal.special && goal.party == 5 && goal.areas.size() == 1 && goal.areas[0].at.x == 3000, "trùm đầu, theo đội năm người");
    r.stand(3000); (void)r.tick(80);
    check(!r.log.has("KILL"), "trùm chưa tới giờ ra: đứng chờ");
    r.monster(500, 3010, 600000); r.monster(501, 5900, 600000); (void)r.tick(40);
    check(r.log.has("family_fuben=BOSS index=1 hp=600000") && r.log.has("BOSS index=2") && !r.log.has("KILL"), "đang đánh");
    // Cổng đẩy lại: vị trí đổi, không có gì khác. Vẫn đánh đúng con đó.
    r.stand(1000); (void)r.tick(3);
    check(r.hunter.goals.back().areas[0].at.x == 3000, "bị đẩy lại: vẫn nhắm trùm đầu");
    r.stand(3000); r.looter.waiting = true; r.monster(500, 3020, 0); r.looter.coins = 4;
    check(r.log.has("family_fuben=KILL index=1 seen=1"), "trùm đầu chết");
    auto hunts = r.hunter.goals.size();
    // Đứng xa chỗ trùm chết (bot đánh xa): đi nốt tới đúng đích, không dừng ngang. Mover còn bận thì bộ não không cho Looter lượt nào (KiemTheMobile#483).
    r.stand(2500); r.mover.walk = true; r.mover.cancels = 0; (void)r.tick();
    check(r.mover.goals.back().at.x == 3020 && r.mover.status().busy, "đi tới chỗ trùm chết");
    r.stand(3010); (void)r.tick();
    check(!r.mover.cancels && r.mover.status().busy, "sát đích: đi nốt, không dừng ngang (KiemTheMobile#395)");
    r.mover.walk = false; r.stand(3020); (void)r.tick();
    check(!r.mover.status().busy, "tới nơi: nhường lượt nhặt đồ");
    r.stand(3000);
    (void)r.tick(20); check(r.hunter.goals.size() == hunts, "còn đồ chưa nhặt: đứng lại");
    r.looter.waiting = false; (void)r.tick(2);
    check(r.hunter.goals.size() > hunts && r.hunter.goals.back().areas[0].at.x == 6000, "nhặt xong: sang trùm hai");
    // Ngã giữa trận.
    r.receiver.world.character.role.set(16, I(0)); r.event(50010); (void)r.tick(3, 200);
    check(r.count(50011) == 1 && r.log.has("family_fuben=DOWN count=1"), "ngã: bấm hồi sinh đúng một lần");
    r.receiver.world.character.role.set(16, I(100)); r.stand(100); r.event(400);
    hunts = r.hunter.goals.size(); (void)r.tick();
    check(r.open == 0 && r.hunter.goals.size() > hunts && r.hunter.goals.back().areas[0].at.x == 6000, "sống lại: quay lại trùm hai");
    // Người khác hạ trùm hai lúc mình chưa tới.
    r.receiver.world.population.monsters.clear(); r.stand(5990); (void)r.tick(20);
    check(r.log.has("family_fuben=KILL index=2 seen=0"), "tới nơi không còn trùm: người khác đã hạ");
    r.config(false); r.act->set_active(false); (void)r.tick(14);
    check(r.mover.goals.back().at.x == 7000 && r.act->status().busy, "xong hết: ra cổng, tắt giữa lượt cũng chơi hết");
    ktmcore::session::WorldEvent xp; xp.changes.gains.push_back({ktmcore::state::Gain::experience, 800}); r.event(157, xp);
    r.go_to(kTown);
    check(r.log.has("family_fuben=END killed=2/2") && r.log.has("exp=800 coins=4 downs=1") && r.squad.leaves == 1, "ghi kết quả, rời đội");
    check(!r.act->status().busy && !r.meeting(), "xong lượt");
}
void lost() {
    {
        Rig r; r.enter(); r.monster(500, 3000, 600000); r.stand(3000); (void)r.tick();
        r.now += 1200000; (void)r.tick(2);
        check(r.log.has("family_fuben=LOSE why=slow") && r.hunter.goals.back().areas[0].at.x == 3000, "quá lâu: nhớ là thua, vẫn đánh tiếp vì không có đường ra");
        r.go_to(kTown); r.now = kMeet + 4 * kHour + 1000; r.event(400);
        check(!r.ready() && r.reason() == "hôm nay đã thua, nghỉ tới ngày mai hoặc tới khi mạnh hơn 20%", "nghỉ hết hôm nay: " + r.reason());
        const auto kept = r.act->memory(), rate = std::to_string(I(r.hunter.usual));
        check(kept == "2 " + std::to_string(a::family_fuben_week(100 * kDay)) + " 1 100 0 100 " + rate, "nhớ ngày và sức lúc thua: " + kept);
        Rig again; check(again.with([&](c::GameIo& io) { return again.act->recall(kept, io); }) && !again.ready(), "khởi động lại vẫn nghỉ");
        again.heart(101); check(again.ready(), "hôm sau đi lại");
        r.hunter.usual *= 1.19; check(!r.ready(), "mạnh hơn chưa đủ");
        r.hunter.usual *= 1.02; check(r.ready(), "mạnh hơn 20%: đi lại trong ngày");
    }
    {
        Rig r; r.enter();
        for (int i = 0; i < 40 && !r.log.has("LOSE"); ++i) {
            r.receiver.world.character.role.set(16, I(0)); r.event(50010); (void)r.tick(2, 200);
            r.receiver.world.character.role.set(16, I(100)); r.event(400); (void)r.tick();
        }
        check(r.log.has("family_fuben=LOSE why=dead"), "ngã quá nhiều: thua");
    }
}
void refuses_hunt() {
    {
        Rig r; r.enter(); (void)r.tick(); r.hunter.cut = true; const auto hunts = r.hunter.goals.size(); (void)r.tick(3);
        check(r.hunter.goals.size() > hunts, "Hunter bỏ cuộc vì bị đẩy lại nhiều lần: giao lại, không đứng luôn");
    }
    Rig r; r.enter(); r.hunter.accept = false; (void)r.tick(5);
    check(r.mover.goals.back().at.x == 3000, "Hunter chưa nhận: tự đi tới chỗ trùm");
    r.stand(3000); (void)r.tick(3);
    const auto text = r.log.text.str(); const auto first = text.find("family_fuben=WAIT reason=");
    check(first != std::string::npos && text.find("family_fuben=WAIT", first + 1) == std::string::npos, "không đánh được: một dòng log có lý do");
}
void restart() {
    Rig r(true, kInside);
    check(r.meeting() && r.log.has("family_fuben=ENTER round=0"), "bật lên thấy mình ở trong: chơi tiếp, không đếm lượt");
    const auto week = std::to_string(a::family_fuben_week(100 * kDay));
    const auto told = [&](const std::string& text, bool ok, bool ready) {
        Rig o; check(o.with([&](c::GameIo& io) { return o.act->recall(text, io); }) == ok && o.ready() == ready, "trí nhớ: " + text);
    };
    told("1 " + week + " 1 0 100 0", true, true);
    told("1 " + week + " 2 0 100 0", true, false);
    told("1 " + week + " 1 1 100 0", true, false);
    told("1 " + week + " 0 0 100 2", true, false);
    told("1 1 2 1 5 2", true, true);
    told("1 " + week + " 1 1 99 0", true, true);   // bản 1, thua hôm trước
    told("2 " + week + " 1 100 0 -1 0", true, true);
    told("2 " + week + " 1 100 0 100 1000000", true, false);
    told("2 " + week + " 1 100 0 99 1000000", true, true);
    told("2 " + week + " 1 100 0 101 5", false, true);
    told("9 x", false, true);
}
} // namespace

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"off", &switched_off}, {"conditions", &conditions}, {"full-bag", &full_bag}, {"few-people", &few_people}, {"member", &member}, {"refused", &refused}, {"round", &round},
                             {"lost", &lost}, {"refuses-hunt", &refuses_hunt}, {"restart", &restart}})
        try { run(); std::cout << "family-fuben " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "family-fuben " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "family-fuben checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
