// Tiêu chí xong của PR cài đặt module combat (contract B4, architecture §9): attack_skills chọn kỹ năng phái đã học.
// Chỉ build khi bật -DKTMBOT_B4_CRITERIA=ON; PR cài đặt bỏ cờ này. Ca Minh Giáo lấy từ lần chạy thật trên QA: bot cấp
// 12 chỉ đánh thường 15 sát thương/đòn vì kỹ năng nhánh chùy cần cầm chùy (WeaponLimit 16). Dữ liệu giả theo đúng
// SkillData.xml thật (FactionID/SubID = 0, nhánh tra Faction.xml), không phải danh sách duyệt tay.
#include "../contract/combat.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace k = ktmbot::gameplay::combat;

static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

struct Data final : c::GameData {
    std::string sha = std::string(64, 'k');
    std::vector<c::Gate> gate_list;
    std::vector<c::FactionDef> faction_list;
    std::map<int, c::SkillDef> skill_list;
    c::AttackSkill basic{1, 140, 0};
    bool has_basic = true;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int) const override { return nullptr; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return has_basic ? &basic : nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<c::FactionDef> factions() const override { return faction_list; }
    const c::SkillDef* skill(int id) const override { auto it = skill_list.find(id); return it == skill_list.end() ? nullptr : &it->second; }
};

static c::SkillDef attack(int id, int require, int weapon, bool horse = false) {
    c::SkillDef s;
    s.id = id; s.type = 1; s.damage = true; s.target_enemy = true; s.require_level = require; s.weapon_limit = weapon; s.horse_limit = horse;
    s.max_level = 20;
    return s;   // faction = route = 0 như SkillData.xml thật
}

int main() try {
    Data d;
    c::SkillDef passive; passive.id = 196; passive.type = 3; passive.require_level = 20;
    c::SkillDef aura = attack(197, 40, 0); aura.aura = true;
    d.skill_list = {{194, attack(194, 10, 16)}, {196, passive}, {197, aura}, {199, attack(199, 30, 0)}, {768, attack(768, 20, 11, true)},
                    {205, attack(205, 10, 12)}};
    c::FactionRoute mace; mace.id = 1; mace.physical = true; mace.skills = {194, 196, 199, 768, 197};
    c::FactionRoute sword; sword.id = 2; sword.skills = {205};
    c::FactionDef minh; minh.id = 11; minh.routes = {mace, sword};
    d.faction_list = {minh};

    using V = std::vector<int>;
    k::CastContext ctx;
    ctx.faction = 11; ctx.route = 1; ctx.learned = {{194, 1}, {196, 1}, {197, 1}, {199, 0}, {768, 2}, {205, 3}};
    check(k::attack_skills(d, ctx) == V{768, 1}, "không cầm vũ khí: chỉ kỹ năng tay không (11) và đòn thường");
    ctx.weapon_category = 16;
    check(k::attack_skills(d, ctx) == V{194, 1}, "cầm chùy: kỹ năng chùy; 11 không dùng khi cầm vũ khí khác loại");
    ctx.learned[199] = 1;
    check(k::attack_skills(d, ctx) == V{199, 194, 1}, "require_level lớn trước; chưa học (cấp 0), bị động, aura không tính");
    ctx.weapon_category = -1; ctx.riding = true; ctx.learned[199] = 0;
    check(k::attack_skills(d, ctx) == V{1}, "HorseLimit khi cưỡi");
    ctx.riding = false; ctx.route = 2; ctx.weapon_category = 12;
    check(k::attack_skills(d, ctx) == V{205, 1}, "chỉ kỹ năng của nhánh mình, dù đã học kỹ năng nhánh khác");
    ctx.faction = 0; ctx.route = 0;
    check(k::attack_skills(d, ctx) == V{1}, "chưa vào phái: đòn thường");
    d.has_basic = false;
    check(k::attack_skills(d, ctx).empty(), "không có đòn thường thì không thêm");
    // Hai kỹ năng cùng require_level: cấp đã học lớn trước, rồi thứ tự trong nhánh.
    d.has_basic = true;
    d.skill_list[194] = attack(194, 30, 0);
    ctx.faction = 11; ctx.route = 1; ctx.weapon_category = -1; ctx.learned = {{194, 1}, {199, 3}};
    check(k::attack_skills(d, ctx) == V{199, 194, 1}, "cùng cấp yêu cầu: cấp đã học lớn trước");
    ctx.learned = {{194, 2}, {199, 2}};
    check(k::attack_skills(d, ctx) == V{194, 199, 1}, "bằng nhau: thứ tự trong Faction.xml");

    std::cout << "combat-b4-criteria=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << "\n";
    return 1;
}
