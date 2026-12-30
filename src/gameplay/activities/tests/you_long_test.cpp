// Hoạt động "you_long" (KiemTheMobile#389, AGENTS.md mục "Du Long Các") với Mover, Hunter giả: điều kiện đi, một chuyến đủ các bước, nhận thưởng,
// thua, từ chối, nhường, trí nhớ. Mã map, NPC, vật phẩm chỉ là dữ liệu test.
#include "../contract/you_long.hpp"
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
constexpr int kVillage = 1, kRoom = 1665, kEntry = 3571, kHost = 3690, kBoss = 3689, kTicket = 1026;
constexpr I kEntryActor = 900, kHostActor = 901, kBossActor = 700;

struct Duel final : c::GameData {
    Data base;
    std::optional<c::YouLongDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int npc) const override { return base.npcs(npc); }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::YouLongDef> you_long() const override { return def; }
};
std::shared_ptr<Duel> duel() {
    auto d = std::make_shared<Duel>();
    d->base.add_map(kVillage);
    d->base.add_map(kRoom).copy_scene = true;
    d->base.npc_spots.push_back({kVillage, kEntry, {200, 200}});
    c::YouLongDef y;
    y.min_level = 50; y.fights_per_day = 20; y.ticket_item = kTicket; y.idle_kick_ms = 360000;
    y.entry_npc = kEntry; y.entry_selection = 3; y.map = kRoom; y.host_npc = kHost; y.host_at = {100, 100};
    y.boss = kBoss; y.boss_at = {100, 100}; y.boss_hp = 10000; y.boss_hp_per_level = 1000; y.again_max = 3;
    d->def = y;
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
    double boss = 900, usual = 9000;
    g::PowerMark mark{57, {}, {}};
    g::PowerMark power_mark(const c::GameIo&) const override { return mark; }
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
    std::vector<std::string> started;
    int open = 0;
    std::uint64_t now = 1000000;
    Log log;
    std::shared_ptr<Duel> data = duel();
    std::unique_ptr<g::Activity> act;
    explicit Rig(int tickets = 3, bool on = true, I hour = 13) {
        receiver.context.active = true;
        receiver.world.bind({{1, {I(17)}}, {4, {I(3)}}, {5, {I(57)}}, {12, {I(kVillage)}}, {13, {I(200)}}, {14, {I(200)}},
                             {16, {I(100)}}, {17, {I(100)}}, {18, {I(100)}}, {20, {I(100)}}, {25, {I(60)}}, {40, {I(99999)}}});
        npc(kEntryActor, kEntry, 200);
        act = a::make_you_long(data, {mover, hunter});
        config(on);
        act->set_active(true);
        bag(tickets);
        if (hour >= 0) heart(hour);
    }
    void npc(I actor, int code, I at) {
        receiver.world.population.residents.clear();
        receiver.world.population.residents[actor] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {actor}}, {2, {I(code)}}, {5, {at}}, {6, {at}}});
    }
    void config(bool on, const std::string& extra = "") {
        act->set_behavior_config(fixture::behavior(std::string(R"({"activity_you_long":)") + (on ? "true" : "false") +
                                                   R"(,"hunt_max_kill_ms":120000,"decision_ms":500,"reply_ms":3000,"arrival_tolerance":10)" + extra + "}"));
    }
    void bag(int tickets, int junk = 0) {
        std::vector<s::Object> rows;
        const auto add = [&](I row, int item, int count) { rows.push_back({{1, {row}}, {2, {I(item)}}, {3, {I(-1)}}, {4, {I(0)}}, {7, {I(0)}}, {9, {I(count)}}, {10, {I(1)}}, {11, {row}}}); };
        if (tickets) add(1, kTicket, tickets);
        for (int i = 0; i < junk; ++i) add(100 + i, 5, 1);
        check(receiver.world.goods.storage.replace(0, std::move(rows)), "túi giả");
    }
    template<class F> auto with(F&& f) {
        const c::CoreStateView view{id, &receiver.world, now, false};
        const c::WorkerBudget budget{id, 1, 0, 4096, 1, true, true, true};
        const c::StartIntent start = [&](const c::ProtocolRequest& r, const std::string&) {
            if (open) return false;
            ++open; started.push_back(r.capability_id); return true;
        };
        const c::FinishIntent finish = [&](const c::ProtocolOutcome&, const c::SessionIdentity&, const std::string&, bool) { --open; return true; };
        const c::Send send = [&](int command, std::span<const std::uint8_t> body) {
            sent.push_back(command); bodies.emplace_back(body.begin(), body.end()); return true;
        };
        c::GameIo io{view, budget, receiver, sch, now, start, finish, send};
        return f(io);
    }
    void tick(int n = 1, std::uint64_t step = 700) {
        for (int i = 0; i < n; ++i) { now += step; (void)with([&](c::GameIo& io) { return act->tick(io); }); }
    }
    bool ready() { return with([&](c::GameIo& io) { return act->ready(io); }); }
    bool meeting() { return with([&](c::GameIo& io) { return act->meeting(io); }); }
    std::string reason() const { return act->status().reason; }
    int count(int command) const { return int(std::count(sent.begin(), sent.end(), command)); }
    void feed(int command, const s::Bytes& body) {
        auto ev = receiver.world.receive({command, body}, sch, true, I(now));
        with([&](c::GameIo& io) { act->observe({command, body}, ev, io); return 0; });
    }
    void text(int command, const std::string& body) { feed(command, s::Bytes(body.begin(), body.end())); }
    void event() { with([&](c::GameIo& io) { act->observe({400, {}}, {}, io); return 0; }); }
    void heart(I hour, I day = 100) {
        const I at = day * kDay + hour * kHour;
        s::Bytes body{0x18};                          // thẻ 3, varint
        for (auto v = std::uint64_t(at); ; v >>= 7) { if (v < 128) { body.push_back(std::uint8_t(v)); break; } body.push_back(std::uint8_t(v | 128)); }
        with([&](c::GameIo& io) { act->observe({23, body}, {}, io); return 0; });
    }
    void dialog(I actor, std::vector<I> choices, const std::string& words = "NPC") {
        s::Object options;
        for (auto ch : choices) options.push_back({int(ch), {std::string("lựa chọn")}});
        auto body = s::encode_message(sch, "g2_c_lua_npcdialog", {{1, {I(50 + I(sent.size()))}}, {2, {actor}}, {3, {words}}, {4, {options}}});
        check(body.has_value(), "mã hóa 50005");
        feed(50005, *body);
    }
    void push(int map, I at) { text(162, "17:" + std::to_string(map) + ":" + std::to_string(at) + ":" + std::to_string(at) + ":0:0"); }
    void land(int map, I at) {
        auto body = s::encode_message(sch, "scmap_change", {{1, {I(17)}}, {2, {I(-1)}}, {3, {I(map)}}, {4, {at}}, {5, {at}}, {6, {I(0)}}, {7, {I(-1)}}, {8, {I(0)}}});
        check(body.has_value(), "mã hóa 123");
        feed(123, *body);
    }
    void move(int map, I at) {
        const auto before = count(123);
        push(map, at); tick();
        check(count(123) == before + 1, "trả lời 162");
        land(map, at);
        check(open == 0, "ý định đổi map đã đóng");
    }
    I last_choice() {
        auto row = s::decode_message(sch, "c2_g_lua_npcdialog", bodies.back());
        check(row.has_value(), "giải mã trả lời hội thoại");
        for (auto& [k, v] : *row) if (k == 3) if (auto n = std::get_if<I>(&v.data)) return *n;
        return 0;
    }
    // Nội dung các gói 50095 đã gửi, nối lại.
    std::string asks() const {
        std::string out;
        for (std::size_t i = 0; i < sent.size(); ++i) if (sent[i] == 50095) out += std::string(bodies[i].begin(), bodies[i].end()) + " ";
        return out;
    }
    void enter() {
        tick(2);
        check(!sent.empty() && sent.back() == 50004, "bấm NPC vào: " + reason());
        dialog(kEntryActor, {-1, -2, -3, -100}); tick(3);   // như Lua_NPCDialog.AddSelection: khóa đảo dấu
        check(sent.back() == 50006 && last_choice() == -3, "chọn vào phụ bản");
        move(kRoom, 100);
        npc(kHostActor, kHost, 100);
        check(log.has("you-long=ENTER"), "đã vào");
    }
    void ask_fight() {
        tick(2);
        check(sent.back() == 50004, "bấm NPC tỷ võ: " + reason());
        dialog(kHostActor, {-1, -2, -3, -4}); tick(2);
        check(sent.back() == 50006 && last_choice() == a::kYouLongFight, "xin tỷ võ");
    }
    void boss(I hp = 1000) {
        receiver.world.population.residents.clear();
        receiver.world.population.monsters[kBossActor] = std::make_shared<ktmcore::state::Entity>(
            s::Object{{1, {kBossActor}}, {6, {I(100)}}, {7, {I(100)}}, {9, {hp}}, {11, {I(kBoss)}}, {17, {I(3)}}});
    }
    void begin(int left) { bag(left); boss(); text(50095, "-1"); }
    void win() { receiver.world.population.monsters.clear(); npc(kHostActor, kHost, 100); text(50095, "0:1032_1|344_1"); }
    // Quay, nhận; kết thúc khi bot gửi việc kế tiếp.
    void collect() {
        tick(2); text(50095, "1:1032_1:5:1");
        tick(2); text(50095, "2");
        tick(2);
    }
};

void conditions() {
    { Rig r; check(r.ready() && !r.meeting(), "đủ điều kiện; không bao giờ có hẹn: " + r.reason()); }
    const auto why = [](Rig& r, const std::string& text) { r.now += 1000; r.event(); check(!r.ready() && r.log.has("you-long=SKIP reason=" + text), text + ": " + r.reason()); };
    { Rig r(0); r.receiver.world.character.role.set(7, 99999999); why(r, "không có Chiến Thư"); r.tick(20); check(r.sent.empty() && r.mover.goals.empty() && !r.act->status().busy, "có tiền cũng không mua"); }
    { Rig r(3, true, -1); r.hunter.boss = 0; r.heart(13); why(r, "chưa đo được sức đánh trùm"); r.tick(10); check(r.sent.empty(), "không lấy số lúc train"); }
    { Rig r; r.hunter.boss = 300; why(r, "không đủ sức: đối thủ 67000 máu, đo được 300 máu mỗi giây, cần 559"); r.config(true, R"(,"hunt_max_kill_ms":300000)"); check(r.ready(), "nới hunt_max_kill_ms"); }
    { Rig r; r.receiver.world.character.role.set(5, 49); why(r, "cần cấp 50"); }
    { Rig r; r.bag(3, 59); why(r, "túi không còn ô trống"); }
    { Rig r; r.receiver.world.team.bind(9, 40); why(r, "đang ở trong đội"); }
    { Rig r(3, true, -1); why(r, "chờ giờ máy chủ"); }
    { Rig r; r.mover.accept = false; r.receiver.world.character.role.set(13, 500); r.tick(2); check(!r.ready(), "không tới được NPC: nhường việc khác"); r.now += 300001; check(r.ready(), "một lúc sau thử lại"); }
}
void switched_off() {
    Rig r(3, false);
    r.event(); r.tick(50);
    check(!r.ready() && !r.meeting() && !r.act->status().busy && !r.act->focus(), "tắt: không sẵn sàng, không hẹn, không bận");
    check(r.sent.empty() && r.mover.goals.empty() && r.hunter.goals.empty() && !r.log.has("you-long="), "tắt: không gửi gì, không đi, không log");
}
void two_wins() {
    Rig r(2);
    r.enter(); r.ask_fight(); r.begin(1);
    check(r.log.has("you-long=FIGHT n=1 again=0"), "log trận 1");
    r.tick(2);
    check(!r.hunter.goals.empty() && r.hunter.goals.back().monster == kBoss && r.hunter.goals.back().special && r.hunter.goals.back().map == kRoom &&
              r.hunter.goals.back().areas.size() == 1, "đánh đối thủ ở chỗ của nó");
    r.win(); r.collect();
    check(r.log.has("item=1032 count=1") && r.asks() == "0 1 3 ", "quay, nhận, đánh lại: " + r.asks());
    r.begin(0);
    check(r.log.has("you-long=FIGHT n=2 again=1"), "trận 2");
    r.tick(2); r.win(); r.collect();
    check(r.asks() == "0 1 3 0 1 -1 ", "hết Chiến Thư: ra, không lần nào đổi Tiền Du Long: " + r.asks());
    r.move(kVillage, 200);
    check(r.log.has("you-long=LEAVE reason=hết Chiến Thư") && !r.act->status().busy && !r.ready() && r.act->memory().starts_with("1 100 2 0 "), "xong, đếm 2 trận");
    for (const auto& name : r.started) check(name == "you_long.talk" || name == "you_long.fight" || name == "you_long.award" || name == "you_long.map", "ý định " + name);
}
void again_then_fresh() {
    Rig r(9);
    r.enter(); r.ask_fight();
    for (int i = 0; i < 5; ++i) { r.begin(8 - i); r.tick(2); r.win(); r.collect(); }
    check(r.asks() == "0 1 3 0 1 3 0 1 3 0 1 4 0 1 3 ", "đánh lại 3 lần rồi danh sách mới: " + r.asks());
}
void losing() {
    Rig r;
    r.enter(); r.ask_fight(); r.begin(2); r.tick(2);
    r.receiver.world.character.role.set(16, 0); r.event();
    check(r.log.has("you-long=LOSE why=dead"), "thua");
    const auto packets = r.sent.size();
    r.tick(5);
    check(r.sent.size() == packets, "chết thì chờ Sống sót");
    r.receiver.world.character.role.set(16, 100); r.move(kVillage, 200);
    check(!r.ready() && !r.act->status().busy, "không vào lại");
    const auto saved = r.act->memory();
    Rig k(3, true, -1);
    check(k.with([&](c::GameIo& io) { return k.act->recall(saved, io); }), "đọc trí nhớ");
    k.heart(13);
    check(!k.ready() && k.act->memory() == saved, "khởi động lại vẫn nhớ");
    k.heart(13, 101); check(!k.ready(), "sang ngày vẫn chưa");
    k.hunter.mark.level = 58; check(k.ready(), "mạnh lên thì đi");
    for (const auto& bad : {std::string(), std::string("2 1 1"), saved.substr(0, saved.size() / 2), saved + " 9"})
        check(!k.with([&](c::GameIo& io) { return k.act->recall(bad, io); }), "trí nhớ hỏng");
    Rig t;
    t.enter(); t.ask_fight(); t.begin(2); t.tick(2); t.move(kVillage, 200);
    check(t.log.has("you-long=LOSE why=time") && !t.ready(), "hết giờ: như thua");
}
void refusals() {
    {
        Rig r; r.tick(2); r.dialog(kEntryActor, {-3}); r.tick(3);
        r.dialog(kEntryActor, {}, "đủ số lượt"); r.tick(2);
        check(r.log.has("you-long=REFUSED text=đủ số lượt") && !r.ready() && r.open == 0, "từ chối: thôi hôm nay");
        r.heart(13, 101); check(r.ready(), "mai thử lại");
    }
    {   // Bị từ chối trong phụ bản: xin ra bằng hai lần chọn, không bấm nhầm "tỷ võ".
        Rig r; r.enter(); r.ask_fight(); r.dialog(kHostActor, {}, "không thể"); r.tick(4);
        check(r.sent.back() == 50004 && r.act->memory().starts_with("1 100 0 1 "), "không tính trận, bấm lại NPC");
        r.dialog(kHostActor, {-1, -2, -3, -4}); r.tick(2); check(r.last_choice() == -4, "xin rời");
        r.dialog(kHostActor, {-1, -2}); r.tick(3); check(r.last_choice() == -1, "xác nhận");
        r.move(kVillage, 200); check(r.log.has("you-long=LEAVE reason=server từ chối"), "đã ra");
    }
    {   // Đánh lại bị server im lặng bỏ qua: xin danh sách mới, vẫn im lặng thì ra.
        Rig r; r.enter(); r.ask_fight(); r.begin(2); r.tick(2); r.win(); r.collect(); r.tick(25);
        check(r.asks().starts_with("0 1 3 4 -1 ") && r.act->memory().starts_with("1 100 1 1 "), "3, 4 rồi ra: " + r.asks());
    }
}
void yielding() {
    Rig r;
    r.enter(); r.ask_fight(); r.begin(2); r.tick(2);
    r.act->set_active(false); r.tick(3);
    check(r.act->status().busy && r.asks().empty(), "đang đánh: đánh nốt");
    r.win(); r.collect();
    check(r.asks() == "0 1 -1 ", "nhận thưởng rồi ra: " + r.asks());
    Rig f;   // túi đầy lúc nhận: chờ, dọn được thì nhận
    f.enter(); f.ask_fight(); f.begin(2); f.tick(2); f.win(); f.tick(2); f.bag(2, 59); f.text(50095, "1:1032_1:5:1"); f.tick(6);
    check(f.asks() == "0 " && f.reason().starts_with("túi đầy"), "túi đầy");
    f.bag(2); f.tick(2); check(f.asks() == "0 1 ", "có ô trống thì nhận");
    Rig m;   // bộ não dựng lại giữa trận
    m.receiver.world.character.role.set(12, kRoom); m.boss(); m.event(); m.tick(2);
    check(!m.hunter.goals.empty() && m.act->status().busy, "đánh nốt trận");
    Rig w;   // vào phòng mà Mover từ chối: ghi lý do, một dòng
    w.enter(); w.receiver.world.character.role.set(13, 500); w.mover.accept = false; w.tick(8);
    const auto text = w.log.text.str(); const auto first = text.find("you-long=WAIT reason=");
    check(first != std::string::npos && text.find("you-long=WAIT", first + 1) == std::string::npos, "không đi được trong phòng: một dòng log có lý do");
    Rig d;
    d.enter(); d.with([&](c::GameIo& io) { d.act->interrupted(io.finish); return 0; });
    check(d.open == 0 && !d.act->status().busy, "mất kết nối");
}
} // namespace

int main() {
    std::vector<std::pair<const char*, void (*)()>> cases{{"conditions", conditions}, {"switched_off", switched_off}, {"two_wins", two_wins},
        {"again_then_fresh", again_then_fresh}, {"losing", losing}, {"refusals", refusals}, {"yielding", yielding}};
    int bad = 0;
    for (const auto& [name, run] : cases)
        try { run(); } catch (const std::exception& e) { ++bad; std::cerr << "FAIL " << name << ": " << e.what() << "\n"; }
    std::cout << "gameplay you_long: " << (bad ? "FAIL" : "PASS") << " checks=" << checks << "\n";
    return bad ? 1 : 0;
}
