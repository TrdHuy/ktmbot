#include "../src/protocol/dispatcher.hpp"
#include <iostream>
#include <stdexcept>
#include <vector>
void check(bool x,const char* msg){if(!x)throw std::runtime_error(msg);}
int main(){
 try{
    ktmbot::protocol::Dispatcher d(3,16);
    using ktmcore::serialization::Frame;
    d.push(Frame{141,{1,2,3}});d.push(Frame{166,{4,5}});
    std::vector<int> ids;d.drain([&](const auto& frame){ids.push_back(frame.command);});
    check(ids.size()==2&&ids[0]==141&&ids[1]==166&&d.size()==0,"stable delivery order");
    check(d.received()==d.delivered(),"no packet loss");
    d.push(Frame{100,{1}});d.push(Frame{101,{2}});d.push(Frame{102,{3}});
    bool exceeded=false;try{d.push(Frame{103,{4}});}catch(...){exceeded=true;}
    check(exceeded&&d.size()==3,"overflow explicitly fails");
    d.clear();
    using Tracker=ktmbot::protocol::RequestTracker;
    Tracker t;
    t.expect(104,7,0,1000,false);
    check(!t.observe(141,7)&&!t.observe(104,6),"unsolicited and old generation ignored");
    check(t.observe(104,7)&&t.status()==Tracker::Status::acknowledged,"correlated reply accepted");
    t.clear();t.expect(50047,8,100,200,true);t.timeout(500);
    check(t.status()==Tracker::Status::indeterminate,"side effects cannot retry blindly");
    t.clear();t.expect(106,9,100,200,false);t.disconnect();
    check(t.status()==Tracker::Status::timed_out,"login request can be reconciled");
    std::cout<<"dispatcher-test=PASS order=PASS backpressure=PASS correlation=PASS side-effect=indeterminate\n";
    return 0;
 }catch(const std::exception& e){std::cerr<<"dispatcher-test=FAIL "<<e.what()<<"\n";return 1;}
}
