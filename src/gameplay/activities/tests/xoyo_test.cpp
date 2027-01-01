// Hoạt động "xoyo" (KiemTheMobile#387, AGENTS.md mục "Tiêu Dao Cốc") với Mover, Hunter, Squad giả: đọc điều kiện đi, lập đội, bấm NPC, trả lời
// từng lần server đưa đi, chọn quái, chết ở khu chờ, trí nhớ. Mã map, quái, lựa chọn chỉ là dữ liệu test.
#include "../contract/xoyo.hpp"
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
constexpr int kLobby = 341, kWait = 304, kNpc = 3238, kActor = 900, kChoice = 7;

struct Valley final : c::GameData {
    Data base;
    std::optional<c::XoyoDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int npc) const override { return base.npcs(npc); }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::XoyoDef> xoyo() const override { return def; }
    std::map<int, std::vector<int>> drops;
    std::vector<int> droppers(int item) const override { const auto it = drops.find(item); return it == drops.end() ? std::vector<int>{} : it->second; }
};
// Map 298 có hai dòng: cùng mã quái thường, khác chỗ đứng, khác trùm. 299, 300 mỗi map một dòng.
std::shared_ptr<Valley> valley() {
    auto d = std::make_shared<Valley>();
    for (int id : {kLobby, kWait, 298, 299, 300}) d->base.add_map(id).team = {true, true, true, true, true, true, true};
    d->base.npc_spots.push_back({kLobby, kNpc, {200, 200}});
    c::XoyoDef x;
    x.min_level = 50; x.rounds_per_day = 2; x.stages = 5;
    x.register_map = kLobby; x.waiting_map = kWait; x.register_npc = kNpc;
    x.selections = {{1, kChoice}, {2, 8}, {3, 9}};
    x.open_hours = {{0, 2}, {12, 24}};
    x.rewards[1] = {1, 1, 1, 1, 2};
    const auto stage = [&](int map, c::Point mobs, int boss) {
        c::XoyoStage s;
        s.map = map; s.difficulty = 1; s.kill_only = true; s.duration_ms = 300000;
        s.foes = {{2009, mobs, 1000, 100, false}, {2009, {mobs.x + 20, mobs.y}, 1000, 100, false}, {boss, mobs, 50000, 0, true}};
        x.maps.push_back(s);
        s.difficulty = 2; s.foes[0].monster = 4000;       // độ trung bình: không bao giờ dùng
        x.maps.push_back(s);
    };
    stage(298, {100, 100}, 3223); stage(298, {500, 500}, 3224); stage(299, {100, 100}, 3225); stage(300, {100, 100}, 3226);
    d->def = x;
    return d;
}
s::Schema schema() {
    auto out = s::build_schema({{"gift", "int int int", {}},
        {"g2_c_lua_npcdialog", "int int text %text *gift bool %text", {}},
        {"c2_g_lua_npcdialog", "int int int gift %text", {}},
        {"scmap_change", "int int int int int int int uint", {}}});
    if (!out) throw std::runtime_error("schema");
    return *out;
}
struct FakeHunter final : g::Hunter {
    std::vector<g::HuntGoal> goals;
    unsigned stops = 0;
    double boss = 550, usual = 9000;
    bool busy = false;
    bool hunt(const g::HuntGoal& x) override { if (busy) return false; goals.push_back(x); return true; }
    void stop() override { ++stops; }
    double boss_rate() const override { return boss; }
    double usual_rate() const override { return usual; }
    std::uint64_t fight_ms(std::uint64_t) const override { return 0; }
    c::TickResult tick(c::GameIo&) override { return c::TickResult::working; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {busy, "hunter"}; }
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
    std::vector<std::string> started;
    int open = 0;                       // ý định chưa đóng
    bool journal = true;
    std::uint64_t now = 900000 + 1000;  // vừa vào giờ hẹn mặc định (phút 15)
    Log log;
    std::shared_ptr<Valley> data;
    std::unique_ptr<g::Activity> xoyo;
    explicit Rig(const std::string& extra = "", I hour = 13, int x = 200, std::shared_ptr<Valley> d = valley()) : data(std::move(d)) {
        receiver.context.active = true;
        receiver.world.bind({{1, {I(17)}}, {4, {I(3)}}, {5, {I(55)}}, {12, {I(kLobby)}}, {13, {I(x)}}, {14, {I(200)}},
                             {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}});
        receiver.world.population.residents[kActor] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {I(kActor)}}, {2, {I(kNpc)}}, {5, {I(200)}}, {6, {I(200)}}});
        make(extra);
        if (hour >= 0) heart(hour);
    }
    void make(const std::string& extra = "") {
        xoyo = a::make_xoyo(data, {mover, hunter, squad});
        config(extra);
        xoyo->set_active(true);
    }
    void config(const std::string& extra) {
        xoyo->set_behavior_config(fixture::behavior(R"({"activity_xoyo":true,"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10)" +
                                                    (extra.empty() ? "" : "," + extra) + "}"));
    }
    template<class F> auto with(F&& f) {
        const c::CoreStateView view{id, &receiver.world, now, false};
        const c::WorkerBudget budget{id, 1, 0, 4096, 1, true, true, true};
        const c::StartIntent start = [&](const c::ProtocolRequest& r, const std::string&) {
            if (!journal || open) return false;     // như kho: mỗi lúc một ý định
            ++open; started.push_back(r.capability_id); return true;
        };
        const c::FinishIntent finish = [&](const c::ProtocolOutcome&, const c::SessionIdentity&, const std::string&, bool) { --open; return true; };
        const c::Send send = [&](int command, std::span<const std::uint8_t> body) {
            sent.push_back(command); bodies.emplace_back(body.begin(), body.end()); return true;
        };
        c::GameIo io{view, budget, receiver, sch, now, start, finish, send};
        return f(io);
    }
    c::TickResult tick(int n = 1, std::uint64_t step = 600) {
        auto r = c::TickResult::idle;
        for (int i = 0; i < n; ++i) { now += step; r = with([&](c::GameIo& io) { return xoyo->tick(io); }); }
        return r;
    }
    bool ready() { return with([&](c::GameIo& io) { return xoyo->ready(io); }); }
    bool meeting() { return with([&](c::GameIo& io) { return xoyo->meeting(io); }); }
    std::string reason() const { return xoyo->status().reason; }
    int count(int command) const { return int(std::count(sent.begin(), sent.end(), command)); }
    void feed(int command, const s::Bytes& body) {
        auto ev = receiver.world.receive({command, body}, sch, true, I(now));
        with([&](c::GameIo& io) { xoyo->observe({command, body}, ev, io); return 0; });
    }
    void event(int command, const ktmcore::session::WorldEvent& ev = {}) {
        with([&](c::GameIo& io) { xoyo->observe({command, {}}, ev, io); return 0; });
    }
    void heart(I hour, I day = 100) {
        const I at = day * kDay + hour * kHour;
        s::Bytes body{0x18};                          // thẻ 3, varint
        for (auto v = std::uint64_t(at); ; v >>= 7) { if (v < 128) { body.push_back(std::uint8_t(v)); break; } body.push_back(std::uint8_t(v | 128)); }
        with([&](c::GameIo& io) { xoyo->observe({23, body}, {}, io); return 0; });
    }
    void dialog(std::vector<I> choices, const std::string& words = "Tiêu Dao Cốc") {
        s::Object options;
        for (auto ch : choices) options.push_back({int(-ch),   // lựa chọn của Lua đi số âm (Lua_NPCDialog.AddSelection)
                                                   {std::string("lựa chọn")}});
        auto body = s::encode_message(sch, "g2_c_lua_npcdialog", {{1, {I(50 + I(sent.size()))}}, {2, {I(kActor)}}, {3, {words}}, {4, {options}}});
        check(body.has_value(), "mã hóa 50005");
        feed(50005, *body);
    }
    // Server đưa đi: 162. Trả lời 123 của bot rồi tới 123 của server, bảng tên ải 50061.
    void push(int map, int x = 100, int y = 100) {
        const auto text = "17:" + std::to_string(map) + ":" + std::to_string(x) + ":" + std::to_string(y) + ":0:0";
        feed(162, s::Bytes(text.begin(), text.end()));
    }
    void land(int map, int x = 100, int y = 100, I code = -1) {
        auto body = s::encode_message(sch, "scmap_change", {{1, {I(17)}}, {2, {I(-1)}}, {3, {I(map)}}, {4, {I(x)}}, {5, {I(y)}}, {6, {I(0)}}, {7, {code}}, {8, {I(0)}}});
        check(body.has_value(), "mã hóa 123");
        feed(123, *body);
    }
    void board(int n) {
        ktmcore::session::WorldEvent ev;
        ev.activity.board = s::Object{{1, {std::string("Tiêu Dao Cốc (Dễ) - ải ") + std::to_string(n)}}, {2, {std::string("TIME|30")}}};
        event(50061, ev);
    }
    // Vào ải n ở map đó: đúng một gói 123.
    void enter_stage(int n, int map) {
        const auto before = count(123);
        push(map);
        (void)tick();
        check(count(123) == before + 1, "ải " + std::to_string(n) + ": trả lời 162 trong một nhịp");
        (void)tick(3, 200);
        check(count(123) == before + 1, "không trả lời hai lần");
        land(map);
        board(n);
        check(open == 0, "ý định đổi map đã đóng");
    }
    void monster(I actor, int code, int x, int y, I hp = 100, I kind = 0) {
        receiver.world.population.monsters[actor] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {actor}}, {6, {I(x)}}, {7, {I(y)}}, {9, {hp}}, {11, {I(code)}}, {17, {kind}}});
    }
    void hit(I source, I target, I hp) {
        ktmcore::session::WorldEvent ev;
        ev.combat.hits.push_back({{source, target, 4, 50, hp}, target == 17, false, target != 17, 300, 300});
        event(45014, ev);
    }
    void clear() { receiver.world.population.monsters.clear(); }
    // Hạ trùm: đòn cuối trong 45014 rồi xác biến mất ngay.
    void kill_boss(int code) {
        monster(700, code, 110, 110, 40, 3);
        event(400);
        hit(18, 700, 0);
        clear();
    }
    void set(int tag, I value) { receiver.world.character.role.set(tag, value); }
    void team(int n, bool leader, int level = 55, int map = kLobby) {
        seat(n, leader, level, map);
        receiver.world.team.bind(5, leader ? 17 : 18);
    }
    void seat(int n, bool leader, int level = 55, int map = kLobby) {
        squad.seen = {true, leader, true, {}};
        for (int i = 0; i < n; ++i) squad.seen.members.push_back({17 + i, level, map, {200, 200}, 100, 100});
    }
    I last_choice() {
        auto row = s::decode_message(sch, "c2_g_lua_npcdialog", bodies.back());
        check(row.has_value(), "giải mã trả lời hội thoại");
        for (auto& [k, v] : *row) if (k == 3) if (auto n = std::get_if<I>(&v.data)) return *n;
        return 0;
    }
    // Tick tới khi gửi thêm một gói.
    bool asked(int n = 12) {
        const auto before = sent.size();
        for (int i = 0; i < n && sent.size() == before; ++i) (void)tick();
        return sent.size() > before;
    }
    // Đội đủ rồi đội trưởng bấm tới lúc NPC mở hội thoại.
    void ask(int people = 6) {
        (void)tick(2);
        team(people, true);
        check(asked() && sent.back() == 50004, "đội trưởng bấm NPC");
    }
    void go(int people = 6) {
        ask(people);
        dialog({kChoice, 8, 9});
        (void)tick(3);
        check(sent.back() == 50006 && last_choice() == -kChoice, "chọn độ dễ");
    }
};

// Món cho Thương Hội (KiemTheMobile#388): quái độ dễ, ải qua được; ngoài giờ mở vẫn tính là còn; hết lượt hoặc yếu thì không.
void gives() {
    auto d = valley(); d->drops = {{650, {3223}}, {649, {4000}}};
    const auto asks = [&](Rig& r, int item) { return r.with([&](c::GameIo& io) { return r.xoyo->gives(item, io); }); };
    { Rig r("", 13, 200, d); check(asks(r, 650) == "Tiêu Dao Cốc" && asks(r, 649).empty() && asks(r, 1).empty(), "chỉ quái độ dễ"); r.hunter.boss = 0; }
    { Rig r("", 5, 200, d); check(!r.ready() && !asks(r, 650).empty(), "chưa tới giờ mở"); }
    { Rig r("", -1, 200, d); r.hunter.boss = 5; r.heart(13); check(asks(r, 650).empty(), "yếu quá thì không trông vào đây"); }
}
void conditions() {
    { Rig r; check(r.ready() && r.meeting() && r.reason().find("chưa") == std::string::npos, "đủ điều kiện, đang giờ hẹn: đi"); }
    { Rig r("", -1); check(!r.ready(), "chưa có giờ máy chủ: không đi"); r.event(400); check(r.reason() == "chờ giờ máy chủ", "nói rõ"); }
    { Rig r("", 5); check(!r.ready() && r.reason() == "ngoài giờ báo danh" && r.log.has("xoyo=SKIP reason=ngoài giờ báo danh"), "giờ đóng"); }
    {   // Tắt hoạt động: không phải "có hẹn", nếu không cả bộ não giữ tiền và nhường việc trong giờ hẹn của việc không làm.
        const auto off = [](Rig& r) { r.xoyo->set_behavior_config(fixture::behavior(R"({"activity_xoyo":false,"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10})")); };
        Rig r; off(r); check(!r.meeting(), "đang giờ hẹn mà activity_xoyo tắt: không có hẹn");
        Rig in; in.enter_stage(1, 299); off(in); check(in.meeting(), "tắt giữa lượt: vẫn chơi nốt");
    }
    { Rig r; r.now += 600000; r.event(400); check(!r.ready() && !r.meeting() && r.reason() == "chờ giờ hẹn", "hết giờ hẹn"); }
    { Rig r; r.set(5, 49); check(!r.ready(), "thiếu cấp"); }
    { Rig r; r.receiver.world.team.bind(9, 40); check(!r.ready(), "đang ở đội khác"); r.squad.seen.in_team = true; check(r.ready(), "đội do mình lập thì được"); }
    { Rig r("", -1); r.hunter.boss = 0; r.heart(13); check(!r.ready() && r.reason() == "chưa đo được sức đánh trùm", "không lấy số lúc train thay vào"); }
    { Rig r("", -1); r.hunter.boss = 5; r.heart(13); check(!r.ready() && r.reason().starts_with("đủ 6 người như mình"), "yếu quá"); }
    {
        auto d = valley(); d->def.reset();
        Rig r("", 13, 200, d);
        (void)r.tick(5);
        check(!r.ready() && r.sent.empty() && r.squad.goals.empty(), "server không có Tiêu Dao Cốc");
        auto shut = valley(); shut->def->open_hours.clear();
        Rig k("", 13, 200, shut);
        check(!k.ready(), "không đọc được giờ mở");
    }
}
void walking_and_gathering() {
    Rig r("", 13, 500);
    (void)r.tick(2);
    check(!r.mover.goals.empty() && r.mover.goals[0].map == kLobby && r.mover.goals[0].at.x == 200 && r.squad.goals.empty(), "đi tới NPC trước, chưa gom");
    r.set(13, 200);
    (void)r.tick(2);
    check(!r.squad.goals.empty() && r.squad.goals.back().why == "xoyo" && r.squad.goals.back().need == 2 && r.squad.goals.back().map == kLobby &&
              r.squad.goals.back().min_level == 50 && r.squad.goals.back().until_ms == 1500000 && r.squad.goals.back().title == "Tiêu Dao Cốc" &&
              r.squad.goals.back().leave_server_ms > 0, "gom đội ở chỗ NPC tới hết giờ hẹn");
    check(r.log.has("xoyo=SEEK percent=100"), "log SEEK");
    r.now = 1500000;
    (void)r.tick(2);
    check(r.log.has("xoyo=DISBAND reason=not-enough-people") && !r.ready() && r.squad.leaves == 1, "hết giờ không đủ người: thôi");
}
void entering() {
    {
        Rig r;
        r.go();
        check(r.count(50006) == 1 && r.count(50004) == 1 && r.xoyo->memory().starts_with("1 100 1 0"), "một lần bấm; lượt ghi trước khi biết kết quả");
        r.enter_stage(1, 299);
        check(r.log.has("xoyo=ENTER round=1 size=6") && r.log.has("xoyo=STAGE n=1 map=299"), "vào ải 1, lượt không đếm hai lần");
        check(r.started == std::vector<std::string>({"xoyo.talk", "xoyo.enter", "xoyo.map"}), "ba loại ý định");
    }
    {   // Thành viên không bấm gì, đếm lượt khi được đưa vào.
        Rig r;
        (void)r.tick(2); r.team(6, false); (void)r.tick(30);
        check(r.sent.empty() && r.reason() == "chờ đội trưởng báo danh", "thành viên chờ");
        r.enter_stage(1, 299);
        check(r.xoyo->memory().starts_with("1 100 1 0"), "thành viên đếm lượt");
    }
    {   // NPC từ chối: trừ lại lượt, bỏ giờ hẹn; hai lần thì thôi tới mai.
        Rig r;
        r.go();
        r.dialog({}, "Đội có người chưa đủ cấp");
        (void)r.tick();
        check(r.log.has("xoyo=REFUSED text=Đội có người chưa đủ cấp") && r.xoyo->memory().starts_with("1 100 0 0 1") && !r.ready() && r.squad.leaves == 1 && r.open == 0, "từ chối");
        r.receiver.world.team.bind(-1, -1);
        r.now += kHour;
        check(r.ready(), "giờ hẹn sau thử lại");
        r.go();
        (void)r.tick(8);                         // lần này NPC im lặng
        r.receiver.world.team.bind(-1, -1);
        r.now += kHour; r.event(400);
        check(!r.ready() && r.reason() == "NPC báo danh đã từ chối 2 lần hôm nay" && r.count(50006) == 2, "hai lần thì thôi");
        r.heart(13, 101);
        check(r.ready(), "sang ngày thì thử lại");
    }
    {   // Menu không có độ dễ.
        Rig r;
        r.ask(); r.dialog({8, 9}); (void)r.tick(3);
        check(r.count(50006) == 0 && r.log.has("xoyo=REFUSED"), "không bao giờ chọn độ khác");
    }
    {   // Vừa có người đổi thì chờ reply_ms; người chưa tới phòng thì chờ.
        Rig r;
        (void)r.tick(2); r.team(6, true); (void)r.tick(3);
        r.team(5, true); (void)r.tick(4);
        check(r.sent.empty(), "đội vừa đổi người");
        r.team(5, true); r.squad.seen.members[3].map = 1; (void)r.tick(10);
        check(r.sent.empty() && r.reason() == "chờ đồng đội tới phòng báo danh", "thiếu người thì chưa bấm");
    }
}
void hand_over_circle() {
    Rig r;
    (void)r.tick(2);
    r.hunter.boss = 80;                           // 6 người như mình thì đủ, 2 người thì không
    r.team(2, true);
    (void)r.tick(3);
    check(r.squad.promoted == std::vector<I>{18} && r.log.has("xoyo=HANDOVER to=18"), "nhường người ID kế tiếp, một lần");
    r.team(2, false); (void)r.tick(3);
    check(r.squad.leaves == 0, "người khác đang quyết");
    r.team(2, true); (void)r.tick(3);
    check(r.squad.leaves == 1 && r.log.has("nobody-leads") && r.sent.empty(), "vòng về mình: tan, chưa từng bấm");
    Rig k;
    (void)k.tick(2); k.hunter.boss = 80; k.team(2, true);
    k.squad.seen.members[1].role = 5;
    (void)k.tick(3);
    check(k.squad.promoted == std::vector<I>{5}, "hết ID lớn hơn thì về nhỏ nhất");
}
void five_moves() {
    Rig r;
    r.go();
    const int maps[] = {298, 299, 298, 298, 300};
    for (int i = 0; i < 5; ++i) {
        r.enter_stage(i + 1, maps[i]);
        check(r.log.has("xoyo=STAGE n=" + std::to_string(i + 1) + " map=" + std::to_string(maps[i])), "log ải");
        r.clear();
        const auto before = r.hunter.goals.size();
        r.monster(100 + i, 2009, 110, 110);
        r.event(400); (void)r.tick(2);
        check(r.hunter.goals.size() > before && r.hunter.goals.back().map == maps[i] && r.hunter.goals.back().monster == 2009, "đánh quái thường");
        check(r.hunter.goals.back().areas.size() == 3 && r.hunter.goals.back().special && r.hunter.goals.back().actor == 0, "bãi của ải");
    }
    check(r.count(123) == 5, "năm lần đưa đi, năm gói 123");
    r.push(kLobby); (void)r.tick(); r.land(kLobby, 200, 200);
    check(r.log.has("xoyo=END passed=0 round=1") && r.log.has("xoyo=LOSE size=6") && r.squad.leaves == 1 && !r.xoyo->status().busy, "hết lượt thì rời đội");
}
void targets() {
    Rig r;
    r.go(); r.enter_stage(1, 298);
    (void)r.tick();
    check(r.hunter.goals.back().monster == 2009 && r.hunter.goals.back().areas.size() == 3, "chưa thấy con nào: đi xem chỗ đứng");
    r.monster(50, 2009, 505, 505); r.monster(51, 3224, 500, 500, 100, 3); r.monster(52, 7777, 101, 101);
    r.event(400); (void)r.tick();
    check(r.hunter.goals.back().monster == 2009 && r.hunter.goals.back().areas[0].at.x == 500, "hai dòng cùng map: chọn dòng khớp chỗ đứng");
    r.clear(); r.monster(51, 3224, 500, 500, 100, 3);
    r.event(400); (void)r.tick();
    check(r.hunter.goals.back().monster == 3224, "hết quái thường mới tới trùm");
    // Thành viên: con đội trưởng đang đánh, kể cả khi con khác gần hơn.
    Rig m;
    (void)m.tick(2); m.team(6, false); (void)m.tick(2); m.enter_stage(1, 299);
    m.seat(6, false, 55, 299); m.squad.seen.members[5].hp = 0;
    m.monster(60, 2009, 101, 101); m.monster(61, 3225, 400, 400, 100, 3);
    m.receiver.world.team.bind(5, 18);
    m.hit(18, 61, 90); (void)m.tick();
    check(m.hunter.goals.back().actor == 61 && m.hunter.goals.back().monster == 3225 && m.hunter.goals.back().party == 5, "đánh theo đội trưởng, chỉ đếm người còn sống");
    (void)m.tick(20);
    check(m.hunter.goals.back().actor == 0 && m.hunter.goals.back().monster == 2009, "lâu không thấy đội trưởng đánh: con gần nhất");
    check(m.xoyo->focus() && m.xoyo->focus()->target == c::QuestTarget::kill_monster, "Sống sót biết là đang săn");
}
void dying() {
    Rig r;
    r.go(); r.enter_stage(1, 299);
    r.kill_boss(3225);
    check(r.log.has("xoyo=PASS n=1 today=1"), "trùm cuối chết là qua ải");
    r.kill_boss(3225);
    check(!r.log.has("today=2"), "một ải chỉ đếm một lần");
    r.enter_stage(2, 300);
    r.monster(70, 2009, 110, 110); (void)r.tick(2);
    r.set(16, 0); r.event(400);
    check(r.log.has("xoyo=DOWN n=2"), "log ngã");
    r.kill_boss(3226);
    check(!r.log.has("xoyo=PASS n=2"), "mình đã ngã thì ải đó không tính");
    r.set(16, 100);
    r.push(kWait); (void)r.tick(); r.land(kWait);
    const auto goals = r.hunter.goals.size(), walks = r.mover.goals.size();
    const auto sent = r.sent.size();
    for (int i = 0; i < 700; ++i) check(r.tick(1, 1000) == c::TickResult::idle, "đứng yên ở khu chờ");
    check(r.hunter.goals.size() == goals && r.mover.goals.size() == walks && r.sent.size() == sent && r.squad.leaves == 0, "không đi, không đánh, không rời đội");
    check(r.reason() == "chờ ở khu chờ, ải 2" && r.xoyo->status().busy && r.ready(), "vẫn trong lượt");
    r.enter_stage(3, 299); r.monster(71, 2009, 110, 110); (void)r.tick();
    check(r.hunter.goals.size() > goals && r.log.has("xoyo=STAGE n=3 map=299"), "vào ải 3 đánh tiếp");
    r.enter_stage(4, 300); r.enter_stage(5, 299);
    r.set(16, 0); r.event(400); r.set(16, 100);
    r.push(kLobby); (void)r.tick(); r.land(kLobby, 200, 200);
    check(r.log.has("xoyo=END passed=1 round=1") && !r.log.has("xoyo=LOSE") && !r.xoyo->status().busy, "chết ải cuối: hết lượt; qua một ải không phải thua cả lượt");
}
void losing() {
    Rig r;
    r.go();
    for (int n = 1; n <= 5; ++n) r.enter_stage(n, 299);
    r.push(kLobby); (void)r.tick(); r.land(kLobby, 200, 200);
    const auto saved = r.xoyo->memory();
    // Khởi động lại, sang ngày: đội như cũ không vào, thêm người mới mạnh hơn thì vào.
    const auto again = [&](int level, double rate, const std::string& extra = "") {
        auto k = std::make_unique<Rig>("", -1);
        k->hunter.boss = rate;
        k->config(extra);
        check(k->with([&](c::GameIo& io) { return k->xoyo->recall(saved, io); }), "đọc lại trí nhớ");
        k->heart(13, 101);
        (void)k->tick(2);
        k->team(6, true, level);
        (void)k->asked();
        return k;
    };
    check(again(55, 550)->sent.empty(), "đội đã thua: không vào lại dù sang ngày");
    check(again(55, 700)->count(50004) == 1, "mạnh hơn 20 %: vào");
    check(again(55, 550, R"("xoyo_min_pass_percent":40)")->count(50004) == 1, "đổi khóa xoyo_*: quên trận thua");
    // Qua ít nhất một ải thì quên.
    auto k = again(55, 700);
    k->dialog({kChoice}); (void)k->tick(3); k->enter_stage(1, 299); k->kill_boss(3225);
    k->push(kLobby); (void)k->tick(); k->land(kLobby, 200, 200);
    check(k->xoyo->memory().find(" 0 .") != std::string::npos, "đã qua một ải: quên trận thua");
    for (const auto& bad : {std::string(), std::string("2 1 1 1"), saved.substr(0, saved.size() / 2), saved + " 9"}) {
        Rig x("", -1);
        const auto before = x.xoyo->memory();
        check(!x.with([&](c::GameIo& io) { return x.xoyo->recall(bad, io); }) && x.xoyo->memory() == before, "trí nhớ hỏng: bỏ, không đổi gì");
    }
}
void rounds() {
    const auto after = [](const std::string& memory, const std::string& extra = "") {
        auto r = std::make_unique<Rig>("", -1);
        r->config(extra);
        check(r->with([&](c::GameIo& io) { return r->xoyo->recall(memory, io); }), "đọc trí nhớ");
        r->heart(13);
        return r->ready();
    };
    check(after("1 100 1 4 0 550 0 ."), "mới qua 4 ải: còn thưởng");
    check(!after("1 100 1 5 0 550 0 ."), "qua 5 ải: lượt hai không còn thưởng");
    check(after("1 100 1 5 0 550 0 .", R"("xoyo_second_round":"always")"), "always");
    check(!after("1 100 2 0 0 550 0 .", R"("xoyo_second_round":"always")"), "hết lượt");
    check(after("1 99 2 9 2 550 0 ."), "sang ngày");
    Rig r("", -1); r.hunter.boss = 0;
    check(r.with([&](c::GameIo& io) { return r.xoyo->recall("1 100 0 0 0 550 0 .", io); }), "đọc");
    r.heart(13);
    check(r.ready(), "chưa có số đo mới thì dùng số đã nhớ");
}
void odd_moves() {
    {   // Tắt giữa lượt: chơi hết.
        Rig r; r.go(); r.enter_stage(1, 299);
        r.xoyo->set_active(false);
        r.monster(80, 2009, 110, 110); r.event(400); (void)r.tick();
        check(!r.hunter.goals.empty() && r.xoyo->status().busy && r.squad.leaves == 0, "tắt giữa lượt vẫn đánh");
        r.enter_stage(2, 300);
        r.push(kLobby); (void)r.tick(); r.land(kLobby, 200, 200);
        check(!r.xoyo->status().busy && r.squad.leaves == 1, "hết lượt mới thôi");
    }
    {   // Tắt lúc đang lập đội: rời đội.
        Rig r; (void)r.tick(2); r.team(3, true); r.xoyo->set_active(false);
        check(r.xoyo->status().busy, "còn phải rời đội");
        (void)r.tick(2);
        check(r.squad.leaves == 1 && !r.xoyo->status().busy, "rời đội rồi thôi");
    }
    {   // Đòn đánh còn treo trong nhật ký lúc 162 tới: vẫn trả lời ngay, và không chờ mãi.
        Rig r; r.go(); r.enter_stage(1, 299);
        r.monster(79, 2009, 110, 110); r.event(400); (void)r.tick();
        r.journal = false; r.push(300); (void)r.tick();
        check(r.count(123) == 2 && r.hunter.stops > 0, "nhật ký bận vẫn trả lời");
        (void)r.tick(8);
        r.journal = true; r.land(300); r.monster(81, 2009, 110, 110); r.event(400); (void)r.tick();
        check(r.hunter.goals.back().map == 300 && r.open == 0, "vẫn nhận ra ải mới");
    }
    {   // 123 không tới: đóng ý định, trả lời 162 kế tiếp.
        Rig r; r.go(); r.enter_stage(1, 299);
        r.push(300); (void)r.tick();
        check(r.open == 1, "đang chờ");
        (void)r.tick(8);
        check(r.open == 0 && r.log.has("xoyo=MAP-SILENT to=300"), "hết giờ thì đóng ý định");
    }
    {   // Mất kết nối: đóng ý định, thôi lượt, lượt đã dùng.
        Rig r; r.go(); r.enter_stage(1, 299);
        r.push(300); (void)r.tick();
        r.with([&](c::GameIo& io) { r.xoyo->interrupted(io.finish); return 0; });
        check(r.open == 0 && !r.xoyo->status().busy && r.xoyo->memory().starts_with("1 100 1 "), "mất kết nối");
    }
    {   // Ngoài lượt, 162 tới chỗ thường là của Mover hay hồi sinh.
        Rig r; r.push(6); (void)r.tick(3);
        check(r.count(123) == 0 && !r.xoyo->status().busy, "không trả lời thay việc khác");
    }
    {   // Dựng lại giữa lượt (người vừa trả nhân vật): chơi nốt, không đếm thêm lượt.
        Rig r; r.set(12, 299); r.monster(90, 2009, 110, 110); r.event(400); (void)r.tick();
        check(!r.hunter.goals.empty() && r.xoyo->status().busy && r.xoyo->memory().starts_with("1 100 0 "), "chơi nốt lượt");
    }
}
} // namespace

int main() {
    std::ostringstream quiet;
    std::vector<std::pair<const char*, void (*)()>> cases{{"gives", gives}, {"conditions", conditions}, {"walking_and_gathering", walking_and_gathering},
        {"entering", entering}, {"hand_over_circle", hand_over_circle}, {"five_moves", five_moves}, {"targets", targets}, {"dying", dying},
        {"losing", losing}, {"rounds", rounds}, {"odd_moves", odd_moves}};
    int bad = 0;
    for (const auto& [name, run] : cases)
        try { run(); } catch (const std::exception& e) { ++bad; std::cerr << "FAIL " << name << ": " << e.what() << "\n"; }
    std::cout << "gameplay xoyo: " << (bad ? "FAIL" : "PASS") << " checks=" << checks << "\n";
    return bad ? 1 : 0;
}
