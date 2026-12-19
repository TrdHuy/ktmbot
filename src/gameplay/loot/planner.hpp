#pragma once

#include "../../contracts/worker.hpp"
#include "../../contracts/capability.hpp"
#include <ktmcore/gameplay/pickup.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/session/world.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace ktmbot::gameplay::loot {

struct LootCommand {
    contracts::ProtocolRequest request;
    ktmcore::session::PlayAction action;
    std::int64_t auto_id{}, goods_id{};
};
struct LootPlan {
    contracts::CapabilityResult result;
    std::optional<ktmcore::gameplay::Position> approach;
    std::optional<LootCommand> command;
};

// GameServer's command 150 is role:autoID:goodsID. Rather than defining a
// second wire encoder, return the official ktmcore::session::PlayAction::take.
// Worker/Chat0 dispatches it via ktmcore::session::perform() exactly once.
[[nodiscard]] inline LootPlan plan_pickup(const contracts::CoreStateView& observed,
                                           const contracts::WorkerBudget& budget,
                                           ktmcore::gameplay::Pickup& picker,
                                           std::span<const ktmcore::gameplay::Drop> observed_drops,
                                           const ktmcore::gameplay::BagCatalog& catalog,
                                           ktmcore::gameplay::Goods inventory,
                                           const ktmcore::gameplay::PickupRules& rules,
                                           bool fighting, bool idle,
                                           std::uint64_t now_ms,
                                           std::uint64_t deadline_ms,
                                           std::string intent_id) {
    LootPlan plan;
    if (!budget.can_dispatch(observed)) { plan.result.reason = "worker/state gate rejected loot"; return plan; }
    const auto& world = *observed.server_state;
    const auto& role = world.character.role;
    if (role.number(12) <= 0 || role.number(16) <= 0 || deadline_ms <= now_ms ||
        intent_id.empty()) {
        plan.result.reason = "invalid loot/map authority or deadline";
        return plan;
    }
    // GameServer accepts a pickup at <=100 units; Client prefers <=50.
    // Select within the configured scan radius, then approach before dispatch.
    if (rules.radius < 0) { plan.result.reason = "invalid pickup search radius"; return plan; }
    const ktmcore::gameplay::Position hero{float(role.number(13)),float(role.number(14))};
    const auto auto_id = picker.choose(std::int64_t(now_ms),hero,observed_drops,
                                        catalog,inventory,rules,fighting,idle);
    if (auto_id <= 0) { plan.result.reason = "no eligible nearby server drop"; return plan; }
    auto it = std::find_if(observed_drops.begin(),observed_drops.end(),[&](const auto& d){
        return d.id == auto_id;
    });
    if (it == observed_drops.end() || it->item <= 0) {
        plan.result.reason = "selected drop is invalid";
        return plan;
    }
    // Require an actual server-authored drop in ktmcore::session::World. Some
    // incoming drops first sit in .pending and become .live on advance_objects().
    // The host must advance the population before building the drop view.
    if (!world.population.packs.live.contains(auto_id)) {
        plan.result.reason = "server drop not committed to active scene";
        return plan;
    }
    // A mismatch is an unsafe projection; request a fresh snapshot instead.
    const auto& pack = world.population.packs.live.at(auto_id);
    if (!pack || pack->number(5) != it->item) {
        plan.result.reason = "server drop item ID mismatch";
        return plan;
    }
    if ((hero-it->point).length() > 50) {
        plan.approach = it->point;
        plan.result.phase = contracts::CapabilityPhase::ready;
        plan.result.reason = "approach selected drop using B1 movement";
        return plan;
    }
    ktmcore::session::PlayAction action{ktmcore::session::PlayAction::Kind::take};
    action.db = auto_id;
    action.id = it->item;
    contracts::ProtocolRequest request{observed.session,"b1.loot.take",std::move(intent_id),
                                       deadline_ms,true};
    if (!request.valid()) { plan.result.reason = "invalid pickup authority"; return plan; }
    plan.command = LootCommand{std::move(request),std::move(action),auto_id,it->item};
    plan.result.phase = contracts::CapabilityPhase::ready;
    plan.result.reason = "loot request prepared; server inventory not verified";
    return plan;
}
} // namespace ktmbot::gameplay::loot
