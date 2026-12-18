#pragma once
#include "plan.hpp"
#include "../build/attributes.hpp"
#include <ktmcore/gameplay/skill_tree.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/session/outgoing.hpp>
#include <algorithm>
#include <cstdint>
#include <optional>

namespace ktmbot::gameplay::skills {
// Source of skill requirement/max/route calculations is ktmcore SkillTree,
// not a bot-owned fork of the Client algorithm.
[[nodiscard]] inline std::optional<Allocation> plan_with_core(
        const progression::Snapshot& observed,const build::Catalog& catalog,
        const build::Preference& wanted,const ktmcore::gameplay::Faction& core_faction,
        const ktmcore::gameplay::Spells& spellbook,int basic_attack_skill) {
    if (!observed.fresh_for(observed.session) || !observed.skills_loaded ||
        !observed.skill_points || *observed.skill_points<=0 || wanted.skills.empty() ||
        observed.faction!=wanted.faction ||
        (observed.route!=0 && observed.route!=wanted.branch)) return {};
    auto decision=build::decide(observed,catalog,wanted,{});
    if (decision.step!=build::Next::ready &&
        decision.step!=build::Next::choose_branch_with_skill) return {};
    std::vector<ktmcore::gameplay::Learned> learned;
    learned.reserve(observed.skills.size());
    for (const auto& s:observed.skills)
        learned.push_back({s.id,s.invested,s.bonus,0,0,s.can_study});
    ktmcore::gameplay::SkillTree tree;
    tree.load_rows(&core_faction,observed.route,observed.level,*observed.skill_points,
                   learned,spellbook,basic_attack_skill,observed.skill_event_at_ms);
    std::size_t group=0;
    for (std::size_t i=1;i<tree.groups.size();i++)
        if (tree.groups[i].id==wanted.branch) {group=i;break;}
    if (!group) return {};
    tree.choose(group);
    for (const auto& priority:wanted.skills) {
        if (priority.id<=0 || priority.target_invested_level<=0) continue;
        const auto& rows=tree.groups[group].rows;
        auto it=std::find_if(rows.begin(),rows.end(),[&](const auto& r){return r.id==priority.id;});
        if (it==rows.end()) continue;
        const auto i=std::size_t(it-rows.begin());
        // Bound the loop by server-confirmed available points.
        for (int n=0;n<*observed.skill_points;n++) {
            auto before=tree.remaining;
            if (tree.view()[i].total>=priority.target_invested_level) break;
            tree.adjust(i,1);
            if (tree.remaining==before) break;
        }
    }
    auto order=tree.order();
    if (!order || order->route!=wanted.branch) return {};
    return validate(observed,catalog,order->route,order->changes);
}

// Produces the real ktmcore PlayAction consumed by session::perform().
// The caller must preserve the Journal's one-in-flight and WorkerBudget gate.
[[nodiscard]] inline ktmcore::session::PlayAction to_core_action(const Allocation& plan) {
    ktmcore::session::PlayAction action{ktmcore::session::PlayAction::Kind::distribute};
    action.id=plan.branch;
    for (const auto& [skill_id,delta]:plan.additions)
        action.changes.push_back({skill_id,{std::int64_t{delta}}});
    return action;
}

// Reuses ktmcore's canonical command 516 serializer, not handwritten bytes.
[[nodiscard]] inline std::optional<ktmcore::serialization::Frame> attribute_packet(
        const ktmcore::serialization::Schema& schema,std::int64_t role,
        const build::AttributePlan& plan) {
    if (role<=0 || plan.total<=0) return {};
    std::vector<std::int64_t> points(plan.increase.begin(),plan.increase.end());
    ktmcore::session::Outgoing outgoing{schema,role,true};
    return outgoing.allocate(points);
}
} // namespace ktmbot::gameplay::skills
