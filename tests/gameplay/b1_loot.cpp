#include "../../src/gameplay/loot/evidence.hpp"
#include <stdexcept>
#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (0)

using namespace ktmbot;
using namespace ktmbot::gameplay::loot;

int main() {
    const contracts::SessionIdentity a{"bot","world",17,10,4};
    const contracts::SessionIdentity stale{"bot","world",17,10,5};
    const contracts::ProtocolRequest req{a,"b1.loot.take","pick-1",5000,true};
    PickupEvidence proof;
    proof.begin(req,301,405);
    proof.server_pickup_ack(a,17,405);
    CHECK(!proof.result(a).succeeded_for(a)); // ACK alone is not loot
    proof.server_inventory_added(stale,405,true);
    proof.server_inventory_added(a,405,false);
    CHECK(!proof.result(a).succeeded_for(a));
    proof.server_inventory_added(a,405,true);
    CHECK(!proof.result(a).succeeded_for(a)); // drop not removed
    proof.server_drop_removed(a,300,true);
    proof.server_drop_removed(stale,301,true);
    CHECK(!proof.result(a).succeeded_for(a));
    proof.server_drop_removed(a,301,true);
    CHECK(proof.result(a).succeeded_for(a));
    proof.clear_completed();

    proof.begin(req,302,405);
    proof.on_lost_ack_or_timeout();
    CHECK(proof.result(a).phase == contracts::CapabilityPhase::needs_reconciliation);
    bool threw = false;
    try { proof.begin(req,302,405); } catch(const std::logic_error&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { proof.clear_completed(); } catch(const std::logic_error&) { threw = true; }
    CHECK(threw);
    proof.reconcile(a,false,true,false); // stale snapshot not evidence
    CHECK(!proof.result(a).succeeded_for(a));
    proof.reconcile(a,true,true,true); // ambiguous: duplicate/drop alive
    CHECK(!proof.result(a).succeeded_for(a));
    proof.reconcile(a,true,true,false); // fresh deltas + removed
    CHECK(proof.result(a).succeeded_for(a));
    proof.clear_completed();

    proof.begin(req,303,406);
    proof.server_pickup_ack(a,17,406);
    proof.server_inventory_added(a,406,true);
    proof.on_lost_ack_or_timeout();
    proof.reconcile(a,true,false,true);
    CHECK(proof.result(a).phase == contracts::CapabilityPhase::failed);
    proof.clear_completed();
}
