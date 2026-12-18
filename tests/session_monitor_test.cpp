#include "../src/session_monitor.hpp"
#include <ktmcore/serialization/message.hpp>
#include <cassert>
#include <iostream>
#include <vector>

int main() {
    ktmcore::session::Receiver receiver;
    assert(receiver.pulse.heart.sign_in("19")==19);
    SessionMonitor session(receiver,77,6,7800,3400,0);
    std::vector<int> sent;
    auto send=[&](int cmd,std::span<const std::uint8_t> data){
        assert(cmd==23 && !data.empty()); sent.push_back(cmd); return true;
    };
    assert(session.tick(9999,109999,send) && sent.empty());
    assert(session.tick(10000,110000,send) && sent.size()==1);
    session.observe({141,{1,2,3}},10001,110001);
    session.observe({23,{8,77,24,110}},10002,110002);
    assert(session.frames_observed()==2 && session.heartbeats_received()==1);
    assert(session.commands().at(141)==1 && session.commands().at(23)==1);
    assert(session.tick(60000,160000,send) && sent.size()==1);
    assert(session.tick(70000,170000,send) && sent.size()==2);
    assert(session.heartbeats_sent()==2);
    bool rejected=false;
    try { session.observe({32767,{}},71000,171000); } catch(const std::runtime_error&) { rejected=true; }
    assert(rejected);
    std::cout<<"session-monitor-test=PASS heartbeats=2 observed=2\n";
}
