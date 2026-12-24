#include "../../src/gameplay/movement/journey.hpp"
#include "../../src/gameplay/movement/grid.hpp"
#include "../../src/gameplay/movement/ordinary_recovery.hpp"
#include "../../src/session/gameplay_catalog.hpp"
#include "../../src/persistence/store.hpp"
#include <filesystem>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <unistd.h>

namespace c=ktmbot::contracts;
namespace m=ktmbot::gameplay::movement;
namespace w=ktmbot::gameplay::movement;
namespace db=ktmbot::persistence;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0,cases=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}

struct Driver {
    std::filesystem::path path;
    std::unique_ptr<db::Store> store;
    db::Lease lease;
    c::SessionIdentity id{"bot","qa",17,1,3};
    ktmcore::session::World world;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    std::shared_ptr<const m::Grid> grid=std::make_shared<const m::Grid>(640,640,std::vector<std::uint8_t>(32*32,1));
    w::MovementSession session;
    w::MovementRecoveryPolicy policy{100,500,20,2,3};
    std::vector<s::Frame> packets;
    std::vector<c::ProtocolRequest> requests;
    struct Receipt {c::ProtocolOutcome outcome;c::SessionIdentity authority;std::string text;bool reconciled;};
    std::vector<Receipt> receipts;
    bool admit=true,send_ok=true,indeterminate_ok=true,terminal_ok=true;
    std::uint64_t observed_at=90;

    Driver(){
        ++cases;
        const auto pattern=(std::filesystem::temp_directory_path()/"ktmbot-movement-unit-XXXXXX").string();
        std::vector<char> name(pattern.begin(),pattern.end());name.push_back('\0');
        const int file=mkstemp(name.data());check(file>=0,"test owns a new isolated SQLite file");
        close(file);path=name.data();
        store=std::make_unique<db::Store>(path.string());
        store->register_bot({"bot","qa","group","account","eco"});store->desired("bot","online");
        check(store->update_role("bot",17),"persist unit role identity");
        lease=store->acquire("bot","unit-worker",30000);check(lease.granted,"unit lease granted");
        id.lease_epoch=static_cast<std::uint64_t>(lease.epoch);
        load(100,100,90);
    }
    ~Driver(){store.reset();for(const auto& suffix:{"","-wal","-shm"})std::filesystem::remove(path.string()+suffix);}
    void load(int x,int y,std::uint64_t now,int map=6,int hp=100,int direction=2){
        s::Object row{{1,{I(id.role_id)}},{5,{I(1)}},{12,{I(map)}},{13,{I(x)}},{14,{I(y)}},
                      {15,{I(direction)}},{16,{I(hp)}},{17,{I(100)}},{50,{I(12)}}};
        auto body=s::encode_message(*schema,"role_data",row);check(bool(body),"actual role_data codec encodes");
        auto decoded=s::decode_message(*schema,"role_data",*body,{1});check(bool(decoded),"actual role_data codec decodes defaults");
        world.bind(std::move(*decoded));observed_at=now;
    }
    c::CoreStateView view()const{return {id,&world,observed_at,false};}
    c::WorkerBudget budget(std::size_t queued=0)const{return {id,1,queued,4096,1,true,true,true};}
    w::QaStartIntent start(){return [&](const auto& request,const std::string& before){
        if(!admit)return false;
        const bool ok=store->start_gameplay_intent(request,lease,before);
        if(ok)requests.push_back(request);return ok;
    };}
    w::QaFinishIntent finish(){return [&](const c::ProtocolOutcome& out,const c::SessionIdentity& current,
                                        const std::string& text,bool reconciled){
        if((out.phase==c::RequestPhase::indeterminate&&!indeterminate_ok)||
           (out.phase!=c::RequestPhase::indeterminate&&!terminal_ok))return false;
        const bool ok=store->finish_gameplay_intent(out,current,lease,text,reconciled);
        if(ok)receipts.push_back({out,current,text,reconciled});return ok;
    };}
    ktmcore::session::Send send(){return [&](int command,std::span<const std::uint8_t> body){
        packets.push_back({command,{body.begin(),body.end()}});return send_ok;
    };}
    m::MoveCommand command(std::uint64_t now,std::string name="move-1",ktmcore::gameplay::Position target={500,100}){
        auto plan=m::plan_move(view(),budget(),m::terrain(grid,2000),target,{64,20,3},*schema,now,now+1000,std::move(name));
        check(plan.command.has_value(),"real movement planner emits collision-checked C107");return std::move(*plan.command);
    }
    bool begin(std::uint64_t now=100){return session.begin(command(now),policy,view(),budget(),*schema,now,start(),finish(),send());}
    w::MovementSession::Tick tick(std::uint64_t now,std::size_t queued=0){
        return session.tick(view(),budget(queued),*schema,63500000000000LL,now,finish(),send());
    }
    void unresolved(const char* expected){
        const auto rows=store->unresolved_intents("bot");
        check(rows.size()==1&&rows[0].second==expected,"original durable journal slot remains unresolved");
    }
    unsigned terminals()const{
        return std::count_if(receipts.begin(),receipts.end(),[](const auto& r){return r.outcome.phase!=c::RequestPhase::indeterminate;});
    }
    void stop_and_close(std::uint64_t now){
        const auto before=packets.size();
        check(!tick(now).reload,"stop enqueue alone never requests immediate close");
        check(packets.size()==before+1&&packets.back().command==413,"one ordinary core C413 substep");
        unresolved("indeterminate");
        check(tick(now+1).reload,"drained local queue requests exactly one reload");
        check(session.disconnected(id,now+2,finish()),"physical old-socket close boundary accepted");
    }
    bool fresh(int x,std::uint64_t now,int map=6,int hp=100){
        ++id.connection_generation;load(x,100,now,map,hp);
        return session.reloaded(view(),now+1,finish());
    }
    bool replan(std::uint64_t now,std::string name){
        return session.replan(command(now,std::move(name)),view(),budget(),*schema,now,start(),finish(),send());
    }
};

static void arrival_and_flush(){
    Driver d;check(d.begin(),"initial move admitted");d.unresolved("pending");
    check(d.packets.size()==1&&d.packets[0].command==107,"one initial C107");
    check(!d.tick(199).reload&&!d.session.done()&&d.terminals()==0,"elapsed time does not confirm position");
    check(!d.tick(200).reload&&d.packets.size()==2,"C413 queued only once at observation budget");
    auto stop=s::decode_message(*d.schema,"sprite_stop_move",d.packets.back().body,{1});
    check(bool(stop),"C413 decodes through actual core codec");const ktmcore::state::Entity row(*stop);
    check(row.number(1)==17&&row.number(2)==100&&row.number(3)==100&&row.number(6)==2&&
          row.number(4)==63500000000000LL,"stop carries observed origin and ordinary host timestamp, no prediction");
    check(!d.tick(201,64).reload&&d.packets.size()==2,"queued stop cannot be dropped by early reload");
    d.unresolved("indeterminate");
    auto forbidden=d.requests[0];forbidden.intent_id="unresolved-new-leg";
    check(!d.store->start_gameplay_intent(forbidden,d.lease,"origin=100,100"),"real store rejects new action while old route unresolved");
    check(d.tick(202).reload,"local queue drain allows controlled reload");
    check(!d.tick(203).reload,"reload request consumed once");
    check(d.session.disconnected(d.id,204,d.finish()),"old connection actually closed");
    check(d.fresh(500,205),"fresh104 at destination reconciles original route");
    check(d.session.arrived()&&d.session.done()&&!d.session.active()&&d.terminals()==1,"arrival finalized once");
    check(d.receipts.back().reconciled&&d.receipts.back().outcome.phase==c::RequestPhase::confirmed,
          "arrival uses explicit cross-generation journal reconciliation");
    check(d.session.receipt().find("C413 delivery/ACK UNKNOWN")!=std::string::npos,"receipt never invents stop ACK");
    check(d.store->unresolved_intents("bot").empty(),"successful reconciliation frees durable slot");
    check(!d.session.reloaded(d.view(),207,d.finish())&&!d.tick(208).reload&&d.packets.size()==2,
          "duplicate load/tick cannot finalize or send again");
}

static void cancellation(){
    for(bool already_arrived:{false,true}){
        Driver d;check(d.begin(),"initial move admitted");
        check(d.session.request_cancel(d.view(),101),"explicit cancel admitted in current authority");
        check(!d.session.request_cancel(d.view(),101),"duplicate cancel does not rearm");
        d.stop_and_close(101);check(d.fresh(already_arrived?500:150,104),"cancel reconciles only after fresh104");
        check(d.session.arrived()==already_arrived&&d.session.cancelled()!=already_arrived,
              "late cancel cannot relabel proven destination as nonarrival");
        check(!d.session.needs_replan()&&d.requests.size()==1&&d.packets.size()==2,"cancel never schedules a replacement move");
        check(d.terminals()==1&&d.receipts.back().outcome.phase==(already_arrived?c::RequestPhase::confirmed:c::RequestPhase::rejected),
              "negative reconciliation applies only to original move postcondition");
    }
}

static void bounded_replans(){
    Driver d;check(d.begin(),"first movement leg");d.stop_and_close(200);check(d.fresh(130,203),"fresh nonarrival reconciles first leg");
    check(d.session.needs_replan()&&d.session.repaths()==0&&!d.session.active(),"nonarrival permits only new bounded plan");
    check(d.receipts.back().text.starts_with("reconciled-route-nonarrival")&&d.receipts.back().reconciled,
          "receipt names state reconciliation rather than invented server rejection");
    check(!d.replan(223,"move-2"),"configured retry delay enforced");
    check(!d.replan(224,"move-1"),"original intent id can never replay");
    auto wrong=d.command(224,"wrong-goal",{400,100});
    check(!d.session.replan(std::move(wrong),d.view(),d.budget(),*d.schema,224,d.start(),d.finish(),d.send()),
          "replan cannot silently change original destination");
    auto stale=d.command(224,"stale-origin");
    auto decoded=s::decode_message(*d.schema,"sprite_move_data",stale.packet.body);check(bool(decoded),"decode move for invalid origin test");
    for(auto& [tag,value]:*decoded)if(tag==2)value=s::Value{I(100)};
    stale.packet.body=*s::encode_message(*d.schema,"sprite_move_data",*decoded);
    check(!d.session.replan(std::move(stale),d.view(),d.budget(),*d.schema,224,d.start(),d.finish(),d.send()),
          "old route packet origin cannot substitute for new104 position");
    check(d.replan(224,"move-2")&&d.session.repaths()==1,"new authority and distinct intent admit one replan");
    auto second=s::decode_message(*d.schema,"sprite_move_data",d.packets.back().body);
    check(second&&ktmcore::state::Entity(*second).number(2)==130,"replacement C107 starts at exact fresh104 X");
    d.stop_and_close(324);check(d.fresh(160,327),"second nonarrival has its own reload proof");
    check(d.replan(348,"move-3")&&d.session.repaths()==2,"last configured replan admitted");
    d.stop_and_close(448);check(d.fresh(190,451),"last leg reconciled before budget exhaustion");
    check(d.session.exhausted()&&d.session.failed()&&!d.session.active()&&!d.session.needs_replan(),"recovery terminates at configured budget");
    check(!d.replan(472,"move-4")&&d.requests.size()==3&&d.packets.size()==6&&d.terminals()==3,
          "no fourth leg or reused intent after exhaustion");
    check(d.store->unresolved_intents("bot").empty(),"every exhausted leg has a terminal observed verdict");
}

static void no_proof_no_retry(){
    {
        Driver d;check(d.begin(),"begin");d.tick(200);check(d.tick(201).reload,"reload requested");
        ++d.id.connection_generation;d.load(150,100,202);
        check(!d.session.reloaded(d.view(),203,d.finish()),"new104 alone cannot skip actual close boundary");
        d.unresolved("indeterminate");check(d.terminals()==0,"no premature negative verdict");
    }
    for(bool loaded_early:{false,true}){
        Driver d;check(d.begin(),"begin");d.stop_and_close(200);
        if(loaded_early){++d.id.connection_generation;d.load(150,100,203);
            check(!d.session.reloaded(d.view(),700,d.finish()),"actual decision deadline rejects an earlier stored snapshot");}
        else d.tick(700);
        check(d.session.failed()&&!d.session.needs_replan()&&d.terminals()==0,"lost/late reload remains unresolved");
        d.unresolved("indeterminate");check(d.packets.size()==2,"deadline never replays either packet");
    }
    {
        Driver d;check(d.begin(),"begin");d.tick(200);d.tick(699,64);d.tick(700,64);
        check(d.session.failed()&&d.terminals()==0&&d.packets.size()==2,"stop that cannot drain has bounded failure");d.unresolved("indeterminate");
    }
    {
        Driver d;check(d.begin(),"begin");
        check(!d.session.disconnected(d.id,110,d.finish()),"unsolicited disconnect cannot authorize replan");
        d.unresolved("indeterminate");check(d.session.failed()&&d.packets.size()==1,"unexpected loss never sends stop/replay");
    }
    {
        Driver d;check(d.begin(),"begin");d.tick(99);
        check(d.session.failed()&&d.terminals()==0,"regressed monotonic clock fails closed");d.unresolved("indeterminate");
    }
    {
        Driver d;check(d.begin(),"begin");
        auto body=s::encode_message(*d.schema,"sprite_stop_move",{{1,{I(17)}},{2,{I(500)}},{3,{I(100)}},{5,{I(12)}},{6,{I(2)}}});
        check(bool(body),"source-shaped stop broadcast encodes");(void)d.world.receive({413,*body},*d.schema,true);
        d.tick(150);check(d.terminals()==0&&!d.session.done()&&d.packets.size()==1,
                         "own-looking S413 is not a guaranteed owner receipt and cannot confirm this route");
    }
}

static void failed_callbacks(){
    {
        Driver d;d.admit=false;check(!d.begin()&&!d.session.active()&&d.packets.empty(),"failed journal start sends nothing");
        d.admit=true;check(d.begin(),"failed admission did not consume a movement attempt");
        auto second=d.command(101,"other");
        check(!d.session.begin(std::move(second),d.policy,d.view(),d.budget(),*d.schema,101,d.start(),d.finish(),d.send()),
              "begin cannot overwrite an unresolved original intent");
    }
    for(bool stop_failure:{false,true}){
        Driver d;
        if(stop_failure){check(d.begin(),"begin");d.send_ok=false;d.tick(200);}
        else{d.send_ok=false;check(!d.begin(),"failed initial send reported");}
        check(d.session.failed()&&d.terminals()==0,"ambiguous send cannot create success");d.unresolved("indeterminate");
        const auto n=d.packets.size();d.tick(201);d.tick(202);check(d.packets.size()==n,"failed sends never retry");
    }
    {
        Driver d;check(d.begin(),"begin");d.indeterminate_ok=false;d.tick(200);
        check(d.session.failed()&&d.packets.size()==1&&d.terminals()==0,"failed journal update prevents stop dispatch");d.unresolved("pending");
    }
    {
        Driver d;check(d.begin(),"begin");d.stop_and_close(200);d.terminal_ok=false;
        check(!d.fresh(150,203)&&d.session.failed()&&!d.session.needs_replan(),"failed durable terminal verdict forbids replacement");
        d.unresolved("indeterminate");check(d.packets.size()==2,"journal failure causes no new move");
    }
}

static void identity_and_snapshot(){
    for(int field=0;field<5;++field){
        Driver d;check(d.begin(),"begin");
        if(field==0)d.id.bot_id="other";if(field==1)d.id.world_id="other";if(field==2)++d.id.role_id;
        if(field==3)++d.id.lease_epoch;if(field==4)++d.id.connection_generation;
        check(!d.session.request_cancel(d.view(),101),"stale/foreign authority cannot cancel");d.tick(102);
        check(d.session.failed()&&d.packets.size()==1&&d.terminals()==0,"every authority field fenced before stop");
        d.unresolved("indeterminate");
    }
    for(int field=0;field<6;++field){
        Driver d;check(d.begin(),"begin");d.stop_and_close(200);++d.id.connection_generation;
        if(field==0)d.id.bot_id="other";if(field==1)d.id.world_id="other";if(field==2)++d.id.role_id;
        if(field==3)++d.id.lease_epoch;if(field==4)--d.id.connection_generation;if(field==5)d.id.connection_generation-=2;
        d.load(150,100,203);
        check(!d.session.reloaded(d.view(),204,d.finish())&&d.session.failed(),"reload requires same owner/lease and authorized newer generation");
        check(d.terminals()==0,"foreign/stale load cannot reject or confirm original move");d.unresolved("indeterminate");
    }
    for(int defect=0;defect<7;++defect){
        Driver d;check(d.begin(),"begin");d.stop_and_close(200);++d.id.connection_generation;
        d.load(150,100,203,defect==0?35:6,defect==1?0:100);
        if(defect==2)std::erase_if(d.world.character.role.fields,[](const auto& p){return p.first==17;});
        if(defect==3)for(auto& [tag,value]:d.world.character.role.fields)if(tag==13)value=s::Value{std::string("150")};
        if(defect==4)d.world.character.role.fields.emplace_back(13,s::Value{I(150)});
        if(defect==5)d.observed_at=202;if(defect==6)d.observed_at=205;
        check(!d.session.reloaded(d.view(),204,d.finish())&&d.session.failed(),"wrong map/dead/malformed/stale/future fresh-state proof rejected");
        d.unresolved("indeterminate");check(d.terminals()==0,"invalid snapshot cannot resolve old intent");
    }
    {
        Driver d;d.load(0,100,90,6,100,0);check(d.begin(),"omitted scalar zeros in real104 codec remain valid observed origin");
        check(d.session.request_cancel(d.view(),101),"zero-origin cancel remains source-shaped");
        d.stop_and_close(101);check(d.fresh(0,104),"ordinary reconnect can prove unchanged zero X");
        check(d.session.cancelled(),"unchanged position is valid cancellation proof, not fabricated movement arrival");
    }
}

static void policy_and_packet_guards(){
    for(int bad=0;bad<7;++bad){
        Driver d;auto command=d.command(100);
        if(bad==0)d.policy={};if(bad==1)d.policy.reload_timeout_ms=0;if(bad==2)d.policy.retry_delay_ms=0;
        if(bad==3)d.policy.max_repaths=0;if(bad==4)d.policy.arrival_tolerance=0;
        if(bad==5)command.request.deadline_monotonic_ms=699;if(bad==6)command.request.has_side_effect=false;
        check(!d.session.begin(std::move(command),d.policy,d.view(),d.budget(),*d.schema,100,d.start(),d.finish(),d.send()),
              "missing explicit policy/deadline/durable side-effect contract cannot enable adapter");
        check(d.requests.empty()&&d.packets.empty(),"invalid configuration has no side effects");
    }
    {
        Driver d;auto command=d.command(100);const auto now=std::numeric_limits<std::uint64_t>::max()-50;
        command.request.deadline_monotonic_ms=std::numeric_limits<std::uint64_t>::max();d.observed_at=now;
        check(!d.session.begin(std::move(command),d.policy,d.view(),d.budget(),*d.schema,now,d.start(),d.finish(),d.send()),
              "deadline arithmetic cannot overflow into an early dispatch");check(d.packets.empty(),"overflow sends nothing");
    }
    for(int bad=0;bad<6;++bad){
        Driver d;auto command=d.command(100);auto budget=d.budget();
        if(bad==0)budget.worker_owns_lease=false;if(bad==1)budget.policy_allows=false;if(bad==2)budget.online=false;
        if(bad==3)budget.decision_tokens=0;if(bad==4)budget.queued_bytes=budget.max_queued_bytes;
        if(bad==5)++budget.session.connection_generation;
        check(!d.session.begin(std::move(command),d.policy,d.view(),budget,*d.schema,100,d.start(),d.finish(),d.send()),
              "worker policy/session/queue gates preserved");check(d.packets.empty(),"blocked gate sends nothing");
    }
}

// Hỏi vị trí server cùng phiên (probe.hpp) với journal SQLite thật: 161 ở đích đóng ý định confirmed ngay trong phiên,
// giải phóng chỗ trong journal cho ý định kế; không có C413, không xin đăng nhập lại. 161 đến trước lúc hỏi không tính.
static void same_socket_probe(){
    Driver d;d.policy.probe_reply_ms=50;check(d.begin(),"move with probe policy admitted");
    auto relocate=[&](int x,std::uint64_t now){
        const std::string text="17:"+std::to_string(x)+":100:2";
        auto ev=d.world.receive({161,s::Bytes(text.begin(),text.end())},*d.schema,true);
        check(ev.relocation.has_value(),"core decodes 161 as relocation");
        d.observed_at=now;d.session.relocated(d.view(),*ev.relocation);
    };
    relocate(500,150);
    check(!d.tick(150).reload&&d.packets.size()==1&&d.terminals()==0,"161 before the probe is not an answer");
    check(!d.tick(200).reload&&d.packets.size()==2&&d.packets.back().command==107,"route budget elapsed: one C107 probe");
    auto probe=s::decode_message(*d.schema,"sprite_move_data",d.packets.back().body,{1});
    check(probe&&ktmcore::state::Entity(*probe).number(2)==-1&&ktmcore::state::Entity(*probe).number(3)==-1,
          "probe origin is outside every map");
    d.unresolved("pending");
    check(!d.tick(220).reload&&d.terminals()==0,"waiting for the server answer");
    relocate(500,230);
    check(!d.tick(231).reload&&d.session.arrived()&&!d.session.active()&&d.terminals()==1,"161 at destination finalizes");
    check(!d.receipts.back().reconciled&&d.receipts.back().outcome.phase==c::RequestPhase::confirmed&&
          c::same_authority(d.receipts.back().authority,d.id),"same-socket confirmed receipt, not cross-generation");
    check(d.session.receipt().starts_with("server-position-arrival; same-socket 161"),"receipt names the server answer");
    check(d.store->unresolved_intents("bot").empty(),"journal slot freed without reload");
    auto next=d.requests[0];next.intent_id="next-chase-leg";
    check(d.store->start_gameplay_intent(next,d.lease,"origin=500,100"),"next chase leg admitted on the same socket");
    check(std::none_of(d.packets.begin(),d.packets.end(),[](const auto& f){return f.command==413;}),"no C413");
}

int main(){
    try{
        // Both headers must coexist in the real parent: the old shared
        // RecoveryPolicy name collided with ordinary revival/sitting policy.
        m::StuckPolicy stuck{100,20,2,3};m::RecoveryPolicy ordinary;
        check(stuck.valid()&&!ordinary.valid(),"stuck and ordinary recovery policy names are distinct");
        arrival_and_flush();cancellation();bounded_replans();no_proof_no_retry();failed_callbacks();
        identity_and_snapshot();policy_and_packet_guards();same_socket_probe();
        std::cout<<"b1-movement-session=PASS cases="<<cases<<" checks="<<checks<<" (real core Codec/SQLite fixtures; no live movement proof)\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<"b1-movement-session=FAIL checks="<<checks<<" "<<error.what()<<"\n";return 1;}
}
