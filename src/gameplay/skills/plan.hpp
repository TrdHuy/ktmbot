#pragma once
#include "../build/selection.hpp"
#include <algorithm>
#include <optional>
#include <vector>

namespace ktmbot::gameplay::skills {
struct Allocation {
    int branch=0;
    std::vector<std::pair<int,int>> additions;
    int points_after=0;
};
// Double-check a planned ktmcore SkillTree order against authoritative
// skill list and budget. Server remains the final validator.
[[nodiscard]] inline std::optional<Allocation> validate(
        const progression::Snapshot& observed,const build::Catalog& catalog,
        int branch,const std::vector<std::pair<int,int>>& changes) {
    if (!observed.fresh_for(observed.session) || !observed.skills_loaded ||
        !observed.skill_points || *observed.skill_points<=0 || changes.empty() ||
        !catalog.find(observed.faction) || branch<=0 ||
        (observed.route!=0 && observed.route!=branch)) return {};
    const auto* faction=catalog.find(observed.faction);
    if (catalog.config_sha.empty()) return {};
    auto route=std::find_if(faction->branches.begin(),faction->branches.end(),
                            [&](const build::Branch& b){return b.id==branch;});
    if (route==faction->branches.end()) return {};
    std::int64_t total=0;
    for (const auto& [id,delta]:changes) {
        if (id<=0 || delta<=0 ||
            std::find(route->skill_ids.begin(),route->skill_ids.end(),id)==route->skill_ids.end()) return {};
        const auto* skill=observed.skill(id);
        if (!skill || !skill->can_study) return {};
        total+=delta;
        if (total>*observed.skill_points) return {};
    }
    for (std::size_t i=0;i<changes.size();i++)
        for (std::size_t j=i+1;j<changes.size();j++)
            if (changes[i].first==changes[j].first) return {};
    return Allocation{branch,changes,int(*observed.skill_points-total)};
}
} // namespace ktmbot::gameplay::skills
