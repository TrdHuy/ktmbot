#pragma once

#include "../../../libs/gametypes/src/contract/budget.hpp"
#include "../../../libs/gametypes/src/contract/capability.hpp"
#include <ktmcore/gameplay/portals.hpp>
#include <ktmcore/session/world.hpp>
#include <ktmcore/serialization/message.hpp>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace ktmbot::gameplay::movement {

struct PortalCommand {
    contracts::ProtocolRequest request;
    ktmcore::serialization::Frame packet;
    ktmcore::gameplay::MapId from_map{};
    ktmcore::gameplay::MapId to_map{};
    std::uint32_t attempt{};
};
struct PortalPlan {
    contracts::CapabilityResult result;
    std::optional<ktmcore::gameplay::Position> approach; // move normally; never teleport
    std::optional<PortalCommand> command;
};

// Portal metadata must match a real server map gate. Never use a negative gate ID:
// GameServer explicitly treats that as a forced transfer and can disconnect the role.
[[nodiscard]] inline PortalPlan plan_portal(const contracts::CoreStateView& observed,
                                             const contracts::WorkerBudget& budget,
                                             const ktmcore::gameplay::Portal& gate,
                                             ktmcore::gameplay::MapId from_map,
                                             const ktmcore::serialization::Schema& schema,
                                             std::uint32_t attempt,
                                             std::uint64_t now_ms,
                                             std::uint64_t deadline_ms,
                                             std::string intent_id) {
    PortalPlan plan;
    if (!budget.can_dispatch(observed)) { plan.result.reason = "worker/state gate rejected portal"; return plan; }
    const auto& world = *observed.server_state;
    const auto& role = world.character.role;
    if (role.number(12) != from_map || from_map <= 0 || role.number(16) <= 0 ||
        gate.id < 0 || gate.destination <= 0 || gate.destination == from_map ||
        gate.exit.x < 0 || gate.exit.y < 0 || !std::isfinite(gate.radius) || gate.radius <= 0 ||
        !std::isfinite(gate.position.x) || !std::isfinite(gate.position.y) ||
        deadline_ms <= now_ms || intent_id.empty() || attempt == 0) {
        plan.result.reason = "invalid server gate, map, position or attempt";
        return plan;
    }
    const ktmcore::gameplay::Position here{float(role.number(13)),float(role.number(14))};
    // Strict inequality to match GameServer TryValidatePortalDistance.
    if ((here-gate.position).length() >= gate.radius) {
        plan.approach = gate.position;
        plan.result.phase = contracts::CapabilityPhase::ready;
        plan.result.reason = "must walk into gate radius before requesting transfer";
        return plan;
    }
    if (world.transition.waiting()) {
        plan.result.reason = "map change already in progress";
        return plan;
    }
    auto fields = world.transition.portal(observed.session.role_id,gate.id,gate.destination,
                                           gate.exit.x,gate.exit.y,attempt,true);
    if (!fields) { plan.result.reason = "ktmcore suppressed portal request"; return plan; }
    auto bytes = ktmcore::serialization::encode_message(schema,"scmap_change",*fields);
    if (!bytes) { plan.result.reason = "ktmcore map change layout unavailable"; return plan; }
    contracts::ProtocolRequest request{observed.session,"b1.move.portal",std::move(intent_id),
                                       deadline_ms,true};
    if (!request.valid()) { plan.result.reason = "invalid portal authority"; return plan; }
    plan.command = PortalCommand{std::move(request),{123,std::move(*bytes)},from_map,
                                 gate.destination,attempt};
    plan.result.phase = contracts::CapabilityPhase::ready;
    plan.result.reason = "server gate request prepared; transfer not yet observed";
    return plan;
}

// Lost replies do not identify a failing request. A fresh role load can
// prove the exact expected destination of the original, journaled gate.
[[nodiscard]] inline bool reconciled_portal_entry(const contracts::ProtocolRequest& original,
                                                  const contracts::CoreStateView& current,
                                                  ktmcore::gameplay::MapId from,
                                                  const ktmcore::gameplay::Portal& gate) {
    const auto& old=original.session;
    const auto& fresh=current.session;
    if(!original.valid()||!original.has_side_effect||original.capability_id!="b1.move.portal"||
       !current.fresh_for(fresh)||fresh.bot_id!=old.bot_id||fresh.world_id!=old.world_id||
       fresh.role_id!=old.role_id||fresh.lease_epoch!=old.lease_epoch||
       fresh.connection_generation<=old.connection_generation||from<=0||
       gate.id<0||gate.destination<=0||gate.destination==from||gate.exit.x<0||gate.exit.y<0)return false;
    const auto& role=current.server_state->character.role;
    const auto match=[&](int tag,std::int64_t expected){
        for(const auto& [key,value]:role.fields)if(key==tag){
            const auto* number=std::get_if<std::int64_t>(&value.data);
            return number&&*number==expected;
        }
        return false;
    };
    return match(1,fresh.role_id)&&match(12,gate.destination)&&match(13,gate.exit.x)&&match(14,gate.exit.y);
}

// Portal success is not the reply alone. Map change requires a new authoritative
// snapshot after the receiver clears its scene and resynchronizes the destination.
class PortalEvidence {
public:
    void begin(PortalCommand command) {
        if (request_) throw std::logic_error("previous portal requires explicit completion and clear");
        request_ = std::move(command.request);
        destination_ = command.to_map;
        attempt_ = command.attempt;
        reply_seen_ = complete_ = false;
        phase_ = contracts::RequestPhase::pending;
    }
    void server_reply(const contracts::SessionIdentity& source, std::uint32_t attempt,
                      bool accepted_transfer, bool rejected) {
        if (!request_ || !contracts::same_authority(request_->session,source) ||
            attempt != attempt_ || complete_) return;
        if (rejected) { phase_ = contracts::RequestPhase::rejected; complete_ = true; }
        else if (accepted_transfer) reply_seen_ = true;
    }
    void server_entered(const contracts::SessionIdentity& source, bool fresh_authoritative_snapshot,
                        ktmcore::gameplay::MapId observed_map) {
        if (!request_ || !contracts::same_authority(request_->session,source) ||
            !reply_seen_ || !fresh_authoritative_snapshot || complete_) return;
        if (observed_map == destination_) { phase_ = contracts::RequestPhase::confirmed; complete_ = true; }
    }
    void disconnect_or_timeout() noexcept {
        if (request_ && !complete_) { phase_ = contracts::RequestPhase::indeterminate; complete_ = true; }
    }
    void clear_completed() {
        if (request_ && (phase_ == contracts::RequestPhase::pending ||
                         phase_ == contracts::RequestPhase::indeterminate))
            throw std::logic_error("unresolved portal side effect");
        request_.reset();
        phase_ = contracts::RequestPhase::not_sent;
        complete_ = reply_seen_ = false;
    }
    [[nodiscard]] contracts::CapabilityResult result(const contracts::SessionIdentity& source) const {
        contracts::CapabilityResult r;
        if (!request_) { r.reason = "no portal request"; return r; }
        if (!contracts::same_authority(source,request_->session)) {
            r.phase = contracts::CapabilityPhase::needs_reconciliation;
            r.reason = "stale map generation";
            return r;
        }
        contracts::ProtocolOutcome o{*request_};
        o.phase = phase_;
        o.server_observed = o.postcondition_verified = phase_ == contracts::RequestPhase::confirmed;
        r.outcome = std::move(o);
        r.phase = phase_ == contracts::RequestPhase::confirmed ? contracts::CapabilityPhase::confirmed :
                  phase_ == contracts::RequestPhase::indeterminate ? contracts::CapabilityPhase::needs_reconciliation :
                  phase_ == contracts::RequestPhase::rejected ? contracts::CapabilityPhase::failed :
                                                                contracts::CapabilityPhase::waiting_for_server;
        r.reason = phase_ == contracts::RequestPhase::confirmed ? "entered destination map with server snapshot" :
                   phase_ == contracts::RequestPhase::indeterminate ? "indeterminate portal; resync" :
                   phase_ == contracts::RequestPhase::rejected ? "GameServer rejected portal" :
                                                                 "waiting for map transfer + enter";
        return r;
    }
private:
    std::optional<contracts::ProtocolRequest> request_;
    ktmcore::gameplay::MapId destination_{};
    std::uint32_t attempt_{};
    bool reply_seen_ = false, complete_ = false;
    contracts::RequestPhase phase_ = contracts::RequestPhase::not_sent;
};
} // namespace ktmbot::gameplay::movement
