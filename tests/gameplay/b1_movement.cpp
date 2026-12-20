#include "../../src/gameplay/movement/recovery.hpp"
#include <stdexcept>
#include <iostream>
#include <limits>
static unsigned checks=0;
#define CHECK(condition) do { ++checks; if (!(condition)) throw std::runtime_error(#condition); } while (0)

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

    // A position received at/after the original intent deadline cannot turn
    // an unresolved movement into successful arrival.
    for (std::uint64_t observed_at : {1050U,1051U}) {
        StuckRecovery bounded({100,20,2,3});
        auto expiring=request;expiring.deadline_monotonic_ms=1050;expiring.has_side_effect=true;
        bounded.begin(expiring,{10,10},{100,10},1000);
        CHECK(bounded.observe(a,{100,10},true,observed_at)!=TravelPhase::arrived);
        CHECK(!bounded.result(a).succeeded_for(a));
        CHECK(bounded.result(a).outcome->phase==contracts::RequestPhase::indeterminate);
    }
    {
        StuckRecovery bounded({100,20,2,3});
        auto expiring=request;expiring.deadline_monotonic_ms=1050;
        bounded.begin(expiring,{10,10},{100,10},1000);
        CHECK(bounded.observe(a,{100,10},true,1049)==TravelPhase::arrived);
        CHECK(!bounded.replan(a,{10,10},true,1051));
        CHECK(bounded.phase()==TravelPhase::arrived);
    }
    for (std::uint64_t deadline : {999U,1000U}) {
        StuckRecovery bounded({100,20,2,3});
        auto expired=request;expired.deadline_monotonic_ms=deadline;
        bool rejected=false;
        try {bounded.begin(expired,{10,10},{100,10},1000);}
        catch (const std::invalid_argument&) {rejected=true;}
        CHECK(rejected);
    }
    {
        StuckRecovery bounded({100,20,2,3});
        auto expiring=request;expiring.deadline_monotonic_ms=1250;expiring.has_side_effect=true;
        bounded.begin(expiring,{10,10},{100,10},1000);
        CHECK(bounded.observe(a,{10,10},false,1100)==TravelPhase::repath_needed);
        CHECK(!bounded.replan(a,{10,10},true,1250));
        CHECK(bounded.phase()==TravelPhase::exhausted);
        CHECK(bounded.result(a).outcome->phase==contracts::RequestPhase::indeterminate);
    }
    {
        StuckRecovery bounded({100,20,2,3});
        bounded.begin(request,{10,10},{100,10},1000);
        CHECK(bounded.observe(a,{20,10},true,1100)==TravelPhase::moving);
        CHECK(bounded.observe(a,{100,10},true,1099)==TravelPhase::resync_required);
        CHECK(!bounded.result(a).succeeded_for(a));
    }
    {
        StuckRecovery bounded({100,200,2,3});
        auto far=request;far.deadline_monotonic_ms=std::numeric_limits<std::uint64_t>::max();
        far.has_side_effect=true;
        bounded.begin(far,{10,10},{100,10},far.deadline_monotonic_ms-1000);
        CHECK(bounded.observe(a,{10,10},false,far.deadline_monotonic_ms-100)==TravelPhase::exhausted);
        CHECK(!bounded.replan(a,{10,10},true,far.deadline_monotonic_ms-99));
        CHECK(bounded.result(a).outcome->phase==contracts::RequestPhase::indeterminate);
    }
    std::cout<<"b1-movement=PASS checks="<<checks<<" (synthetic watchdog contract, no live proof)\n";
}
