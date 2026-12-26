#pragma once
#include "protocol.hpp"
#include <optional>
#include <string>

namespace ktmbot::contracts {
enum class Support : std::uint8_t { not_supported, partial, supported, blocked };

struct CapabilityDescriptor {
    std::string id;
    Version version{};
    Support support = Support::not_supported;
    std::string evidence_ref;

    // A partially implemented or unverified capability must never be scheduled.
    [[nodiscard]] bool plannable() const noexcept {
        return !id.empty() && version.major == kApiMajor &&
               support == Support::supported && !evidence_ref.empty();
    }
};

struct Preconditions {
    bool met = false;
    std::string reason;
};

enum class CapabilityPhase : std::uint8_t {
    blocked, ready, waiting_for_server, confirmed, failed, needs_reconciliation
};

struct CapabilityResult {
    CapabilityPhase phase = CapabilityPhase::blocked;
    std::string reason;
    std::optional<ProtocolOutcome> outcome;

    [[nodiscard]] bool succeeded_for(const SessionIdentity& current) const noexcept {
        return phase == CapabilityPhase::confirmed && outcome.has_value() &&
               outcome->committed_for(current);
    }
};
} // namespace ktmbot::contracts
