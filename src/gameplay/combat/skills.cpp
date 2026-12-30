// attack_skills (contract B4): kỹ năng tấn công phái đã học, đúng vũ khí đang cầm, mạnh nhất trước.
// Server kiểm ở KTSkillManager.cs:283-360 (UseSkill_CheckCondition): bị động, sai vũ khí, sai phái/nhánh, đang cưỡi.
// cast_shortage (contract nội lực): thiếu sinh lực, nội lực, thể lực theo SkillDef::cost (KTSkillManager.cs:383-402).
#include "contract/combat.hpp"
#include <algorithm>
#include <utility>
#include <numeric>
#include <tuple>

namespace ktmbot::gameplay::combat {

namespace {
struct Pick { int id, require, level; bool aura; };

// Chiêu của nhánh đã học, đúng vũ khí đang cầm, dùng được lúc đang cưỡi hay không, và thỏa want. Theo thứ tự route.skills.
template <class Want>
std::vector<Pick> usable_skills(const contracts::GameData& data, const CastContext& context, Want want) {
    std::vector<Pick> picks;
    const auto factions = data.factions();   // trả theo giá trị: giữ lại để con trỏ nhánh còn hợp lệ
    const contracts::FactionRoute* route = nullptr;
    if (context.faction > 0)
        for (const auto& faction : factions)
            if (faction.id == context.faction)
                for (const auto& r : faction.routes)
                    if (r.id == context.route) route = &r;
    if (!route) return picks;
    for (const int id : route->skills) {
        const auto learned = context.learned.find(id);
        if (learned == context.learned.end() || learned->second <= 0) continue;
        const auto* skill = data.skill(id);
        if (!skill || skill->type == 3 || skill->type == -1 || !want(*skill)) continue;
        if (skill->weapon_limit == 11) {
            if (context.weapon_category != -1 && context.weapon_category != 11) continue;
        } else if (skill->weapon_limit != 0 && skill->weapon_limit != context.weapon_category) continue;
        if (skill->horse_limit && context.riding) continue;
        if (std::any_of(picks.begin(), picks.end(), [&](const Pick& p) { return p.id == id; })) continue;
        picks.push_back({id, skill->require_level, learned->second, skill->aura});
    }
    return picks;
}

// Cấp yêu cầu lớn trước, rồi cấp đã học lớn trước; bằng nhau giữ thứ tự nhánh.
bool stronger(const Pick& a, const Pick& b) { return std::tuple{a.require, a.level} > std::tuple{b.require, b.level}; }
} // namespace

std::vector<int> attack_skills(const contracts::GameData& data, const CastContext& context) {
    auto picks = usable_skills(data, context, [](const contracts::SkillDef& s) { return s.damage && s.target_enemy && !s.aura; });
    std::stable_sort(picks.begin(), picks.end(), stronger);
    std::vector<int> out;
    for (const auto& p : picks) out.push_back(p.id);
    if (const auto* basic = data.basic_attack()) out.push_back(basic->id);
    return out;
}

// Contract dùng hết chiêu đã học (KiemTheMobile#336).
std::vector<int> support_skills(const contracts::GameData& data, const CastContext& context) {
    const auto picks = usable_skills(data, context, [](const contracts::SkillDef& s) { return s.target_self && !s.damage; });
    const Pick* aura = nullptr;
    for (const auto& p : picks)
        if (p.aura && (!aura || stronger(p, *aura))) aura = &p;
    std::vector<int> out;
    if (aura) out.push_back(aura->id);
    for (const auto& p : picks)
        if (!p.aura) out.push_back(p.id);
    return out;
}

// Chiêu chỉ để người chơi bấm (KiemTheMobile#336). Không damage nên attack_skills không lấy, không target_self với khinh công và
// không trùng TargetType với khống chế nên support_skills cũng không: bot không có đường nào ra các chiêu này.
std::vector<int> player_only_skills(const contracts::GameData& data, const CastContext& context) {
    std::vector<int> out;
    const auto add = [&](auto want) {
        auto picks = usable_skills(data, context, [&](const contracts::SkillDef& s) { return !s.damage && !s.aura && want(s); });
        std::stable_sort(picks.begin(), picks.end(), stronger);
        for (const auto& p : picks) out.push_back(p.id);
    };
    add([](const contracts::SkillDef& s) { return s.type == 1 && !s.target_enemy && !s.target_self; });   // khinh công
    add([](const contracts::SkillDef& s) { return s.target_enemy; });                                    // khống chế
    return out;
}

std::vector<int> order_by_damage(const std::vector<int>& skills, const std::map<int, std::vector<std::int64_t>>& hits) {
    std::map<int, double> average;   // chỉ chiêu đã đủ số đòn
    for (const auto& [id, damage] : hits)
        if (damage.size() >= kSkillSamples)
            average[id] = std::accumulate(damage.begin(), damage.end(), 0.0) / double(damage.size());
    auto out = skills;
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) {
        const auto x = average.find(a), y = average.find(b);
        if (x == average.end() || y == average.end()) return x == average.end() && y != average.end();
        return x->second > y->second;
    });
    return out;
}

std::vector<int> fill_skill_bar(const std::vector<int>& current, const std::vector<int>& wanted) {
    auto bar = current;
    bar.resize(kSkillBarSlots, -1);
    for (const int id : wanted) {
        if (std::find(bar.begin(), bar.end(), id) != bar.end()) continue;
        const auto free = std::find(bar.begin(), bar.end(), -1);
        if (free == bar.end()) break;
        *free = id;
    }
    return bar;
}

// Contract ô chính trên thanh kỹ năng (KiemTheMobile#414).
int main_slot_skill(const std::vector<int>& attacks, const std::map<int, std::int64_t>& cooldown_ms) {
    const auto wait = [&](int id) { const auto it = cooldown_ms.find(id); return it == cooldown_ms.end() ? std::int64_t(0) : std::max<std::int64_t>(it->second, 0); };
    const auto best = std::min_element(attacks.begin(), attacks.end(), [&](int a, int b) { return wait(a) < wait(b); });
    return best == attacks.end() ? 0 : *best;
}

std::vector<int> set_main_slot(const std::vector<int>& current, int skill, const std::vector<int>& attacks) {
    auto bar = current;
    bar.resize(kSkillBarSlots, -1);
    if (skill <= 0 || bar.front() == skill) return bar;
    if (bar.front() != -1 && std::find(attacks.begin(), attacks.end(), bar.front()) == attacks.end()) return bar;
    auto from = std::find(bar.begin(), bar.end(), skill);
    if (from == bar.end()) {
        if (bar.front() == -1) { bar.front() = skill; return bar; }
        from = std::find(bar.begin(), bar.end(), -1);
        if (from == bar.end()) return bar;
    }
    *from = std::exchange(bar.front(), skill);
    return bar;
}

// Contract bảng kỹ năng (KiemTheMobile#340).
std::vector<int> choose_skills(const std::vector<int>& skills, const std::vector<int>& priority, const std::vector<int>& off) {
    const auto in = [](const std::vector<int>& list, int id) { return std::find(list.begin(), list.end(), id) != list.end(); };
    std::vector<int> out;
    const auto take = [&](int id) { if (!in(off, id) && !in(out, id)) out.push_back(id); };
    for (const int id : priority) if (in(skills, id)) take(id);
    for (const int id : skills) take(id);
    return out;
}

std::vector<int> pin_skill_bar(const std::vector<int>& current, const std::map<int, int>& pins, const std::vector<int>& learned) {
    auto bar = current;
    bar.resize(kSkillBarSlots, -1);
    std::map<int, int> valid;   // ô (từ 0) -> chiêu
    for (const auto& [slot, id] : pins)
        if (slot >= 1 && slot <= int(kSkillBarSlots) && std::find(learned.begin(), learned.end(), id) != learned.end())
            valid[slot - 1] = id;
    for (std::size_t i = 0; i < bar.size(); ++i) {
        if (const auto pin = valid.find(int(i)); pin != valid.end()) bar[i] = pin->second;
        else if (std::any_of(valid.begin(), valid.end(), [&](const auto& p) { return p.second == bar[i]; })) bar[i] = -1;
    }
    return bar;
}

// Contract nội lực: đúng phép so của server (KTSkillManager.cs:383-402), chi phí theo cấp hiệu lực = cấp + bonus.
std::optional<int> cast_shortage(const contracts::GameData& data, int skill, int level, int bonus, const Vitals& vitals) {
    const auto* def = data.skill(skill);
    if (!def || def->cost.empty() || level <= 0) return std::nullopt;
    const int effective = level + bonus;
    if (effective < 1 || effective > static_cast<int>(def->cost.size())) return std::nullopt;
    const std::int64_t need = def->cost[static_cast<std::size_t>(effective - 1)];
    switch (def->cost_type) {
    case 0: return vitals.hp < need ? std::optional<int>(17) : std::nullopt;        // Not_Enough_Life
    case 1: return vitals.mp < need ? std::optional<int>(3) : std::nullopt;         // Not_Enough_Mana
    case 2: return vitals.stamina < need ? std::optional<int>(18) : std::nullopt;   // Not_Enough_Stamina
    default: return std::nullopt;
    }
}
} // namespace ktmbot::gameplay::combat
