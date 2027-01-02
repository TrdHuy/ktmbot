// Đòn báo trước và nội lực của chiêu cho mượn (KiemTheMobile#517, AGENTS.md mục "Đòn báo trước"): Hunter thật với server giả. Mã chỉ là dữ liệu test.
#include "../contract/blast.hpp"
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
#include <sstream>
using namespace t;
namespace g = ktmbot::gameplay;
#define CHECK(ok, why) do { const bool good = (ok); check(good, good ? std::string() : std::string(why) + "\n" + f.out.str()); } while (0)
namespace {
constexpr int kMap = 87, kFoe = 2132, kSkill = 21, kCost = 50;
struct Spot { double x = 0, y = 0; };
double gap(Spot a, Spot b) { return std::hypot(a.x - b.x, a.y - b.y); }

struct Field final : c::GameData {
    Data base;
    std::optional<c::DojoDef> def;
    const std::string& source_sha() const override { return base.sha; }
    const c::MapInfo* map(int id) const override { return base.map(id); }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return base.gate_list; }
    std::optional<int> seek_range(int m) const override { return base.seek_range(m); }
    std::vector<c::MonsterSpawn> spawns(int m) const override { return base.spawns(m); }
    const c::AttackSkill* basic_attack() const override { return base.basic_attack(); }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<c::FactionDef> factions() const override { return base.factions(); }
    const c::SkillDef* skill(int id) const override { return base.skill(id); }
    std::optional<c::DojoDef> dojo() const override { return def; }
};
struct Walker final : g::Mover {
    World* w = nullptr;
    std::vector<g::MoveGoal> goals;
    bool walk = false, there = false, halt = false;
    std::uint64_t last = 0;
    [[nodiscard]] Spot at() const { const auto& r = w->receiver.world.character.role; return {double(r.number(13)), double(r.number(14))}; }
    bool go(const g::MoveGoal& goal) override { goals.push_back(goal); walk = true; there = halt = false; last = w->now; return true; }
    void cancel() override { if (walk) halt = true; }
    bool walking() const override { return walk; }
    bool arrived() const override { return there; }
    std::optional<c::RegionEntry> region_entry() const override { return {}; }
    bool region_entered(const c::GameIo&) override { return false; }
    c::TickResult tick(c::GameIo& io) override {
        if (halt) { halt = walk = false; return c::TickResult::idle; }
        if (!walk) return c::TickResult::idle;
        const Spot to{double(goals.back().at.x), double(goals.back().at.y)}, from = at();
        const double left = gap(from, to), step = 0.25 * double(io.now_ms - last), part = left <= step ? 1 : step / left;
        last = io.now_ms;
        auto& r = w->receiver.world.character.role;
        r.set(13, I(std::lround(from.x + (to.x - from.x) * part)));
        r.set(14, I(std::lround(from.y + (to.y - from.y) * part)));
        if (part >= 1) { walk = false; there = true; }
        return c::TickResult::working;
    }
    void observe(const s::Frame&, const ktmcore::session::WorldEvent&, const c::GameIo&) override {}
    void interrupted(const c::FinishIntent&) override {}
    c::CapabilityStatus status() const override { return {walk || halt, ""}; }
};
struct Sim {
    Walker m;
    World w;
    c::DojoState trial;
    std::shared_ptr<Field> field = std::make_shared<Field>();
    std::unique_ptr<g::Hunter> h;
    std::ostringstream out;
    std::streambuf* old;
    struct Shot { int skill; I target; Spot from; std::uint64_t at; };
    std::vector<Shot> shots;
    std::size_t seen = 0;
    bool mute = false;              // server chưa trả lời đòn nào
    struct Mark { Spot at; int radius; std::uint64_t boom; };
    std::optional<Mark> mark;       // vệt server đang giữ
    int burned = 0;
    explicit Sim(bool walled = false, bool dojo = false) {
        auto schema = s::build_schema({{"c2_g_use_skill", "int int int int int", {}}, {"g2_c_use_skill_result", "int int int", {}},
            {"skill_result", "int int int int int", {}}, {"dynamic_area", "int int int int text int int", {}}});
        check(bool(schema), "schema thử");
        w.schema = *schema;
        m.w = &w;
        auto& map = field->base.add_map(kMap, 50);
        map.width = map.height = 10240; map.cols = map.rows = 512; map.walkable.assign(512 * 512, 1);
        if (walled) for (int x = 0; x < 512; ++x) for (int y = 0; y < 512; ++y) map.walkable[std::size_t(x) * 512 + std::size_t(y)] = std::abs(x - 200) < 5 && std::abs(y - 150) < 5;
        field->base.monsters.push_back({kMap, kFoe, 55, "Quái", true, {{{4000, 3000}, 900, 10}}});
        field->base.attack = c::AttackSkill{1, 140, 0};
        c::SkillDef k;
        k.id = kSkill; k.type = 1; k.damage = k.target_enemy = true; k.range = 200; k.max_level = 20; k.cost_type = 1; k.cost.assign(20, kCost);
        field->base.skill_list[kSkill] = k;
        c::FactionRoute route; route.id = 1; route.skills = {kSkill};
        c::FactionDef f; f.id = 3; f.routes = {route};
        field->base.faction_list = {f};
        if (dojo) { c::DojoDef d; d.max_mana_percent = 4; d.kits = {{3, 1, {kSkill}}}; field->def = d; }
        h = g::combat::make_hunter(field, {m});
        h->set_behavior_config(fixture::behavior(R"({"build_branch":1,"hunt_max_kill_ms":3600000})"));
        w.bind(kMap, 4000, 3000, {}, 52, 3);
        role().fields.emplace_back(19, s::Value{I(100)});
        skills(0);
        check(h->hunt({kMap, kFoe, 40, 0, 0, "517"}), "nhận mục tiêu săn");
        mob(101, {4060, 3000});
        old = std::cout.rdbuf(out.rdbuf());
    }
    ~Sim() { std::cout.rdbuf(old); }
    ktmcore::state::Entity& role() { return w.receiver.world.character.role; }
    void skills(I lent) {
        s::List rows{s::Value{s::Object{{2, {I(1)}}, {3, {I(1)}}}}, s::Value{s::Object{{2, {I(kSkill)}}, {3, {I(10)}}, {9, {lent}}}}};
        std::erase_if(role().fields, [](const auto& x) { return x.first == 28; });
        role().fields.emplace_back(28, s::Value{std::move(rows)});
    }
    void mob(I id, Spot p) {
        w.receiver.world.population.monsters[id] = std::make_shared<ktmcore::state::Entity>(s::Object{
            {1, {id}}, {6, {I(p.x)}}, {7, {I(p.y)}}, {9, {I(200000)}}, {11, {I(kFoe)}}, {12, {I(2)}}, {17, {I(0)}}});
    }
    void area(Spot at, int radius, int delay) {
        w.message(*h, 50050, "dynamic_area", {{1, {I(7)}}, {2, {I(at.x)}}, {3, {I(at.y)}}, {4, {I(4295)}}, {5, {std::string("vệt")}}, {6, {I(radius)}}, {7, {I(delay)}}});
        if (delay > 0) mark = Mark{at, radius, w.now + std::uint64_t(delay)};
    }
    void boom() {
        if (!mark || w.now < mark->boom) return;
        burned += gap(m.at(), mark->at) <= mark->radius;
        mark.reset();
        const std::string text = "7:" + std::to_string(kMap);
        const s::Frame frame{50051, {text.begin(), text.end()}};
        w.with([&](c::GameIo& io) { h->observe(frame, {}, io); return 0; });
    }
    void serve() {
        while (!mute && seen < w.frames.size()) {
            const auto frame = w.frames[seen++];
            if (frame.command != 45009) continue;
            auto row = s::decode_message(w.schema, "c2_g_use_skill", frame.body, {1});
            check(bool(row), "gói đánh");
            I skill = 0, target = 0;
            for (auto& [tag, v] : *row) { if (tag == 1) skill = std::get<I>(v.data); if (tag == 3) target = std::get<I>(v.data); }
            shots.push_back({int(skill), target, m.at(), w.now});
            w.now += 20;
            w.message(*h, 45009, "g2_c_use_skill_result", {{1, {I(19)}}, {2, {I(m.at().x)}}, {3, {I(m.at().y)}}});
            auto& e = *w.receiver.world.population.monsters.at(target);
            const I hp = e.number(9) - 150;
            e.set(9, hp);
            w.now += 50;
            w.message(*h, 45014, "skill_result", {{1, {I(17)}}, {2, {target}}, {3, {I(4)}}, {4, {I(150)}}, {5, {hp}}});
        }
    }
    void step() { check(w.tick(*h, 50) != c::TickResult::failed, "không dừng hẳn\n" + out.str()); serve(); boom(); }
    void run(double seconds) { for (const auto end = w.now + std::uint64_t(seconds * 1000); w.now < end;) step(); }
    void attacks(std::size_t n) { for (const auto end = w.now + 20000; shots.size() < n && w.now < end;) step(); }
    [[nodiscard]] long said(const std::string& line) const {
        long n = 0;
        const auto all = out.str();
        for (std::size_t at = 0; (at = all.find(line, at)) != std::string::npos; ++at) ++n;
        return n;
    }
};

void steps_out() {
    Sim f;
    f.attacks(3);
    CHECK(f.shots.size() == 3 && f.shots.back().target == 101 && f.m.goals.empty(), "đang đánh tại chỗ");
    f.mob(102, {4000, 3190});   // gần lối ra hơn con đang đánh: không được đổi con
    const Spot at = f.m.at();
    f.area(at, 120, 1500);
    for (int i = 0; i < 3 && f.m.goals.empty(); ++i) f.step();   // đòn vừa ra còn phải đóng
    CHECK(!f.m.goals.empty() && f.h->status().busy, "đi ngay, đang né thì bận");
    const auto before = f.shots.size();
    while (f.mark) f.step();
    CHECK(f.burned == 0 && gap(f.m.at(), at) > 120, "ra ngoài trước lúc nổ");
    for (std::size_t i = before; i < f.shots.size(); ++i) CHECK(gap(f.shots[i].from, at) > 120 + g::combat::kBlastMargin, "không đánh khi còn trong vệt");
    CHECK(f.said("main-hunt=DODGE blast=7 radius=120") == 1, "ghi log một lần");
    f.attacks(before + 3);
    CHECK(f.shots.size() == before + 3 && f.shots.back().target == 101, "nổ xong đánh lại đúng con cũ");
    CHECK(f.said("UNREACHABLE") == 0 && f.said("TOO-STRONG") == 0, "né không tính là thua hay kẹt");
}
void plain_area() {
    Sim f;
    f.attacks(2);
    f.area(f.m.at(), 120, 0);
    const auto before = f.shots.size();
    f.run(3);
    CHECK(f.m.goals.empty() && f.shots.size() > before + 1 && f.said("DODGE") == 0, "khu vực không hẹn nổ: đánh như thường");
}
void waits_for_reply() {   // đòn đã gửi: chờ server trả lời rồi mới đi
    Sim f;
    f.attacks(2);
    f.mute = true;
    for (int i = 0; i < 60 && f.seen == f.w.frames.size(); ++i) f.step();
    CHECK(f.seen < f.w.frames.size(), "đang chờ trả lời một đòn");
    const auto closed = f.w.finished.size();
    f.area(f.m.at(), 120, 1500);
    for (int i = 0; i < 4; ++i) f.step();
    CHECK(f.m.goals.empty() && f.w.finished.size() == closed, "chưa trả lời thì chưa đi, chưa bỏ đòn");
    f.mute = false;
    while (f.mark) f.step();
    CHECK(!f.m.goals.empty() && f.burned == 0, "trả lời xong thì ra kịp");
    CHECK(f.w.finished.size() > closed && f.w.finished[closed] == c::RequestPhase::confirmed, "đòn đó đóng bằng kết quả của server");
}
void no_way_out() {
    Sim f(true);
    f.attacks(2);
    f.area(f.m.at(), 180, 1500);
    const auto before = f.shots.size();
    while (f.mark) f.step();
    CHECK(f.m.goals.empty() && f.shots.size() > before && f.said("main-hunt=DODGE-NONE blast=7") == 1, "không có lối ra: đánh tiếp, ghi log");
}
void keeps_away() {   // vệt nằm quanh con quái ở xa: chờ nổ xong mới lại gần
    Sim f;
    f.w.receiver.world.population.monsters.clear();
    f.mob(103, {4500, 3000});
    f.area({4500, 3000}, 220, 1500);
    while (f.mark) { f.step(); CHECK(gap(f.m.at(), {4500, 3000}) > 220, "không đi vào vệt"); }
    CHECK(f.shots.empty() && f.m.goals.empty(), "chưa tới nơi, cũng không đi rồi dừng liên tục");
    f.attacks(2);
    CHECK(f.shots.size() == 2 && f.shots.back().target == 103 && f.said("UNREACHABLE") == 0, "nổ xong thì tới đánh");
}
void turns_back() {   // đang đi tới quái thì vệt hiện giữa đường
    Sim f;
    f.w.receiver.world.population.monsters.clear();
    f.mob(103, {4900, 3000});
    f.run(0.6);
    CHECK(!f.m.goals.empty() && f.m.at().x > 4000, "đang đi tới quái");
    f.area({4450, 3000}, 180, 1500);
    while (f.mark) f.step();
    CHECK(f.burned == 0, "không băng qua vệt");
    f.attacks(1);
    CHECK(f.shots.size() == 1 && f.shots[0].target == 103, "nổ xong đi tiếp tới đúng con đó");
}
void banned_map() {   // map của chuỗi cấm ra chiêu theo MapSetting, server vẫn cho người trong chuỗi đánh
    const auto shots = [](bool def, bool packet, int stage) {
        Sim f(false, def);
        f.field->base.maps[kMap].allow_attack = false;
        if (def) { c::DojoStep x; x.kind = c::DojoStepKind::kill; x.map = kMap; f.field->def->stages = {{1, {x}}}; }
        f.h = g::combat::make_hunter(f.field, {f.m});
        f.h->set_behavior_config(fixture::behavior(R"({"build_branch":1})"));
        f.trial.stage = stage;
        if (packet) f.w.dojo = &f.trial;
        g::HuntGoal goal{kMap, kFoe, 0, 0, 0, "dojo"};
        goal.special = true; goal.areas = {{{4060, 3000}, 0, 1}};
        for (int i = 0; i < 100; ++i) { (void)f.h->hunt(goal); f.step(); }
        return f.shots.size();
    };
    check(shots(true, true, 1) > 3, "trong chuỗi: đánh được");
    check(shots(true, true, 0) == 0 && shots(true, false, 1) == 0 && shots(false, true, 1) == 0, "ngoài chuỗi: map cấm thì không đánh, như cũ");
}
void lent_skill() {
    const auto first = [](bool def, bool packet, int stage, I lent, I mp) {
        Sim f(false, def);
        f.skills(lent);
        f.role().set(18, mp);
        f.trial.stage = stage; f.trial.faction = 3; f.trial.route = 1;
        if (packet) f.w.dojo = &f.trial;
        f.attacks(1);
        CHECK(f.shots.size() == 1, "có đánh");
        return f.shots[0].skill;
    };
    check(first(true, true, 3, 10, 0) == kSkill, "trong chuỗi: hết nội lực vẫn dùng chiêu thử");
    check(first(true, true, 0, 8, 4) == kSkill && first(true, true, 0, 8, 3) == 1, "sau bái sư: tốn nhiều nhất MaxManaPercent của nội lực tối đa");
    check(first(true, true, 0, 0, 40) == 1, "hết phần cho mượn: tốn như thường");
    check(first(false, true, 3, 10, 40) == 1 && first(true, false, 3, 10, 40) == 1, "không có Dojo.xml hoặc chưa có 50155: như cũ");
}
}
int main() { try {
    steps_out(); plain_area(); waits_for_reply(); no_way_out(); keeps_away(); turns_back(); banned_map(); lent_skill();
    std::cout << "blast=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& e) { std::cerr << "blast=FAIL " << e.what() << "\n"; return 1; } }
