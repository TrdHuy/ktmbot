#pragma once
#include "state.hpp"
#include <cstddef>
#include <cstdint>

namespace ktmbot::contracts {
// The owning worker enforces leases, policy, admission and queue limits at runtime.
// This read-only gate is a contract for capability consumers, not a replacement for
// fencing or the existing event loop/Dispatcher/RequestTracker implementation.
struct WorkerBudget {
    SessionIdentity session;
    std::uint64_t policy_revision = 0;
    std::size_t queued_bytes = 0;
    std::size_t max_queued_bytes = 0;
    std::uint32_t decision_tokens = 0;
    bool worker_owns_lease = false;
    bool online = false;
    bool policy_allows = false;

    template<class WorldState>
    [[nodiscard]] bool can_dispatch(const ObservedStateView<WorldState>& observed) const noexcept {
        return worker_owns_lease && online && policy_allows && decision_tokens > 0 &&
               max_queued_bytes > 0 && queued_bytes < max_queued_bytes &&
               observed.fresh_for(session);
    }
};
} // namespace ktmbot::contracts
