#include "../../src/gameplay/movement/recovery.hpp"
#include <stdexcept>
#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (0)

using namespace ktmbot;
using namespace ktmbot::gameplay::movement;

int main() {
    const contracts::SessionIdentity a{"bot","world",17,10,4};
    const contracts::SessionIdentity stale{"bot","world",17,10,5};
    const contracts::ProtocolRequest request{a,"b1.move","move-1",5000,false};
    StuckRecovery watch({100,20,2,3});
    CHECK(watch.phase() == TravelPhase::idle);
    watch.begin(request,{10,10},{100,10},100);
    CHECK(watch.observe(a,{100,10},false,150) == TravelPhase::moving);
    CHECK(!watch.result(a).succeeded_for(a));
    CHECK(watch.observe(a,{30,10},true,180) == TravelPhase::moving);
    CHECK(watch.observe(a,{30,10},false,279) == TravelPhase::moving);
    CHECK(watch.observe(a,{30,10},false,280) == TravelPhase::repath_needed);
    CHECK(!watch.replan(a,{30,10},true,299));
    CHECK(!watch.replan(a,{30,10},false,300));
    CHECK(!watch.replan(stale,{30,10},true,300));
    CHECK(watch.replan(a,{30,10},true,300) && watch.repaths() == 1);
    CHECK(watch.observe(a,{31,10},true,399) == TravelPhase::moving);
    CHECK(watch.observe(a,{31,10},false,500) == TravelPhase::repath_needed);
    CHECK(watch.replan(a,{31,10},true,520) && watch.repaths() == 2);
    CHECK(watch.observe(a,{31,10},false,621) == TravelPhase::exhausted);
    CHECK(watch.result(a).phase == contracts::CapabilityPhase::failed);

    watch.reset();
    watch.begin(request,{10,10},{100,10},700);
    CHECK(watch.observe(a,{98,12},true,701) == TravelPhase::arrived);
    CHECK(watch.result(a).succeeded_for(a));
    CHECK(!watch.result(stale).succeeded_for(stale));
    watch.reset();
    watch.begin(request,{10,10},{100,10},1000);
    CHECK(watch.observe(stale,{100,10},true,1001) == TravelPhase::resync_required);
    CHECK(!watch.result(a).succeeded_for(a));
    bool threw = false;
    try { StuckRecovery invalid({0,10,1,2}); }
    catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
}
