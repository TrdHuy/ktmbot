#pragma once

#include "../../../libs/gametypes/src/contract/budget.hpp"
#include "../../../libs/gametypes/src/contract/capability.hpp"
#include <ktmcore/gameplay/targeting.hpp>
#include <ktmcore/gameplay/motion.hpp>
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/world.hpp>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace ktmbot::gameplay::combat {

struct CastCommand {
    contracts::ProtocolRequest request;
    ktmcore::serialization::Frame packet;
    ktmcore::gameplay::ActorId target{};
    std::int64_t target_hp_before{};
};
struct CastPlan {
    contracts::CapabilityResult result;
    std::optional<ktmcore::gameplay::Position> approach;
    std::optional<CastCommand> command;
};

// Uses existing ktmcore AutoTarget/Casting skill validation, cooldown, MP and
// range handling. PvP is explicitly disabled: this B1 task only farms monsters.
// The host provides a server-derived population and learned skill catalog.
[[nodiscard]] inline CastPlan plan_cast(const contracts::CoreStateView& observed,
                                         const contracts::WorkerBudget& budget,
                                         const ktmcore::gameplay::Population& observed_population,
                                         const ktmcore::gameplay::CombatSkills& skills,
                                         int skill_id,
                                         int max_search_radius,
                                         bool map_offensive_allowed,
                                         const ktmcore::serialization::Schema& schema,
                                         std::uint64_t now_ms,
                                         std::uint64_t deadline_ms,
                                         std::string intent_id) {
    CastPlan plan;
    if (!budget.can_dispatch(observed)) { plan.result.reason = "worker/state gate rejected combat"; return plan; }
    const auto& role = observed.server_state->character.role;
    if (role.number(12) <= 0 || role.number(16) <= 0 || !map_offensive_allowed) {
        plan.result.reason = "dead or map prohibits offensive combat";
        return plan;
    }
    if (skill_id <= 0 || max_search_radius <= 0 || deadline_ms <= now_ms || intent_id.empty() ||
        !skills.learned_loaded || !std::isfinite(observed_population.hero.x) ||
        !std::isfinite(observed_population.hero.y)) {
        plan.result.reason = "missing/invalid skill, scene or deadline";
        return plan;
    }
    const ktmcore::gameplay::Position hero{float(role.number(13)),float(role.number(14))};
    if ((observed_population.hero-hero).length() > 1.0f ||
        skills.bars[0] != role.number(16) || skills.bars[1] != role.number(18)) {
        plan.result.reason = "combat scene/HP/MP not synchronized to server snapshot";
        return plan;
    }
    // Strip the player set even if other host modules enable PK in their config.
    auto pve = observed_population;
    pve.players = {};
    pve.allowed = false;
    const auto id = ktmcore::gameplay::AutoTarget::search(
        pve,max_search_radius,false,false,0,{},-1);
    const auto* mob = pve.monster(id);
    if (!mob || !mob->eligible(pve.camp) || (mob->point-pve.hero).length()>max_search_radius) {
        plan.result.reason = "no eligible server-visible monster";
        return plan;
    }
    ktmcore::gameplay::Casting casting;
    casting.selected = id;
    // Data carries the authoritative cooldown, learned skill and available bars.
    const int direction = ktmcore::gameplay::Motion::heading(mob->point-pve.hero);
    auto cast = casting.prepare(skill_id,skills,pve,direction,false,false);
    if (!cast.warning.empty()) {
        plan.result.reason = std::move(cast.warning);
        return plan;
    }
    if (cast.approach) {
        plan.approach = *cast.approach;
        plan.result.phase = contracts::CapabilityPhase::ready;
        plan.result.reason = "approach target using B1 movement; cast withheld";
        return plan;
    }
    if (cast.skill != skill_id || (cast.target != -1 && cast.target != id) || (skills.book.skill(skill_id)->needs_target() && cast.target!=id)) {
        plan.result.reason = "ktmcore rejected target or skill";
        return plan;
    }
    const ktmcore::session::Outgoing outgoing{schema,observed.session.role_id,true};
    auto frame = outgoing.cast(cast.skill,cast.direction,cast.target,cast.point.x,cast.point.y);
    if (!frame) { plan.result.reason = "missing ktmcore cast schema"; return plan; }
    contracts::ProtocolRequest request{observed.session,"b1.combat.cast",std::move(intent_id),
                                       deadline_ms,true};
    if (!request.valid()) { plan.result.reason = "invalid combat authority"; return plan; }
    plan.command = CastCommand{std::move(request),std::move(*frame),id,mob->hp};
    plan.result.phase = contracts::CapabilityPhase::ready;
    plan.result.reason = "cast prepared; damage not confirmed";
    return plan;
}
} // namespace ktmbot::gameplay::combat
