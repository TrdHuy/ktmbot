// attack_skills (contract B4): kỹ năng tấn công phái đã học, đúng vũ khí đang cầm, mạnh nhất trước.
// Server kiểm ở KTSkillManager.cs:283-360 (UseSkill_CheckCondition): bị động, sai vũ khí, sai phái/nhánh, đang cưỡi.
#include "contract/combat.hpp"
#include <algorithm>
#include <tuple>

namespace ktmbot::gameplay::combat {

std::vector<int> attack_skills(const contracts::GameData& data, const CastContext& context) {
    struct Pick { int id, require, level; std::size_t order; };
    std::vector<Pick> picks;
    const auto factions = data.factions();   // trả theo giá trị: giữ lại để con trỏ nhánh còn hợp lệ
    const contracts::FactionRoute* route = nullptr;
    if (context.faction > 0)
        for (const auto& faction : factions)
            if (faction.id == context.faction)
                for (const auto& r : faction.routes)
                    if (r.id == context.route) route = &r;
    if (route) {
        for (std::size_t i = 0; i < route->skills.size(); ++i) {
            const int id = route->skills[i];
            const auto learned = context.learned.find(id);
            if (learned == context.learned.end() || learned->second <= 0) continue;
            const auto* skill = data.skill(id);
            if (!skill || !skill->damage || !skill->target_enemy || skill->type == 3 || skill->type == -1 || skill->aura)
                continue;
            if (skill->weapon_limit == 11) {
                if (context.weapon_category != -1 && context.weapon_category != 11) continue;
            } else if (skill->weapon_limit != 0 && skill->weapon_limit != context.weapon_category) continue;
            if (skill->horse_limit && context.riding) continue;
            if (std::any_of(picks.begin(), picks.end(), [&](const Pick& p) { return p.id == id; })) continue;
            picks.push_back({id, skill->require_level, learned->second, i});
        }
    }
    std::stable_sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) {
        return std::tuple{-a.require, -a.level, a.order} < std::tuple{-b.require, -b.level, b.order};
    });
    std::vector<int> out;
    for (const auto& p : picks) out.push_back(p.id);
    if (const auto* basic = data.basic_attack()) out.push_back(basic->id);
    return out;
}
} // namespace ktmbot::gameplay::combat
