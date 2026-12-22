#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include <ktmcore/session/batch.hpp>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace w=ktmbot::worker;
namespace m=ktmbot::gameplay::movement;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
static const std::string tasks_xml=R"(<Tasks><Task ID="117" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="1" TargetNPC="2201" TargetNum="8" TargetMapCode="35"/></Tasks>)";

struct Log {
    std::ostringstream text;
    std::streambuf* before=std::cout.rdbuf(text.rdbuf());
    ~Log(){std::cout.rdbuf(before);}
    std::size_t count(const std::string& token)const{
        const auto value=text.str();std::size_t n=0,pos=0;
        while((pos=value.find(token,pos))!=std::string::npos){++n;pos+=token.size();}return n;
    }
};

struct Driver {
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<s::Frame> packets;
    std::vector<c::ProtocolRequest> requests;
    unsigned confirmed=0,indeterminate=0;
    bool admit=true,finish_ok=true,send_ok=true;
    Driver(bool exposure=true,bool recovery=true){
        std::string error;auto tasks=ktmbot::gameplay::quest::Catalog::load(tasks_xml,"synthetic-exposure",error);
        check(bool(tasks),"synthetic hunt catalog");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=3000;cfg.move_wait_ms=10000;cfg.max_completed=1;
        cfg.limits={64,20,10};cfg.search_limit=2000;
        for(int map:{6,35})cfg.grids.emplace(map,std::make_shared<const m::Grid>(640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{{35,1,2201,200,0},{{150,100}},"synthetic-unit"});
        const std::string source(64,'a');
        if(recovery)cfg.recovery_policy=m::RecoveryPolicy::parse("limit 2 10000\ntown 35 6 100 100 49 "+source+
            "\ntown 6 6 100 100 49 "+source+"\nsit 6 100 100 "+source+"\n");
        check(!recovery||cfg.recovery_policy.has_value(),"reviewed recovery fixture");
        if(exposure)cfg.qa_recovery_exposure=w::RecoveryExposurePolicy{1000};
        bind(35,100);
    }
    void bind(int map,int hp,int progress=3){
        s::List tasks{s::Value{s::Object{{1,{I(33)}},{2,{I(117)}},{3,{I(progress)}}}}};
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        auto fields=s::Object{{1,{I(17)}},{5,{I(5)}},{7,{I(0)}},{9,{I(1500)}},{10,{I(0)}},
            {12,{I(map)}},{13,{I(100)}},{14,{I(100)}},{15,{I(2)}},{16,{I(hp)}},{17,{I(100)}},
            {18,{I(20)}},{19,{I(100)}},{20,{I(20)}},{21,{I(100)}},{41,{I(1348)}},{50,{I(10)}},{51,{I(1)}},
            {26,{std::move(tasks)}},{28,{std::move(skills)}}};
        auto body=s::encode_message(*schema,"role_data",fields);check(bool(body),"role snapshot encodes");
        auto decoded=s::decode_message(*schema,"role_data",*body,{1});check(bool(decoded),"actual role Codec defaults");
        receiver.world.bind(std::move(*decoded));quest.bind(receiver.world,id,cfg);
        for(I actor:{101,102})receiver.world.population.monsters[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{actor}},{6,{I(actor==101?150:180)}},{7,{I(100)}},{9,{I(134)}},{11,{I(2201)}},{12,{I(2)}}});
    }
    c::CoreStateView view(std::uint64_t now){return {id,&receiver.world,now,false};}
    w::QaFinishIntent finish(){return [&](const c::ProtocolOutcome& out,const c::SessionIdentity& authority,const std::string&,bool reconciled){
        check(!reconciled&&c::same_authority(out.request.session,authority),"journal retains original authority");
        if(!finish_ok)return false;
        if(out.phase==c::RequestPhase::confirmed)++confirmed;
        if(out.phase==c::RequestPhase::indeterminate)++indeterminate;
        return true;
    };}
    bool tick(std::uint64_t now){
        c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        return quest.tick(cfg,view(now),budget,receiver,*schema,now,
            [&](const auto& request,const std::string&){if(admit)requests.push_back(request);return admit;},finish(),
            [&](int command,std::span<const std::uint8_t> body){packets.push_back({command,{body.begin(),body.end()}});return send_ok;});
    }
    void raw(int command,s::Bytes body,std::uint64_t now){
        auto event=receiver.world.receive({command,body},*schema,true);
        quest.observe(command,event,receiver.world,id,now,body);
    }
    void observe(int command,const char* layout,s::Object fields,std::uint64_t now){
        auto body=s::encode_message(*schema,layout,fields);check(bool(body),"server fixture encodes");raw(command,std::move(*body),now);
    }
    I target()const{
        auto row=s::decode_message(*schema,"c2_g_use_skill",packets.back().body);
        check(bool(row),"ordinary cast packet decodes");return ktmcore::state::Entity(*row).number(3);
    }
    void hit(I target,I hp,I amount,I kind,std::uint64_t now,I source=17){
        observe(45014,"skill_result",{{1,{source}},{2,{target}},{3,{kind}},{4,{amount}},{5,{hp}}},now);
    }
    void ack(std::uint64_t now){observe(45009,"g2_c_use_skill_result",{{1,{I(19)}}},now);}
    void confirm(std::uint64_t now=110,I hp=124,I amount=10,I kind=4){
        const auto actor=target();ack(now);hit(actor,hp,amount,kind,now);tick(now);
    }
    void health(int hp,std::uint64_t now,I actor=17){
        auto body=s::encode_message(*schema,"sprite_life_change_data",{{1,{actor}},{2,{I(hp)}},{3,{I(20)}},
            {4,{I(20)}},{5,{I(100)}},{6,{I(100)}},{7,{I(100)}}});check(bool(body),"health Codec encodes");
        if(hp==0)check(std::find(body->begin(),body->end(),std::uint8_t{0x10})==body->end(),"physical zero HP field omitted by Codec");
        raw(166,std::move(*body),now);
    }
    void death(std::uint64_t now,I actor=17){const auto text=std::to_string(actor);raw(183,{text.begin(),text.end()},now);}
    void armed(){tick(100);check(packets.size()==1&&packets.back().command==45009,"one ordinary cast before hold");confirm();}
    void revive_and_rebind(){
        health(0,120);tick(121);check(packets.back().command==50011,"death enters unchanged ordinary revival");
        observe(119,"monster_realive_data",{{1,{I(17)}},{2,{I(100)}},{3,{I(100)}},{4,{I(2)}},
            {5,{I(1)}},{6,{I(20)}},{7,{I(20)}},{8,{I(20)}}},130);
        const std::string notice="17:6:100:100:2:0";raw(162,{notice.begin(),notice.end()},135);tick(136);
        check(packets.back().command==123,"one ordinary forced-map follow-up");
        observe(123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(6)}},{4,{I(100)}},{5,{I(100)}},{6,{I(2)}},{7,{I(-1)}}},140);
        check(quest.region_entered(view(145),finish(),145),"original ordinary region contract confirms revival");
        ++id.connection_generation;bind(35,100);
    }
};

static void policy_tests(){
    for(const char* value:{"1000","300000","300001","1800000"," 1000\n"}){
        const auto policy=w::RecoveryExposurePolicy::parse(value);
        check(policy&&policy->timeout_ms==std::stoull(value),"bounded explicit policy preserves exact timeout");
    }
    for(const char* value:{"","0","999","1800001","-1000","1000 extra","1000 2000","NaN","18446744073709551615","18446744073709551616"})
        check(!w::RecoveryExposurePolicy::parse(value),"invalid QA policy rejected");
    struct Directory {
        std::filesystem::path path=std::filesystem::temp_directory_path()/("ktmbot-exposure-"+
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Directory(){std::filesystem::create_directory(path);}~Directory(){std::filesystem::remove_all(path);}
        void put(const char* name,const std::string& value){std::ofstream file(path/name,std::ios::binary);file<<value;}
    } dir;
    const std::string mask(1024,'\1'),npcs="35 3583 100 100\n",source(64,'a');
    const auto maps="35 640 640 "+w::QuestResources::hash(mask)+"\n";
    dir.put("SystemTasks.xml",tasks_xml);dir.put("obs-35.bin",mask);dir.put("maps.txt",maps);dir.put("npcs.txt",npcs);
    dir.put("policy.txt",w::QuestResources::hash(tasks_xml)+" "+source+" "+w::QuestResources::hash(maps+npcs)+
        " 500 10000 3000 2000 64 20 10 1\n");
    check(!w::QuestResources::load(dir.path)->qa_recovery_exposure,"optional file absent defaults OFF");
    dir.put("qa-recovery-exposure.txt","1000\n");
    auto denied=[&]{try{(void)w::QuestResources::load(dir.path);return false;}catch(const std::runtime_error&){return true;}};
    check(denied(),"exposure file without recovery policy fails closed");
    const auto recovery="limit 2 10000\ntown 35 35 100 100 49 "+source+"\nsit 35 100 100 "+source+"\n";
    dir.put("hunt-recovery.txt",recovery);dir.put("hunt-recovery.sha256",w::QuestResources::hash(recovery)+"\n");
    check(w::QuestResources::load(dir.path)->qa_recovery_exposure->timeout_ms==1000,"explicit file interoperates with recovery policy");
    dir.put("qa-recovery-exposure.txt","1800000\n");
    check(w::QuestResources::load(dir.path)->qa_recovery_exposure->timeout_ms==1800000,"maximum explicit file preserves thirty-minute budget");
    dir.put("qa-recovery-exposure.txt","1800001\n");check(denied(),"file above maximum fails closed");
    dir.put("qa-recovery-exposure.txt","1000 extra\n");check(denied(),"extra QA policy data rejected");
}

static void extended_deadline_tests(){
    Log log;
    for(const std::uint64_t timeout:{300000,1800000}){
        Driver d;d.cfg.qa_recovery_exposure=w::RecoveryExposurePolicy{timeout};d.armed();
        d.tick(110+timeout-1);
        check(!d.quest.failed()&&d.packets.size()==1&&d.requests.size()==1&&d.quest.scene_pulse_allowed(),
              "old and extended budgets preserve hold through final millisecond");
        d.tick(110+timeout);
        check(d.quest.failed()&&d.packets.size()==1&&d.requests.size()==1,
              "old and extended deadlines fail without death or new admission");
    }
    Driver d;w::RecoveryExposure exposure;
    ktmbot::gameplay::quest::Observed observed;observed.bind(d.receiver.world,d.id);
    const auto* task=d.cfg.tasks.find(117);const auto* active=observed.active(117);
    check(task&&active,"overflow fixture retains actual observed hunt");
    c::WorkerBudget budget{d.id,1,0,4096,1,true,true,true};
    c::ProtocolRequest cast{d.id,"b1.combat.cast","overflow-check",UINT64_MAX,true};
    const ktmcore::protocol::Hit hit{17,101,4,10,124};
    const auto now=UINT64_MAX-1800000;
    check(!exposure.arm({1800000},cast,d.view(now+1),budget,*task,*active,hit,*d.schema,now+1,true)&&
          !exposure.used(),"deadline addition overflow cannot arm or consume one-use hold");
    check(exposure.arm({1800000},cast,d.view(now),budget,*task,*active,hit,*d.schema,now,true)&&
          exposure.holding(),"largest nonoverflowing deadline remains valid");
}

static void arming_tests(){
    Log log;
    Driver off(false);off.armed();off.tick(1010);
    check(off.packets.size()==2&&log.count("exposure=ARMED")==0,"default OFF keeps ordinary combat admissions");
    Driver missing(true,false);missing.tick(100);
    check(missing.quest.failed()&&missing.packets.empty(),"direct config cannot bypass required recovery policy");
    Driver d;d.armed();
    check(d.confirmed==1&&d.requests.size()==1&&log.count("exposure=ARMED")==1,"arm follows successful journal finalization");
    d.tick(120);d.health(90,200);d.tick(500);d.tick(1109);
    check(d.packets.size()==1&&d.requests.size()==1&&d.quest.scene_pulse_allowed()&&!d.quest.failed(),"hold admits no new gameplay while scene pulses remain enabled");
    check(log.text.str().find("intent=main-2-3-1-hunt-cast")!=std::string::npos&&
          log.text.str().find("deadline_ms=1110")!=std::string::npos,"QA log binds confirmed intent and monotonic deadline");
    for(bool lethal:{false,true}){
        Driver ineligible;ineligible.tick(100);const auto before=log.count("exposure=ARMED");
        ineligible.confirm(110,lethal?0:134,lethal?134:0,lethal?4:1);ineligible.tick(1010);
        check(ineligible.confirmed==1&&ineligible.packets.size()==2&&log.count("exposure=ARMED")==before,
              "lethal hit and confirmed miss do not arm");
        ineligible.confirm(1020);check(log.count("exposure=ARMED")==before+1,"later eligible hit can arm unused hold");
    }
    Driver complete;complete.tick(100);const auto count=log.count("exposure=ARMED");
    complete.raw(139,{'3','3',':','1','1','7',':','8',':','0',':','0'},105);complete.confirm();
    check(log.count("exposure=ARMED")==count&&!complete.quest.failed(),"completed hunt does not arm");
}

static void admission_tests(){
    Log log;
    Driver pending;pending.tick(100);pending.hit(101,124,10,4,110);pending.tick(120);
    check(log.count("exposure=ARMED")==0&&pending.packets.size()==1,"hit without ACK leaves original cast pending");
    pending.health(0,130);pending.tick(140);pending.tick(3100);
    check(pending.quest.failed()&&pending.indeterminate==1&&pending.packets.size()==1,"pending cast never discarded to expose or revive");
    Driver denied;denied.admit=false;denied.tick(100);
    check(denied.quest.failed()&&denied.packets.empty()&&log.count("exposure=ARMED")==0,"failed admission cannot arm");
    Driver journal;journal.tick(100);journal.finish_ok=false;journal.confirm();journal.tick(1010);
    check(journal.quest.failed()&&journal.confirmed==0&&journal.packets.size()==1&&log.count("exposure=ARMED")==0,
          "failed journal finalization cannot arm or discard pending cast");
}

static void death_tests(){
    Log log;
    Driver d;d.armed();d.health(0,120,99);d.death(125,99);d.tick(130);
    check(d.packets.size()==1&&log.count("exposure=DEATH")==0,"foreign death and HP0 never release hold");
    d.hit(17,0,100,4,140,101);d.tick(150);
    check(d.packets.size()==1&&log.count("exposure=DEATH")==0,"killing hit alone waits for existing raw Oracle death marker");
    d.death(160,99);d.health(0,170,99);d.raw(183,{'1','7',':'},180);d.tick(190);
    check(d.packets.size()==1&&log.count("exposure=DEATH")==0,"foreign or malformed marker cannot adopt prior own HP0");
    d.death(200);d.tick(201);d.death(202);d.tick(203);
    check(d.packets.size()==2&&d.packets.back().command==50011&&log.count("exposure=DEATH")==1,
          "canonical own183 releases once into unchanged revival");
    Driver own166;own166.armed();own166.health(0,120);own166.tick(121);
    check(own166.packets.size()==2&&own166.packets.back().command==50011&&log.count("exposure=DEATH")==2,
          "own166 physical-zero HP with exact positive maximum releases");
    Driver once;once.armed();const auto arms=log.count("exposure=ARMED");once.revive_and_rebind();
    const auto size=once.packets.size();once.tick(1500);once.confirm(1510);once.tick(2410);
    check(!once.quest.failed()&&once.packets.size()==size+2&&log.count("exposure=ARMED")==arms,
          "completed revival and fresh bind never rearm one-use QA hold");
}

static void failure_tests(){
    Log log;
    Driver timeout;timeout.armed();timeout.tick(1110);timeout.tick(2000);
    check(timeout.quest.failed()&&timeout.packets.size()==1&&log.count("reason=no_authoritative_death_before_deadline")==1,
          "timeout fails coverage once without force or retry");
    Driver late;late.armed();const auto deaths=log.count("exposure=DEATH");late.health(0,1110);late.tick(1111);
    check(late.quest.failed()&&late.packets.size()==1&&log.count("exposure=DEATH")==deaths,"late own death cannot pass exposure deadline");
    for(const auto& change:std::vector<std::function<void(c::SessionIdentity&)>>{
        [](auto& a){a.bot_id="other";},[](auto& a){a.world_id="other";},[](auto& a){++a.role_id;},
        [](auto& a){++a.lease_epoch;},[](auto& a){++a.connection_generation;}}){
        Driver stale;stale.armed();change(stale.id);stale.tick(120);
        check(stale.quest.failed()&&stale.packets.size()==1,"every authority field fences held admission");
    }
    for(int tag:{1,12}){
        Driver changed;changed.armed();changed.receiver.world.character.role.set(tag,99);changed.tick(120);
        check(changed.quest.failed()&&changed.packets.size()==1,"changed own role or map fails coverage");
    }
    Driver task;task.armed();task.observe(156,"task_data",{{1,{I(33)}},{2,{I(117)}}},120);task.tick(121);
    check(task.quest.failed()&&task.packets.size()==1,"removed active task invalidates exposure");
    Driver db;db.armed();db.observe(125,"task_data",{{1,{I(34)}},{2,{I(117)}},{3,{I(3)}}},120);db.tick(121);
    check(db.quest.failed()&&db.packets.size()==1,"replacement task instance invalidates exposure");
    Driver rebound;rebound.armed();rebound.bind(35,100);rebound.tick(120);
    check(rebound.quest.failed()&&rebound.packets.size()==1,"rebind cannot reset and rearm held state");
    Driver interrupted;interrupted.armed();interrupted.quest.interrupted(interrupted.finish());interrupted.tick(120);
    check(interrupted.quest.failed()&&interrupted.packets.size()==1&&interrupted.indeterminate==0,
          "hold interruption creates no fabricated pending intent");
    Driver policy;policy.armed();policy.cfg.qa_recovery_exposure.reset();policy.tick(120);
    check(policy.quest.failed()&&policy.packets.size()==1,"removing QA policy cannot silently resume held gameplay");
    Driver missing;missing.armed();std::erase_if(missing.receiver.world.character.role.fields,[](const auto& field){return field.first==16;});missing.tick(120);
    check(missing.quest.failed()&&missing.packets.size()==1,"missing HP never means own death");
}

int main(){try{policy_tests();extended_deadline_tests();arming_tests();admission_tests();death_tests();failure_tests();
    std::cout<<"b2-recovery-exposure=PASS checks="<<checks<<" (synthetic MainQuest/core integration; no live death claim)\n";return 0;
}catch(const std::exception& e){std::cerr<<"b2-recovery-exposure=FAIL "<<e.what()<<'\n';return 1;}}
