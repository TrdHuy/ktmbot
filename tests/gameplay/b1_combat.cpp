#include "../../src/gameplay/combat/evidence.hpp"
#include <stdexcept>
#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (0)

using namespace ktmbot;
using namespace ktmbot::gameplay::combat;

int main() {
    const contracts::SessionIdentity a{"bot","world",17,10,4};
    const contracts::SessionIdentity stale{"bot","world",17,10,5};
    const contracts::ProtocolRequest request{a,"b1.combat.cast","attack-1",5000,true};
    AttackEvidence proof;
    proof.begin(request,42,100);
    CHECK(!proof.may_send());
    proof.server_cast_reply(a,false);
    CHECK(proof.result(a).phase == contracts::CapabilityPhase::waiting_for_server);
    proof.server_damage(a,17,42,99,false); // local prediction, not a server result
    proof.server_damage(stale,17,42,99,true);
    proof.server_damage(a,18,42,90,true);
    proof.server_damage(a,17,41,90,true);
    proof.server_damage(a,17,42,100,true);
    CHECK(!proof.result(a).succeeded_for(a));
    proof.server_damage(a,17,42,90,true);
    CHECK(proof.result(a).succeeded_for(a));
    CHECK(!proof.result(stale).succeeded_for(stale));
    proof.clear_completed();
    CHECK(proof.may_send());

    proof.begin(request,42,100);
    proof.lost_ack_or_timeout();
    CHECK(proof.needs_reconciliation());
    CHECK(!proof.result(a).succeeded_for(a));
    bool threw = false;
    try { proof.clear_completed(); } catch (const std::logic_error&) { threw=true; }
    CHECK(threw);
    threw = false;
    try { proof.begin(request,43,100); } catch (const std::logic_error&) { threw=true; }
    CHECK(threw);
    proof.resolved_after_resync(a,false,true);
    CHECK(proof.needs_reconciliation());
    proof.resolved_after_resync(a,true,false);
    CHECK(proof.result(a).phase == contracts::CapabilityPhase::failed);
    proof.clear_completed();

    proof.begin(request,42,50);
    proof.server_cast_reply(a,true);
    CHECK(proof.result(a).phase == contracts::CapabilityPhase::failed);
    proof.clear_completed();
}
