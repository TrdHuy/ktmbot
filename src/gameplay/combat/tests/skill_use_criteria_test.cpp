// Tiêu chí xong của contract "Dùng hết chiêu đã học" (AGENTS.md combat). Số liệu kỹ năng theo SkillData.xml thật của Đường Môn,
// Minh Giáo và Côn Lôn; dữ liệu giả chỉ giữ các trường quy tắc dùng tới.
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

static c::SkillDef make(int id, int type, int require, bool self, bool aura) {
    c::SkillDef s;
    s.id = id; s.type = type; s.require_level = require; s.max_level = 20;
    s.target_self = self; s.target_enemy = !self; s.damage = !self; s.aura = aura;
    return s;
}

int main() try {
    using V = std::vector<int>;
    Data d;
    c::SkillDef passive = make(60, 3, 20, true, false);
    c::SkillDef dash = make(64, 1, 30, false, false); dash.damage = dash.target_enemy = false;   // khinh công: không có TargetType
    d.skill_list = {{59, make(59, 5, 10, false, false)}, {60, passive}, {64, dash}, {61, make(61, 4, 40, true, true)},
                    {855, make(855, 4, 110, true, true)}, {177, make(177, 2, 40, true, false)}, {180, make(180, 2, 70, true, false)}};
    c::FactionRoute route; route.id = 1; route.skills = {59, 60, 64, 177, 61, 180, 855};
    c::FactionDef faction; faction.id = 3; faction.routes = {route};
    d.faction_list = {faction};
    k::CastContext ctx;
    ctx.faction = 3; ctx.route = 1;
    ctx.learned = {{59, 20}, {60, 10}, {64, 10}, {61, 13}, {177, 14}, {180, 0}, {855, 0}};

    check(k::support_skills(d, ctx) == V{61, 177}, "vòng sáng trước, rồi chiêu bổ trợ; bỏ tấn công, bị động, khinh công, chưa học");
    ctx.learned[855] = 1; ctx.learned[180] = 1;
    check(k::support_skills(d, ctx) == V{855, 177, 180}, "chỉ một vòng sáng, cấp yêu cầu cao nhất");
    d.skill_list[177].weapon_limit = 13; d.skill_list[180].horse_limit = true; ctx.weapon_category = 12; ctx.riding = true;
    check(k::support_skills(d, ctx) == V{855}, "sai vũ khí hoặc đang cưỡi thì không dùng");
    ctx.faction = 0;
    check(k::support_skills(d, ctx).empty(), "chưa vào phái thì không có");

    using Hits = std::map<int, std::vector<std::int64_t>>;
    auto hits = [](std::int64_t value, std::size_t n = k::kSkillSamples) { return std::vector<std::int64_t>(n, value); };
    check(k::order_by_damage({24, 21}, Hits{}) == V{24, 21}, "chưa đo gì: giữ thứ tự cũ");
    check(k::order_by_damage({24, 21}, Hits{{24, hits(300)}, {21, hits(520)}}) == V{21, 24}, "chiêu cấp 50 mới có ít điểm đánh nhẹ hơn thì đứng sau");
    check(k::order_by_damage({24, 21}, Hits{{24, hits(300)}, {21, hits(520, k::kSkillSamples - 1)}}) == V{21, 24}, "chưa đủ đòn thì được đo trước");
    check(k::order_by_damage({24, 21}, Hits{{24, hits(520)}, {21, hits(520)}}) == V{24, 21}, "bằng nhau: giữ thứ tự cũ");
    auto missed = hits(0); missed[0] = 2000;
    check(k::order_by_damage({24, 21}, Hits{{24, missed}, {21, hits(520)}}) == V{21, 24}, "đòn hụt tính là 0");

    const V empty(k::kSkillBarSlots, -1);
    check(k::fill_skill_bar(empty, {199, 194}) == V{199, 194, -1, -1, -1, -1, -1, -1, -1, -1}, "thanh trống: xếp theo thứ tự");
    check(k::fill_skill_bar({}, {194}).size() == k::kSkillBarSlots, "server chưa có thanh: vẫn đủ mười ô");
    check(k::fill_skill_bar({-1, 194, 6, -1, -1, -1, -1, -1, -1, -1}, {199, 194, 198}) == V{199, 194, 6, 198, -1, -1, -1, -1, -1, -1},
          "không dời, không xóa ô người chơi đã đặt; không lặp chiêu");
    const V full{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    check(k::fill_skill_bar(full, {199}) == full, "hết ô thì thôi");
    std::cout << "gameplay-combat-skill-use=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "gameplay-combat-skill-use=FAIL " << e.what() << "\n";
    return 1;
}
