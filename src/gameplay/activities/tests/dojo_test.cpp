// Hoạt động "dojo" (KiemTheMobile#517, AGENTS.md mục "Thiên Võ Đường") với Mover, Hunter, Builder giả và server giả đi theo đúng kịch bản. Mã chỉ là dữ liệu test.
#include "../contract/dojo.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;
namespace a = ktmbot::gameplay::activities;
using K = c::DojoStepKind;
namespace {
constexpr int kHall = 41, kVillage = 3, kCamp = 33, kDummy = 10, kThief = 20, kArcher = 21, kBoss = 90, kCall = 91;

c::DojoStep step(K kind, int map, std::vector<c::DojoFoe> foes = {}) { c::DojoStep s; s.kind = kind; s.map = map; s.at = {500, 500}; s.foes = std::move(foes); return s; }
c::DojoDef script() {
    c::DojoDef d;
    d.boss = kBoss; d.calls = {{kCall, {5, 5}}};
    auto door = step(K::reach, kCamp); door.radius = 150;
    d.stages = {{1, {step(K::choose, kHall)}},
                {2, {step(K::kill, kHall, {{kDummy, {1, 1}}, {kDummy, {2, 2}}}), step(K::kill, kHall, {{kDummy, {3, 3}}})}},
                {3, {step(K::kill, kHall, {{kArcher, {4, 4}}})}},
                {4, {step(K::go, kVillage)}},
                {5, {step(K::kill, kVillage, {{kThief, {1, 1}}, {kThief, {2, 2}}, {kThief, {3, 3}}, {kArcher, {4, 4}}})}},
                {6, {step(K::rescue, kVillage, {{kThief, {6, 6}}})}},
                {7, {step(K::go, kCamp), step(K::kill, kCamp, {{kThief, {7, 7}}}), door}},
                {8, {step(K::kill, kCamp, {{kBoss, {8, 8}}})}},
                {9, {step(K::go, kHall), step(K::kill, kHall, {{kArcher, {4, 4}}})}},
                {10, {step(K::join, kHall)}}};
    d.kits = {{1, 1, {}}, {1, 2, {}}, {5, 1, {}}};
    return d;
}
struct Field final : c::GameData {
    Data base;
    std::optional<c::DojoDef> def = script();
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<c::FactionDef> factions() const override { return base.factions(); }
    std::optional<c::DojoDef> dojo() const override { return def; }
};
template<class Base> struct Quiet : Base {
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
};
struct FakeHunter final : Quiet<g::Hunter> {
    std::vector<g::HuntGoal> goals;
    bool accept = true, on = false;
    int ticks = 0;
    bool hunt(const g::HuntGoal& x) override { if (accept) { goals.push_back(x); on = true; } return accept; }
    void stop() override { on = false; }
    std::uint64_t fight_ms(std::uint64_t) const override { return 0; }
    c::TickResult tick(c::GameIo&) override { ++ticks; return c::TickResult::working; }
    c::CapabilityStatus status() const override { return {false, accept ? "đang đánh" : "không có đường tới"}; }
};
struct FakeBuilder final : Quiet<g::Builder> {
    bool join_faction(const g::FactionGoal&) override { check(false, "trong chuỗi không được vào phái qua Builder"); return false; }
    int faction() const override { return 0; }
    bool points_pending(const c::GameIo&) const override { return false; }
    std::vector<g::FactionPick> rank(const std::vector<g::FactionPick>& among, const c::GameIo&) const override { auto v = among; std::reverse(v.begin(), v.end()); return v; }
    c::TickResult tick(c::GameIo&) override { return c::TickResult::idle; }
    c::CapabilityStatus status() const override { return {}; }
};
struct Log {
    std::ostringstream text;
    std::streambuf* old;
    Log() : old(std::cout.rdbuf(text.rdbuf())) {}
    ~Log() { std::cout.rdbuf(old); }
    [[nodiscard]] int count(const std::string& what) const {
        int n = 0;
        const auto all = text.str();
        for (std::size_t at = 0; (at = all.find(what, at)) != std::string::npos; ++at) ++n;
        return n;
    }
};
struct Rig {
    MockMover mover;
    FakeHunter hunter;
    FakeBuilder builder;
    std::shared_ptr<Field> field = std::make_shared<Field>();
    ktmcore::session::Receiver receiver;
    s::Schema sch;
    c::SessionIdentity id{"bot", "qa", 17, 2, 3};
    std::optional<c::DojoState> state;
    std::vector<int> sent;
    std::vector<std::string> asks;                              // thân các gói 50155 đã gửi
    std::vector<std::pair<std::string, c::RequestPhase>> closed;
    std::string open;
    std::uint64_t now = 1000000;
    std::string refuse;                                         // khác rỗng: server từ chối mọi yêu cầu
    bool mute = false, here_by_go = false;
    Log log;
    std::unique_ptr<g::Activity> act;

    explicit Rig(std::optional<c::DojoDef> def = script(), int map = kHall) {
        field->def = std::move(def);
        auto schema = s::build_schema({{"scmap_change", "int int int int int int int uint", {}}, {"c2_g_client_revive", "int", {}}});
        check(bool(schema), "schema");
        sch = *schema;
        for (const int id : {1, 5}) {
            c::FactionDef f;
            f.id = id; f.sex_limit = id == 1 ? 0 : 1; f.routes.resize(2); f.routes[0].id = 1; f.routes[1].id = 2;
            field->base.faction_list.push_back(f);
        }
        receiver.context.active = true;
        receiver.world.bind({{1, {I(17)}}, {3, {I(0)}}, {4, {I(0)}}, {5, {I(1)}}, {12, {I(map)}}, {13, {I(100)}}, {14, {I(100)}}, {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}});
        act = a::make_dojo(field, {mover, hunter, builder});
        config();
        act->set_active(true);
    }
    void config(const std::string& extra = "") {
        act->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10,"revive_per_hour":1)" + extra + "}"));
    }
    template<class F> auto with(F&& f) {
        const c::CoreStateView view{id, &receiver.world, now, false, state ? &*state : nullptr};
        const c::WorkerBudget budget{id, 1, 0, 4096, 1, true, true, true};
        const c::StartIntent start = [&](const c::ProtocolRequest& r, const std::string&) { if (!open.empty()) return false; open = r.capability_id; return true; };
        const c::FinishIntent finish = [&](const c::ProtocolOutcome& o, const c::SessionIdentity&, const std::string& receipt, bool) {
            check(!receipt.empty(), "đóng phải có bằng chứng");
            closed.push_back({o.request.capability_id, o.phase}); open.clear(); return true; };
        const c::Send send = [&](int command, std::span<const std::uint8_t> body) {
            sent.push_back(command);
            if (command == a::kDojoCommand) asks.emplace_back(body.begin(), body.end());
            return true; };
        c::GameIo io{view, budget, receiver, sch, now, start, finish, send};
        return f(io);
    }
    ktmcore::state::Entity& role() { return receiver.world.character.role; }
    [[nodiscard]] int count(int command) const { return int(std::count(sent.begin(), sent.end(), command)); }
    void event(int command, const ktmcore::session::WorldEvent& ev = {}) { with([&](c::GameIo& io) { act->observe({command, {}}, ev, io); return 0; }); }
    void feed(int command, const s::Bytes& body) {
        auto ev = receiver.world.receive({command, body}, sch, true, I(now));
        with([&](c::GameIo& io) { act->observe({command, body}, ev, io); return 0; });
    }
    void packet() { event(a::kDojoCommand); }
    c::TickResult tick(int n = 1, std::uint64_t ms = 500) {
        auto r = c::TickResult::idle;
        for (int i = 0; i < n; ++i) { now += ms; r = with([&](c::GameIo& io) { return act->tick(io); }); check(r != c::TickResult::failed, "không dừng hẳn: " + reason()); }
        return r;
    }
    [[nodiscard]] std::string reason() const { return act->status().reason; }
    bool ready() { return with([&](c::GameIo& io) { return act->ready(io); }); }
    bool unfinished() { return with([&](c::GameIo& io) { return act->unfinished(io); }); }

    // ----- Server -----
    [[nodiscard]] const std::vector<c::DojoStep>& steps() const { return field->def->stages[std::size_t(state->stage - 1)].steps; }
    void enter(int stage, int done = 0) {
        if (!state) state.emplace();
        state->stage = stage; state->done = done; state->total = 0; state->title = "chặng thử"; state->refusal.clear();
        for (const auto& x : steps()) state->total += x.count();
        aim();
    }
    void aim() {   // như DojoRun: đứng sai map của bước hiện tại thì next là go
        int n = 0;
        const c::DojoStep* now_step = nullptr;
        for (const auto& x : steps()) { n += x.count(); if (x.count() && state->done < n) { now_step = &x; break; } }
        if (!now_step) now_step = &steps().front();
        state->next = now_step->kind == K::choose ? c::DojoNext::choose : now_step->kind == K::join ? c::DojoNext::join :
                      int(role().number(12)) != now_step->map ? c::DojoNext::go : c::DojoNext::none;
        if (now_step->kind == K::go && state->next == c::DojoNext::none) { enter(state->stage + 1); }
    }
    void push(int map) {
        const auto text = "17:" + std::to_string(map) + ":100:100:0:0";
        feed(162, s::Bytes(text.begin(), text.end()));
        const auto before = count(123);
        (void)tick();
        check(count(123) == before + 1, "trả lời 162 trong một nhịp");
        auto body = s::encode_message(sch, "scmap_change", {{1, {I(17)}}, {2, {I(-1)}}, {3, {I(map)}}, {4, {I(100)}}, {5, {I(100)}}, {6, {I(0)}}, {7, {I(-1)}}, {8, {I(0)}}});
        check(body.has_value(), "mã hóa 123");
        feed(123, *body);
    }
    void reply() {   // một lời đáp cho yêu cầu cuối
        const auto text = asks.back();
        if (mute) return;
        state->refusal = refuse;
        if (!refuse.empty() || text == "0:0:0") { packet(); state->refusal.clear(); return; }
        if (text == "2:0:0") {
            packet();
            push(steps().front().kind == K::go ? steps().front().map : steps().back().map);
            aim(); packet();
            return;
        }
        const int faction = text[2] - '0', route = text[4] - '0';
        if (text[0] == '1') { state->faction = faction; state->route = route; role().set(4, I(faction)); enter(2); packet(); return; }
        check(text[0] == '3', "yêu cầu lạ: " + text);
        state->stage = 0; state->fade = 80; state->next = c::DojoNext::none;
        packet();
    }
    void progress() {
        ++state->done;
        if (state->done >= state->total) enter(state->stage + 1); else aim();
        packet();
    }
    // Chạy tới khi sang chặng stage (0 là bái sư xong).
    void play(int stage, int limit = 400) {
        while (state->stage != stage && limit-- > 0) {
            const auto before = asks.size();
            hunter.on = false;
            const auto moves = mover.goals.size();
            (void)tick();
            if (asks.size() > before) { (void)tick(2); check(asks.size() == before + 1, "chờ trả lời thì không gửi lại"); reply(); continue; }
            if (hunter.on) progress();
            else if (mover.goals.size() > moves) { role().set(13, I(mover.goals.back().at.x)); role().set(14, I(mover.goals.back().at.y)); progress(); }
        }
        check(state->stage == stage, "tới chặng " + std::to_string(stage) + ", đang ở " + std::to_string(state->stage) + "\n" + log.text.str());
    }
};

void as_before() {
    const auto silent = [](Rig& r, const std::string& why) {
        (void)r.tick(40);
        check(r.sent.empty() && r.hunter.goals.empty() && r.mover.goals.empty() && !r.ready() && !r.unfinished() && !r.act->status().busy && r.log.text.str().empty(), why);
    };
    { Rig r; silent(r, "chưa có gói 50155"); }
    { Rig r; r.state.emplace(); r.packet(); silent(r, "stage 0: đã qua chuỗi từ trước"); }
    { Rig r(std::nullopt); r.state.emplace(); r.state->stage = 5; r.state->next = c::DojoNext::go; r.packet(); silent(r, "không có Dojo.xml"); }
}
void whole_chain() {
    Rig r;
    r.enter(1); r.packet();
    check(r.ready() && r.unfinished() && r.log.count("dojo=ENTER stage=1 done=0") == 1, "gói tới thì sẵn sàng");
    r.play(5);
    check(r.asks == std::vector<std::string>{"1:1:2", "2:0:0"}, "chọn bộ đứng đầu của Builder::rank, rồi xin đi; mỗi yêu cầu một lần");
    r.play(0);
    check(r.asks == std::vector<std::string>{"1:1:2", "2:0:0", "2:0:0", "2:0:0", "3:1:2"}, "bái sư đúng phái đã chọn");
    check(r.count(123) == 3 && std::all_of(r.sent.begin(), r.sent.end(), [](int x) { return x == 123 || x == a::kDojoCommand; }), "chỉ gửi yêu cầu và trả lời 162");
    check(std::all_of(r.closed.begin(), r.closed.end(), [](const auto& x) { return x.second == c::RequestPhase::confirmed; }) && r.closed.size() == 8, "mọi ý định đóng được");
    check(r.closed[0].first == "dojo.choose" && r.closed[1].first == "dojo.go" && r.closed[2].first == "dojo.map" && r.closed.back().first == "dojo.join", "tên ý định như contract");
    for (const auto& x : r.hunter.goals) check(x.special && !x.areas.empty(), "giao chỗ đứng, không bỏ vì quá sức");
    check(r.log.count("dojo=DONE fade=80") == 1 && r.log.count("dojo=JOIN faction=1 route=2") == 1, "ghi log bái sư");
    // Sau bái sư server đưa về chỗ cũ: vẫn là việc của dojo.
    check(r.act->status().busy && !r.unfinished(), "chờ server đưa về");
    r.push(kVillage);
    (void)r.tick();
    check(!r.act->status().busy, "về tới nơi thì hết việc");
    { Rig q; q.enter(10); q.state->faction = 1; q.state->route = 1; q.packet(); q.play(0); (void)q.tick(8); check(!q.act->status().busy, "server không đưa đi thì hết reply_ms là thôi chờ"); }
}
void prey() {
    Rig r(script(), kVillage);
    r.enter(5, 1); r.packet(); (void)r.tick();
    check(r.hunter.goals.back().monster == kThief && r.hunter.goals.back().areas.size() == 2 && r.hunter.goals.back().map == kVillage, "vào lại giữa chặng: đánh nốt phần còn lại");
    r.receiver.world.population.monsters[5] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {I(5)}}, {9, {I(10)}}, {11, {I(kArcher)}}});
    (void)r.tick();
    check(r.hunter.goals.back().monster == kArcher, "thấy con nào đánh con đó trước");
    r.receiver.world.population.monsters[5]->set(9, I(0)); (void)r.tick();
    check(r.hunter.goals.back().monster == kThief, "xác không tính");
    check(r.act->focus() && r.act->focus()->target == c::QuestTarget::kill_monster, "đang săn để Sống sót ăn uống");
}
void hint() {   // chưa thấy con nào thì tới chỗ gói chỉ
    Rig r(script(), kVillage);
    r.enter(5); r.state->map = kVillage; r.state->x = 400; r.state->y = 300; r.packet(); (void)r.tick();
    const auto& goals = r.hunter.goals;
    check(goals.back().areas.size() == 1 && goals.back().areas[0].at.x == 400, "tới chỗ gói chỉ trước");
    r.receiver.world.population.monsters[5] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {I(5)}}, {9, {I(10)}}, {11, {I(kThief)}}});
    (void)r.tick(); check(goals.back().areas.size() == 3, "thấy quái thì theo chỗ đứng của chúng");
    r.receiver.world.population.monsters.clear();
    r.role().set(13, I(400)); r.role().set(14, I(300)); (void)r.tick();
    r.role().set(13, I(100)); (void)r.tick();
    check(goals.back().areas.size() == 3, "tới rồi mà không thấy thì tìm khắp nơi, không quay lại");
    r.state->x = 450; r.packet(); (void)r.tick();
    check(goals.back().areas.size() == 1 && goals.back().areas[0].at.x == 450, "gói chỉ chỗ mới thì tới đó");
}
void refused() {
    Rig r;
    r.refuse = "đang gục";
    r.enter(1); r.packet();
    for (int i = 0; i < 100 && r.asks.size() < 7; ++i) { const auto n = r.asks.size(); (void)r.tick(); if (r.asks.size() > n) { r.reply(); const auto at = r.now; (void)r.tick(5); check(r.asks.size() == n + 1 && r.now - at < a::kDojoRetryMs, "chờ kDojoRetryMs rồi mới xin lại"); } }
    check(r.asks == std::vector<std::string>{"1:1:2", "1:1:2", "1:1:2", "1:1:1", "1:1:1", "1:1:1", "1:1:2"}, "đủ kDojoTries lần thì sang bộ kế, hết thì vòng lại");
    check(r.log.count("dojo=REFUSED action=1 text=đang gục") == 7 && r.closed[0].second == c::RequestPhase::rejected, "ghi lý do");
    Rig j;
    j.refuse = "túi đầy";
    j.enter(10); j.state->faction = 1; j.state->route = 2; j.packet();
    for (int i = 0; i < 100 && j.asks.size() < 5; ++i) { const auto n = j.asks.size(); (void)j.tick(); if (j.asks.size() > n) j.reply(); }
    check(j.asks == std::vector<std::string>(5, "3:1:2"), "bái sư bị từ chối: chỉ xin lại đúng phái");
}
void silent_server() {
    Rig r;
    r.mute = true;
    r.enter(1); r.packet();
    (void)r.tick(5);
    check(r.asks.size() == 1, "chờ tới hết reply_ms");
    (void)r.tick(60);
    check(r.asks.size() > 3 && std::all_of(r.asks.begin(), r.asks.end(), [](const auto& x) { return x == "1:1:2"; }) && r.closed[0].second == c::RequestPhase::rejected, "im lặng: đóng, gửi lại, không tính là từ chối bộ này");
}
void falls() {
    Rig r(script(), kVillage);
    r.enter(5); r.packet(); (void)r.tick();
    for (int i = 1; i <= 4; ++i) {   // revive_per_hour là 1
        r.role().set(16, I(0));
        (void)r.tick(3);
        check(r.count(50011) == i - 1, "server chưa mở bảng thì chưa bấm");
        r.event(50010); (void)r.tick(3, 200);
        check(r.count(50011) == i, "đứng dậy lần " + std::to_string(i));
        r.role().set(16, I(100)); r.event(400);
        check(r.open.empty() && r.log.count("dojo=DOWN stage=5 count=" + std::to_string(i)) == 1, "sống lại thì đóng ý định");
        const auto hunts = r.hunter.goals.size();
        (void)r.tick();
        check(r.hunter.goals.size() > hunts, "đánh tiếp");
    }
    r.config(R"(,"revive":false)");
    r.role().set(16, I(0)); r.event(50010); (void)r.tick(10);
    check(r.count(50011) == 4 && r.reason().find("revive") != std::string::npos, "khóa revive tắt: nằm chờ, có lý do");
}
void stuck() {
    Rig r(script(), kVillage);
    r.hunter.accept = false;
    r.enter(5); r.packet();
    (void)r.tick(590);
    check(r.log.count("dojo=STUCK") == 0 && r.reason().find("không có đường tới") != std::string::npos, "chưa tới hạn");
    (void)r.tick(20);
    check(r.log.count("dojo=STUCK stage=5 done=0 map=3 job=kill reason=không có đường tới") == 1 && r.asks == std::vector<std::string>{"0:0:0"}, "kẹt: ghi lý do, hỏi lại trạng thái");
    check(r.reason().find("kẹt") == 0 && r.open.empty(), "lý do lên dashboard");
    (void)r.tick(600);
    check(r.log.count("dojo=STUCK") == 2, "còn kẹt thì báo lại");
    r.hunter.accept = true; (void)r.tick(10); r.progress(); (void)r.tick();
    check(r.reason().find("kẹt") == std::string::npos, "có tiến triển thì hết kẹt");
}
void mismatch() {
    Rig r(script(), kVillage);
    r.enter(5); r.state->total = 9; r.packet();
    (void)r.tick(30);
    check(r.sent.empty() && r.hunter.goals.empty() && r.log.count("dojo=MISMATCH stage=5 total=9") == 1 && r.reason().find("Dojo.xml") != std::string::npos, "khác Dojo.xml: đứng yên, báo một lần");
}
void switched_off() {
    Rig r(script(), kVillage);
    r.enter(5); r.packet(); (void)r.tick(2);
    r.config(R"(,"activity_dojo":false)");
    const auto hunts = r.hunter.goals.size();
    (void)r.tick(30);
    check(!r.ready() && r.unfinished() && r.sent.empty() && r.hunter.goals.size() == hunts && !r.hunter.on, "tắt giữa chuỗi: đứng yên, vẫn giữ lượt");
    check(r.reason() == "đang ở Thiên Võ Đường nhưng hoạt động này đang tắt" && r.log.count("dojo=SKIP") == 1, "lý do đúng chữ của contract");
    r.config();
    (void)r.tick();
    check(r.hunter.goals.size() > hunts, "bật lại thì làm tiếp");
}
void copy_expired() {   // bản đồ riêng hết giờ: server đưa về võ đường
    Rig r(script(), kVillage);
    r.enter(5, 2); r.packet(); (void)r.tick();
    r.push(kHall);
    r.aim(); r.packet();
    check(r.state->next == c::DojoNext::go, "server đòi bấm go");
    r.play(6);
    check(r.asks == std::vector<std::string>{"2:0:0"}, "bấm go rồi đánh nốt");
}
}
int main() { try {
    as_before(); whole_chain(); prey(); hint(); refused(); silent_server(); falls(); stuck(); mismatch(); switched_off(); copy_expired();
    std::cout << "dojo=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& e) { std::cerr << "dojo=FAIL " << e.what() << "\n"; return 1; } }
