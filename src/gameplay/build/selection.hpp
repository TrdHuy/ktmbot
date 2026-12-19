#pragma once
#include "../progression/model.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ktmbot::gameplay::build {
struct Branch {int id=0;bool physical=false;std::vector<int> skill_ids;};
struct Faction {
    int id=0, gender_limit=-1, element=0;
    std::vector<Branch> branches;
};
// Caller loads the GameServer's Config/KT_Faction/Faction.xml (same QA asset
// revision) and supplies the verified content SHA. No hardcoded faction table.
struct Catalog {
    std::string config_sha;
    std::map<int,Faction> factions;
    [[nodiscard]] const Faction* find(int id) const noexcept {
        auto i=factions.find(id); return i==factions.end()?nullptr:&i->second;
    }
};
struct SkillPriority {int id=0,target_invested_level=0;};
struct Preference {
    int faction=0,branch=0;
    // Nonnegative relative weights; zero disables spending into a stat.
    // These are operator policy, NOT character points.
    std::array<int,4> attribute_weights{};
    std::vector<SkillPriority> skills;
};
enum class Next {blocked,join_via_quest,choose_branch_with_skill,ready};
struct Decision {Next step=Next::blocked;std::string reason;};

// A join-faction action requires B2's server-observed NPC/quest entitlement;
// there is no authoritative "select faction" TCP command from Client.
[[nodiscard]] inline Decision decide(const progression::Snapshot& observed,
                                     const Catalog& catalog,const Preference& wanted,
                                     std::optional<int> observed_gender) {
    if (!observed.fresh_for(observed.session)) return {Next::blocked,"stale or incomplete role"};
    if (catalog.config_sha.empty()) return {Next::blocked,"faction config SHA not verified"};
    auto faction=catalog.find(wanted.faction);
    if (!faction || faction->id<=0) return {Next::blocked,"desired faction absent from GameServer config"};
    auto branch=std::find_if(faction->branches.begin(),faction->branches.end(),
                             [&](const Branch& b){return b.id==wanted.branch;});
    if (wanted.branch<=0 || branch==faction->branches.end())
        return {Next::blocked,"desired branch absent from faction config"};
    if (observed.faction==0) {
        if (faction->gender_limit!=-1 && (!observed_gender || *observed_gender!=faction->gender_limit))
            return {Next::blocked,"gender eligibility not server-confirmed"};
        return {Next::join_via_quest,"B2 NPC/quest must join faction"};
    }
    if (observed.faction!=wanted.faction)
        return {Next::blocked,"faction respec requires real server quest"};
    if (observed.route==0) {
        if (!observed.skills_loaded || !observed.skill_points || *observed.skill_points<=0)
            return {Next::blocked,"server skill list/points required for initial branch"};
        return {Next::choose_branch_with_skill,"first valid 45001 allocation selects branch"};
    }
    if (observed.route!=wanted.branch)
        return {Next::blocked,"route respec not authorized"};
    return {Next::ready,"server faction and branch match build"};
}
[[nodiscard]] inline std::optional<progression::BuildReadModel> export_read_model(
        const progression::Snapshot& observed,const Catalog& catalog) {
    if (!observed.fresh_for(observed.session) || catalog.config_sha.empty() || observed.faction<=0 || observed.route<=0)
        return {};
    auto faction=catalog.find(observed.faction);
    if (!faction) return {};
    auto it=std::find_if(faction->branches.begin(),faction->branches.end(),
                         [&](const Branch& b){return b.id==observed.route;});
    if (it==faction->branches.end()) return {};
    return progression::BuildReadModel{observed.session,catalog.config_sha,
        observed.level,observed.faction,observed.route,faction->element,it->physical,
        observed.skill_points,observed.attributes?std::optional{observed.attributes->remaining}:std::nullopt,
        it->skill_ids,observed.skills_loaded?observed.skills:std::vector<progression::Skill>{}};
}
} // namespace ktmbot::gameplay::build
