#pragma once

#include "../../../libs/gametypes/src/contract/capability.hpp"
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ktmbot::gameplay::combat {

// One outstanding cast per session. ACK/cast visual is not proof of damage or kill.
class AttackEvidence {
public:
    void begin(contracts::ProtocolRequest request, std::int64_t target,
               std::int64_t target_hp_before) {
        if (!request.valid() || request.capability_id != "b1.combat.cast" ||
            !request.has_side_effect || target <= 0 || target_hp_before <= 0)
            throw std::invalid_argument("invalid combat intent");
        if (pending_) throw std::logic_error("previous cast must be completed and cleared");
        pending_ = std::move(request);
        target_ = target;
        initial_hp_ = target_hp_before;
        completed_ = false;
        evidence_ = false;
        reconciled_ = false;
        phase_ = contracts::RequestPhase::pending;
    }

    // A server result=0 only means accepted for processing; it cannot confirm damage.
    void server_cast_reply(const contracts::SessionIdentity& source, bool rejected) {
        if (!current(source) || completed_) return;
        if (rejected) {
            completed_ = true;
            phase_ = contracts::RequestPhase::rejected;
        }
    }

    void server_damage(const contracts::SessionIdentity& source, std::int64_t caster,
                       std::int64_t target, std::int64_t target_hp_after,
                       bool server_authored) {
        if (!current(source) || completed_ || !server_authored || caster != source.role_id ||
            target != target_ || target_hp_after >= initial_hp_ || target_hp_after < 0)
            return;
        evidence_ = true;
        completed_ = true;
        phase_ = contracts::RequestPhase::confirmed;
    }

    void lost_ack_or_timeout() noexcept {
        if (pending_ && !completed_) {
            phase_ = contracts::RequestPhase::indeterminate;
            completed_ = true;
        }
    }

    [[nodiscard]] bool may_send() const noexcept { return !pending_; }
    [[nodiscard]] bool needs_reconciliation() const noexcept {
        return phase_ == contracts::RequestPhase::indeterminate;
    }
    // Caller must reconcile with fresh server state before discarding a side-effect intent.
    void resolved_after_resync(const contracts::SessionIdentity& previous,
                               bool fresh_server_state, bool effect_verified) {
        if (!current(previous) || !needs_reconciliation() || !fresh_server_state) return;
        reconciled_ = true;
        evidence_ = effect_verified;
        phase_ = effect_verified ? contracts::RequestPhase::confirmed
                                 : contracts::RequestPhase::rejected;
    }
    [[nodiscard]] contracts::CapabilityResult result(const contracts::SessionIdentity& source) const {
        contracts::CapabilityResult r;
        if (!pending_) { r.reason = "no cast intent"; return r; }
        if (!current(source)) {
            r.phase = contracts::CapabilityPhase::needs_reconciliation;
            r.reason = "stale combat authority";
            return r;
        }
        contracts::ProtocolOutcome o{*pending_};
        o.phase = phase_;
        o.server_observed = evidence_;
        o.postcondition_verified = evidence_;
        r.outcome = std::move(o);
        r.phase = phase_ == contracts::RequestPhase::confirmed ? contracts::CapabilityPhase::confirmed :
                  phase_ == contracts::RequestPhase::indeterminate ? contracts::CapabilityPhase::needs_reconciliation :
                  phase_ == contracts::RequestPhase::rejected ? contracts::CapabilityPhase::failed :
                                                                contracts::CapabilityPhase::waiting_for_server;
        r.reason = evidence_ ? "server damage observed" :
                   phase_ == contracts::RequestPhase::rejected ? "server rejected cast" :
                   phase_ == contracts::RequestPhase::indeterminate ? "cast outcome indeterminate" :
                                                                    "waiting for damage";
        return r;
    }
    [[nodiscard]] bool reconciled() const noexcept { return reconciled_; }

    // New intent only when the previous one is conclusively complete; explicit reset
    // happens on session teardown, with indeterminate intents journaled by worker.
    void clear_completed() {
        if (pending_ && (phase_ == contracts::RequestPhase::pending ||
                         phase_ == contracts::RequestPhase::indeterminate))
            throw std::logic_error("unresolved cast");
        pending_.reset();
        target_ = initial_hp_ = 0;
        phase_ = contracts::RequestPhase::not_sent;
        evidence_ = completed_ = reconciled_ = false;
    }

private:
    [[nodiscard]] bool current(const contracts::SessionIdentity& source) const noexcept {
        return pending_ && contracts::same_authority(source, pending_->session);
    }
    std::optional<contracts::ProtocolRequest> pending_;
    std::int64_t target_ = 0, initial_hp_ = 0;
    contracts::RequestPhase phase_ = contracts::RequestPhase::not_sent;
    bool evidence_ = false, completed_ = false, reconciled_ = false;
};
} // namespace ktmbot::gameplay::combat
