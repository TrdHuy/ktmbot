#include "../../src/gameplay/movement/ordinary_recovery.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include "../../src/session/state/world_projection.hpp"
#include <algorithm>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace m=ktmbot::gameplay::movement;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
static std::string policy_text(){
    const std::string sha(64,'a');
    return "limit 2 30000\ntown 35 6 7800 3400 49 "+sha+"\ntown 6 6 7800 3400 49 "+sha+"\nsit 6 100 100 "+sha+"\n";
}
struct Driver {
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    ktmcore::session::Receiver receiver;
    c::SessionIdentity id{"bot;recover","qa;world",17,2,3};
    m::RecoveryPolicy policy=*m::RecoveryPolicy::parse(policy_text());
    std::unique_ptr<WorldProjection> projection;
    std::vector<s::Frame> sent;
    std::uint64_t now=100;
    Driver(I map=35,I hp=0,I maximum=100){
        s::Object role{{1,{I(17)}},{5,{I(5)}},{10,{I(0)}},{12,{map}},{13,{I(7800)}},{14,{I(3400)}},
            {15,{I(0)}},{16,{hp}},{17,{maximum}},{18,{I(20)}},{19,{I(100)}},{20,{I(20)}},{21,{I(100)}}};
        auto wire=s::encode_message(*schema,"role_data",role);check(bool(wire),"real role_data fixture encodes");
        if(hp==0){auto fields=s::decode_fields(*wire);check(bool(fields),"role wire fields decode");
            check(std::none_of(fields->begin(),fields->end(),[](const auto& p){return p.first==16;}),
                  "dead HP0 is physically omitted by protobuf producer");}
        auto decoded=s::decode_message(*schema,"role_data",*wire,{1,5,12});check(bool(decoded),"role_data decodes through core Codec");
        receiver.context.active=true;
        projection=std::make_unique<WorldProjection>(std::move(*decoded),receiver,schema,id,now);
    }
    c::CoreStateView view()const{return projection->view(id);}
    c::WorkerBudget budget()const{return {id,1,0,4096,1,true,true,true};}
    template<class Action> void watch(Action& action){
        projection->set_observer([&action,this](const s::Frame& frame,const ktmcore::session::WorldEvent& event,std::uint64_t at){
            action.observe(frame.command,event,receiver.world,id,at,frame.body);});
    }
    template<class Action> bool start(Action& action,bool journal=true){
        if(!journal)return false;
        if(!action.admit(view(),budget(),now))return false;
        sent.push_back(action.packet);return true;
    }
    void packet(int command,std::string_view name,s::Object values){
        auto bytes=s::encode_message(*schema,name,values);check(bool(bytes),"server fixture encodes");
        projection->observe({command,std::move(*bytes)},63933330000000,now+=10);
    }
    void revive(I actor=17,I hp=20,I x=7800,I y=3400){
        packet(119,"monster_realive_data",{{1,{actor}},{2,{x}},{3,{y}},{4,{I(0)}},{5,{I(12)}},
            {6,{hp}},{7,{I(20)}},{8,{I(20)}}});
    }
    void transfer(I map=6,I actor=17,I status=-1){
        packet(123,"scmap_change",{{1,{actor}},{2,{I(-1)}},{3,{map}},{4,{I(7800)}},{5,{I(3400)}},{6,{I(0)}},{7,{status}}});
    }
    void raw_notice(const std::string& text){
        projection->observe({162,s::Bytes(text.begin(),text.end())},63933330000000,now+=10);
    }
    void notice(I actor=17,I map=6,I x=7800,I y=3400,I direction=0,I restore=0){
        raw_notice(std::to_string(actor)+":"+std::to_string(map)+":"+std::to_string(x)+":"+
                   std::to_string(y)+":"+std::to_string(direction)+":"+std::to_string(restore));
    }
    bool respond(m::TownRevive& action){
        auto packet=action.take_forced_map_request(view(),budget(),*schema,now);
        if(!packet)return false;
        sent.push_back(std::move(*packet));return true;
    }
    void speed(){
        packet(45019,"g2_c_move_speed_changed",{{1,{id.role_id}},{2,{I(12)}}});
    }
    void posture(I actor=17,I action=8,I x=7800){
        packet(50007,"g2_c_sprite_change_action",{{1,{actor}},{2,{I(0)}},{3,{x}},{4,{I(3400)}},{5,{action}}});
    }
    void health(I hp,I maximum=100,I actor=17){
        packet(166,"sprite_life_change_data",{{1,{actor}},{2,{hp}},{3,{I(20)}},{4,{I(20)}},
            {5,{maximum}},{6,{I(100)}},{7,{I(100)}}});
    }
    void peer(){receiver.world.character.peers[18]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{I(18)}},{12,{I(35)}},{13,{I(7800)}},{14,{I(3400)}},{16,{I(0)}},{17,{I(100)}}});}
    m::TownRevive town(){
        const auto map=receiver.world.character.role.number(12);
        auto plan=m::plan_town_revive(policy.towns.at(map),view(),budget(),*schema,now,now+30000,"revive-1");
        check(plan.command.has_value(),"normal town revival plan");return std::move(*plan.command);
    }
    m::SitRecovery sit(m::SitRule rule={}){
        if(!rule.map)rule=policy.sits.at(6);
        // Explicit source-clock-shaped value supplied by host; never the monotonic action deadline.
        auto plan=m::plan_sit(rule,view(),budget(),*schema,63933330000000,now,now+30000,"sit-1");
        check(plan.command.has_value(),"ordinary sitting plan");return std::move(*plan.command);
    }
    void enter(){
        check(projection->begin_region_entry(id,6),"consume actual core map transfer");
        const std::string role=std::to_string(id.role_id);sent.push_back({106,s::Bytes(role.begin(),role.end())});
        check(projection->acknowledge_region_play(id,role),"accept matching normal PLAY response");
        sent.push_back({124,{}}); // Same ordinary host hook as AsyncBot, after accepted106.
        speed();
        check(view().fresh_for(id),"own post124 speed sync restores original-generation freshness");
    }
};

static void policy_and_plan_tests(){
    auto policy=m::RecoveryPolicy::parse(policy_text());check(bool(policy),"explicit complete policy parses");
    check(policy->sit_entry_settle_ms==0,"legacy policy has no implicit entry delay");
    for(int delay:{0,1,1000,10000}){
        auto settled=m::RecoveryPolicy::parse(policy_text()+"settle "+std::to_string(delay)+"\n");
        check(settled&&settled->sit_entry_settle_ms==unsigned(delay),"explicit bounded entry settle parses");
    }
    for(const char* row:{"settle -1\n","settle 10001\n","settle\n","settle 1 extra\n","settle 1\nsettle 1\n"})
        check(!m::RecoveryPolicy::parse(policy_text()+row),"invalid or duplicate entry settle rejected");
    auto unbounded=*policy;unbounded.sit_entry_settle_ms=10001;
    check(!unbounded.valid(),"programmatic entry settle remains bounded");
    const std::string sha(64,'a');
    for(const auto& text:std::vector<std::string>{"",policy_text()+"limit 2 30000\n",policy_text()+"sit 6 100 100 "+sha+"\n",
        policy_text()+"town 35 6 7800 3400 49 "+sha+"\n",policy_text()+"unknown 1\n",
        "limit 0 30000\ntown 35 6 7800 3400 49 "+sha+"\nsit 6 100 100 "+sha+"\n",
        "limit 17 30000\ntown 35 6 7800 3400 49 "+sha+"\nsit 6 100 100 "+sha+"\n",
        "limit 2 999\ntown 35 6 7800 3400 49 "+sha+"\nsit 6 100 100 "+sha+"\n",
        "limit 2 300001\ntown 35 6 7800 3400 49 "+sha+"\nsit 6 100 100 "+sha+"\n",
        "limit 2 30000\ntown 35 6 7800 3400 50 "+sha+"\nsit 6 100 100 "+sha+"\n",
        "limit 2 30000\ntown 35 6 7800 3400 49 "+sha+"\nsit 6 101 100 "+sha+"\n",
        "limit 2 30000\ntown 35 6 7800 3400 49 "+sha+"\nsit 35 100 100 "+sha+"\n",
        "limit 2 30000\ntown 35 6 7800 3400 49 "+sha+"\nsit 6 100 100 "+std::string(64,'b')+"\n"})
        check(!m::RecoveryPolicy::parse(text),"invalid/duplicate/incomplete/source-divergent policy rejected");
    Driver d;auto rule=d.policy.towns.at(35);
    check(ktmcore::session::Outgoing{*d.schema,17,false}.revive(1).has_value(),"core revive alone does not enforce online");
    for(int bad=0;bad<10;++bad){
        auto budget=d.budget();auto view=d.view();auto candidate=rule;
        if(bad==0)budget.online=false;
        if(bad==1)budget.worker_owns_lease=false;
        if(bad==2)budget.policy_allows=false;
        if(bad==3)budget.decision_tokens=0;
        if(bad==4)budget.queued_bytes=budget.max_queued_bytes;
        if(bad==5)view.resync_required=true;
        if(bad==6)++budget.session.connection_generation;
        if(bad==7)candidate.from_map=99;
        if(bad==8)candidate.max_level=4;
        if(bad==9)candidate.source_sha="unknown";
        check(!m::plan_town_revive(candidate,view,budget,*d.schema,100,1000,"denied").command,"host/rule gate precedes core revive");
    }
    for(int missing:{1,5,10,12,13,14,15,16,17}){
        Driver bad;std::erase_if(bad.receiver.world.character.role.fields,[&](const auto& field){return field.first==missing;});
        check(!m::plan_town_revive(rule,bad.view(),bad.budget(),*bad.schema,100,1000,"missing").command,
              "missing numeric snapshot field is not a dead role");
    }
    for(int mode=0;mode<7;++mode){
        Driver bad;
        if(mode==0)bad.receiver.world.character.role.set(16,1);
        if(mode==1)bad.receiver.world.character.role.set(16,-1);
        if(mode==2)bad.receiver.world.character.role.set(17,0);
        if(mode==3)bad.receiver.world.character.role.set(5,50);
        if(mode==4)bad.receiver.world.character.role.set(10,3);
        if(mode==5)bad.receiver.world.character.role.fields.emplace_back(16,s::Value{I(0)});
        if(mode==6)for(auto& [tag,value]:bad.receiver.world.character.role.fields)if(tag==16)value=s::Value{false};
        check(!m::plan_town_revive(rule,bad.view(),bad.budget(),*bad.schema,100,1000,"invalid").command,
              "alive/negative/deceptive HP, unknown max, high level and non-Peace stay unsupported");
    }
    Driver alive;alive.health(0);check(alive.town().packet.command==50011,"actual own166 HP0 supplies typed death state");
    Driver inactive;inactive.receiver.context.active=false;auto packet=s::encode_message(*inactive.schema,"sprite_life_change_data",{{1,{I(17)}},{2,{I(100)}},{5,{I(100)}}});
    inactive.projection->observe({166,*packet},63933330000000,110);
    check(inactive.receiver.world.character.role.number(16)==0,"inactive core Receiver does not import gameplay HP");
}

static void revive_tests(){
    Driver d;auto revive=d.town();d.watch(revive);
    check(!revive.confirmed(d.view())&&revive.receipt_fields().empty(),"prepared intent has no effect evidence");
    check(d.start(revive),"journal admission before one send");
    auto request=s::decode_message(*d.schema,"c2_g_client_revive",d.sent.front().body);
    check(request&&ktmcore::state::Entity(*request).number(1)==1&&d.sent.front().command==50011,
          "real core packet uses ordinary free town method1");
    check(revive.before_fields().find("from-map=35;from-x=7800;from-y=3400;")!=std::string::npos&&
          revive.before_fields().find(";pk-mode=0;")!=std::string::npos,"revival audit binds observed ordinary source position and PK mode");
    d.revive();check(!revive.confirmed(d.view())&&!revive.region_entry(),"own119 alone cannot prove cross-map arrival");
    d.notice();d.speed();
    check(!revive.region_entry()&&!revive.confirmed(d.view()),"own162 and DoRelive speed sync are not map entry");
    check(d.respond(revive)&&!d.respond(revive),"exact core forced response is consumed once before sending");
    auto forced=s::decode_message(*d.schema,"scmap_change",d.sent[1].body,{1,2,3,4,5});check(bool(forced),"actual core forced-map response decodes");
    const ktmcore::state::Entity forced_row(*forced);
    check(d.sent[1].command==123&&forced_row.number(1)==17&&forced_row.number(2)==-1&&forced_row.number(3)==6&&
          forced_row.number(4)==7800&&forced_row.number(5)==3400&&forced_row.number(8)==0,
          "negative gate follows only source-qualified own162 with core attempt0");
    d.transfer();check(revive.region_entry()==6&&!revive.confirmed(d.view())&&!revive.region_entered(d.view()),
                       "actual123 requires normal entry and fresh state");
    d.enter();check(revive.region_entered(d.view())&&revive.confirmed(d.view()),"same-generation119/123/entry completes revival");
    check(d.sent.size()==4&&d.sent[2].command==106&&d.sent[3].command==124,"normal123/106/124 handshake without a second revival");
    check(revive.receipt_fields().find(";own-revive=1;forced-notice=1;forced-request=1;map-transfer=1;region-entered=1;")!=std::string::npos&&
          revive.receipt_fields().find(";bot-hex=626f743b7265636f766572;")!=std::string::npos,"receipt binds transfer and escaped authority");
    auto new_view=d.view();++new_view.session.connection_generation;
    check(!revive.confirmed(new_view),"new generation cannot claim original revival receipt");
    check(!revive.admit(d.view(),d.budget(),d.now),"completed action cannot be dispatched again");

    Driver same(6);auto local=same.town();same.watch(local);check(same.start(local),"same-map admission");same.revive();same.speed();
    check(local.confirmed(same.view())&&!local.region_entry()&&same.sent.size()==1,"same-map source path confirms own119 without fictitious123/124");
    check(local.receipt_fields().find(";forced-notice=0;forced-request=0;map-transfer=0;region-entered=0;")!=std::string::npos,"same-map receipt distinguishes no forced response or transfer");
    Driver refused(6);auto denied=refused.town();refused.watch(denied);check(!refused.start(denied,false),"journal refusal");refused.revive();
    check(!denied.confirmed(refused.view())&&refused.sent.empty(),"pre-admission receipt cannot confirm/send action");
    Driver peer(6);peer.peer();auto other=peer.town();peer.watch(other);check(peer.start(other),"foreign receipt fixture admission");peer.revive(18);
    check(!other.confirmed(peer.view()),"other actor119 is not own revival");
    for(int conflict=0;conflict<6;++conflict){
        Driver bad;auto action=bad.town();bad.watch(action);check(bad.start(action),"revival negative admission");
        if(conflict==0)bad.revive(17,20,7801);
        if(conflict==1){bad.revive();bad.revive();}
        if(conflict==2){bad.revive();bad.notice();check(bad.respond(action),"wrong destination fixture follows actual forced request");bad.transfer(7);}
        if(conflict==3){bad.health(20);bad.transfer();}
        if(conflict==4){bad.revive();bad.transfer(6,17,0);}
        if(conflict==5){action.interrupted();bad.revive();}
        check(action.ambiguous()&&!action.confirmed(bad.view())&&!action.region_entry(),"conflict/loss cannot confirm or request another transfer");
        check(!action.admit(bad.view(),bad.budget(),bad.now)&&bad.sent.size()==(conflict==2?2:1),"no blind replay after ambiguous revival");
    }
    for(const auto& mutate:std::vector<std::function<void(c::SessionIdentity&)>>{
        [](auto& a){a.bot_id+="x";},[](auto& a){a.world_id+="x";},[](auto& a){++a.role_id;},
        [](auto& a){++a.lease_epoch;},[](auto& a){++a.connection_generation;}}){
        Driver stale(6);auto action=stale.town();check(stale.start(action),"stale revival admission");auto identity=stale.id;mutate(identity);
        auto bytes=s::encode_message(*stale.schema,"monster_realive_data",{{1,{I(17)}},{2,{I(7800)}},{3,{I(3400)}},{6,{I(20)}}});
        auto event=stale.receiver.world.receive({119,*bytes},*stale.schema,true);
        action.observe(119,event,stale.receiver.world,identity,110);
        check(!action.confirmed(stale.view()),"all five identity fields fence own119 despite matching current snapshot");
    }
    Driver missing(6);auto no_receipt=missing.town();missing.watch(no_receipt);check(missing.start(no_receipt),"missing receipt fixture");
    missing.health(20);check(!no_receipt.confirmed(missing.view()),"positive own166 is not an own119 revival receipt");
    no_receipt.observe(50011,{},missing.receiver.world,missing.id,120);
    check(!no_receipt.confirmed(missing.view()),"generic50011 result is not revival success");
    Driver late(6);auto timeout=late.town();late.watch(timeout);check(late.start(timeout),"timeout fixture");late.now=30100;late.revive();
    check(timeout.ambiguous()&&!timeout.confirmed(late.view()),"late revival cannot satisfy expired original intent");
    for(bool cross_map:{false,true}){
        Driver overdue(cross_map?35:6);auto action=overdue.town();overdue.watch(action);check(overdue.start(action),"delayed confirmation fixture");
        overdue.revive();if(cross_map){overdue.notice();check(overdue.respond(action),"delayed entry follows own162/core123");overdue.transfer();overdue.enter();}
        auto view=overdue.view();view.observed_at_monotonic_ms=action.request.deadline_monotonic_ms;
        check(!(cross_map?action.region_entered(view):action.confirmed(view))&&action.ambiguous()&&action.receipt_fields().empty(),
              "same-map confirmation and delayed fresh region hook reject expired intent even after timely prior receipts");
        check(!action.admit(overdue.view(),overdue.budget(),overdue.now),"late confirmation cannot authorize revival replay");
    }
}

static void forced_map_tests(){
    // Reproduce the previously omitted producer step: 119 is followed by
    // server162, not an unsolicited123. A synthetic119->123 must now fail.
    for(bool notice:{false,true}){
        Driver d;auto action=d.town();d.watch(action);check(d.start(action),"missing forced chain admission");d.revive();
        if(notice)d.notice();
        d.transfer();
        check(action.ambiguous()&&!action.region_entry()&&!action.confirmed(d.view())&&!d.respond(action),
              "missing source162 or missing consumed123 cannot be replaced by a direct map reply");
    }
    Driver rejected;auto refused=rejected.town();rejected.watch(refused);check(!rejected.start(refused,false),"forced response journal refusal");
    rejected.revive();rejected.notice();check(!rejected.respond(refused)&&rejected.sent.empty(),"unadmitted original intent cannot respond to162");
    Driver missing;auto no_revival=missing.town();missing.watch(no_revival);check(missing.start(no_revival),"missing own119 fixture");missing.notice();
    check(no_revival.ambiguous()&&!missing.respond(no_revival),"unsolicited162 before own119 cannot authorize direct transfer");
    Driver same(6);auto local=same.town();same.watch(local);check(same.start(local),"same-map forced notice fixture");same.revive();same.notice();
    check(local.ambiguous()&&!same.respond(local),"same-map revival cannot acquire a forced transfer");

    for(const auto& text:std::vector<std::string>{"17:7:7800:3400:0:0", "17:6:7801:3400:0:0", "17:6:7800:3401:0:0",
            "17:6:7800:3400:1:0", "17:6:7800:3400:0:1", "17:6:7800:3400:0:-1", "17:6:7800:3400:0",
            "17:6:7800:3400:0:0:0", "017:6:7800:3400:0:0", "17:6:7800:3400:0:0\n"}){
        Driver bad;auto action=bad.town();bad.watch(action);check(bad.start(action),"wrong/malformed notice fixture");bad.revive();bad.raw_notice(text);
        check(action.ambiguous()&&!bad.respond(action)&&bad.sent.size()==1,
              "wrong destination/direction/restore or noncanonical six-field notice cannot cause a negative-gate request");
    }
    for(bool already_sent:{false,true}){
        Driver d;auto action=d.town();d.watch(action);check(d.start(action),"duplicate162 fixture");d.revive();d.notice();
        if(already_sent)check(d.respond(action),"first forced response admitted");
        d.notice();check(action.ambiguous()&&!d.respond(action)&&!action.region_entry(),"duplicate own162 is indeterminate without replay");
        check(d.sent.size()==(already_sent?2:1),"duplicate notice does not send another123");
    }
    Driver foreign;auto owned=foreign.town();foreign.watch(owned);check(foreign.start(owned),"foreign162 fixture");foreign.revive();foreign.notice(18);
    check(!owned.ambiguous()&&!foreign.respond(owned),"foreign162 is not own transfer authority");foreign.notice();
    check(foreign.respond(owned),"foreign notice does not consume the pending own response");

    Driver body;auto no_body=body.town();body.watch(no_body);check(body.start(no_body),"missing raw notice fixture");body.revive();
    body.projection->set_observer([&](const s::Frame& frame,const ktmcore::session::WorldEvent& event,std::uint64_t at){
        no_body.observe(frame.command,event,body.receiver.world,body.id,at);});
    body.notice();check(no_body.ambiguous()&&!body.respond(no_body),"typed forced summary alone cannot stand in for exact own162 body");
    Driver typed;auto changed=typed.town();typed.watch(changed);check(typed.start(changed),"typed forced disagreement fixture");typed.revive();
    typed.projection->set_observer([&](const s::Frame& frame,const ktmcore::session::WorldEvent& event,std::uint64_t at){
        auto conflict=event;
        if(conflict.forced)for(auto& [tag,value]:*conflict.forced)if(tag==2)value=s::Value{I(1)};
        changed.observe(frame.command,conflict,typed.receiver.world,typed.id,at,frame.body);});
    typed.notice();check(changed.ambiguous()&&!typed.respond(changed),"core typed request and source notice must agree exactly");

    const std::vector<std::function<void(c::SessionIdentity&)>> mutations{
        [](auto& a){a.bot_id+="x";},[](auto& a){a.world_id+="x";},[](auto& a){++a.role_id;},
        [](auto& a){++a.lease_epoch;},[](auto& a){++a.connection_generation;}};
    for(const auto& mutate:mutations){
        Driver d;auto action=d.town();d.watch(action);check(d.start(action),"stale notice authority fixture");d.revive();
        auto authority=d.id;mutate(authority);
        d.projection->set_observer([&](const s::Frame& frame,const ktmcore::session::WorldEvent& event,std::uint64_t at){
            action.observe(frame.command,event,d.receiver.world,authority,at,frame.body);});
        d.notice();check(!d.respond(action)&&!action.region_entry(),"all identity fields fence the original162 before response");

        Driver ready;auto prepared=ready.town();ready.watch(prepared);check(ready.start(prepared),"response authority fixture");ready.revive();ready.notice();
        auto view=ready.view();auto budget=ready.budget();mutate(view.session);budget.session=view.session;
        check(!prepared.take_forced_map_request(view,budget,*ready.schema,ready.now),"changed authority cannot consume a stored forced response");
        check(ready.respond(prepared),"stale response caller did not consume original authority's packet");
    }
    for(int denial=0;denial<6;++denial){
        Driver d;auto action=d.town();d.watch(action);check(d.start(action),"response budget fixture");d.revive();d.notice();
        auto view=d.view();auto budget=d.budget();
        if(denial==0)budget.online=false;
        if(denial==1)budget.worker_owns_lease=false;
        if(denial==2)budget.policy_allows=false;
        if(denial==3)budget.decision_tokens=0;
        if(denial==4)budget.queued_bytes=budget.max_queued_bytes;
        if(denial==5)view.resync_required=true;
        check(!action.take_forced_map_request(view,budget,*d.schema,d.now),"budget/freshness gate also applies to forced response");
        check(d.respond(action),"temporary gate denial does not silently consume unsent response");
    }
    for(int mutation=0;mutation<3;++mutation){
        Driver d;auto action=d.town();d.watch(action);check(d.start(action),"response state change fixture");d.revive();d.notice();
        d.receiver.world.character.role.set(mutation==0?12:mutation==1?13:16,mutation==0?7:mutation==1?7801:0);
        check(!d.respond(action)&&action.ambiguous(),"old map, destination coordinates and alive state must remain observed at send");
    }
    Driver late;auto expired=late.town();late.watch(expired);check(late.start(expired),"forced response expiry fixture");late.revive();late.notice();
    late.now=expired.request.deadline_monotonic_ms;
    check(!late.respond(expired)&&expired.ambiguous(),"actual send time expires stored notice even if view timestamp is earlier");
    Driver schema;auto unsupported=schema.town();schema.watch(unsupported);check(schema.start(unsupported),"forced schema fixture");schema.revive();schema.notice();
    auto missing_schema=*schema.schema;missing_schema.erase("scmap_change");
    check(!unsupported.take_forced_map_request(schema.view(),schema.budget(),missing_schema,schema.now)&&unsupported.ambiguous(),
          "missing core encoding layout cannot create a hand-crafted forced request");
    Driver loss;auto lost=loss.town();loss.watch(lost);check(loss.start(lost),"forced send loss fixture");loss.revive();loss.notice();
    auto packet=lost.take_forced_map_request(loss.view(),loss.budget(),*loss.schema,loss.now);check(bool(packet),"consume before host send attempt");
    lost.interrupted();loss.transfer();
    check(!loss.respond(lost)&&lost.ambiguous()&&!lost.confirmed(loss.view())&&!lost.region_entry(),"failed follow-up send remains original indeterminate intent without retry");
}

static void sit_tests(){
    for(bool health_first:{false,true}){
        Driver d(6,20);auto sit=d.sit();d.watch(sit);check(d.start(sit),"ordinary sitting admitted once");
        auto row=s::decode_message(*d.schema,"c2_g_sprite_change_action",sit.packet.body);check(bool(row),"sitting packet decodes in real catalog");
        const ktmcore::state::Entity packet(*row);
        check(sit.packet.command==50008&&packet.number(1)==0&&packet.number(2)==7800&&packet.number(3)==3400&&
              packet.number(4)==8&&packet.number(5)==63933330000000,"core action8 uses observed position/direction and supplied server clock");
        check(sit.before_fields().find(";pk-mode=0;")!=std::string::npos,"sitting audit binds observed Peace mode");
        if(health_first)d.health(100);else d.posture();
        check(!sit.confirmed(d.view()),"one sitting/health receipt cannot complete recovery");
        if(health_first)d.posture();else d.health(100);
        check(sit.confirmed(d.view())&&!sit.ambiguous(),"own posture plus authoritative maxHP threshold in either arrival order");
        check(sit.receipt_fields().find(";hp-after=100;max-hp-after=100;own-sit=1;own-health=1;")!=std::string::npos,"sitting receipt records actual health and authority");
    }
    Driver threshold(6,20,101);auto rule=threshold.policy.sits.at(6);rule.target_hp_percent=80;rule.start_hp_percent=80;
    auto rest=threshold.sit(rule);threshold.watch(rest);check(threshold.start(rest),"fractional threshold admission");threshold.posture();threshold.posture();
    threshold.health(80,101);check(!rest.confirmed(threshold.view()),"threshold uses exact observed maxHP rather than rounded percent");
    threshold.health(81,101);check(rest.confirmed(threshold.view()),"ceil-equivalent HP threshold with idempotent posture refresh");
    for(int mode=0;mode<7;++mode){
        Driver bad(6,20);auto rule=bad.policy.sits.at(6);auto budget=bad.budget();
        if(mode==0)bad.receiver.world.character.role.set(16,0);
        if(mode==1)bad.receiver.world.character.role.set(16,100);
        if(mode==2)bad.receiver.world.character.role.set(12,35);
        if(mode==3)bad.receiver.world.character.role.set(17,0);
        if(mode==4)bad.receiver.world.character.role.set(10,1);
        if(mode==5)budget.online=false;
        if(mode==6){rule.start_hp_percent=10;rule.target_hp_percent=80;}
        check(!m::plan_sit(rule,bad.view(),budget,*bad.schema,63933330000000,100,1000,"denied").command,
              "dead/full-health/non-town/invalidmax/non-Peace/nonactive/above-start sit is blocked");
    }
    Driver refused(6,20);auto denied=refused.sit();refused.watch(denied);check(!refused.start(denied,false),"sit journal refusal");
    refused.posture();refused.health(100);check(!denied.confirmed(refused.view())&&refused.sent.empty(),"refused sitting cannot acquire evidence");
    Driver absent(6,20);auto no_health=absent.sit();absent.watch(no_health);check(absent.start(no_health),"missing166 fixture");absent.posture();
    absent.receiver.world.character.role.set(16,100);
    check(!no_health.confirmed(absent.view()),"snapshot/timer match alone is not authoritative health receipt");
    Driver peer(6,20);peer.peer();auto foreign=peer.sit();peer.watch(foreign);check(peer.start(foreign),"foreign sitting fixture");peer.posture(18);peer.health(100,100,18);
    check(!foreign.confirmed(peer.view()),"foreign posture/health cannot confirm own sitting");
    for(int mode=0;mode<5;++mode){
        Driver d(6,20);auto action=d.sit();d.watch(action);check(d.start(action),"sitting conflict admission");
        if(mode==0)d.posture(17,3);
        if(mode==1)d.posture(17,8,7801);
        if(mode==2)d.health(0);
        if(mode==3){action.interrupted();d.posture();d.health(100);}
        if(mode==4){d.now=30100;d.posture();}
        check(action.ambiguous()&&!action.confirmed(d.view())&&!action.admit(d.view(),d.budget(),d.now),"sitting conflict/loss/deadline is indeterminate without replay");
    }
    Driver changed(6,20);auto action=changed.sit();changed.receiver.world.character.role.set(16,21);
    check(!action.admit(changed.view(),changed.budget(),changed.now),"changing baseline between plan and journal cannot be sent blindly");
    Driver stale(6,20);auto pending=stale.sit();stale.watch(pending);check(stale.start(pending),"new generation sit fixture");
    stale.posture();stale.health(100);auto view=stale.view();++view.session.connection_generation;
    check(!pending.confirmed(view),"new-generation full HP cannot confirm original sitting");
    for(const auto& mutate:std::vector<std::function<void(c::SessionIdentity&)>>{
        [](auto& a){a.bot_id+="x";},[](auto& a){a.world_id+="x";},[](auto& a){++a.role_id;},
        [](auto& a){++a.lease_epoch;},[](auto& a){++a.connection_generation;}}){
        Driver changed(6,20);auto action=changed.sit();check(changed.start(action),"stale sitting admission");auto identity=changed.id;mutate(identity);
        changed.projection->set_observer([&](const s::Frame& frame,const ktmcore::session::WorldEvent& event,std::uint64_t at){
            action.observe(frame.command,event,changed.receiver.world,identity,at);});
        changed.posture();changed.health(100);
        check(!action.confirmed(changed.view()),"all five identity fields fence both sitting receipts despite full HP snapshot");
    }
    Driver overdue(6,20);auto late=overdue.sit();overdue.watch(late);check(overdue.start(late),"late sitting confirmation fixture");
    overdue.posture();overdue.health(100);auto late_view=overdue.view();late_view.observed_at_monotonic_ms=late.request.deadline_monotonic_ms;
    check(!late.confirmed(late_view)&&late.ambiguous()&&late.receipt_fields().empty(),"confirmation cannot first succeed at deadline after earlier sit/health receipts");
}

int main(){try{policy_and_plan_tests();revive_tests();forced_map_tests();sit_tests();
    std::cout<<"ordinary-recovery=PASS checks="<<checks<<" (real core Codec/projection fixtures; no live recovery claim)\n";return 0;
}catch(const std::exception& error){std::cerr<<"ordinary-recovery=FAIL "<<error.what()<<'\n';return 1;}}
