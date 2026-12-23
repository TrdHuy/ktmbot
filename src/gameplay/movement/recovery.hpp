#pragma once

#include "../../../libs/gametypes/src/contract/capability.hpp"
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace ktmbot::gameplay::movement {

struct Position2D {
    std::int64_t x = 0, y = 0;
    friend constexpr bool operator==(const Position2D&, const Position2D&) = default;
};

// Separate from the ordinary revival/sitting RecoveryPolicy in this category.
struct StuckPolicy {
    std::uint64_t stuck_after_ms = 0;
    std::uint64_t retry_delay_ms = 0;
    std::uint32_t max_repaths = 0;
    std::uint32_t arrival_tolerance = 0;
    [[nodiscard]] constexpr bool valid() const noexcept {
        return stuck_after_ms > 0 && retry_delay_ms > 0 && max_repaths > 0 &&
               arrival_tolerance > 0;
    }
};

enum class TravelPhase { idle, moving, arrived, repath_needed, exhausted, resync_required };

// Only server-OBSERVED position updates count as movement progress/arrival.
// The worker owns dispatch/lease; this object never sends packets or schedules retries.
class StuckRecovery {
public:
    explicit StuckRecovery(StuckPolicy policy) : policy_(policy) {
        if (!policy_.valid()) throw std::invalid_argument("invalid movement recovery policy");
    }

    void begin(contracts::ProtocolRequest request, Position2D origin,
               Position2D target, std::uint64_t now_ms) {
        if (!request.valid() || request.capability_id != "b1.move" ||
            !now_ms || request.deadline_monotonic_ms <= now_ms)
            throw std::invalid_argument("invalid movement intent");
        request_ = std::move(request);
        origin_ = last_position_ = origin;
        goal_ = target;
        last_progress_at_ = last_observation_at_ = now_ms;
        next_retry_at_ = 0;
        repaths_ = 0;
        phase_ = TravelPhase::moving;
    }

    void reset() noexcept {
        request_.reset();
        phase_ = TravelPhase::idle;
        repaths_ = 0;
        next_retry_at_ = 0;
    }

    // false means there was no server-authored position event: never infer progress.
    [[nodiscard]] TravelPhase observe(const contracts::SessionIdentity& authority,
                                      Position2D position, bool server_position_event,
                                      std::uint64_t now_ms) {
        if (!request_) return phase_;
        if (!contracts::same_authority(authority, request_->session)) {
            phase_ = TravelPhase::resync_required;
            return phase_;
        }
        if (phase_ != TravelPhase::moving) return phase_;
        if (now_ms < last_observation_at_) {
            phase_ = TravelPhase::resync_required;
            return phase_;
        }
        last_observation_at_ = now_ms;
        if (now_ms >= request_->deadline_monotonic_ms) {
            phase_ = TravelPhase::exhausted;
            return phase_;
        }
        if (server_position_event) {
            if (position != last_position_) {
                last_position_ = position;
                last_progress_at_ = now_ms;
            }
            if (within(position, goal_, policy_.arrival_tolerance)) {
                phase_ = TravelPhase::arrived;
                return phase_;
            }
        }
        if (now_ms >= last_progress_at_ && now_ms - last_progress_at_ >= policy_.stuck_after_ms) {
            if (repaths_ >= policy_.max_repaths ||
                now_ms > std::numeric_limits<std::uint64_t>::max() - policy_.retry_delay_ms ||
                now_ms + policy_.retry_delay_ms >= request_->deadline_monotonic_ms)
                phase_ = TravelPhase::exhausted;
            else {
                phase_ = TravelPhase::repath_needed;
                next_retry_at_ = now_ms + policy_.retry_delay_ms;
            }
        }
        return phase_;
    }

    // Re-path only from a NEW server position and after a bounded backoff.
    [[nodiscard]] bool replan(const contracts::SessionIdentity& authority,
                              Position2D observed_position, bool server_position_event,
                              std::uint64_t now_ms) {
        if (!request_ || phase_ != TravelPhase::repath_needed || !server_position_event ||
            !contracts::same_authority(authority, request_->session)) return false;
        if (now_ms >= request_->deadline_monotonic_ms) {
            phase_ = TravelPhase::exhausted;
            return false;
        }
        if (now_ms < next_retry_at_ || now_ms < last_observation_at_)
            return false;
        ++repaths_;
        last_position_ = observed_position;
        last_progress_at_ = last_observation_at_ = now_ms;
        phase_ = TravelPhase::moving;
        return true;
    }

    [[nodiscard]] contracts::CapabilityResult result(
        const contracts::SessionIdentity& authority) const {
        contracts::CapabilityResult r;
        if (!request_) { r.reason = "no movement intent"; return r; }
        if (!contracts::same_authority(authority, request_->session)) {
            r.phase = contracts::CapabilityPhase::needs_reconciliation;
            r.reason = "lease/generation changed";
            return r;
        }
        contracts::ProtocolOutcome out{*request_};
        switch (phase_) {
        case TravelPhase::arrived:
            out.phase = contracts::RequestPhase::confirmed;
            out.server_observed = out.postcondition_verified = true;
            r.phase = contracts::CapabilityPhase::confirmed;
            r.reason = "server position reached destination";
            break;
        case TravelPhase::moving:
            out.phase = contracts::RequestPhase::pending;
            r.phase = contracts::CapabilityPhase::waiting_for_server;
            r.reason = "waiting for server position";
            break;
        case TravelPhase::repath_needed:
            out.phase = contracts::on_lost_ack(request_->has_side_effect);
            r.phase = contracts::CapabilityPhase::needs_reconciliation;
            r.reason = "stuck: requires server-position replan";
            break;
        case TravelPhase::resync_required:
            out.phase = contracts::RequestPhase::indeterminate;
            r.phase = contracts::CapabilityPhase::needs_reconciliation;
            r.reason = "server location must resync";
            break;
        case TravelPhase::exhausted:
            out.phase = contracts::on_lost_ack(request_->has_side_effect);
            r.phase = contracts::CapabilityPhase::failed;
            r.reason = "bounded stuck recovery exhausted";
            break;
        default:
            r.reason = "movement not started";
            break;
        }
        r.outcome = std::move(out);
        return r;
    }

    [[nodiscard]] TravelPhase phase() const noexcept { return phase_; }
    [[nodiscard]] std::uint32_t repaths() const noexcept { return repaths_; }

private:
    [[nodiscard]] static bool within(Position2D a, Position2D b,
                                      std::uint32_t tolerance) noexcept {
        const auto dx = static_cast<long double>(a.x) - static_cast<long double>(b.x);
        const auto dy = static_cast<long double>(a.y) - static_cast<long double>(b.y);
        const auto t = static_cast<long double>(tolerance);
        return dx * dx + dy * dy <= t * t;
    }

    StuckPolicy policy_;
    std::optional<contracts::ProtocolRequest> request_;
    Position2D origin_{}, goal_{}, last_position_{};
    std::uint64_t last_progress_at_ = 0, last_observation_at_ = 0, next_retry_at_ = 0;
    std::uint32_t repaths_ = 0;
    TravelPhase phase_ = TravelPhase::idle;
};
} // namespace ktmbot::gameplay::movement
