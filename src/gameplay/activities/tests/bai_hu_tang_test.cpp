// Hoạt động "bai_hu_tang" (KiemTheMobile#394, AGENTS.md mục "Bạch Hổ Đường") với Mover, Hunter, Squad giả. Mã map, NPC, lựa chọn chỉ là dữ liệu test.
#include "../contract/bai_hu_tang.hpp"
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
constexpr I kMinute = 60000;
constexpr int kTown = 225, kInside = 226, kSecond = 230, kNpc = 2655, kActor = 900, kFoe = 2660, kBoss = 2661, kPeer = 77;

struct Realm final : c::GameData {
    Data base;
    std::optional<c::BaiHuDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int npc) const override { return base.npcs(npc); }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::BaiHuDef> bai_hu_tang() const override { return def; }
    std::map<int, std::vector<int>> drops;
    std::vector<int> droppers(int item) const override { const auto it = drops.find(item); return it == drops.end() ? std::vector<int>{} : it->second; }
};
constexpr int kLate = 8888;
std::shared_ptr<Realm> realm() {
    auto d = std::make_shared<Realm>();
    for (int id : {kTown, kInside, kSecond}) d->base.add_map(id).team = {true, true, true, true, true, true, true};
    d->base.npc_spots.push_back({kTown, kNpc, {200, 200}});
    c::BaiHuDef x;
    x.register_at = {530, 710}; x.register_ms = 600000;                       // 08:50, 11:50
    x.doors.push_back({kTown, kNpc, {1}, kInside, 60, 89});
    c::BaiHuStage one;
    one.map = kInside; one.round = 1; one.level = 80; one.starts = {540, 720}; one.duration_ms = 1200000; one.boss_after_ms = 300000;
    one.foes = {{kFoe, {100, 100}, 1000, 300, false}, {kFoe, {120, 100}, 1000, 300, false}, {kBoss, {50, 50}, 10000, 100000, true}, {kBoss, {1500, 90}, 10000, 100000, true}};
    one.exit = {1400, 100}; one.next_map = kSecond; one.out_map = kTown;
    auto two = one;
    two.map = kSecond; two.round = 2; two.starts = {550, 730}; two.next_map = 0;
    two.foes.push_back({kLate, {60, 60}, 10000, 100000, true});             // chỉ có ở tầng hai
    x.stages = {one, two};
    d->drops = {{376, {kBoss}}, {377, {9999}}, {378, {kLate}}};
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
    unsigned stops = 0;
    int normal = 0;
    bool hunt(const g::HuntGoal& x) override { goals.push_back(x); return true; }
    void stop() override { ++stops; }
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
    ktmcore::session::Receiver receiver;
    s::Schema sch = schema();
    c::SessionIdentity id{"bot", "qa", 17, 2, 3};
    std::vector<int> sent;
    std::vector<s::Bytes> bodies;
    int open = 0;
    std::uint64_t now = 5000;
    Log log;
    std::unique_ptr<g::Activity> act;
    explicit Rig(bool on = true, int map = kTown, I minute = 531) {
        receiver.context.active = true;
        receiver.world.bind({{1, {I(17)}}, {4, {I(3)}}, {5, {I(80)}}, {12, {I(map)}}, {13, {I(200)}}, {14, {I(200)}},
                             {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}});
        receiver.world.population.residents[kActor] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {I(kActor)}}, {2, {I(kNpc)}}, {5, {I(200)}}, {6, {I(200)}}});
        act = a::make_bai_hu_tang(realm(), {mover, hunter, squad});
        config(on);
        act->set_active(on);
        heart(100, minute);
    }
    void config(bool on) {
        act->set_behavior_config(fixture::behavior(std::string(R"({"activity_bai_hu_tang":)") + (on ? "true" : "false") +
                                                   R"(,"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10})"));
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
    void heart(I day, I minute) {
        s::Bytes body{0x18};
        for (auto v = std::uint64_t(day * kDay + minute * kMinute); ; v >>= 7) { if (v < 128) { body.push_back(std::uint8_t(v)); break; } body.push_back(std::uint8_t(v | 128)); }
        with([&](c::GameIo& io) { act->observe({23, body}, {}, io); return 0; });
    }
    void dialog(std::vector<I> choices, const std::string& words = "Hộ Vệ") {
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
    void enter() {
        (void)tick(2); team(3, true); heart(100, 539);
        check(asked() && sent.back() == 50004, "còn 1 phút: tự bấm Hộ Vệ");
        dialog({1, 100}); check(asked() && sent.back() == 50006 && last_choice() == -1, "chọn vào cửa, số âm như server");
        go_to(kInside);
    }
    void mob(I actor, int code, I hp) {
        receiver.world.population.monsters[actor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {I(actor)}}, {6, {I(60)}}, {7, {I(60)}}, {9, {I(hp)}}, {11, {I(code)}}});
    }
    void struck() {
        receiver.world.character.peers[kPeer] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {I(kPeer)}}, {13, {I(60)}}, {14, {I(60)}}});
        ktmcore::session::WorldEvent ev;
        ev.combat.hits.push_back({{kPeer, 17, 0, 50, 90}, true, true, false, 0, 0});
        event(45014, ev);
    }
};

void switched_off() {
    Rig r(false);
    (void)r.tick(40);
    check(!r.meeting() && r.sent.empty() && r.squad.goals.empty() && r.mover.goals.empty() && !r.act->status().busy, "công tắc tắt, đang giờ báo danh: không hẹn, không làm gì");
}
// Món cho Thương Hội (KiemTheMobile#388): theo quái của cửa hợp cấp, cả các tầng sau; ngoài giờ báo danh vẫn tính là còn.
void gives() {
    const auto asks = [&](Rig& r, int item) { return r.with([&](c::GameIo& io) { return r.act->gives(item, io); }); };
    Rig r;
    check(asks(r, 376) == "Bạch Hổ Đường" && asks(r, 378) == "Bạch Hổ Đường" && asks(r, 377).empty() && asks(r, 1).empty(), "theo bảng rơi của server");
    r.heart(100, 545); check(!r.ready() && !asks(r, 376).empty(), "đã đóng báo danh: chờ lần sau");
    r.receiver.world.character.role.set(5, I(59)); check(asks(r, 376).empty(), "không có cửa hợp cấp");
}
void conditions() {
    { Rig r; check(r.ready() && r.meeting(), "đang mở báo danh"); r.heart(100, 545); check(!r.ready() && !r.meeting(), "đã đóng"); }
    { Rig r; r.receiver.world.character.role.set(5, I(59)); check(!r.ready(), "thiếu cấp"); }
    { Rig r; r.receiver.world.team.bind(9, 40); check(!r.ready(), "đang ở đội khác"); }
}
void round() {
    Rig r;
    r.enter();
    check(r.squad.goals.size() >= 1 && r.squad.goals[0].map == kTown, "lập đội ở cửa");
    check(r.log.has("bai_hu_tang=ENTER map=226 size=3") && r.act->memory() == "1 100 1", "vào, đếm lượt hôm nay");
    (void)r.tick(3);
    check(r.hunter.goals.empty(), "tầng chưa bắt đầu: đứng chờ");
    r.heart(100, 541); (void)r.tick();
    check(!r.hunter.goals.empty() && r.hunter.goals.back().monster == kFoe && !r.hunter.goals.back().special && r.hunter.goals.back().areas.size() == 2, "chưa tới giờ trùm: quái thường");
    r.config(false); r.act->set_active(false);
    check(r.meeting() && r.act->status().busy, "tắt giữa trận: đánh nốt");
    r.heart(100, 546); r.mob(500, kBoss, 8000000); r.event(400); (void)r.tick();
    const auto& goal = r.hunter.goals.back();
    check(goal.monster == kBoss && goal.special && goal.party == 3 && goal.areas.size() == 2 && r.log.has("bai_hu_tang=BOSS round=1 hp=8000000"), "trùm ra: cả đội đánh trùm");
    const auto hunts = r.hunter.goals.size(), stops = std::size_t(r.hunter.stops);
    r.struck(); (void)r.tick(4);
    check(r.hunter.goals.size() == hunts && r.hunter.stops > stops && !r.mover.goals.empty() && r.mover.goals.back().at.x == 1500, "bị người đánh: thôi đánh, chạy tới chỗ xa nhất, không giao mục tiêu nào");
    (void)r.tick(20);
    check(r.hunter.goals.size() > hunts, "10 giây không bị đánh: đánh tiếp");
    r.mob(500, kBoss, 0); r.event(400); (void)r.tick(3);
    check(r.log.has("bai_hu_tang=PASS round=1") && r.mover.goals.back().at.x == 1400, "trùm chết: ra cổng");
    r.mover.accept = false; (void)r.tick(5);
    const auto text = r.log.text.str(); const auto first = text.find("bai_hu_tang=WAIT reason=");
    check(first != std::string::npos && text.find("bai_hu_tang=WAIT", first + 1) == std::string::npos, "không đi được: một dòng log có lý do");
    r.mover.accept = true;
    r.go_to(kSecond);
    check(r.log.has("bai_hu_tang=STAGE round=2 map=230"), "sang tầng sau");
    r.receiver.world.character.role.set(16, I(0));
    r.event(50010); (void)r.tick(6, 200);
    check(r.count(50011) == 1 && r.log.has("bai_hu_tang=DOWN round=2"), "ngã: bấm về đúng một lần");
    r.receiver.world.character.role.set(16, I(100));
    r.go_to(kTown);
    check(r.log.has("bai_hu_tang=END passed=1") && !r.log.has("LOSE") && r.squad.leaves == 1, "chết là hết trận, đã hạ một trùm thì không phải thua");
    r.receiver.world.team.bind(-1, -1);
    check(!r.act->status().busy && !r.meeting(), "xong");
}
void lose() {
    Rig r;
    r.enter(); r.heart(100, 546); (void)r.tick(2);
    r.go_to(kTown);
    check(r.log.has("bai_hu_tang=LOSE rate=500 people=3") && r.act->memory() == "1 100 1 500 3", "không hạ trùm nào: nhớ sức");
    r.receiver.world.team.bind(-1, -1);
    r.heart(101, 531);
    check(r.ready(), "hôm sau, đủ 6 người thì đông hơn 3");
    Rig other;
    check(other.with([&](c::GameIo& io) { return other.act->recall("1 99 1 500 6", io); }) && !other.ready(), "thua với 6 người: chưa mạnh hơn thì thôi");
    other.hunter.usual = 600;
    check(other.ready(), "mạnh hơn 20%");
}
void refused() {
    Rig r;
    (void)r.tick(2); r.heart(100, 539);
    check(r.asked() && r.sent.back() == 50004, "một mình cũng vào");
    r.dialog({}, "Ngày mai hãy quay lại"); (void)r.tick(3);
    check(r.log.has("bai_hu_tang=REFUSED text=Ngày mai hãy quay lại") && !r.ready() && r.open == 0, "từ chối: thôi tới mai");
}
} // namespace

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"off", &switched_off}, {"conditions", &conditions}, {"gives", &gives}, {"round", &round}, {"lose", &lose}, {"refused", &refused}})
        try { run(); std::cout << "bai-hu " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "bai-hu " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "bai-hu checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
