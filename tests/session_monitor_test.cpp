#include "../src/session_monitor.hpp"

#include <iostream>
#include <span>
#include <stdexcept>
#include <vector>

static void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

int main() {
    try {
        ktmcore::session::Receiver receiver;
        require(receiver.pulse.heart.sign_in("19")==19,"session token");
        SessionMonitor session(receiver,77,6,7800,3400,0);
        std::vector<int> sent;
        auto send=[&](int cmd,std::span<const std::uint8_t> data){
            require(cmd==23 && !data.empty(),"heartbeat payload");
            sent.push_back(cmd);
            return true;
        };
        require(session.tick(9999,109999,send) && sent.empty(),"premature heartbeat");
        require(session.tick(10000,110000,send) && sent.size()==1,"first heartbeat");
        session.observe({141,{1,2,3}},10001,110001);
        session.observe({23,{8,77,24,110}},10002,110002);
        require(session.frames_observed()==2 && session.heartbeats_received()==1,"all events handled");
        require(session.commands().at(141)==1 && session.commands().at(23)==1,"unsolicited packet retained in metrics");
        require(session.tick(60000,160000,send) && sent.size()==1,"no heartbeat before 60s");
        require(session.tick(70000,170000,send) && sent.size()==2,"second heartbeat after 60s");
        require(session.heartbeats_sent()==2,"sent statistics");
        bool rejected=false;
        try { session.observe({32767,{}},71000,171000); }
        catch(const std::runtime_error&) { rejected=true; }
        require(rejected,"server rejection must stop session");

        ktmcore::session::Receiver fail_receiver;
        require(fail_receiver.pulse.heart.sign_in("20")==20,"fail token");
        SessionMonitor failing(fail_receiver,42,6,0,0,0);
        require(!failing.tick(10000,110000,[](int,auto){return false;}),"send failures propagate");
        require(failing.heartbeats_sent()==0,"failed send must not be counted");
        std::cout<<"session-monitor-test=PASS heartbeats=2 observed=2 rejection=PASS failure=PASS\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"session-monitor-test=FAIL reason="<<e.what()<<"\n";
        return 1;
    }
}
