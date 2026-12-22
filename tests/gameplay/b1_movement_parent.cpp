#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include "../../src/persistence/store.hpp"
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <unistd.h>

namespace c=ktmbot::contracts;
namespace w=ktmbot::worker;
namespace m=ktmbot::gameplay::movement;
namespace db=ktmbot::persistence;
namespace s=ktmcore::serialization;
namespace g=ktmcore::gameplay;
using I=std::int64_t;
static unsigned checks=0,cases=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}

struct Driver {
    enum class Lane {npc,travel,hunt,hunt_return,loot};
    std::filesystem::path path;
    std::unique_ptr<db::Store> store;
    db::Lease lease;
    c::SessionIdentity id{"bot","qa",17,1,3};
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    Lane lane;
    int task=100,map=6,task_progress=0;
    I task_db=33;
    bool active=false,admit=true,send_ok=true,terminal_ok=true,indeterminate_ok=true,owns=true,allowed=true,resync=false;
    std::uint64_t observed_at=90;
    std::vector<s::Frame> packets;
    std::vector<c::ProtocolRequest> requests;
    struct Receipt {c::ProtocolOutcome outcome;c::SessionIdentity authority;std::string text;bool reconciled;};
    std::vector<Receipt> receipts;
    struct Row {std::string intent,operation,status,before,receipt;};

    explicit Driver(Lane which=Lane::npc):lane(which){
        ++cases;
        const auto pattern=(std::filesystem::temp_directory_path()/"ktmbot-movement-parent-XXXXXX").string();
        std::vector<char> name(pattern.begin(),pattern.end());name.push_back('\0');
        const int file=mkstemp(name.data());check(file>=0,"new isolated SQLite fixture");close(file);path=name.data();
        store=std::make_unique<db::Store>(path.string());
        store->register_bot({"bot","qa","group","account","eco"});store->desired("bot","online");
        check(store->update_role("bot",17),"unit role persists");
        lease=store->acquire("bot","unit-worker",120000);check(lease.granted,"real journal lease");id.lease_epoch=lease.epoch;
        active=which==Lane::hunt||which==Lane::hunt_return||which==Lane::loot;
        task=active?117:100;map=(which==Lane::hunt||which==Lane::loot)?35:6;
        std::string error;
        const auto xml=std::string("<Tasks><Task ID=\"")+std::to_string(task)+
            "\" TaskClass=\"0\" PrevTask=\"-1\" NextTask=\"-1\" MinLevel=\"1\" MaxLevel=\"20\" SourceNPC=\"900\" DestNPC=\"900\" TargetType=\""+
            (active?"1":"0")+"\" TargetNPC=\""+(active?"2201":"900")+"\" TargetNum=\"8\" TargetMapCode=\"35\"/></Tasks>";
        auto catalog=ktmbot::gameplay::quest::Catalog::load(xml,"synthetic-movement-parent",error);
        check(bool(catalog),"independent task source");cfg.tasks=std::move(*catalog);
        cfg.decision_ms=10;cfg.reply_ms=1000;cfg.move_wait_ms=10000;cfg.max_completed=1;
        cfg.limits={128,20,5};cfg.search_limit=2000;
        for(int code:{6,35})cfg.grids.emplace(code,std::make_shared<const m::Grid>(640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.npcs.push_back({which==Lane::travel?35:6,900,{400,100}});
        cfg.gates.push_back(m::MapGate{6,1,{7,"ordinary",{300,100},35,0,{100,100},60},{260,100}});
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{{35,1,2201,100,0},{{500,100}},"synthetic"});
        cfg.movement_policy=w::MovementPolicy{2,5000,20};
        load(100,100,90);
        if(which==Lane::hunt||which==Lane::loot)monster(which==Lane::loot?150:500);
        if(which==Lane::loot){enable_loot();pack(400);}
    }
    ~Driver(){store.reset();for(const auto& suffix:{"","-wal","-shm"})std::filesystem::remove(path.string()+suffix);}
    void load(int x,int y,std::uint64_t now,int hp=100){
        s::List tasks,skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        if(active)tasks.emplace_back(s::Object{{1,{task_db}},{2,{I(task)}},{3,{I(task_progress)}}});
        s::Object row{{1,{I(id.role_id)}},{5,{I(5)}},{12,{I(map)}},{13,{I(x)}},{14,{I(y)}},
            {15,{I(2)}},{16,{I(hp)}},{17,{I(100)}},{18,{I(100)}},{19,{I(100)}},{20,{I(100)}},{21,{I(100)}},
            {25,{I(100)}},{26,{std::move(tasks)}},{28,{std::move(skills)}},{50,{I(12)}},{51,{I(1)}}};
        auto bytes=s::encode_message(*schema,"role_data",row);check(bool(bytes),"role104 uses real core encoder");
        auto decoded=s::decode_message(*schema,"role_data",*bytes,{1});check(bool(decoded),"role104 uses real decoder defaults");
        receiver.world.bind(std::move(*decoded));receiver.context.active=true;observed_at=now;
        quest.bind(receiver.world,id,cfg);
    }
    void monster(int x){receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{I(101)}},{6,{I(x)}},{7,{I(100)}},{9,{I(134)}},{11,{I(2201)}},{12,{I(2)}}});}
    c::CoreStateView view()const{return {id,&receiver.world,observed_at,resync};}
    std::vector<Row> rows(){
        sqlite3* handle=nullptr;check(sqlite3_open_v2(path.c_str(),&handle,SQLITE_OPEN_READONLY,nullptr)==SQLITE_OK,"read isolated journal");
        std::vector<Row> result;
        {db::Statement q(handle,"SELECT intent_id,operation,status,before_state,server_result FROM intents ORDER BY rowid");
         int step;while((step=q.step())==SQLITE_ROW)result.push_back({q.value(0),q.value(1),q.value(2),q.value(3),q.value(4)});
         check(step==SQLITE_DONE,"journal SELECT done");}
        sqlite3_close(handle);return result;
    }
    Row row(){auto out=rows();check(!out.empty(),"journal row exists");return out.back();}
    w::QaStartIntent start(){return [&](const c::ProtocolRequest& request,const std::string& before){
        if(!admit)return false;
        const bool ok=store->start_gameplay_intent(request,lease,before);if(ok)requests.push_back(request);return ok;
    };}
    w::QaFinishIntent finish(){return [&](const c::ProtocolOutcome& out,const c::SessionIdentity& current,
                                         const std::string& text,bool reconciled){
        if((out.phase==c::RequestPhase::indeterminate&&!indeterminate_ok)||
           (out.phase!=c::RequestPhase::indeterminate&&!terminal_ok))return false;
        const bool ok=store->finish_gameplay_intent(out,current,lease,text,reconciled);
        if(ok)receipts.push_back({out,current,text,reconciled});return ok;
    };}
    ktmcore::session::Send send(){return [&](int command,std::span<const std::uint8_t> body){
        if(command==107)check(row().status=="pending","C107 follows durable pending admission");
        if(command==413)check(row().status=="indeterminate","C413 follows durable unresolved journal");
        packets.push_back({command,{body.begin(),body.end()}});return send_ok;
    };}
    bool tick(std::uint64_t now,std::size_t queued=0){
        return quest.tick(cfg,view(),{id,1,queued,4096,1,owns,true,allowed},receiver,*schema,now,start(),finish(),send());
    }
    std::uint64_t window()const{return requests.back().deadline_monotonic_ms-100-cfg.movement_policy->reload_timeout_ms;}
    void begin(){
        check(!tick(100),"admission does not reload");
        check(!quest.failed()&&packets.size()==1&&packets[0].command==107&&requests.size()==1,"parent admits one ordinary move");
        check(row().operation=="b1.move"&&row().status=="pending"&&quest.movement_pending(),"adapter owns original move intent");
        check(row().before.find("task="+std::to_string(task)+";")==0&&row().before.find(";position-check-ms=")!=std::string::npos,
              "parent task context and child route budget share durable before state");
    }
    void stop(std::uint64_t now){
        const auto before=packets.size();check(!tick(now),"stop enqueue is not reload proof");
        check(packets.size()==before+1&&packets.back().command==413&&row().status=="indeterminate","ordinary one-stop substep");
        check(!tick(now+1,64),"queued stop delays reconnect");
        check(tick(now+2),"zero queued bytes requests controlled reload");
        check(!tick(now+3),"reload request is one-use");
    }
    void close_old(std::uint64_t now){check(quest.movement_disconnected(id,now,finish()),"actual old-socket boundary");}
    bool fresh(int x,std::uint64_t now){++id.connection_generation;load(x,100,now);return quest.fresh_role_loaded(view(),now+1,finish());}
    void receive(int command,s::Bytes body,std::uint64_t now){
        auto event=receiver.world.receive({command,body},*schema,true);observed_at=now;
        quest.observe(command,event,receiver.world,id,now,body);
    }
    void enable_loot(){
        auto policy=ktmbot::gameplay::loot::LootPolicy::parse("limit 600 1000 750 4\nfilter 0 0 1 -1 1\nitem 501 0 10 "+std::string(64,'a')+"\nmap 35 501\n");
        check(bool(policy),"explicit loot policy");cfg.loot_policy=*policy;quest.bind(receiver.world,id,cfg);
    }
    void pack(int x){
        auto raw=s::encode_message(*schema,"new_goods_pack_data",{{1,{I(17)}},{2,{I(301)}},{3,{I(x)}},
            {4,{I(100)}},{5,{I(501)}},{6,{I(12345)}},{7,{I(-1)}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
        check(bool(raw),"real147 pack codec");receive(147,*raw,91);
    }
};

static void admissions_and_default(){
    for(auto lane:{Driver::Lane::npc,Driver::Lane::travel,Driver::Lane::hunt,Driver::Lane::hunt_return,Driver::Lane::loot}){
        Driver d(lane);d.begin();const auto check_at=100+d.window();
        check(d.requests[0].deadline_monotonic_ms==check_at+5000,"total deadline includes route plus reload budget");
        check(!d.quest.scene_pulse_allowed(),"pending move suppresses guessed-position scene pulses");
        check(!d.tick(check_at-1)&&d.packets.size()==1,"ordinary tick cannot confirm route");
        d.stop(check_at);
        const auto stop=s::decode_message(*d.schema,"sprite_stop_move",d.packets.back().body,{1});
        check(stop&&ktmcore::state::Entity(*stop).number(2)==100&&ktmcore::state::Entity(*stop).number(3)==100,
              "core stop carries observed origin, no destination teleport");
    }
    Driver d;d.cfg.movement_policy.reset();d.tick(100);
    check(d.packets.size()==1&&!d.quest.movement_pending(),"absent policy preserves legacy admission");
    const auto deadline=d.requests[0].deadline_monotonic_ms;
    check(d.tick(deadline)&&d.packets.size()==1&&d.row().status=="indeterminate","legacy route reload has no new stop hook");
    ++d.id.connection_generation;d.load(400,100,deadline+1);d.tick(deadline+2);
    check(d.row().status=="confirmed"&&!d.quest.failed(),"legacy fresh position behavior unchanged");
}

static void fresh_reconciliation(){
    Driver d;d.begin();const auto check_at=100+d.window();d.stop(check_at);d.close_old(check_at+4);
    check(d.fresh(400,check_at+5),"fresh104 at goal reconciles original route");
    check(d.row().status=="confirmed"&&d.store->unresolved_intents("bot").empty(),"terminal result is durably stored before parent resumes");
    check(d.row().receipt.find("server move task=100;confirmed-ms="+std::to_string(check_at+6)+";reconciled-route-arrival;")==0,
          "actual host confirmation clock and child arrival meaning preserved");
    check(d.row().receipt.find("C413 delivery/ACK UNKNOWN")!=std::string::npos,"snapshot never masquerades as stop ACK");
    d.tick(check_at+7);check(!d.quest.movement_pending()&&!d.quest.failed(),"parent releases only finalized journey");
    check(d.packets.size()==2&&d.rows().size()==1,"reconciliation itself admits no extra move");
    for(int variant=0;variant<5;++variant){
        Driver n; n.begin();const auto at=100+n.window();n.stop(at);
        if(variant!=0)n.close_old(at+4);
        if(variant==1){++n.id.connection_generation;n.load(400,100,at+5);n.tick(at+6);
            check(n.row().status=="indeterminate"&&!n.quest.failed()&&n.packets.size()==2,
                  "bind plus newer generation is not actual fresh104 hook");continue;}
        if(variant==2)n.terminal_ok=false;
        const auto fresh_at=variant==3?n.requests[0].deadline_monotonic_ms:at+5;
        if(variant==4)n.observed_at=at+3;
        ++n.id.connection_generation;n.load(400,100,fresh_at);
        if(variant==4)n.observed_at=at+3;
        check(!n.quest.fresh_role_loaded(n.view(),fresh_at+1,n.finish()),"unproven, refused, stale or late fresh boundary rejected");
        check(n.quest.failed()&&n.row().status=="indeterminate"&&n.packets.size()==2,"original action retained without replay");
    }
}

static void bounded_replan(){
    Driver d;d.begin();const auto first=d.requests[0];const auto at=100+d.window();d.stop(at);d.close_old(at+4);
    check(d.fresh(200,at+5)&&d.row().status=="rejected","fresh nonarrival resolves move postcondition negatively");
    check(d.row().receipt.find("reconciled-route-nonarrival;")!=std::string::npos,"not a claimed server rejection of C107/C413");
    d.tick(at+25);check(d.requests.size()==1,"bounded replan backoff remains");
    d.tick(at+26);check(d.requests.size()==2&&d.requests[1].intent_id!=first.intent_id&&d.packets.back().command==107,
                        "distinct intent admitted after durable terminal reconciliation");
    auto body=s::decode_message(*d.schema,"sprite_move_data",d.packets.back().body,{1});
    const ktmcore::state::Entity move(*body);
    check(move.number(2)==200&&move.number(3)==100&&move.number(4)==400&&move.number(5)==100,
          "replan packet is built from exact fresh origin to original destination");
    check(d.requests[1].session.connection_generation==first.session.connection_generation+1,
          "new intent binds authorized new generation");
    check(d.rows().front().status=="rejected"&&d.row().status=="pending","prior intent stays terminal, new leg owns journal slot");
    for(int variant=0;variant<4;++variant){
        Driver n;n.begin();const auto wait=100+n.window();n.stop(wait);n.close_old(wait+4);check(n.fresh(200,wait+5),"replan setup");
        if(variant==0)n.receiver.world.character.role.set(13,201);
        if(variant==1)n.cfg.grids.erase(6);
        if(variant==2)n.cfg.grids[6]=std::make_shared<const m::Grid>(640,640,std::vector<std::uint8_t>(32*32,0));
        if(variant==3)n.cfg.movement_policy->retry_delay_ms++;
        n.tick(wait+26);check(n.quest.failed()&&n.requests.size()==1&&n.packets.size()==2,
                             "changed exact origin, collision metadata or policy cannot admit replan");
    }
    Driver exhausted;exhausted.cfg.movement_policy->max_repaths=1;exhausted.begin();
    auto at1=100+exhausted.window();exhausted.stop(at1);exhausted.close_old(at1+4);check(exhausted.fresh(200,at1+5),"first nonarrival");
    exhausted.tick(at1+26);auto at2=exhausted.requests.back().deadline_monotonic_ms-5000;
    exhausted.stop(at2);exhausted.close_old(at2+4);
    check(!exhausted.fresh(250,at2+5)&&exhausted.quest.failed(),"configured distinct-new-leg budget stops at exact limit");
    check(exhausted.requests.size()==2&&exhausted.row().status=="rejected"&&exhausted.store->unresolved_intents("bot").empty(),
          "exhausted route retains all terminal evidence and admits no third leg");
}

static void cancellation(){
    Driver d;d.begin();check(d.quest.request_move_cancel(d.view(),101),"explicit cancellation accepted");
    check(!d.quest.request_move_cancel(d.view(),102),"duplicate cancellation does not add work");
    d.stop(103);d.close_old(107);check(d.fresh(150,108),"cancel fresh104 reconciles quiesced actual position");
    check(d.quest.movement_cancelled()&&d.row().status=="rejected"&&d.row().receipt.find("reconciled-route-cancel;")!=std::string::npos,
          "terminal cancellation is distinct from arrival and nonarrival retry");
    d.tick(200);d.tick(20000);check(d.requests.size()==1&&d.packets.size()==2,"normal cancellation never silently resumes");
    check(d.quest.continue_cancelled_move(d.view(),20001),"new explicit decision releases only terminal cancelled journey");
    d.tick(20002);check(d.requests.size()==2&&d.requests[0].intent_id!=d.requests[1].intent_id,
                        "new decision plans a new journey, not a replay");
    for(bool continuation:{false,true}){
        Driver q;q.cfg.qa_movement_cancel=w::QaMovementCancelPolicy{50,continuation};q.begin();
        q.tick(149);check(q.packets.size()==1,"QA delay keeps normal move until configured instant");
        q.stop(150);q.close_old(154);check(q.fresh(150,155),"QA cancellation gets same durable proof as real cancellation");
        q.tick(157);q.tick(158);
        check(q.requests.size()==(continuation?2u:1u),"explicit continuation field controls new-journey admission");
        if(continuation){q.tick(208);check(q.packets.size()==3,"QA hook never rearms on new journey or new generation");}
    }
    Driver too_short;too_short.cfg.qa_movement_cancel=w::QaMovementCancelPolicy{60000,true};too_short.begin();
    too_short.tick(200);check(too_short.packets.size()==1,"delay outside route window cannot arm");
    Driver external;external.cfg.qa_movement_cancel=w::QaMovementCancelPolicy{50,true};external.begin();
    check(external.quest.request_move_cancel(external.view(),101),"real cancel supersedes QA before timer");
    external.stop(102);external.close_old(106);check(external.fresh(150,107),"external cancellation remains reconcilable");
    external.tick(200);check(external.requests.size()==1&&external.quest.movement_cancelled(),"QA continuation cannot undo real cancellation");
    for(bool after_proof:{false,true}){
        Driver later;later.cfg.qa_movement_cancel=w::QaMovementCancelPolicy{50,true};later.begin();later.stop(150);
        if(!after_proof)(void)later.quest.request_move_cancel(later.view(),153);
        later.close_old(154);check(later.fresh(150,155),"already requested cancellation remains reconcilable");
        if(after_proof)(void)later.quest.request_move_cancel(later.view(),157);
        later.tick(158);later.tick(159);
        check(later.requests.size()==1&&later.quest.movement_cancelled(),"real cancellation also overrides QA after timer or terminal proof");
    }
}

static void fencing_and_failures(){
    for(int variant=0;variant<5;++variant){
        Driver d;d.begin();auto at=100+d.window();d.stop(at);d.close_old(at+4);
        ++d.id.connection_generation;
        if(variant==0)d.id.bot_id="other";if(variant==1)d.id.world_id="other";if(variant==2)d.id.role_id=18;
        if(variant==3)++d.id.lease_epoch;if(variant==4)--d.id.connection_generation;
        d.load(400,100,at+5);check(!d.quest.fresh_role_loaded(d.view(),at+6,d.finish()),"all five original authority fields fenced");
        check(d.row().status=="indeterminate"&&d.packets.size()==2,"foreign snapshot cannot commit or replay original movement");
    }
    for(int variant=0;variant<4;++variant){
        Driver d(Driver::Lane::hunt);d.begin();auto at=100+d.window();d.stop(at);d.close_old(at+4);
        if(variant==0)++d.task_progress;if(variant==1)++d.task_db;if(variant==2)d.active=false;if(variant==3)d.map=6;
        check(!d.fresh(455,at+5)&&d.quest.failed()&&d.row().status=="indeterminate","changed quest/map context cannot be restored after reload");
    }
    Driver unexpected;unexpected.begin();unexpected.quest.interrupted(unexpected.finish());
    check(unexpected.row().status=="pending","interruption notification alone is not actual close");
    check(!unexpected.quest.movement_disconnected(unexpected.id,101,unexpected.finish())&&unexpected.row().status=="indeterminate",
          "unexpected actual disconnect retains original uncertainty");
    Driver lost;lost.begin();auto at=100+lost.window();lost.stop(at);lost.close_old(at+4);
    lost.owns=false;lost.tick(lost.requests[0].deadline_monotonic_ms);
    check(lost.quest.failed()&&lost.row().status=="indeterminate","missing fresh104 expires even when admission gate closes");
    for(int variant=0;variant<3;++variant){
        Driver d;if(variant==0)d.admit=false;if(variant==1)d.send_ok=false;if(variant==2)d.cfg.movement_policy->reload_timeout_ms=0;
        d.tick(100);d.tick(1000);check(d.quest.failed()&&d.packets.size()==(variant==1?1u:0u),"failed admission/send/invalid policy never replays");
        if(variant==1)check(d.row().status=="indeterminate","failed send remains ambiguous");
    }
    Driver no_save;no_save.begin();no_save.indeterminate_ok=false;no_save.tick(100+no_save.window());
    check(no_save.quest.failed()&&no_save.packets.size()==1&&no_save.row().status=="pending","stop cannot precede failed indeterminate journal update");
    Driver overflow;overflow.cfg.movement_policy->reload_timeout_ms=60000;overflow.observed_at=UINT64_MAX-12001;
    overflow.tick(UINT64_MAX-12000);check(overflow.quest.failed()&&overflow.requests.empty()&&overflow.packets.empty(),
                                        "route plus reload deadline addition cannot wrap");
    Driver qa_without_policy;qa_without_policy.cfg.movement_policy.reset();qa_without_policy.cfg.qa_movement_cancel=w::QaMovementCancelPolicy{50,true};
    qa_without_policy.tick(100);check(qa_without_policy.quest.failed()&&qa_without_policy.packets.empty(),"QA cannot enable recovery implicitly");
}

static void obstacle_and_loot(){
    Driver d;std::vector<std::uint8_t> cells(32*32,1);for(int y=0;y<10;++y)cells[12*32+y]=0;
    d.cfg.grids[6]=std::make_shared<const m::Grid>(640,640,cells);d.cfg.move_wait_ms=30000;d.begin();
    auto decoded=s::decode_message(*d.schema,"sprite_move_data",d.packets[0].body,{1});
    auto nodes=g::Motion::decode_nodes(ktmcore::state::Entity(*decoded).text(6),false);
    check(nodes.size()>2&&!d.cfg.grids.at(6)->clear({100,100},{400,100}),"parent uses collision route around real fixture obstacle");
    for(std::size_t i=1;i<nodes.size();++i)check(d.cfg.grids.at(6)->clear(nodes[i-1],nodes[i]),"every encoded route segment clears obstacle");
    Driver loot(Driver::Lane::loot);loot.receiver.world.population.packs={};loot.pack(110);loot.tick(100);
    check(loot.packets.size()==1&&loot.packets[0].command==150,"existing near-pack pickup still precedes movement and hunt");
    auto raw=s::encode_message(*loot.schema,"add_goods_data",{{1,{I(17)}},{2,{I(6001)}},{3,{I(501)}},
        {4,{I(0)}},{5,{I(1)}},{6,{I(0)}},{7,{I(0)}},{8,{I(1)}},{9,{std::string("1900-01-01 12$00$00")}},
        {10,{I(100)}},{11,{I(4)}},{12,{s::Object{}}},{13,{I(-1)}},{14,{std::string{}}},{15,{I(0)}}});
    check(bool(raw),"actual130 inventory codec");loot.receive(130,*raw,200);
    loot.receive(148,{'3','0','1',':','1','7'},201);loot.receive(150,{'1','7',':','5','0','1'},202);loot.tick(203);
    check(loot.row().status=="confirmed"&&loot.row().receipt.starts_with("server ground-loot confirmed-ms=203;"),
          "parent preserves loot prefix and records actual confirmation time");
}

static void policy_files(){
    ++cases;
    for(const auto* text:{"limit 1 1000 1\n","limit 16 60000 60000\n"})check(bool(w::MovementPolicy::parse(text)),"explicit policy inclusive bounds");
    for(const auto* text:{"","limit 0 1000 1","limit 17 1000 1","limit 1 999 1","limit 1 60001 1",
        "limit 1 1000 0","limit 1 1000 60001","limit -1 1000 1","limit +1 1000 1","limit 1 1000 1 extra",
        "limit 1 1000 1\nlimit 1 1000 1","limit 1 18446744073709551616 1"})
        check(!w::MovementPolicy::parse(text),"invalid, duplicate, signed or overflowing policy rejected");
    for(const auto* text:{"once 1 0","once 60000 1"})check(bool(w::QaMovementCancelPolicy::parse(text)),"QA requires explicit continuation choice");
    for(const auto* text:{"once 0 1","once 60001 1","once 50","once 50 2","once 50 -1","once 50 true","once 50 1 extra"})
        check(!w::QaMovementCancelPolicy::parse(text),"malformed QA cancellation policy rejected");
}

int main(){try{
    policy_files();admissions_and_default();fresh_reconciliation();bounded_replan();cancellation();
    fencing_and_failures();obstacle_and_loot();
    std::cout<<"b1-movement-parent=PASS cases="<<cases<<" checks="<<checks
             <<" (real MainQuest/core Codec/temp SQLite; synthetic server input and explicit lifecycle boundaries)\n";
    return 0;
}catch(const std::exception& error){std::cerr<<"b1-movement-parent=FAIL "<<error.what()<<" cases="<<cases<<" checks="<<checks<<'\n';return 1;}}
