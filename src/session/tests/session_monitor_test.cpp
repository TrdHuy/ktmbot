#include "../session_monitor.hpp"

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
        require(session.tick(0,100000,send) && sent.size()==1,"first heartbeat right after entering");
        require(session.tick(10000,110000,send) && sent.size()==1,"one early heartbeat only");
        session.observe({141,{1,2,3}},10001,110001);
        session.observe({23,{8,77,24,110}},10002,110002);
        require(session.frames_observed()==2 && session.heartbeats_received()==1,"all events handled");
        require(session.commands().at(141)==1 && session.commands().at(23)==1,"unsolicited packet retained in metrics");
        require(session.tick(59999,159999,send) && sent.size()==1,"no heartbeat before 60s");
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
        ktmcore::session::Receiver scene;
        require(scene.pulse.heart.sign_in("22")==22,"scene token");
        SessionMonitor visibility(scene,77,6,7800,3400,0);
        scene.world.character.peers[88]=std::make_shared<ktmcore::state::Entity>(
            ktmcore::serialization::Object{{1,{std::int64_t(88)}},{12,{std::int64_t(6)}}});
        scene.world.character.peers[99]=std::make_shared<ktmcore::state::Entity>(
            ktmcore::serialization::Object{{1,{std::int64_t(99)}},{12,{std::int64_t(28)}}});
        int reports=0;
        auto pos=[&](int cmd,std::span<const std::uint8_t> data){
            if(cmd==112){
                ++reports;
                using namespace ktmcore::serialization;
                Schema schema{{"position",{{"int","int","int","int","*int"},{}}}};
                auto row=decode_message(schema,"position",data,{1,2,3,4,5});
                require(bool(row),"position decode");
                const ktmcore::state::Entity parsed(*row);
                require(parsed.number(1)==77&&parsed.number(2)==6&&parsed.number(3)==7800&&parsed.number(4)==3400,"observed position");
                const auto& fields=parsed.fields;
                bool seen=false;
                for(const auto& [tag,value]:fields)if(tag==5){
                    auto ids=std::get_if<List>(&value.data);
                    require(ids&&ids->size()==1&&std::get<std::int64_t>(ids->front().data)==88,"only observed same-map peer");
                    seen=true;
                }
                require(seen,"peer list present");
            }
            return true;
        };
        require(visibility.tick_scene(799,100799,pos)&&reports==0,"no early position report");
        require(visibility.tick_scene(800,100800,pos)&&reports==1,"ordinary position report");
        scene.context.transfer=true;
        require(visibility.tick_scene(2000,102000,pos)&&reports==1,"no position during transfer");
        std::cout<<"session-monitor-test=PASS heartbeats=2 observed=2 rejection=PASS failure=PASS\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"session-monitor-test=FAIL reason="<<e.what()<<"\n";
        return 1;
    }
}
