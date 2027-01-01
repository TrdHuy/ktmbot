// Hoạt động "mi_jing" (KiemTheMobile#392, AGENTS.md mục "Bí Cảnh") với Mover, Hunter, Squad, Buyer giả. Mã map, NPC, lựa chọn chỉ là dữ liệu test.
#include "../contract/mi_jing.hpp"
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
constexpr int kTown = 5, kInside = 343, kNpc = 2711, kActor = 900, kTicket = 590;
constexpr std::uint64_t kMeet = 10200000;

struct Realm final : c::GameData {
    Data base;
    std::optional<c::MiJingDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int npc) const override { return base.npcs(npc); }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::MiJingDef> mi_jing() const override { return def; }
};
std::shared_ptr<Realm> realm() {
    auto d = std::make_shared<Realm>();
    for (int id : {kTown, kInside}) d->base.add_map(id).team = {true, true, true, true, true, true, true};
    d->base.npc_spots.push_back({kTown, kNpc, {200, 200}});
    c::MiJingDef x;
    x.min_level = 80; x.rounds_per_day = 2; x.duration_ms = 7200000; x.map = kInside; x.ticket = kTicket;
    x.gate_map = kTown; x.gate_npc = kNpc; x.selections = {2, 3};
    for (int i = 0; i < 6; ++i) x.foes.push_back({2038, {i, 10}, 1675, 132, false});
    x.foes.push_back({21048, {99, 10}, 134000, 10520, true});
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
    double usual = 500;
    int normal = 0;
    bool accept = true;
    bool hunt(const g::HuntGoal& x) override { if (accept) goals.push_back(x); return accept; }
    void stop() override {}
    double usual_rate() const override { return usual; }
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
struct FakeBuyer final : g::Buyer {
    int tickets = 1, buys = 0;
    bool buy(const g::PurchaseGoal&) override { ++buys; return false; }
    int count_in_bag(int item) const override { return item == kTicket ? tickets : 0; }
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
    FakeBuyer buyer;
    ktmcore::session::Receiver receiver;
    s::Schema sch = schema();
    c::SessionIdentity id{"bot", "qa", 17, 2, 3};
    std::vector<int> sent;
    std::vector<s::Bytes> bodies;
    int open = 0;
    std::uint64_t now = kMeet + 1000;
    Log log;
    std::unique_ptr<g::Activity> act;
    explicit Rig(bool on = true, int map = kTown) {
        receiver.context.active = true;
        receiver.world.bind({{1, {I(17)}}, {4, {I(3)}}, {5, {I(80)}}, {12, {I(map)}}, {13, {I(200)}}, {14, {I(200)}},
                             {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}});
        receiver.world.population.residents[kActor] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {I(kActor)}}, {2, {I(kNpc)}}, {5, {I(200)}}, {6, {I(200)}}});
        act = a::make_mi_jing(realm(), {mover, hunter, squad, buyer});
        config(on);
        act->set_active(on);
        heart(100);
    }
    void config(bool on) {
        act->set_behavior_config(fixture::behavior(std::string(R"({"activity_mi_jing":)") + (on ? "true" : "false") +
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
    void team(int n, bool leader) {
        squad.seen = {true, leader, true, {}};
        for (int i = 0; i < n; ++i) squad.seen.members.push_back({17 + i, 80, kTown, {200, 200}, 100, 100});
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
    // Đội đủ, đội trưởng bấm hết chuỗi lựa chọn.
    void ask() {
        (void)tick(2); team(3, true);
        check(asked() && sent.back() == 50004, "đội trưởng bấm NPC");
        dialog({1, 2, 50}); check(asked() && sent.back() == 50006 && last_choice() == -2, "chọn Vào Bí Cảnh");
        dialog({3, 50}); check(asked() && sent.back() == 50006 && last_choice() == -3, "chọn vào");
    }
};

void switched_off() {
    Rig r(false);
    (void)r.tick(40);
    check(!r.meeting() && r.sent.empty() && r.squad.goals.empty() && r.mover.goals.empty() && !r.act->status().busy, "công tắc tắt, đang giờ hẹn: không hẹn, không làm gì");
}
void conditions() {
    { Rig r; check(r.ready() && r.meeting(), "đủ điều kiện, đang giờ hẹn"); r.now += 600000; check(!r.ready(), "hết giờ hẹn"); }
    { Rig r; r.receiver.world.character.role.set(5, I(79)); check(!r.ready(), "thiếu cấp"); }
    { Rig r; r.hunter.usual = 0; check(!r.ready(), "chưa đo sức"); r.hunter.usual = 100; check(!r.ready(), "quá sức"); }
    { Rig r; r.receiver.world.team.bind(9, 40); check(!r.ready(), "đang ở đội khác"); }
}
void no_ticket() {
    Rig r;
    r.buyer.tickets = 0;
    (void)r.tick(2); check(!r.squad.goals.empty() && r.squad.goals.back().title == "Bí Cảnh", "gom đội, có rao"); r.team(3, true); (void)r.tick(3);
    check(r.squad.promoted == std::vector<I>{18}, "không có bản đồ: nhường người kế");
    r.squad.seen.leader = false; r.receiver.world.team.bind(5, 18); (void)r.tick(3);
    r.squad.seen.leader = true; r.receiver.world.team.bind(5, 17); (void)r.tick(3);
    check(r.log.has("mi_jing=DISBAND reason=nobody-has-ticket") && r.sent.empty() && r.buyer.buys == 0 && r.squad.leaves == 1, "hết vòng thì tan, không bấm, không mua");
    r.receiver.world.team.bind(-1, -1);
    r.now += 4 * kHour;
    check(r.ready(), "mới hỏng một lần: hẹn sau thử lại");
    (void)r.tick(2); r.now += 600000; (void)r.tick(2);
    r.now += 4 * kHour - 600000; r.event(400);
    check(!r.ready() && r.reason() == "hôm nay hẹn 2 lần không vào được", "hai lần thì thôi tới mai");
    r.heart(101);
    check(r.ready(), "sang ngày thì đi lại");
    {   // Vừa nhường chỗ cho người chơi xin vào (KiemTheMobile#467): thôi chuyến này, không tính hẹn hỏng.
        Rig g; (void)g.tick(2); g.team(3, false); (void)g.tick(2);
        g.squad.seen = {}; g.squad.seen.gave_seat = true; g.receiver.world.team.bind(-1, -1); (void)g.tick(3);
        check(g.log.has("DISBAND reason=gave-seat size=3 misses=0") && !g.log.has("team-gone") && g.squad.leaves == 1 && !g.ready() && g.sent.empty(), "nhường chỗ: thôi chuyến này, không tính hẹn hỏng");
    }
}
void round() {
    Rig r;
    r.ask();
    r.go_to(kInside);
    check(r.log.has("mi_jing=ENTER round=1 size=3") && r.act->memory() == "1 100 1 0", "vào, đếm một lượt");
    (void)r.tick(2);
    const auto& goal = r.hunter.goals.back();
    check(goal.map == kInside && goal.monster == 2038 && !goal.special && goal.areas.size() == 2 && goal.areas[0].at.x == 0, "mỗi người một phần chỗ quái, không đánh Tinh Anh");
    r.hunter.accept = false; (void)r.tick(5); r.hunter.accept = true;
    const auto text = r.log.text.str(); const auto first = text.find("mi_jing=WAIT reason=");
    check(first != std::string::npos && text.find("mi_jing=WAIT", first + 1) == std::string::npos, "không đánh được: một dòng log có lý do");
    r.squad.seen.members.pop_back(); (void)r.tick();
    check(r.hunter.goals.back().areas.size() == 3, "bớt người thì chia lại");
    r.now += kHour; r.config(false); r.act->set_active(false);
    check(r.meeting() && r.act->status().busy, "tắt giữa lượt, ngoài giờ hẹn: farm hết lượt");
    r.receiver.world.character.role.set(16, I(0));
    r.event(50010); (void)r.tick(3, 200);
    check(r.count(50011) == 1 && r.log.has("mi_jing=DOWN count=1"), "ngã: bấm hồi sinh đúng một lần");
    r.receiver.world.character.role.set(16, I(20)); r.event(400);
    check(r.open == 0, "sống lại: đóng ý định");
    const auto hunts = r.hunter.goals.size(); (void)r.tick();
    check(r.hunter.goals.size() > hunts, "đánh tiếp");
    r.hunter.normal = 7;
    ktmcore::session::WorldEvent xp; xp.changes.gains.push_back({ktmcore::state::Gain::experience, 800});
    r.event(157, xp);
    r.go_to(kTown);
    check(r.log.has("exp=800 kills=7 downs=1") && r.squad.leaves == 1, "hết giờ server đưa ra: ghi kết quả, rời đội");
    r.receiver.world.team.bind(-1, -1);
    check(!r.act->status().busy && !r.meeting(), "xong lượt");
}
void refused() {
    Rig r;
    r.ask();
    r.dialog({}, "Đội trưởng không có bản đồ"); (void)r.tick(2);
    check(r.log.has("mi_jing=REFUSED text=Đội trưởng không có bản đồ") && r.act->memory() == "1 100 0 1" && r.open == 0 && r.squad.leaves == 1, "NPC từ chối: hỏng một lần, tan đội");
}
void restart() {
    Rig r(true, kInside);
    check(r.meeting() && r.act->memory() == "1 100 0 0", "bật lên thấy mình trong Bí Cảnh: farm tiếp, không đếm lượt");
    Rig other;
    check(other.with([&](c::GameIo& io) { return other.act->recall("1 100 2 0", io); }) && !other.ready(), "nhớ đã hết lượt");
    check(!other.with([&](c::GameIo& io) { return other.act->recall("9 x", io); }), "trí nhớ lạ thì bỏ");
}
} // namespace

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"off", &switched_off}, {"conditions", &conditions}, {"no-ticket", &no_ticket}, {"round", &round}, {"refused", &refused}, {"restart", &restart}})
        try { run(); std::cout << "mi-jing " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "mi-jing " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "mi-jing checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
