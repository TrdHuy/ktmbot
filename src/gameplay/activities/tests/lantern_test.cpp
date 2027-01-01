// Hoạt động "lantern" (KiemTheMobile#393, AGENTS.md mục "Đoán hoa đăng") với Mover giả. Mã map, NPC, giờ chỉ là dữ liệu test.
#include "../contract/lantern.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <set>
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;
namespace a = ktmbot::gameplay::activities;
namespace {
constexpr I kMinute = 60000, kDay = 24 * 60 * kMinute, kFriday = 102;   // ngày 0 là thứ Hai: 102 % 7 = 4
constexpr int kHome = 23, kVillage = 1, kNpc = 3690, kWalker = 3689;
constexpr I kActor = 900;

struct Fair final : c::GameData {
    Data base;
    std::optional<c::LanternDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::LanternDef> lantern() const override { return def; }
};
std::shared_ptr<Fair> fair() {
    auto d = std::make_shared<Fair>();
    d->base.add_map(kVillage); d->base.add_map(kHome);
    c::LanternDef l;
    l.min_level = 80; l.questions_per_day = 5; l.stand_ms = 60000; l.gap_ms = 10000; l.npc = kNpc; l.walker = kWalker;
    l.opens = {{1, 1260}, {5, 1260}}; l.open_ms = 50 * kMinute;
    l.spots[kVillage] = {{100, 100}, {1000, 100}, {3000, 100}};
    for (int n = 1; n <= 5; ++n) l.questions.push_back({"Câu " + std::to_string(n) + "?", "đúng", {"sai 1", "sai 2", "sai 3"}});
    d->def = l;
    return d;
}
s::Schema schema() {
    auto out = s::build_schema({{"gift", "int int int", {}},
        {"g2_c_lua_npcdialog", "int int text %text *gift bool %text", {}},
        {"c2_g_lua_npcdialog", "int int int gift %text", {}}});
    if (!out) throw std::runtime_error("schema");
    return *out;
}
struct Log {
    std::ostringstream text;
    std::streambuf* old;
    Log() : old(std::cout.rdbuf(text.rdbuf())) {}
    ~Log() { std::cout.rdbuf(old); }
    bool has(const std::string& what) const { return text.str().find(what) != std::string::npos; }
};
// Đi tới đâu là tới ngay ở nhịp kế.
struct Walk final : g::Mover {
    std::vector<g::MoveGoal> goals;
    bool accept = true, busy = false;
    ktmcore::session::Receiver* receiver = nullptr;
    bool go(const g::MoveGoal& x) override { if (accept) { goals.push_back(x); busy = true; } return accept; }
    void cancel() override { busy = false; }
    bool walking() const override { return busy; }
    bool arrived() const override { return !busy; }
    std::optional<c::RegionEntry> region_entry() const override { return {}; }
    bool region_entered(const c::GameIo&) override { return false; }
    c::TickResult tick(c::GameIo&) override {
        if (!busy) return c::TickResult::idle;
        auto& role = receiver->world.character.role;
        role.set(12, I(goals.back().map)); role.set(13, I(goals.back().at.x)); role.set(14, I(goals.back().at.y));
        busy = false;
        return c::TickResult::working;
    }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {busy, "walk"}; }
};
struct Rig {
    Walk mover;
    ktmcore::session::Receiver receiver;
    s::Schema sch = schema();
    c::SessionIdentity id{"bot", "qa", 17, 2, 3};
    std::vector<int> sent;
    std::vector<s::Bytes> bodies;
    std::vector<std::string> started;
    int open = 0;
    std::uint64_t now = 1000000;
    Log log;
    std::shared_ptr<Fair> data = fair();
    std::unique_ptr<g::Activity> act;
    explicit Rig(bool on = true, I day = kFriday, I minute = 1260, int level = 80, int map = kHome) {
        receiver.context.active = true;
        receiver.world.bind({{1, {I(17)}}, {4, {I(3)}}, {5, {I(level)}}, {12, {I(map)}}, {13, {I(500)}}, {14, {I(100)}},
                             {16, {I(100)}}, {17, {I(100)}}, {41, {I(1000)}}});
        mover.receiver = &receiver;
        act = a::make_lantern(data, {mover});
        config(on);
        act->set_active(true);
        heart(day, minute);
    }
    void config(bool on, bool random = false) {
        act->set_behavior_config(fixture::behavior(std::string(R"({"activity_lantern":)") + (on ? "true" : "false") + R"(,"lantern_random_answer":)" + (random ? "true" : "false") + R"(,"decision_ms":500,"reply_ms":3000})"));
    }
    template<class F> auto with(F&& f) {
        const c::CoreStateView view{id, &receiver.world, now, false};
        const c::WorkerBudget budget{id, 1, 0, 4096, 1, true, true, true};
        const c::StartIntent start = [&](const c::ProtocolRequest& r, const std::string&) { if (open) return false; ++open; started.push_back(r.capability_id); return true; };
        const c::FinishIntent finish = [&](const c::ProtocolOutcome&, const c::SessionIdentity&, const std::string&, bool) { --open; return true; };
        const c::Send send = [&](int command, std::span<const std::uint8_t> body) { sent.push_back(command); bodies.emplace_back(body.begin(), body.end()); return true; };
        c::GameIo io{view, budget, receiver, sch, now, start, finish, send};
        return f(io);
    }
    void tick(int n = 1, std::uint64_t step = 700) { for (int i = 0; i < n; ++i) { now += step; (void)with([&](c::GameIo& io) { return act->tick(io); }); } }
    bool ready() { return with([&](c::GameIo& io) { return act->ready(io); }); }
    bool meeting() { return with([&](c::GameIo& io) { return act->meeting(io); }); }
    bool unfinished() { return with([&](c::GameIo& io) { return act->unfinished(io); }); }
    int count(int command) const { return int(std::count(sent.begin(), sent.end(), command)); }
    void event() { now += 600; with([&](c::GameIo& io) { act->observe({400, {}}, {}, io); return 0; }); }
    void heart(I day, I minute) {
        s::Bytes body{0x18};
        for (auto v = std::uint64_t(day * kDay + minute * kMinute); ; v >>= 7) { if (v < 128) { body.push_back(std::uint8_t(v)); break; } body.push_back(std::uint8_t(v | 128)); }
        with([&](c::GameIo& io) { act->observe({23, body}, {}, io); return 0; });
    }
    void clear() { receiver.world.population.residents.clear(); receiver.world.population.monsters.clear(); }
    void npc(I at) { clear(); receiver.world.population.residents[kActor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {kActor}}, {2, {I(kNpc)}}, {5, {at}}, {6, {I(100)}}}); }
    void walker(I at) { clear(); receiver.world.population.monsters[700] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, {I(700)}}, {6, {at}}, {7, {I(100)}}, {9, {I(100)}}, {11, {I(kWalker)}}}); }
    I key = -1;                                     // mã của đáp án đúng trong hội thoại kế tiếp
    I speaker = -1;                                 // server mở câu hỏi với mã NPC -1, không phải mã NPC thật
    void dialog(const std::string& words) {
        s::Object options;
        int wrong = 0;
        for (I ch : {-3, -1, -4, -2}) options.push_back({int(ch), {ch == key ? std::string("đúng") : "sai " + std::to_string(++wrong)}});
        auto body = s::encode_message(sch, "g2_c_lua_npcdialog", {{1, {I(50 + I(sent.size()))}}, {2, {speaker}}, {3, {words}}, {4, {options}}});
        check(body.has_value(), "mã hóa 50005");
        auto ev = receiver.world.receive({50005, *body}, sch, true, I(now));
        with([&](c::GameIo& io) { act->observe({50005, *body}, ev, io); return 0; });
    }
    void question(int n, bool strange = false) { dialog("ĐOÁN HOA ĐĂNG<br>- Tổng số câu hỏi đã tham gia: <color=green>" + std::to_string(n) + "/5</color><br>" + (strange ? "Câu lạ 9/9?" : "Câu " + std::to_string(n) + "?")); }
    I last_choice() {
        auto row = s::decode_message(sch, "c2_g_lua_npcdialog", bodies.back());
        check(row.has_value(), "giải mã trả lời hội thoại");
        for (auto& [k, v] : *row) if (k == 3) if (auto n = std::get_if<I>(&v.data)) return *n;
        return 0;
    }
    // Đứng cạnh NPC, đã qua khoảng chờ: hỏi câu n, trả lời; right thì server trả bạc khóa.
    I one(int n, bool right, bool strange = false) {
        const int talks = count(50004), answers = count(50006);
        for (int i = 0; i < 20 && count(50004) == talks; ++i) tick();
        check(count(50004) == talks + 1, "mở câu hỏi: " + act->status().reason);
        question(n, strange); tick(2);
        check(count(50006) == answers + 1, "trả lời một lần");
        const auto choice = last_choice();
        if (right) { auto& r = receiver.world.character.role; r.set(41, r.number(41) + 5000); tick(); } else tick(4);
        check(open == 0, "ý định đã đóng");
        return choice;
    }
};
void conditions() {
    { Rig r; check(r.ready() && r.meeting() && !r.unfinished(), "thứ Sáu 21:00: đi"); }
    { Rig r(true, kFriday - 4); check(r.ready(), "thứ Hai: đi"); }
    const auto why = [](Rig&& r, const std::string& text) { r.event(); check(!r.ready() && !r.meeting() && r.log.has("lantern=SKIP reason=" + text), text + ": " + r.act->status().reason); r.tick(20); check(r.sent.empty() && r.mover.goals.empty(), text + ": không làm gì"); };
    why(Rig(true, kFriday, 1259), "chờ giờ mở"); why(Rig(true, kFriday, 1310), "chờ giờ mở"); why(Rig(true, kFriday + 1), "chờ giờ mở"); why(Rig(true, kFriday, 1260, 79), "cần cấp 80");
    { Rig r(false); r.event(); r.tick(20); check(!r.ready() && !r.meeting() && r.sent.empty() && r.mover.goals.empty() && !r.log.has("lantern="), "tắt: không làm gì, không log"); }
    { Rig r; r.mover.accept = false; r.tick(2); check(!r.ready() && !r.act->status().busy, "không có đường: nhường việc khác"); r.now += 300001; r.heart(kFriday, 1270); check(r.ready(), "5 phút sau thử lại"); }
}
void whole_evening() {
    Rig r;
    r.tick(2);
    check(r.log.has("lantern=GO map=1") && !r.mover.goals.empty() && r.mover.goals[0].map == kVillage, "tới làng");
    r.npc(200);
    for (int n = 1; n <= 5; ++n) (void)r.one(n, n % 2);
    r.tick(3);
    check(r.log.has("lantern=ASK count=5/5") && r.log.has("lantern=DONE right=3 asked=5 reason=hết lượt hôm nay") && !r.ready() && !r.act->status().busy, "đủ câu thì thôi");
    const auto packets = r.sent.size(); r.tick(50); check(r.sent.size() == packets, "không bấm nữa");
    for (const auto& name : r.started) check(name == "lantern.talk" || name == "lantern.answer", "ý định " + name);
    Rig k;   // khởi động lại trong tối đó, rồi kỳ sau
    const auto saved = r.act->memory();
    check(k.with([&](c::GameIo& io) { return k.act->recall(saved, io); }) && !k.ready(), "nhớ đã xong");
    k.heart(kFriday + 3, 1260); check(k.ready(), "thứ Hai sau: đi tiếp");
    for (const auto& bad : {std::string(), std::string("2 1 ."), saved + "9"}) check(!k.with([&](c::GameIo& io) { return k.act->recall(bad, io); }), "trí nhớ hỏng");
}
void pace_and_moves() {
    Rig r(true, kFriday, 1260, 80, kVillage);
    r.walker(3000); r.tick(3);
    check(r.count(50004) == 0 && r.mover.goals.back().at.x == 3000, "đi theo lúc nó đang đi, không bấm");
    r.npc(3000); r.tick(); check(r.count(50004) == 1, "đứng lại thì hỏi");
    const auto first = r.now; r.question(1); r.tick(6);
    while (r.count(50004) == 1 && r.now < first + 20000) r.tick();
    check(r.count(50004) == 2 && r.now >= first + 10000, "đủ 10 giây mới hỏi câu kế: " + std::to_string(r.now - first));
    r.question(2); r.clear(); r.tick(2);
    check(r.count(50006) == 2, "NPC vừa đi mất: câu đang mở vẫn trả lời được");
    const auto before = r.mover.goals.size(); r.tick(4);
    check(r.mover.goals.size() > before && r.mover.goals[before].map == kVillage && r.mover.goals[before].at.x == 1000, "mất dấu: ghé chỗ gần nhất chưa ghé");
    r.act->set_active(false); r.tick(2); check(!r.act->status().busy, "nhường: dừng");
}
// Server báo chỗ sắp đứng khi Nhan Như Ngọc rời đi: tới đó đợi, không đi tìm khắp làng (QA 175, 01/01/2027, KiemTheMobile#393).
void waits_at_destination() {
    Rig r(true, kFriday, 1260, 80, kVillage);
    r.npc(200); (void)r.one(1, true);
    r.walker(200);
    ktmcore::session::WorldEvent ev;
    ev.motion = ktmcore::session::WorldEvent::Motion{ktmcore::state::Entity(s::Object{{1, {I(700)}}, {4, {I(3000)}}, {5, {I(100)}}}), true, false, true, false, false};
    r.with([&](c::GameIo& io) { r.act->observe({107, {}}, ev, io); return 0; });
    const auto before = r.mover.goals.size();
    r.tick(3);
    check(r.mover.goals.size() > before && r.mover.goals.back().at.x == 3000, "đi thẳng tới chỗ sắp đứng");
    r.clear(); r.tick(30);
    check(r.mover.goals.back().at.x == 3000 && r.act->status().reason == "đợi Nhan Như Ngọc đi tới", "mất dấu giữa đường vẫn đợi ở đó: " + r.act->status().reason);
    r.npc(3000); (void)r.one(2, true);
}
void silence_and_off() {
    Rig r(true, kFriday, 1260, 80, kVillage);
    r.npc(500); r.tick(80);
    check(r.count(50004) == 3 && r.count(50006) == 0 && r.log.has("reason=NPC không mở câu hỏi") && !r.ready() && r.open == 0, "ba lần im lặng: thôi");
    Rig o(true, kFriday, 1260, 80, kVillage);
    o.npc(500); (void)o.one(1, false); o.config(false); const auto packets = o.sent.size(); o.tick(40);
    check(o.sent.size() == packets && !o.ready() && !o.meeting() && !o.unfinished() && !o.act->status().busy, "tắt giữa chừng: thôi ngay");
    Rig d(true, kFriday, 1260, 80, kVillage);
    d.npc(500); d.tick(2); d.with([&](c::GameIo& io) { d.act->interrupted(io.finish); return 0; });
    check(d.open == 0 && !d.act->status().busy, "mất kết nối: đóng ý định");
    Rig e(true, kFriday, 1260, 80, kVillage);
    e.npc(500); (void)e.one(1, true); e.heart(kFriday, 1310); e.event();
    check(e.log.has("lantern=DONE right=1 asked=1 reason=hết giờ") && !e.ready(), "hết giờ");
}
void knows_answers() {
    Rig r(true, kFriday, 1260, 80, kVillage);
    r.npc(500);
    for (int n = 1; n <= 4; ++n) { r.key = -n; check(r.one(n, true) == -n, "trả lời đúng dù mã đáp án là " + std::to_string(-n)); }
    check(!r.log.has("lantern=UNKNOWN"), "nhận ra mọi câu");
    std::map<I, int> picks;   // câu lạ: vẫn trả lời, chọn ngẫu nhiên
    for (int n = 0; n < 60; ++n) { Rig s(true, kFriday, 1260, 80, kVillage); s.npc(500); ++picks[s.one(1, false, true)]; check(s.log.has("lantern=UNKNOWN choices=4"), "câu lạ"); }
    check(picks.size() == 4, "câu lạ: chọn ngẫu nhiên");
}
void random_choice() {   // bật lantern_random_answer: không thiên về đáp án nào
    std::map<I, int> picks;
    for (int n = 0; n < 200; ++n) { Rig r(true, kFriday, 1260, 80, kVillage); r.config(true, true); r.npc(500); ++picks[r.one(1, false)]; }
    check(picks.size() == 4, "chọn đủ cả bốn đáp án");
    for (const auto& [choice, times] : picks) check(times > 20 && times < 90, "đáp án " + std::to_string(choice) + " được chọn " + std::to_string(times) + "/200 lần");
}
} // namespace
int main() {
    int bad = 0;
    for (const auto& [name, run] : std::vector<std::pair<const char*, void (*)()>>{{"conditions", conditions}, {"whole_evening", whole_evening},
             {"pace_and_moves", pace_and_moves}, {"waits_at_destination", waits_at_destination}, {"silence_and_off", silence_and_off}, {"knows_answers", knows_answers}, {"random_choice", random_choice}})
        try { run(); } catch (const std::exception& e) { ++bad; std::cerr << "FAIL " << name << ": " << e.what() << "\n"; }
    std::cout << "gameplay lantern: " << (bad ? "FAIL" : "PASS") << " checks=" << checks << "\n";
    return bad ? 1 : 0;
}
