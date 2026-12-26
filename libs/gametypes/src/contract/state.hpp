#pragma once
#include "common.hpp"
#include <cstdint>

namespace ktmcore::session { class World; }

namespace ktmbot::contracts {
// Read-only, borrowed authoritative state. Do not cache across reconnect, tick or lease change.
// The existing ktmcore::session::World remains the state implementation/source of truth.
template<class WorldState>
struct ObservedStateView {
    SessionIdentity session;
    const WorldState* server_state = nullptr;
    std::uint64_t observed_at_monotonic_ms = 0;
    bool resync_required = true;

    [[nodiscard]] bool fresh_for(const SessionIdentity& current) const noexcept {
        return same_authority(session, current) && server_state != nullptr &&
               observed_at_monotonic_ms > 0 && !resync_required;
    }
};

using CoreStateView = ObservedStateView<ktmcore::session::World>;
} // namespace ktmbot::contracts
