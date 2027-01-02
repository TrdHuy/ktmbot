// Thiên Võ Đường trong bộ não (KiemTheMobile#517, AGENTS.md mục cùng tên): trong chuỗi chỉ Sống sót, hoạt động dojo, Hunter, Mover chạy; không có gói
// 50155 hoặc Dojo.xml thì y như cũ. Mọi con là bản thật trừ Outfitter, Crafter, Nghĩa Quân, quà. Mã chỉ là dữ liệu test. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../economy/contract/economy.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace c = ktmbot::contracts;
namespace g = ktmbot::gameplay;
namespace s = ktmcore::serialization;
using I = std::int64_t;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static s::Value n(I v) { return s::Value{v}; }
constexpr int kTown = 6, kField = 56, kFoe = 2204, kOther = 2205, kFood = 128;

static c::DojoDef script() {
    c::DojoDef d;
    c::DojoStep go; go.map = kField; go.at = {1000, 1000};
    c::DojoStep kill; kill.kind = c::DojoStepKind::kill; kill.map = kField; kill.foes = {{kFoe, {1060, 1000}}, {kFoe, {1060, 1000}}};
    c::DojoStep join; join.kind = c::DojoStepKind::join; join.map = kField;
    d.stages = {{1, {go}}, {2, {kill}}, {3, {join}}};
    d.kits = {{1, 1, {1}}};
    return d;
}
struct Data final : c::GameData {
    std::string sha = std::string(64, 'a');
    std::vector<c::Gate> none;
    std::map<int, c::MapInfo> maps;
    c::AttackSkill basic{1, 140, 0};
    std::optional<c::DojoDef> def;
    Data() {
        for (int id : {kTown, kField}) {
            auto& m = maps[id];
            m.id = id; m.type = id == kTown ? "village" : "fight"; m.allow_attack = id == kField; m.width = 9600; m.height = 3200; m.cell = 20; m.cols = 512; m.rows = 256; m.walkable.assign(512 * 256, 1);
        }
    }
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int id) const override { auto it = maps.find(id); return it == maps.end() ? nullptr : &it->second; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return none; }
    std::optional<int> seek_range(int) const override { return 600; }
    std::vector<c::MonsterSpawn> spawns(int id) const override { if (id != kOther) return {}; return {{kField, kOther, 12, "Quái", true, {{{1000, 1000}, 300, 5}}}}; }
    const c::AttackSkill* basic_attack() const override { return &basic; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    std::vector<c::RevivePoint> revive_points() const override { return {{kTown, {7800, 2400}}}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::optional<c::DojoDef> dojo() const override { return def; }
};
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p) { std::ifstream in(p, std::ios::binary); std::ostringstream t; t << in.rdbuf(); return t.str(); }
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& bot_layer) {
    c::BehaviorSchema schema;
    std::string error;
    check(c::parse_behavior_schema(slurp(g_config / "behavior.schema.json"), schema, error), "nạp schema: " + error);
    const c::BehaviorLayer layers[] = {{"default", "behavior.default.json", slurp(g_config / "behavior.default.json")}, {"bot:bot", "bots/bot.json", bot_layer}};
    auto r = c::merge_behavior(schema, layers);
    check(r.ok(), "config hành vi hợp lệ: " + bot_layer);
    return r.config;
}
template<class Base> struct Quiet : Base {
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>) override {}
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
};
struct Counts { int outfit = 0, craft = 0, army = 0, gifts = 0; bool operator==(const Counts&) const = default; };
struct Outfit final : Quiet<g::Outfitter> {   // lúc nào cũng có việc
    int& ticks; explicit Outfit(int& t) : ticks(t) {}
    void set_signals(const g::OutfitSignals&) override {}
    bool wants_turn(const c::GameIo& io) const override { return io.now_ms % 1000 == 0; }
    c::TickResult tick(c::GameIo&) override { ++ticks; return c::TickResult::working; }
    c::CapabilityStatus status() const override { return {false, ""}; }
};
struct Craft final : Quiet<g::Crafter> {
    int& ticks; explicit Craft(int& t) : ticks(t) {}
    bool craft(const g::CraftGoal&) override { return false; }
    int count_in_bag(int) const override { return 0; }
    c::TickResult tick(c::GameIo&) override { ++ticks; return c::TickResult::idle; }
    c::CapabilityStatus status() const override { return {false, ""}; }
};
struct Job final : Quiet<g::Activity> {       // săn quái khác qua Hunter thật
    std::string id_ = "army"; g::quest::Ports ports; int& ticks;
    Job(g::quest::Ports p, int& t) : ports(p), ticks(t) {}
    const std::string& id() const override { return id_; }
    bool ready(const c::GameIo&) const override { return true; }
    void set_active(bool) override {}
    std::optional<g::ActivityFocus> focus() const override { return {}; }
    c::TickResult tick(c::GameIo& io) override { ++ticks; (void)ports.hunter.hunt({kField, kOther, 5000, 0, 0, "200"}); return ports.hunter.tick(io); }
    c::CapabilityStatus status() const override { return {false, ""}; }
};
struct Gifts final : Quiet<g::Capability> {
    int& ticks; explicit Gifts(int& t) : ticks(t) {}
    c::TickResult tick(c::GameIo&) override { ++ticks; return c::TickResult::idle; }
    c::CapabilityStatus status() const override { return {false, ""}; }
};
struct Rig {
    std::uint64_t now = 1000;
    Counts ran;
    std::optional<c::DojoState> state;
    std::string open, open_kind;
    std::vector<std::string> kinds;
    std::vector<int> wire;
    std::vector<std::string> bodies, asks;
    std::vector<std::pair<int, s::Bytes>> out;
    std::shared_ptr<Data> data = std::make_shared<Data>();
    ktmcore::session::Receiver receiver;
    s::Schema schema;
    c::SessionIdentity id{"bot", "qa", 17, 2, 3};
    std::unique_ptr<c::Brain> brain;
    explicit Rig(bool def, const std::string& extra = "") {
        if (def) data->def = script();
        schema = *s::build_schema({{"sprite_move_data", "int int int int int text", {{6, {std::string{""}}}}}, {"sprite_stop_move", "int int int long int int", {}},
            {"c2_g_use_skill", "int int int int int", {}}, {"g2_c_use_skill_result", "int int int", {}}, {"skill_result", "int int int int int", {}},
            {"scmap_change", "int int int int int int int uint", {}}, {"c2_g_client_revive", "int", {}}, {"g2_c_show_revive_frame", "text bool", {}}});
        receiver.context.active = true;
        g::brain_detail::Children k;
        k.outfitter = [this](std::shared_ptr<const c::GameData>, g::Mover&, g::Buyer&, g::ClickClock*) -> std::unique_ptr<g::Outfitter> { return std::make_unique<Outfit>(ran.outfit); };
        k.crafter = [this](std::shared_ptr<const c::GameData>, g::Buyer&, g::ClickClock*) -> std::unique_ptr<g::Crafter> { return std::make_unique<Craft>(ran.craft); };
        k.army = [this](std::shared_ptr<const c::GameData>, g::quest::Ports p) -> std::unique_ptr<g::Activity> { return std::make_unique<Job>(p, ran.army); };
        k.gifts = [this]() -> std::unique_ptr<g::Capability> { return std::make_unique<Gifts>(ran.gifts); };
        brain = g::brain_detail::make_brain({}, data, k);
        config(extra);
        s::List learned{s::Value{s::Object{{2, n(1)}, {3, n(5)}}}};
        receiver.world.bind({{1, n(17)}, {3, n(0)}, {4, n(0)}, {5, n(35)}, {12, n(kField)}, {13, n(1000)}, {14, n(1000)}, {16, n(100)}, {17, n(100)}, {18, n(100)}, {19, n(100)},
            {20, n(100)}, {21, n(100)}, {25, n(60)}, {28, s::Value{learned}}, {41, n(0)}, {7, n(0)}, {45, n(1)}, {48, n(0)}, {50, n(12)}, {51, n(1)}, {55, n(0)},
            {10, n(0)}, {15, n(0)}, {9, n(0)}, {26, s::Value{s::List{}}}, {36, s::Value{s::List{}}}});
        check(receiver.world.goods.storage.replace(0, {}), "túi trống");
    }
    void config(const std::string& extra = "") {
        brain->set_behavior_config(behavior(R"({"activity_army":true,"activity_order":["army","main_quest"],"food_buy":false,"potion":false,"mount_use":false,"revive_per_hour":1)" + extra + "}"));
    }
    template<class F> void with(F&& f) {
        const c::CoreStateView view{id, &receiver.world, now, false, state ? &*state : nullptr};
        const c::WorkerBudget budget{id, 1, 0, 4096, 1, true, true, true};
        const c::StartIntent start = [&](const c::ProtocolRequest& r, const std::string&) { if (!open.empty()) return false; open = r.intent_id; open_kind = r.capability_id; kinds.push_back(open_kind); return true; };
        const c::FinishIntent finish = [&](const c::ProtocolOutcome& o, const c::SessionIdentity&, const std::string&, bool) {
            if (o.request.intent_id != open) return false;
            if (o.phase != c::RequestPhase::indeterminate) open.clear();
            return true; };
        const c::Send send = [&](int command, std::span<const std::uint8_t> b) {
            out.push_back({command, s::Bytes(b.begin(), b.end())}); wire.push_back(command); bodies.emplace_back(b.begin(), b.end());
            if (command == 50155) asks.push_back(bodies.back());
            return true; };
        c::GameIo io{view, budget, receiver, schema, now, start, finish, send};
        f(io);
    }
    void feed(int command, s::Bytes body) {
        s::Frame frame{command, std::move(body)};
        auto event = receiver.world.receive(frame, schema, true, I(now));
        with([&](c::GameIo& io) { brain->observe(frame, event, io); });
    }
    void message(int command, std::string_view name, s::Object values) { auto body = s::encode_message(schema, name, values); check(bool(body), "gói server thử"); feed(command, std::move(*body)); }
    void dojo(int stage, int done, int total, c::DojoNext next = c::DojoNext::none) {
        state.emplace();
        state->stage = stage; state->done = done; state->total = total; state->next = next; state->faction = state->route = stage ? 1 : 0;
        feed(50155, {});
    }
    void mob(I actor, int monster, I life = 100000) { receiver.world.population.monsters[actor] = std::make_shared<ktmcore::state::Entity>(s::Object{{1, n(actor)}, {6, n(1060)}, {7, n(1000)}, {9, n(life)}, {11, n(monster)}, {12, n(2)}}); }
    void serve() {
        auto sent = std::move(out);
        out.clear();
        for (const auto& [command, body] : sent) if (command == 45009) {
            auto row = s::decode_message(schema, "c2_g_use_skill", body, {1});
            I target = 0;
            for (auto& [tag, v] : *row) if (tag == 3) target = std::get<I>(v.data);
            message(45009, "g2_c_use_skill_result", {{1, n(19)}, {2, n(1000)}, {3, n(1000)}});
            auto& e = *receiver.world.population.monsters.at(target);
            e.set(9, e.number(9) - 10); hit = int(e.number(11));
            message(45014, "skill_result", {{1, n(17)}, {2, n(target)}, {3, n(4)}, {4, n(10)}, {5, n(e.number(9))}});
        }
        feed(116, {});
    }
    int hit = 0;   // mã quái vừa đánh
    void step() { now += 50; with([&](c::GameIo& io) { check(brain->tick(io) != c::TickResult::failed, "bộ não không dừng: " + brain->status().reason); }); serve(); }
    void run(std::uint64_t ms) { for (const auto end = now + ms; now < end;) step(); }
    [[nodiscard]] long count(int command) const { return std::count(wire.begin(), wire.end(), command); }
};

static void as_before() {
    // Ba bot giống nhau: không Dojo.xml; có Dojo.xml mà server chưa gửi 50155; có Dojo.xml và đã qua chuỗi. Gói gửi đi phải trùng từng byte.
    Rig plain(false), quiet(true), done(true);
    done.dojo(0, 0, 0);
    Rig old_xml(false);
    old_xml.dojo(2, 0, 2);   // server mở chuỗi mà bot chưa có Dojo.xml: không can thiệp
    old_xml.state->faction = 0;
    for (auto* r : {&plain, &quiet, &done, &old_xml}) { r->mob(101, kOther); r->run(8000); }
    check(plain.count(45009) > 3 && plain.ran.army > 50 && plain.ran.outfit > 3 && plain.ran.gifts > 0, "bot thường vẫn làm mọi việc");
    for (auto* r : {&quiet, &done, &old_xml})
        check(r->wire == plain.wire && r->bodies == plain.bodies && r->kinds == plain.kinds && r->ran == plain.ran && r->brain->activity() == plain.brain->activity(), "không ở trong chuỗi: y như cũ");
}
static void only_dojo() {
    Rig r(true);
    r.receiver.world.character.role.set(48, 9); r.receiver.world.character.role.set(49, 9);   // điểm chưa cộng
    r.dojo(2, 0, 2);
    r.mob(101, kOther); r.mob(102, kFoe);
    r.run(10000);
    check(r.brain->activity() == "dojo" && r.hit == kFoe && r.count(45009) > 3, "đánh đúng quái của chuỗi");
    check(r.ran == Counts{}, "Outfitter, Crafter, Nghĩa Quân, quà không được lượt");
    const std::set<int> allowed{45009, 107, 112, 413, 160, 123, 50155, 50011};
    for (const int x : r.wire) check(allowed.contains(x), "gói lạ trong chuỗi: " + std::to_string(x));
    check(r.brain->status().reason.find("chặng 2") != std::string::npos, "lý do của dojo lên dashboard: " + r.brain->status().reason);
    // Tắt khóa: đứng yên, việc khác vẫn dừng.
    r.config(R"(,"activity_dojo":false)");
    r.run(1000);
    const auto before = r.count(45009);
    r.run(5000);
    check(r.count(45009) == before && r.ran == Counts{} && r.brain->status().reason == "đang ở Thiên Võ Đường nhưng hoạt động này đang tắt", "tắt giữa chuỗi: đứng yên, báo lý do: " + r.brain->status().reason);
    r.config(); r.run(3000);
    check(r.count(45009) > before, "bật lại thì đánh tiếp");
    // Bái sư xong: việc thường chạy lại.
    r.dojo(3, 0, 0, c::DojoNext::join); r.run(3000);
    check(r.asks == std::vector<std::string>{"3:1:1"} && r.open_kind == "dojo.join", "xin bái sư");
    r.dojo(0, 0, 0); r.run(20000);
    check(r.ran.army > 10 && r.ran.outfit > 0 && r.hit == kOther && r.brain->activity() == "army", "hết chuỗi: chọn việc như thường");
}
static void moved_by_server() {
    Rig r(true);
    r.dojo(1, 0, 0, c::DojoNext::go); r.run(1000);
    check(r.asks == std::vector<std::string>{"2:0:0"}, "xin đi, một lần");
    r.dojo(1, 0, 0, c::DojoNext::go);
    const std::string text = "17:" + std::to_string(kTown) + ":100:100:0:0";
    r.feed(162, s::Bytes(text.begin(), text.end()));
    const auto entry = r.brain->region_entry();
    check(entry && entry->cause == "dojo" && entry->destination_map == kTown, "162 là của dojo");
    r.step();
    check(r.count(123) == 1 && r.open_kind == "dojo.map", "trả lời ngay nhịp sau");
    r.message(123, "scmap_change", {{1, n(17)}, {2, n(-1)}, {3, n(kTown)}, {4, n(100)}, {5, n(100)}, {6, n(0)}, {7, n(-1)}, {8, n(0)}});
    bool ok = false;
    r.with([&](c::GameIo& io) { ok = r.brain->region_entered(io); });
    check(ok && r.open.empty(), "vào đúng map, không coi là lạc");
}
static void keeps_rising() {   // revive_per_hour là 1, ngã bốn lần
    Rig r(true);
    r.dojo(2, 0, 2); r.mob(102, kFoe); r.run(1000);
    for (int i = 1; i <= 4; ++i) {
        auto& role = r.receiver.world.character.role;
        role.set(16, 0);
        r.message(50010, "g2_c_show_revive_frame", {{1, {std::string("Trọng thương")}}, {2, {false}}});
        r.run(2000);
        check(r.count(50011) == i && r.open_kind == "dojo.revive", "đứng dậy lần " + std::to_string(i) + ", lệnh: " + r.open_kind);
        role.set(16, 100); r.feed(116, {});
        const auto hits = r.count(45009);
        r.run(3000);
        check(r.count(45009) > hits, "đánh tiếp sau lần " + std::to_string(i) + ": " + r.brain->status().reason);
    }
}
static void trial_faction() {   // thẻ 4 mang phái đang thử: không phải đã vào phái
    Rig r(true);
    r.receiver.world.character.role.set(4, 1);
    c::OpenIntent join;
    join.request.capability_id = "build.join_faction"; join.before_state = "faction=1";
    r.dojo(2, 0, 2);
    r.with([&](c::GameIo& io) { check(r.brain->judge_intent(join, io).phase != c::RequestPhase::confirmed, "đang thử: chưa vào phái"); });
    r.dojo(0, 0, 0);
    r.with([&](c::GameIo& io) { check(r.brain->judge_intent(join, io).phase == c::RequestPhase::confirmed, "đã bái sư: vào phái rồi"); });
    for (const char* kind : {"dojo.choose", "dojo.go", "dojo.join", "dojo.map", "dojo.revive"}) {
        c::OpenIntent old;
        old.request.capability_id = kind;
        r.with([&](c::GameIo& io) { check(r.brain->judge_intent(old, io).phase == c::RequestPhase::rejected, std::string("phiên sau đóng được ") + kind); });
    }
}
int main(int argc, char** argv) { try {
    if (argc < 2) { std::cerr << "usage: dojo_brain_test <repo>/config\n"; return 2; }
    g_config = argv[1];
    as_before(); only_dojo(); moved_by_server(); keeps_rising(); trial_faction();
    std::cout << "gameplay-dojo-brain=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& e) { std::cerr << "gameplay-dojo-brain=FAIL " << e.what() << "\n"; return 1; } }
