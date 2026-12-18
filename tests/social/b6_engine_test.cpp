#include "../../src/social/engine.hpp"
#include <iostream>
#include <stdexcept>
#include <utility>

using namespace ktmbot;
using namespace ktmbot::social;
using namespace ktmbot::contracts;

namespace {
struct FakeServer {int tag=1;};
template<class T> void require(const T& ok,std::string_view msg){if(!static_cast<bool>(ok))throw std::runtime_error(std::string(msg));}
WorkerBudget worker(std::string name,std::int64_t role) {
    WorkerBudget b;
    b.session={std::move(name),"world-test",role,4,7};
    b.worker_owns_lease=b.online=b.policy_allows=true;
    b.decision_tokens=10;b.max_queued_bytes=4096;
    return b;
}
Policy policy(){
    Policy p;
    p.chat=p.party_create=p.party_invite=p.party_join=p.party_approve=p.party_leave=true;
    p.follow_leader=p.family_join=p.family_leave=p.guild_reply=p.guild_leave=true;
    p.action_timeout_ms=5000;p.chat_cooldown_ms=1000;p.max_chat_bytes=200;
    p.max_incoming_bytes=1000;p.max_chat_rules=10;
    p.follow_distance=10;
    p.allowed_chat_channels={4,5,7,8};
    return p;
}
MapPermissions permissions(){return {true,true,true,true,6};}
}

int main(){
try{
    FakeServer server;
    auto alice=worker("alice-bot",101),bob=worker("bob-bot",102);
    ObservedStateView<FakeServer> alice_state{alice.session,&server,10000,false};
    ObservedStateView<FakeServer> bob_state{bob.session,&server,10000,false};
    Engine a(policy(),{{Channel::near,"xin chao","Chao ban!"},
                       {Channel::private_message,"di team","Minh se xem loi moi nhe."},
                       {Channel::global,"hello","Chao moi nguoi!"}});
    Engine b(policy());
    const auto perms=permissions();
    PartyView empty;
    auto created=a.party(alice,alice_state,empty,perms,ActionKind::party_create,0,-1,10000,"create");
    require(created,"Alice creates a party via a normal planned action");
    require(!a.reconcile_party(*created.action,alice_state,empty,true).postcondition_verified,
            "send/ACK must not count as team creation");
    auto denied_create=perms; denied_create.create=false;
    require(!a.party(alice,alice_state,empty,denied_create,ActionKind::party_create,0,-1,10000,"map-create-denied"),
            "create requires separate GameServer AllowCreateTeam permission");
    PartyView first{88,101,{{101,6,100,100}}, {}};
    auto created_result=a.reconcile_party(*created.action,alice_state,first,true);
    require(created_result.committed_for(alice.session),"observed server team creation");
    auto invited=a.party(alice,alice_state,first,perms,ActionKind::party_invite,102,-1,10001,"invite-bob");
    require(invited,"only leader invites target");
    auto premature=a.reconcile_party(*invited.action,alice_state,first,true);
    require(!premature.committed_for(alice.session),"no success from sending invite");
    auto requested=b.party(bob,bob_state,empty,perms,ActionKind::party_request,101,-1,10002,"ask-alice");
    require(requested && !b.reconcile_party(*requested.action,bob_state,first,true).postcondition_verified,
            "request does not confirm before bot joins target team");
    Invite invitation{88,101,3};
    auto accepted=b.party(bob,bob_state,empty,perms,ActionKind::party_accept,101,88,10002,"accept-alice",invitation);
    require(accepted && accepted.action->invite_serial==3,"accept observed invite with correct serial");
    auto wrong_sender=b.party(bob,bob_state,empty,perms,ActionKind::party_accept,999,88,10002,"bad-invite",invitation);
    require(!wrong_sender,"cannot accept spoofed invite sender");
    PartyView united{88,101,{{101,6,100,100},{102,6,0,0}}, {}};
    require(b.reconcile_party(*requested.action,bob_state,united,true).committed_for(bob.session),
            "join request verified against target leader in authoritative roster");
    PartyView different{99,999,{{999,6,1,1},{102,6,2,2}}, {}};
    require(!b.reconcile_party(*requested.action,bob_state,different,true).committed_for(bob.session),
            "joining an unrelated party is not confirmation of requested team");
    auto applicants=first; applicants.applicants={102};
    auto approved=a.party(alice,alice_state,applicants,perms,ActionKind::party_approve,102,88,10002,"approve-bob");
    require(approved && a.reconcile_party(*approved.action,alice_state,united,true).committed_for(alice.session),
            "leader approves observed applicant and verifies joined member");
    require(b.reconcile_party(*accepted.action,bob_state,united,true).committed_for(bob.session),
            "Bob joins team with server-observed roster");
    require(a.reconcile_party(*invited.action,alice_state,united,true).committed_for(alice.session),
            "Alice invite verified after server-observed member");
    require(b.commit(united,102,"do-quest-together"),"commit team activity");
    require(!b.party(bob,bob_state,united,perms,ActionKind::party_leave,0,88,10003,"leave-early"),
            "cannot abandon team promise");
    auto follow=b.follow(bob,bob_state,united,6,0,0,true);
    require(follow.target && follow.target->leader==101 && follow.target->x==100 &&
            follow.reason=="delegate_to_B1","B6 suggests leader position; B1 owns movement");
    require(!b.follow(bob,bob_state,united,6,0,0,false).target,"deny stale leader position");
    united.members[0].map=7;
    require(!b.follow(bob,bob_state,united,6,0,0,true).target,"cross-map requires B1 portal");
    united.members[0].map=6;
    require(b.release_commitment(88),"release only same active team");
    auto leaving=b.party(bob,bob_state,united,perms,ActionKind::party_leave,0,88,10004,"leave-later");
    require(leaving,"can leave after explicit release");
    require(on_lost_ack(leaving.action->request.has_side_effect)==RequestPhase::indeterminate,
            "lost ACK requires reconciliation and never blind replay");
    require(!b.reconcile_party(*leaving.action,bob_state,united,false).committed_for(bob.session),
            "do not invent state during lost ACK");
    require(b.reconcile_party(*leaving.action,bob_state,empty,true).committed_for(bob.session),
            "leave committed only after server roster removed");

    IncomingChat hello{Channel::near,"Human","","XIN CHAO",true};
    auto chat=a.chat(alice,alice_state,hello,"BotA",first,false,false,1,11000,"chat1");
    require(chat && chat.action->message=="Chao ban!" && !chat.action->request.has_side_effect,
            "rule-based no-LLM chat generates safe reply");
    require(!a.chat(alice,alice_state,hello,"BotA",first,false,false,1,11010,"chat2"),
            "chat flood cooldown");
    require(!a.chat(alice,alice_state,{Channel::global,"Human","","hello",true},"BotA",first,false,false,1,12100,"chat3"),
            "GameServer global chat minimum level 20");
    require(!a.chat(alice,alice_state,{Channel::private_message,"Human","OtherBot","di team",true},
                    "BotA",first,false,false,25,12100,"chat4"),"private only to this role");
    auto private_reply=a.chat(alice,alice_state,{Channel::private_message,"Human","BotA","di team",true},
                              "BotA",first,false,false,25,12100,"chat5");
    require(private_reply && private_reply.action->receiver=="Human","safe private reply");
    require(!a.chat(alice,alice_state,{Channel::near,"<invalid>","","xin chao",true},
                    "BotA",first,false,false,25,14100,"chat6"),"reject markup sender");
    auto stale=bob_state;stale.session.connection_generation++;
    require(!b.party(bob,stale,empty,perms,ActionKind::party_create,0,-1,15000,"fenced"),
            "fail closed after stale generation");
    auto denied=perms;denied.leave=std::nullopt;
    require(!a.party(alice,alice_state,first,denied,ActionKind::party_leave,0,88,15000,"unknown-map"),
            "unknown map permissions fail closed");
    auto full=first; full.members.resize(6);
    require(!a.party(alice,alice_state,full,perms,ActionKind::party_invite,777,-1,15000,"full-team"),
            "team capacity comes from server metadata");
    require(!a.group(alice,alice_state,ActionKind::family_join,42,15000,"no-core",false),
            "family join requires ktmcore eligibility");
    require(a.group(alice,alice_state,ActionKind::family_join,42,15000,"family",true),
            "ktmcore eligibility can authorize a request, not success");
    std::cout<<"B6 two-bot in-process social simulation: PASS; no live GameServer/client.\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"B6 FAIL: "<<e.what()<<'\n';return 1;}
}
