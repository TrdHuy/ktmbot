// Hoạt động "help" (KiemTheMobile#468, AGENTS.md mục "Đi giúp người khác") với Mover, Hunter, Squad, HelpDesk giả: nhận lời, tới, vào đội, đánh đúng con, rời; các luật
// chống lợi dụng; trí nhớ. Mã map, mã quái, tên người chỉ là dữ liệu test.
#include "../contract/help.hpp"
#include "../../../../libs/gametypes/src/contract/activity.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;
namespace a = ktmbot::gameplay::activities;
namespace {
constexpr int kHome = 8, kField = 86, kMob = 100, kBoss = 2966;
constexpr I kAsker = 77, kClock = 739000LL * 86400000;

template<class Base> struct Quiet : Base {
    c::TickResult tick(c::GameIo&) override { return c::TickResult::idle; }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
};
struct FakeHunter final : Quiet<g::Hunter> {
    std::vector<g::HuntGoal> goals;
    bool accept = true;
    int stops = 0;
    bool hunt(const g::HuntGoal& x) override { if (accept) goals.push_back(x); return accept; }
    void stop() override { ++stops; }
    std::uint64_t fight_ms(std::uint64_t) const override { return 0; }
    c::TickResult tick(c::GameIo&) override { return c::TickResult::working; }
    c::CapabilityStatus status() const override { return {false, "không có bãi"}; }
};
struct FakeSquad final : Quiet<g::Squad> {
    std::vector<g::SquadGoal> goals;
    g::SquadView team;
    int left = 0;
    std::vector<I> promoted;
    bool gather(const g::SquadGoal& x) override { goals.push_back(x); return true; }
    g::SquadView view(const c::GameIo&) const override { return team; }
    void leave() override { ++left; team = {}; }
    bool promote(I role) override { promoted.push_back(role); team.leader = false; return true; }
    c::CapabilityStatus status() const override { return {}; }
};
struct FakeDesk final : Quiet<g::HelpDesk> {
    std::vector<g::HelpCall> open;
    Answer next = Answer::said;
    std::vector<std::pair<std::string, int>> answers;
    bool ask(const g::HelpAsk&) override { return false; }
    void stop_asking() override {}
    int coming() const override { return 0; }
    std::vector<g::HelpCall> calls(const c::GameIo&) const override { return open; }
    Answer answer(const std::string& who, int hops, const c::GameIo&) override {
        answers.push_back({who, hops});
        if (next == Answer::said && hops >= 0) std::erase_if(open, [&](const auto& c) { return c.who == who; });   // như bản thật: nhận lời xong thì không còn là lời đang mở
        return next;
    }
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
    World w;
    MockMover mover;
    FakeHunter hunter;
    FakeSquad squad;
    FakeDesk desk;
    std::shared_ptr<Data> data = std::make_shared<Data>();
    std::map<int, int> hops{{kField, 2}};
    std::unique_ptr<g::Activity> act;
    Log log;
    explicit Rig(const std::string& patch = "{}", bool clock = true) {
        for (const int id : {kHome, kField}) data->add_map(id).team = {true, true, true, true, true, true, true};
        data->monsters = {{kField, kMob, 60, "quái", true, {{{300, 300}, 0, 9}}, 500}, {kField, kBoss, 62, "trùm", false, {{{300, 300}, 0, 1}}, 9000}};
        w.schema = s::Schema{{"sprite_chat", {{"text", "text", "text", "int"}, {}}}};
        w.now = 1000000;
        w.bind(kHome, 100, 100, {}, 60, 3);
        w.receiver.world.character.role.fields.push_back({2, {std::string("Bot")}});
        make(patch);
        if (clock) heart(0);
    }
    void make(const std::string& patch = "{}") {
        act = a::make_help(data, {mover, hunter, squad, desk, [this](const c::GameIo& io, int map) -> std::optional<int> {
            if (io.view.server_state->character.role.number(12) == map) return 0;
            const auto it = hops.find(map);
            return it == hops.end() ? std::nullopt : std::optional(it->second);
        }});
        config(patch);
        act->set_active(true);
    }
    void config(const std::string& patch) { act->set_behavior_config(fixture::behavior(patch)); }
    void heart(I later) {
        const s::Schema one{{"heart", {{"int", "int", "long", "long"}, {}}}};
        const auto body = s::encode_message(one, "heart", {{1, {I(17)}}, {2, {I(1)}}, {3, {kClock + later}}, {4, {I(0)}}});
        check(bool(body), "nhịp tim");
        w.with([&](c::GameIo& io) { act->observe({23, *body}, {}, io); return 0; });
    }
    void call(const std::string& who = "TieuLong", std::optional<g::HelpPlace> at = g::HelpPlace{kField, {200, 200}}) { desk.open = {{who, 8, at, 0, 0, w.now}}; }
    bool ready() { return w.with([&](c::GameIo& io) { return act->ready(io); }); }
    bool away() { return w.with([&](c::GameIo& io) { return act->unfinished(io); }); }
    void tick(int n = 1, std::uint64_t step = 600) { for (; n > 0; --n) check(w.tick(*act, step) != c::TickResult::failed, "không làm bot dừng"); }
    void stand(int map, int x, int y) { auto& r = w.receiver.world.character.role; r.set(12, I(map)); r.set(13, I(x)); r.set(14, I(y)); }
    void see(const std::string& name = "TieuLong", int x = 200, int y = 200) {
        w.receiver.world.character.peers[kAsker] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {kAsker}}, {2, {name}}, {5, {I(60)}}, {12, {I(kField)}}, {13, {I(x)}}, {14, {I(y)}}, {34, {I(-1)}}, {35, {I(-1)}}});
    }
    void mob(I actor, int code, I hp, I max, int x = 300, int y = 200, I level = 60, I camp = 5) {
        w.receiver.world.population.monsters[actor] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {actor}}, {5, {level}}, {6, {I(x)}}, {7, {I(y)}}, {9, {hp}}, {10, {max}}, {11, {I(code)}}, {12, {camp}}, {17, {I(0)}}});
    }
    void enroll(bool leader = false) {
        squad.team = {true, leader, false, {{17, 60, kField, {200, 200}, 100, 100}, {kAsker, 60, kField, {200, 200}, 100, 100}}};
        w.receiver.world.character.peers.at(kAsker)->set(34, I(5));
    }
    // Tới lúc đã chung đội.
    void join() {
        call(); tick(); check(away(), "đã nhận lời, lên đường");
        desk.open.clear(); stand(kField, 200, 200); see(); tick(2); enroll(); tick();
        check(log.has("help=JOIN who=TieuLong"), "vào đội");
    }
    std::string chat() const {
        for (const auto& f : w.frames) if (f.command == 159) {
            const auto row = s::decode_message(w.schema, "sprite_chat", f.body);
            return row ? ktmcore::state::Entity(*row).text(3) + "#" + std::to_string(ktmcore::state::Entity(*row).number(4)) : "hỏng";
        }
        return {};
    }
};

void trip() {
    Rig r;
    check(!r.ready() && !r.away() && !r.act->status().busy, "không ai nhờ thì không làm gì");
    r.call(); check(r.ready(), "có người nhờ, đi được");
    r.desk.next = g::HelpDesk::Answer::waiting; r.tick();
    check(r.desk.answers.back() == std::pair<std::string, int>{"TieuLong", 2} && !r.away() && !r.act->status().busy && r.mover.goals.empty(), "chưa tới lượt: vẫn làm việc của mình");
    r.desk.next = g::HelpDesk::Answer::said; r.tick();
    check(r.away() && r.log.has("help=GO who=TieuLong map=86 hops=2"), "nói rồi mới đi");
    r.tick(); check(r.mover.goals.back().map == kField && r.mover.goals.back().at.x == 200, "đi tới chỗ người nhờ");
    r.stand(kField, 200, 200); r.tick(); check(r.log.has("help=ARRIVE who=TieuLong seen=0"), "tới nơi"); r.tick();
    check(r.squad.goals.empty(), "chưa thấy người đó thì chưa gom đội");
    r.see(); r.mob(1, kMob, 400, 500); r.tick();
    check(!r.squad.goals.empty() && r.squad.goals.back().only == kAsker && r.squad.goals.back().map == kField && r.hunter.goals.empty(), "chỉ vào đội với người đó; chưa chung đội thì chưa đánh");
    r.enroll(); r.mob(2, kBoss, 8000, 9000, 350, 200, 62); r.mob(3, kBoss, 1, 99999, 250, 200, 90); r.mob(4, kBoss, 1, 99999, 250, 200, 60, 1); r.tick();
    check(!r.hunter.goals.empty() && r.hunter.goals.back().actor == 2 && r.hunter.goals.back().special && r.hunter.goals.back().party == 2, "đánh con to đang bị đánh; bỏ con quá cấp và con cùng phe");
    r.w.receiver.world.population.monsters.clear(); r.tick(); r.tick(20, 2000); check(r.away(), "vừa hết quái thì còn ở lại");
    r.tick(15, 2000); check(!r.away() && r.squad.left == 1 && r.log.has("reason=done"), "một phút không có gì đánh: xong việc");
    check(r.chat() == "Mình đi nhé, cần thì gọi lại.#4" && r.log.has("kills=1"), "chào ở kênh đội rồi rời: " + r.chat());
}
void where() {
    Rig r; r.call("TieuLong", std::nullopt); r.tick();
    check(r.desk.answers.back() == std::pair<std::string, int>{"TieuLong", -1} && !r.away(), "chưa biết chỗ: nhận lời và hỏi, chưa đi");
    r.desk.open.push_back({"Khac", 8, g::HelpPlace{kField, {1, 1}}, 0, 0, r.w.now}); r.tick();
    check(r.desk.answers.back().first == "TieuLong", "đang chờ vị trí của một người thì không nhận thêm ai");
    r.desk.open = {{"TieuLong", 8, g::HelpPlace{kField, {200, 200}}, 0, 0, r.w.now}}; r.tick(); check(r.away(), "có vị trí thì đi");
    Rig n; n.hops[kHome] = 0; n.desk.next = g::HelpDesk::Answer::waiting;
    n.desk.open = {{"Xa", 8, g::HelpPlace{kField, {1, 1}}, 0, 0, 1}, {"Mu", 8, {}, 0, 0, 0}, {"Gan", 8, g::HelpPlace{kHome, {1, 1}}, 0, 0, 5}}; n.tick();
    check(n.desk.answers.back().first == "Gan", "nhiều lời thì lời gần nhất trước");
}
void refuse() {
    const auto silent = [](Rig& r, const std::string& verdict, const std::string& why) {
        r.call(); check(!r.ready(), why + ": không sẵn sàng"); r.tick(3);
        check(r.desk.answers.empty() && !r.away() && r.log.has("verdict=" + verdict), why + ": im lặng, ghi lý do " + verdict);
    };
    { Rig r; r.act->set_active(false); silent(r, "busy", "đang làm nhiệm vụ"); }
    { Rig r("{}", false); silent(r, "busy", "chưa biết giờ máy chủ"); }
    { Rig r; r.w.receiver.world.character.role.set(16, I(0)); silent(r, "busy", "đã ngã"); }
    { Rig r; g::PowerState p; p.lacking = true; r.act->set_power(p); silent(r, "busy", "thiếu bình"); }
    { Rig r; r.hops.clear(); silent(r, "bad-map", "không có đường"); }
    { Rig r; r.hops[kField] = 9; silent(r, "far", "xa quá"); }
    { Rig r; r.w.receiver.world.character.role.set(5, I(20)); silent(r, "too-strong", "quái của map quá sức"); }
    { Rig r(R"({"help_go":false})"); r.call(); r.tick(3); check(!r.ready() && r.desk.answers.empty(), "tắt help_go: không trả lời ai"); }
    { Rig r; r.desk.next = g::HelpDesk::Answer::closed; r.call(); r.tick(5); check(r.desk.answers.size() == 1, "không nói được thì không hỏi lại mỗi nhịp"); }
}
void limits() {
    Rig r;
    const auto once = [&](const std::string& who) { r.call(who); r.tick(); const bool gone = r.away(); r.act->interrupted({}); r.desk.open.clear(); return gone; };
    check(once("A") && once("A") && !once("A"), "một người hai lần một giờ");
    check(once("B") && once("C") && !once("D"), "bốn lần một giờ cho mọi người, kể cả lần không tới nơi");
    const auto saved = r.act->memory();
    r.make(); r.heart(600000);
    check(r.w.with([&](c::GameIo& io) { return r.act->recall(saved, io); }) && !once("D"), "khởi động lại không có thêm lượt");
    r.heart(3700000); check(once("D"), "một giờ sau thì được");
    for (const auto* bad : {"", "1", "2 0 .", "1 1 5 0 3:AB", "1 1 5 0 2:AB . thừa"})
        check(!r.w.with([&](c::GameIo& io) { return r.act->recall(bad, io); }), std::string("trí nhớ hỏng: ") + bad);
}
void fall() {
    Rig r; r.join(); r.mob(1, kMob, 400, 500); r.tick();
    r.w.receiver.world.character.role.set(16, I(0)); r.w.observe(*r.act, 110, {}); r.w.receiver.world.character.role.set(16, I(100)); r.stand(kHome, 1, 1); r.tick();
    check(!r.away() && r.squad.left == 1 && r.log.has("reason=down"), "ngã thì rời đội");
    r.call(); check(!r.ready() && r.log.has("verdict=grudge"), "một ngày không giúp người đó nữa");
    r.call("Khac"); check(r.ready(), "người khác thì vẫn giúp");
}
void leave() {
    { Rig r; r.join(); r.squad.team = {}; r.tick(); check(!r.away() && r.log.has("reason=gone"), "người nhờ rời đội"); }
    { Rig r; r.join(); r.w.receiver.world.character.peers.clear(); r.squad.team.members[1].map = 9; r.tick(2); check(r.away(), "vị trí đồng đội tới chậm: chờ chút"); r.tick(12); check(r.log.has("reason=gone"), "sang map khác thì không theo"); }
    { Rig r; r.join(); r.mob(1, kMob, 400, 500); r.tick(); r.act->set_active(false); r.tick(); check(r.away(), "có hẹn của mình: đánh nốt con đang đánh");
      r.w.receiver.world.population.monsters.clear(); r.tick(); check(!r.away() && r.log.has("reason=called"), "rồi đi"); }
    { Rig r; r.join(); r.config(R"({"help_go":false})"); r.tick(); check(!r.away() && r.log.has("reason=off"), "tắt trên dashboard"); }
    { Rig r; r.call(); r.tick(); r.stand(kField, 200, 200); r.tick(80, 1000); check(!r.away() && r.log.has("reason=not-joined"), "một phút không vào được đội"); }
    { Rig r; r.call(); r.tick(2); r.tick(61, 5000); check(!r.away() && r.log.has("reason=slow"), "đi quá năm phút"); }
    { Rig r; r.mover.accept = false; r.call(); r.tick(6); check(!r.away() && r.log.has("reason=no-way"), "không có đường đi"); }
    { Rig r; r.join(); r.mob(1, kMob, 400, 500); r.tick(1300, 1000); check(!r.away() && r.log.has("reason=over"), "quá giờ thì về"); }
}
void fight() {
    { Rig r; r.join(); r.mob(1, kMob, 500, 500); r.tick(20); check(r.hunter.goals.empty(), "người nhờ chưa ra tay thì chờ"); r.tick(10); check(!r.hunter.goals.empty(), "quá 15 giây thì đánh trước"); }
    { Rig r; r.join(); r.hunter.accept = false; r.mob(1, kMob, 400, 500); r.tick(3); check(r.away() && r.log.has("help=SKIP monster=100"), "Hunter không nhận thì bỏ con đó, không bỏ người"); }
    { Rig r; r.join(); r.see("TieuLong", 600, 200); r.tick(); check(r.mover.goals.back().at.x == 600 && r.mover.goals.back().map == kField, "đi theo người nhờ"); }
    { Rig r; r.call(); r.tick(); r.stand(kField, 200, 200); r.see(); r.tick(2); r.enroll(true); r.tick(2); check(r.squad.promoted == std::vector<I>{kAsker}, "mình lập đội giúp thì trả quyền đội trưởng, một lần"); }
}
} // namespace
int main() {
    check(ktmbot::contracts::help_activity.implemented, "đã bật trong danh mục");
    int bad = 0;
    for (auto [name, run] : {std::pair{"trip", &trip}, {"where", &where}, {"refuse", &refuse}, {"limits", &limits}, {"fall", &fall}, {"leave", &leave}, {"fight", &fight}})
        try { run(); std::cout << "help " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "help " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "help checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
