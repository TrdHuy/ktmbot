#pragma once
#include "common.hpp"
#include <cstdint>
#include <string>

namespace ktmbot::contracts {
// A host-level intent/correlation envelope. Encoding/wire commands stay in ktmcore.
struct ProtocolRequest {
    SessionIdentity session;
    std::string capability_id;
    std::string intent_id;
    std::uint64_t deadline_monotonic_ms = 0;
    bool has_side_effect = false;

    [[nodiscard]] bool valid() const noexcept {
        return session.valid() && !capability_id.empty() && !intent_id.empty() &&
               deadline_monotonic_ms > 0;
    }
};

enum class RequestPhase : std::uint8_t {
    not_sent, pending, confirmed, rejected, timed_out, indeterminate
};

// ACK alone does not imply successful gameplay. Confirmation requires server-observed
// state/result AND a verified postcondition for the same intent and session generation.
struct ProtocolOutcome {
    ProtocolRequest request;
    RequestPhase phase = RequestPhase::not_sent;
    bool server_observed = false;
    bool postcondition_verified = false;

    [[nodiscard]] bool committed_for(const SessionIdentity& current) const noexcept {
        return request.valid() && same_authority(request.session, current) &&
               phase == RequestPhase::confirmed && server_observed && postcondition_verified;
    }
    [[nodiscard]] bool needs_reconciliation() const noexcept {
        return phase == RequestPhase::indeterminate;
    }
};

// Loss of acknowledgement is not a reason to replay a side-effecting action.
[[nodiscard]] constexpr RequestPhase on_lost_ack(bool has_side_effect) noexcept {
    return has_side_effect ? RequestPhase::indeterminate : RequestPhase::timed_out;
}
} // namespace ktmbot::contracts
