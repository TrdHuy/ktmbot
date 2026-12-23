#include "../libs/gametypes/src/contract/capability.hpp"
#include "../libs/gametypes/src/contract/budget.hpp"
#include <stdexcept>
#include <string>
#include <iostream>

using namespace ktmbot::contracts;
static void require(bool value, const char* reason) {
    if (!value) throw std::runtime_error(reason);
}
int main() {
    const SessionIdentity current{"bot1", "qa", 200001, 3, 9};
    require(current.valid(), "valid identity");
    require(compatible({1, 0}, {1, 1}), "compatible minor");
    require(!compatible({2, 0}, {1, 7}), "reject major mismatch");

    int core_world_fixture = 7; // Contract test only: no mocked GameServer outcomes.
    ObservedStateView<int> state{current, &core_world_fixture, 100, false};
    WorkerBudget worker{current, 7, 0, 2048, 1, true, true, true};
    require(worker.can_dispatch(state), "valid worker gate");
    worker.worker_owns_lease = false;
    require(!worker.can_dispatch(state), "fenced lease rejected");
    worker.worker_owns_lease = true;
    worker.queued_bytes = worker.max_queued_bytes;
    require(!worker.can_dispatch(state), "queue at cap rejected");
    worker.queued_bytes = 0;

    auto stale = current;
    stale.connection_generation++;
    require(!worker.can_dispatch(ObservedStateView<int>{stale, &core_world_fixture, 101, false}),
            "stale connection rejected");
    require(!worker.can_dispatch(ObservedStateView<int>{current, &core_world_fixture, 101, true}),
            "resync-required state rejected");

    CapabilityDescriptor cap{"movement.move", {1, 0}, Support::partial, ""};
    require(!cap.plannable(), "partial capability not plannable");
    cap.support = Support::supported;
    require(!cap.plannable(), "capability without evidence not plannable");
    cap.evidence_ref = "https://github.com/TrdHuy/KiemTheMobile/issues/25#issuecomment-1";
    require(cap.plannable(), "verified capability plannable");

    ProtocolRequest request{current, cap.id, "intent-17", 150, true};
    require(request.valid(), "valid request");
    require(on_lost_ack(true) == RequestPhase::indeterminate, "side effect needs reconcile");
    require(on_lost_ack(false) == RequestPhase::timed_out, "read-only timeout");
    ProtocolOutcome outcome{request, RequestPhase::confirmed, true, false};
    CapabilityResult result{CapabilityPhase::confirmed, "", outcome};
    require(!result.succeeded_for(current), "ACK is not sufficient");
    result.outcome->postcondition_verified = true;
    require(result.succeeded_for(current), "server verified postcondition");
    require(!result.succeeded_for(stale), "stale connection cannot confirm");
    result.outcome->phase = RequestPhase::indeterminate;
    require(result.outcome->needs_reconciliation(), "indeterminate outcome tracked");
    require(!result.succeeded_for(current), "indeterminate not success");

    std::cout << "contracts-test=PASS version ownership resync budget capability ack reconciliation\n";
}
