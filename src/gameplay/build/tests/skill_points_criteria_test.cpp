// Tiêu chí xong của contract "Bảng kỹ năng" cho phần cộng điểm (AGENTS.md build).
#include "../contract/build.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

namespace c = ktmbot::contracts;
struct Data final : c::GameData {
    std::string sha = std::string(64, 'd');
    std::map<int, c::MapInfo> maps;
    std::vector<c::Gate> gate_list;
    std::vector<c::FactionDef> faction_list;
    std::map<int, c::SkillDef> skill_list;
    std::vector<c::NpcService> joins;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int id) const override { auto it = maps.find(id); return it == maps.end() ? nullptr : &it->second; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<c::FactionDef> factions() const override { return faction_list; }
    const c::SkillDef* skill(int id) const override { auto it = skill_list.find(id); return it == skill_list.end() ? nullptr : &it->second; }
    std::vector<c::NpcService> services(c::NpcServiceKind kind) const override {
        return kind == c::NpcServiceKind::join_faction ? joins : std::vector<c::NpcService>{};
    }
};

int main() try {
    namespace b = ktmbot::gameplay::build;
    using Plan = std::vector<std::pair<int, int>>;
    Data d;
    auto add = [&](int id, int require) { c::SkillDef s; s.id = id; s.require_level = require; s.max_level = 20; d.skill_list[id] = s; };
    add(194, 10); add(768, 40); add(198, 50);
    c::FactionRoute r; r.id = 1; r.skills = {194, 768, 198};
    const std::map<int, int> now{{194, 10}, {768, 5}, {198, 0}};   // ở cấp 55: trần 194 là 20, 768 là 16, 198 là 6
    check(b::plan_wanted_points(d, r, 55, 12, now, {}) == b::plan_skill_points(d, r, 55, 12, now), "không chỉ định: như cũ");
    check(b::plan_wanted_points(d, r, 55, 4, now, {{198, 20}}) == Plan{{198, 4}}, "chiêu chỉ định được cộng trước");
    check(b::plan_wanted_points(d, r, 55, 8, now, {{198, 20}}) == Plan{{198, 6}, {194, 2}}, "tới trần ở cấp hiện tại thì điểm dư theo thứ tự nhánh");
    check(b::plan_wanted_points(d, r, 55, 30, now, {{194, 12}, {768, 0}}) == Plan{{194, 2}, {198, 6}}, "không vượt cấp đã đặt; cấp 0 là không cộng");
    check(b::plan_wanted_points(d, r, 55, 9, now, {{194, 0}, {768, 0}, {198, 0}}).empty(), "không cho cộng chiêu nào: để dành điểm");
    check(b::plan_wanted_points(d, r, 55, 9, now, {{198, 2}, {198, 6}, {194, 0}, {768, 0}}) == Plan{{198, 2}}, "mã lặp: mục đầu có hiệu lực");
    check(b::plan_wanted_points(d, r, 55, 2, now, {{21, 20}}) == Plan{{194, 2}}, "chiêu không thuộc nhánh: bỏ qua");
    std::cout << "gameplay-build-skill-points=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "gameplay-build-skill-points=FAIL " << e.what() << "\n";
    return 1;
}
