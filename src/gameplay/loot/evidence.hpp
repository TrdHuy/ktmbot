#pragma once

#include "../../contracts/capability.hpp"
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ktmbot::gameplay::loot {

class PickupEvidence {
public:
    void begin(contracts::ProtocolRequest request, std::int64_t auto_id,
               std::int64_t goods_id) {
        if (!request.valid() || request.capability_id != "b1.loot.take" ||
            !request.has_side_effect || auto_id <= 0 || goods_id <= 0)
            throw std::invalid_argument("invalid loot intent");
        if (intent_) throw std::logic_error("previous loot intent requires explicit reconciliation");
        intent_ = std::move(request);
        auto_id_ = auto_id;
        goods_id_ = goods_id;
        phase_ = contracts::RequestPhase::pending;
        server_pickup_ack_ = false;
        inventory_changed_ = false;
        server_drop_removed_ = false;
    }

    // Server command 150 acknowledges pickup. Inventory and drop removal must also be observed.
    void server_pickup_ack(const contracts::SessionIdentity& source,
                           std::int64_t role, std::int64_t goods_id) {
        if (current(source) && role == source.role_id && goods_id == goods_id_)
            server_pickup_ack_ = true;
        confirm();
    }

    // GameServer inventory add/update observed via ktmcore Goods; not a local guess.
    void server_inventory_added(const contracts::SessionIdentity& source,
                                std::int64_t goods_id, bool server_authored) {
        if (current(source) && server_authored && goods_id == goods_id_)
            inventory_changed_ = true;
        confirm();
    }

    void server_drop_removed(const contracts::SessionIdentity& source,
                             std::int64_t auto_id, bool server_authored) {
        if (current(source) && server_authored && auto_id == auto_id_)
            server_drop_removed_ = true;
        confirm();
    }

    void on_lost_ack_or_timeout() noexcept {
        if (intent_ && phase_ == contracts::RequestPhase::pending)
            phase_ = contracts::RequestPhase::indeterminate;
    }

    // A prior delivery may have succeeded without its ACK; never auto-replay.
    void reconcile(const contracts::SessionIdentity& source, bool fresh_inventory,
                   bool verified_inventory_delta, bool drop_still_on_map) {
        if (!current(source) || phase_ != contracts::RequestPhase::indeterminate || !fresh_inventory) return;
        if (verified_inventory_delta && !drop_still_on_map) {
            server_pickup_ack_ = inventory_changed_ = server_drop_removed_ = true;
            phase_ = contracts::RequestPhase::confirmed;
        } else if (drop_still_on_map && !verified_inventory_delta) {
            phase_ = contracts::RequestPhase::rejected;
        }
        // Ambiguous combination remains indeterminate; no automatic replay.
    }

    [[nodiscard]] contracts::CapabilityResult result(const contracts::SessionIdentity& source) const {
        contracts::CapabilityResult r;
        if (!intent_) { r.reason = "no pickup intent"; return r; }
        if (!current(source)) {
            r.phase = contracts::CapabilityPhase::needs_reconciliation;
            r.reason = "stale loot authority";
            return r;
        }
        contracts::ProtocolOutcome o{*intent_};
        o.phase = phase_;
        o.server_observed = server_pickup_ack_ && inventory_changed_ && server_drop_removed_;
        o.postcondition_verified = server_pickup_ack_ && inventory_changed_ && server_drop_removed_;
        r.outcome = std::move(o);
        r.phase = phase_ == contracts::RequestPhase::confirmed ? contracts::CapabilityPhase::confirmed :
                  phase_ == contracts::RequestPhase::indeterminate ? contracts::CapabilityPhase::needs_reconciliation :
                  phase_ == contracts::RequestPhase::rejected ? contracts::CapabilityPhase::failed :
                                                                contracts::CapabilityPhase::waiting_for_server;
        r.reason = phase_ == contracts::RequestPhase::confirmed ? "server pickup + inventory verified" :
                   phase_ == contracts::RequestPhase::indeterminate ? "reconcile pickup; do not replay" :
                   phase_ == contracts::RequestPhase::rejected ? "server state excludes pickup" :
                                                                 "waiting for server inventory + ACK";
        return r;
    }

    void clear_completed() {
        if (intent_ && (phase_ == contracts::RequestPhase::pending ||
                        phase_ == contracts::RequestPhase::indeterminate))
            throw std::logic_error("unresolved side effect");
        intent_.reset();
        server_pickup_ack_ = inventory_changed_ = server_drop_removed_ = false;
        phase_ = contracts::RequestPhase::not_sent;
    }
private:
    [[nodiscard]] bool current(const contracts::SessionIdentity& source) const noexcept {
        return intent_ && contracts::same_authority(source, intent_->session);
    }
    void confirm() noexcept {
        if (phase_ == contracts::RequestPhase::pending && server_pickup_ack_ && inventory_changed_ && server_drop_removed_)
            phase_ = contracts::RequestPhase::confirmed;
    }
    std::optional<contracts::ProtocolRequest> intent_;
    std::int64_t auto_id_ = 0, goods_id_ = 0;
    bool server_pickup_ack_ = false, inventory_changed_ = false, server_drop_removed_ = false;
    contracts::RequestPhase phase_ = contracts::RequestPhase::not_sent;
};
} // namespace ktmbot::gameplay::loot
