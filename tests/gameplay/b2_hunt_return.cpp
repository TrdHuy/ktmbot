#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace w=ktmbot::worker;
namespace g=ktmcore::gameplay;
namespace m=ktmbot::gameplay::movement;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}

struct Driver {
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<s::Frame> packets;
    std::vector<c::ProtocolRequest> requests;
    unsigned confirmed=0,indeterminate=0;
    bool admit=true,send_ok=true,owns=true,resync=false;
    Driver(int target_map=35,bool active=true){
        std::string error;
        const auto xml=std::string(R"(<Tasks><Task ID="117" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="1" TargetNPC="2201" TargetNum="8" TargetMapCode=")")+
            std::to_string(target_map)+R"("/></Tasks>)";
        auto tasks=ktmbot::gameplay::quest::Catalog::load(xml,"synthetic-unit",error);
        check(bool(tasks),"load independent synthetic hunt");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=3000;cfg.move_wait_ms=10000;cfg.max_completed=1;
        cfg.limits={64,20,10};cfg.search_limit=2000;
        for(int map:{6,35,28})cfg.grids.emplace(map,std::make_shared<const m::Grid>(640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{{35,1,2201,200,0},{{150,100}},"synthetic-unit"});
        cfg.gates.push_back(m::MapGate{6,1,{7,"ordinary",{300,100},35,0,{100,100},60},{260,100}});
        std::map<int,std::shared_ptr<const m::Grid>> plain;for(int map:{6,35,28})plain.emplace(map,cfg.grids.at(map));
        check(cfg.gates.front().valid(plain,cfg.limits.arrival_tolerance),"test gate passes normal resource validation");
        bind(6,100,active);
    }
    void bind(int map,int x,bool active=true){
        s::List tasks,skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        if(active)tasks.push_back(s::Value{s::Object{{1,{I(33)}},{2,{I(117)}},{3,{I(1)}}}});
        receiver.world.bind({{1,{I(17)}},{5,{I(5)}},{12,{I(map)}},{13,{I(x)}},{14,{I(100)}},
            {16,{I(100)}},{18,{I(100)}},{20,{I(100)}},{50,{I(10)}},{51,{I(1)}},
            {26,{std::move(tasks)}},{28,{std::move(skills)}}});
        quest.bind(receiver.world,id,cfg);
    }
    c::CoreStateView view(std::uint64_t now){return {id,&receiver.world,now,resync};}
    bool finish(const c::ProtocolOutcome& out,const c::SessionIdentity& authority,const std::string&,bool reconciled){
        check(authority.bot_id==id.bot_id&&authority.role_id==id.role_id,"journal owns original role");
        if(out.phase==c::RequestPhase::confirmed){++confirmed;
            check(reconciled== (authority.connection_generation>out.request.session.connection_generation),"fresh reconciliation marker");}
        if(out.phase==c::RequestPhase::indeterminate)++indeterminate;
        return true;
    }
    bool tick(std::uint64_t now){
        c::WorkerBudget budget{id,1,0,4096,1,owns,true,true};
        return quest.tick(cfg,view(now),budget,receiver,*schema,now,
            [&](const auto& request,const std::string& before){
                if(admit){requests.push_back(request);check(before.find("return-hunt=1")!=std::string::npos||request.capability_id=="b1.combat.cast","travel admission carries purpose");}
                return admit;
            },
            [&](const auto& out,const auto& authority,const auto& evidence,bool reconciled){return finish(out,authority,evidence,reconciled);},
            [&](int command,std::span<const std::uint8_t> body){packets.push_back({command,{body.begin(),body.end()}});return send_ok;});
    }
    void transfer(int destination=35,int x=100){
        auto body=s::encode_message(*schema,"scmap_change",{{1,{I(17)}},{2,{I(7)}},{3,{I(destination)}},{4,{I(x)}},{5,{I(100)}},{7,{I(-1)}}});
        check(bool(body),"encode actual core map reply");
        auto event=receiver.world.receive({123,*body},*schema,true);
        quest.observe(123,event,receiver.world,id,1000);
    }
};

static void return_path(){
    Driver d;d.tick(100);
    check(d.packets.size()==1&&d.packets[0].command==107,"walk toward ordinary gate before transfer");
    auto move=s::decode_message(*d.schema,"sprite_move_data",d.packets[0].body);
    check(bool(move),"outgoing move decoded by core");ktmcore::state::Entity row(*move);
    check(row.number(1)==17&&row.number(4)==260&&row.number(5)==100,"move to reviewed gate approach");
    const auto deadline=d.requests.back().deadline_monotonic_ms;
    d.tick(deadline-1);check(d.packets.size()==1&&d.confirmed==0,"time alone cannot confirm travel");
    check(d.tick(deadline)&&d.indeterminate==1,"movement asks fresh role snapshot at deadline");
    ++d.id.connection_generation;d.bind(6,260);d.tick(deadline+1);
    check(d.confirmed==1&&!d.quest.failed(),"fresh role position confirms original movement");
    d.tick(deadline+20);check(d.packets.size()==2&&d.packets.back().command==123,"only then request ordinary portal");
    auto portal=s::decode_message(*d.schema,"scmap_change",d.packets.back().body);
    check(bool(portal),"portal decodes");row=ktmcore::state::Entity(*portal);
    check(row.number(2)==7&&row.number(3)==35&&row.number(4)==100,"nonnegative reviewed gate and exact exit");
    d.transfer();check(d.quest.region_entry().has_value(),"matching server map reply requests normal region handshake");
    check(d.confirmed==1,"map reply alone does not commit portal");
    check(d.quest.region_entered(d.view(deadline+21),[&](auto&&... args){return d.finish(args...);},deadline+21),"host region-entry hook accepts authoritative destination");
    ++d.id.connection_generation;d.bind(35,100);d.tick(deadline+30);
    check(d.confirmed==2&&!d.quest.failed(),"fresh post-entry snapshot commits portal");
    d.receiver.world.population.monsters[901]=std::make_shared<ktmcore::state::Entity>(s::Object{
        {1,{I(901)}},{6,{I(150)}},{7,{I(100)}},{9,{I(50)}},{11,{I(2201)}},{12,{I(2)}}});
    d.tick(deadline+50);
    check(d.packets.size()==3&&d.packets.back().command==45009,"resume hunting using newly observed actor");
    auto cast=s::decode_message(*d.schema,"c2_g_use_skill",d.packets.back().body);
    check(cast&&ktmcore::state::Entity(*cast).number(3)==901,"no static spawn or prior actor replay");
}

static void gates_and_failures(){
    for(int variant=0;variant<10;++variant){
        Driver d;
        if(variant==0)d.cfg.gates.clear();
        if(variant==1)d.cfg.gates[0].min_level=6;
        if(variant==2)d.cfg.hunts.begin()->second.spawns.clear();
        if(variant==3)d.cfg.hunts.begin()->second.rule.min_level=6;
        if(variant==4)d.cfg.grids.erase(35);
        if(variant==5)d.cfg.grids.erase(6);
        if(variant==6)d.receiver.world.character.role.set(16,0);
        if(variant==7)d.owns=false;
        if(variant==8)d.resync=true;
        if(variant==9)d.cfg.hunts.begin()->second.rule.monster=2202;
        d.tick(100);check(d.packets.empty()&&d.requests.empty(),"missing/invalid route, source or authority does not send");
    }
    Driver wrong_map(28);wrong_map.tick(100);check(wrong_map.packets.empty(),"explicit quest map cannot be replaced by another spawn map");
    Driver unrestricted(0);unrestricted.tick(100);check(unrestricted.packets.size()==1,"unrestricted hunt may use reviewed spawn map");
    Driver unaccepted(35,false);unaccepted.tick(100);check(unaccepted.packets.empty(),"do not broaden unaccepted hunt eligibility");
    Driver denied;denied.admit=false;denied.tick(100);check(denied.quest.failed()&&denied.packets.empty(),"journal denial blocks send");
    Driver sendfail;sendfail.send_ok=false;sendfail.tick(100);sendfail.tick(20000);
    check(sendfail.quest.failed()&&sendfail.indeterminate==1&&sendfail.packets.size()==1,"send failure never retries move");
    Driver badpos;badpos.tick(100);auto deadline=badpos.requests.back().deadline_monotonic_ms;
    check(badpos.tick(deadline),"request move resync");++badpos.id.connection_generation;badpos.bind(6,100);badpos.tick(deadline+1);
    check(badpos.quest.failed()&&badpos.packets.size()==1&&badpos.confirmed==0,"wrong fresh position cannot advance to portal");
    Driver missing;missing.bind(6,260);missing.tick(100);check(missing.packets[0].command==123,"already at gate sends portal only");
    auto timeout=missing.requests.back().deadline_monotonic_ms;
    check(missing.tick(timeout),"lost portal reply requires fresh reconciliation");
    ++missing.id.connection_generation;missing.bind(6,260);missing.tick(timeout+1);
    check(missing.quest.failed()&&missing.packets.size()==1&&missing.confirmed==0,"lost portal cannot replay when role stayed in source map");
    Driver unexpected;unexpected.bind(6,260);unexpected.tick(100);unexpected.transfer(28);unexpected.tick(101);
    check(unexpected.quest.failed()&&unexpected.confirmed==0,"wrong destination reply rejects transfer evidence");
    Driver multihop;multihop.cfg.gates[0].gate.destination=28;
    multihop.cfg.gates.push_back(m::MapGate{28,1,{8,"second",{300,100},35,0,{100,100},60},{260,100}});
    multihop.bind(6,260);multihop.tick(100);auto p=s::decode_message(*multihop.schema,"scmap_change",multihop.packets.back().body);
    check(p&&ktmcore::state::Entity(*p).number(3)==28,"choose first ordinary gate of multihop route");
}

int main(){try{return_path();gates_and_failures();
    std::cout<<"b2-hunt-return=PASS checks="<<checks<<" (synthetic MainQuest/core integration)\n";return 0;
}catch(const std::exception& e){std::cerr<<"b2-hunt-return=FAIL "<<e.what()<<'\n';return 1;}}
