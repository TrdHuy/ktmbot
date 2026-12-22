#include "../../src/worker/main_quest.hpp"
#include "../../src/session/protocol/gameplay_catalog.hpp"
#include <ktmcore/session/batch.hpp>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace hc=ktmbot::gameplay::combat;
namespace g=ktmcore::gameplay;
namespace s=ktmcore::serialization;
namespace w=ktmbot::worker;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool yes,const char* why){++checks;if(!yes)throw std::runtime_error(why);}

static void selection_tests(){
    const c::SessionIdentity id{"bot","qa",17,2,3};
    const std::vector<g::Monster> initial{{101,{150,100},6,2201,2,0},{102,{200,100},134,2201,2,0}};
    auto monsters=initial;
    auto scene=[&](){return g::Population{monsters,{}, {100,100},1,0,false,{}};};
    auto select=[&](hc::HuntTarget& target,const c::SessionIdentity& authority){
        return target.select(scene(),authority,117,35,2201,6000);
    };
    hc::HuntTarget focus;
    check(select(focus,id)==101,"initial nearest quest monster");
    monsters[1].point={110,100};
    check(select(focus,id)==102,"selection without admitted action does not retain candidate");
    monsters=initial;focus.reset();
    check(select(focus,id)==101,"reset selects from current observations");focus.admitted(101);
    monsters[1].point={110,100};
    check(select(focus,id)==101,"nearer competitor does not steal live target at HP6");
    monsters[0].hp=134;
    check(select(focus,id)==101,"nonlethal hit, miss or regeneration does not end target lifetime");
    focus.confirmed_dead(102,id);
    check(select(focus,id)==101,"unrelated death cannot clear retained actor");
    auto stale=id;++stale.connection_generation;focus.confirmed_dead(101,stale);
    check(select(focus,id)==101,"stale generation death cannot clear retained actor");
    focus.confirmed_dead(101,id);
    check(select(focus,id)==102,"confirmed death clears even if same actor ID already respawned");

    // Each invalid observation ends retention before core chooses a replacement.
    for(const auto& invalidate:std::vector<std::function<void(g::Monster&)>>{
        [](auto& m){m.hp=0;},[](auto& m){m.hp=-1;},[](auto& m){m.code=2202;},
        [](auto& m){m.camp=1;},[](auto& m){m.camp=-1;},[](auto& m){m.type=10;},
        [](auto& m){m.point={6101,100};}}){
        monsters=initial;hc::HuntTarget target;check(select(target,id)==101,"valid starting target");target.admitted(101);
        invalidate(monsters[0]);
        check(select(target,id)==102,"invalid target replaced using current eligible quest monster");
        monsters=initial;monsters[1].point={110,100};
        check(select(target,id)==102,"previous invalid target does not silently regain retention");
    }
    monsters=initial;hc::HuntTarget missing;select(missing,id);missing.admitted(101);
    monsters.erase(monsters.begin());check(select(missing,id)==102,"disappeared target reacquired");
    monsters=initial;monsters[1].point={110,100};
    check(select(missing,id)==102,"reappearing actor ID is a new selection");
    monsters=initial;hc::HuntTarget bounded;select(bounded,id);bounded.admitted(101);
    monsters[0].point={6100,100};check(select(bounded,id)==101,"exact existing search radius retained");
    monsters[0].point.x+=1;check(select(bounded,id)==102,"outside existing search radius replaced");
    for(float bad:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}){
        monsters=initial;hc::HuntTarget malformed;select(malformed,id);malformed.admitted(101);
        monsters[0].point.x=bad;
        // observed_hunt rejects malformed positions before constructing a scene.
        // Even for a malformed direct caller, never return the invalid actor.
        check(select(malformed,id)!=101,"nonfinite retained target rejected");
        monsters=initial;monsters[1].point={110,100};
        check(select(malformed,id)==102,"nonfinite observation clears prior retention");
    }
    monsters={initial[0]};monsters[0].point={200,100};
    check(bounded.select(scene(),id,117,35,2201,50)==-1,"core nearest fallback cannot bypass host radius");
    monsters.clear();check(select(bounded,id)==-1,"empty observation cannot invent actor");

    // Every authority field matters; matching role ID alone is insufficient.
    for(const auto& change:std::vector<std::function<void(c::SessionIdentity&)>>{
        [](auto& a){a.bot_id="other";},[](auto& a){a.world_id="other";},
        [](auto& a){++a.role_id;},[](auto& a){++a.lease_epoch;},[](auto& a){++a.connection_generation;}}){
        monsters=initial;hc::HuntTarget target;select(target,id);target.admitted(101);
        monsters[1].point={110,100};auto next=id;change(next);
        check(select(target,next)==102,"full authority change resets selection");
        check(select(target,id)==102,"old authority cannot restore stale retained actor");
    }
    for(bool task_change:{true,false}){
        monsters=initial;hc::HuntTarget target;select(target,id);target.admitted(101);monsters[1].point={110,100};
        check(target.select(scene(),id,task_change?118:117,task_change?35:6,2201,6000)==102,
              "task or map change resets selection");
    }
    monsters=initial;hc::HuntTarget invalid;select(invalid,id);invalid.admitted(101);
    check(select(invalid,{})==-1,"invalid session cannot select");
    monsters[1].point={110,100};check(select(invalid,id)==102,"invalid session clears previous target");
    invalid.admitted(102);invalid.reset();monsters=initial;
    check(select(invalid,id)==101,"explicit bind/completion reset clears selection");
}

// Exercise MainQuest itself: actual packet preparation, journal admission,
// projected server ACK/hit receipts and the pre-existing cooldown/no-replay gate.
struct Driver {
    ktmcore::session::Receiver receiver;
    decltype(ktmbot::protocol::gameplay_reference_catalog()) schema=ktmbot::protocol::gameplay_reference_catalog();
    w::QuestResources cfg;
    w::MainQuest quest;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::vector<I> sent;
    std::vector<std::string> intents;
    unsigned confirmed=0,indeterminate=0;
    bool admit=true;
    Driver(){
        std::string error;
        auto tasks=ktmbot::gameplay::quest::Catalog::load(R"(<Tasks>
<Task ID="117" TaskClass="0" PrevTask="-1" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="3583" DestNPC="3583" TargetType="1" TargetNPC="2201" TargetNum="8"/>
</Tasks>)","synthetic-unit",error);
        check(bool(tasks),"synthetic hunt catalog");cfg.tasks=std::move(*tasks);
        cfg.decision_ms=10;cfg.reply_ms=3000;cfg.move_wait_ms=3000;cfg.max_completed=1;
        cfg.grids.emplace(35,std::make_shared<const ktmbot::gameplay::movement::Grid>(640,640,std::vector<std::uint8_t>(32*32,1)));
        cfg.hunts.emplace(std::pair{35,2201},w::QuestResources::HuntResource{{35,1,2201,200,0},{{150,100}},"synthetic-unit"});
        s::List active_rows{s::Value{s::Object{{1,{I(33)}},{2,{I(117)}},{3,{I(0)}}}}};
        s::List skill_rows{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};
        receiver.world.bind(s::Object{{1,{I(17)}},{5,{I(5)}},{12,{I(35)}},{13,{I(100)}},{14,{I(100)}},
            {16,{I(100)}},{18,{I(100)}},{20,{I(100)}},{51,{I(1)}},
            {26,{std::move(active_rows)}},{28,{std::move(skill_rows)}}});
        monster(101,150,16);monster(102,200,134);quest.bind(receiver.world,id,cfg);
    }
    void monster(I actor,I x,I hp){
        receiver.world.population.monsters[actor]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,{actor}},{6,{x}},{7,{I(100)}},{9,{hp}},{11,{I(2201)}},{12,{I(2)}}});
    }
    bool tick(std::uint64_t now){
        c::CoreStateView view{id,&receiver.world,now,false};
        c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        return quest.tick(cfg,view,budget,receiver,*schema,now,
            [&](const auto& request,const std::string&){if(admit)intents.push_back(request.intent_id);return admit;},
            [&](const c::ProtocolOutcome& outcome,const auto& authority,const std::string&,bool reconciled){
                check(!reconciled&&c::same_authority(authority,id),"journal authority unchanged");
                if(outcome.phase==c::RequestPhase::confirmed)++confirmed;
                else if(outcome.phase==c::RequestPhase::indeterminate)++indeterminate;
                return true;
            },
            [&](int command,std::span<const std::uint8_t> body){
                check(command==45009,"only ordinary cast command sent");
                auto row=s::decode_message(*schema,"c2_g_use_skill",body);check(bool(row),"core cast packet decodes");
                sent.push_back(ktmbot::gameplay::quest::wire::number(*row,3));return true;
            });
    }
    void observe(int command,const char* layout,s::Object fields,std::uint64_t now){
        auto body=s::encode_message(*schema,layout,fields);check(bool(body),"server fixture encodes");
        auto event=receiver.world.receive({command,*body},*schema,true);
        quest.observe(command,event,receiver.world,id,now);
    }
    void hit(I actor,I hp,I amount,I kind,std::uint64_t now){
        observe(45014,"skill_result",{{1,{I(17)}},{2,{actor}},{3,{kind}},{4,{amount}},{5,{hp}}},now);
    }
    void confirm(I hp,I amount,I kind,std::uint64_t now){
        observe(45009,"g2_c_use_skill_result",{{1,{I(19)}}},now);
        hit(sent.back(),hp,amount,kind,now);tick(now);
    }
};

static void main_quest_tests(){
    Driver d;d.tick(100);check(d.sent==std::vector<I>{101},"MainQuest initially casts at nearest observed target");
    d.monster(102,110,134);d.hit(102,124,10,4,101);d.tick(102);
    check(d.confirmed==0&&d.sent.size()==1,"other actor hit cannot finish or replace pending cast");
    d.confirm(6,10,4,110);check(d.confirmed==1,"matching cast ACK and hit commit journal");
    d.tick(120);check(d.sent.size()==1,"retention does not bypass existing action cooldown");
    d.tick(1010);check(d.sent==std::vector<I>({101,101}),"MainQuest keeps HP6 target despite nearer competitor");
    d.confirm(8,0,1,1100);d.tick(2000);
    check(d.sent==std::vector<I>({101,101,101}),"confirmed miss with regen keeps target");
    d.confirm(0,8,4,2100);d.monster(101,150,134);d.tick(3000);
    check(d.sent.back()==102,"confirmed kill resets before same-ID respawn");
    check(d.intents.size()==4&&std::set<std::string>(d.intents.begin(),d.intents.end()).size()==4,
          "each cast retains distinct admitted journal intent");
    d.confirm(114,10,4,3100);d.monster(101,105,134);d.quest.bind(d.receiver.world,d.id,d.cfg);d.tick(4000);
    check(d.sent.back()==101,"bind clears retention even with same identity");
    d.confirm(124,10,4,4100);d.monster(102,101,114);++d.id.connection_generation;
    d.quest.bind(d.receiver.world,d.id,d.cfg);d.tick(5000);
    check(d.sent.back()==102&&!d.quest.failed(),"new generation selects from fresh observed scene");

    Driver denied;denied.admit=false;denied.tick(100);
    check(denied.quest.failed()&&denied.sent.empty()&&denied.intents.empty(),"journal refusal never sends cast");
    Driver lost;lost.tick(100);lost.monster(102,110,134);lost.tick(3100);
    check(lost.quest.failed()&&lost.sent.size()==1&&lost.indeterminate==1,
          "missing receipt remains indeterminate without replay or new target action");
}

int main(){try{
    selection_tests();main_quest_tests();
    std::cout<<"b2-hunt-target=PASS checks="<<checks<<" (synthetic unit/integration)\n";return 0;
}catch(const std::exception& e){std::cerr<<"b2-hunt-target=FAIL "<<e.what()<<'\n';return 1;}}
