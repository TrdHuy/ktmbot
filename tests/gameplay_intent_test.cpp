#include "../src/persistence/store.hpp"
#include "../libs/gametypes/src/contract/capability.hpp"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

namespace db=ktmbot::persistence;
namespace c=ktmbot::contracts;
static void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){
    const auto path=std::filesystem::temp_directory_path()/("ktmbot-b-intent-"+std::to_string(getpid())+".sqlite");
    auto cleanup=[&]{std::filesystem::remove(path);std::filesystem::remove(path.string()+"-wal");std::filesystem::remove(path.string()+"-shm");};
    cleanup();
    try {
        {
            db::Store a(path.string()),b(path.string());
            a.register_bot({"bot1","qa","group1","account1","eco"});
            a.desired("bot1","online");
            check(a.update_role("bot1",77),"role");
            const auto lease=a.acquire("bot1","worker1",30000);
            const c::SessionIdentity owner{"bot1","qa",77,static_cast<std::uint64_t>(lease.epoch),1};
            const c::ProtocolRequest req{owner,"b4.shop.buy","intent-1",10000,true};
            auto wrong=req;wrong.session.world_id="other";
            check(!a.start_gameplay_intent(wrong,lease,"gold=100"),"world fencing");
            wrong=req;wrong.session.role_id=78;
            check(!a.start_gameplay_intent(wrong,lease,"gold=100"),"role fencing");
            check(!a.start_gameplay_intent(req,lease,""),"before state required");
            check(a.start_gameplay_intent(req,lease,"gold=100"),"durable pre-send");
            check(!b.start_gameplay_intent(req,lease,"gold=100"),"duplicate blocked");
            auto second=req;second.intent_id="intent-2";
            check(!a.start_gameplay_intent(second,lease,"gold=100"),"unresolved intent blocks new side effects");
            bool bypass=false;
            try{a.intent_status("bot1","intent-1","confirmed","fake");bypass=true;}catch(const std::runtime_error&){}
            check(!bypass,"legacy journal API cannot resolve new gameplay authority");
            c::ProtocolOutcome outcome{req,c::RequestPhase::confirmed,true,false};
            check(!a.finish_gameplay_intent(outcome,owner,lease,"ACK"),"ACK alone rejected");
            outcome.phase=c::RequestPhase::indeterminate;
            check(a.finish_gameplay_intent(outcome,owner,lease,"lost ACK"),"persist lost ACK");
            check(!a.start_gameplay_intent(second,lease,"gold=100"),"lost ACK prevents replay");
            a.release("bot1",lease);
            const auto next=b.acquire("bot1","worker2",30000);
            check(next.granted&&next.epoch>lease.epoch,"lease takeover");
            const c::SessionIdentity new_owner{"bot1","qa",77,static_cast<std::uint64_t>(next.epoch),1};
            outcome.phase=c::RequestPhase::confirmed;
            outcome.postcondition_verified=true;
            check(!a.finish_gameplay_intent(outcome,owner,lease,"old ACK"),"old owner cannot commit");
            check(!b.finish_gameplay_intent(outcome,new_owner,next,"old ACK"),"cross-generation ACK rejected");
            check(!b.finish_gameplay_intent(outcome,new_owner,next,"",true),"fresh receipt required");
            check(b.finish_gameplay_intent(outcome,new_owner,next,"fixture server reloaded inventory: gold=50",true),
                  "explicit reconciliation by new owner");
            check(b.unresolved_intents("bot1").empty(),"journal resolved");
            second.session=new_owner;
            check(b.start_gameplay_intent(second,next,"gold=50"),"next distinct intent allowed");
            c::ProtocolOutcome denied{second,c::RequestPhase::rejected,true,false};
            check(!b.finish_gameplay_intent(denied,new_owner,next,"unverified rejection"),"unverified rejection denied");
            denied.postcondition_verified=true;
            check(b.finish_gameplay_intent(denied,new_owner,next,"fixture definitive server rejection"),"terminal rejection accepted");
            check(!b.start_gameplay_intent(second,next,"gold=50"),"rejected intent ID cannot replay");
            auto third=second;third.intent_id="intent-3";
            check(b.start_gameplay_intent(third,next,"gold=50"),"new intent after terminal rejection");
        }
        {
            db::Store restarted(path.string());
            check(restarted.unresolved_intents("bot1").size()==1,"journal survives process restart");
        }
        cleanup();
        std::cout<<"gameplay-intent=PASS (SQLite/authority fixtures; no live game actions)\n";
        return 0;
    }catch(const std::exception& e){cleanup();std::cerr<<"gameplay-intent=FAIL "<<e.what()<<"\n";return 1;}
}
