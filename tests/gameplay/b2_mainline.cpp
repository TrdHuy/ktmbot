#include "../../src/gameplay/quest/item_objective.hpp"
#include "../../src/gameplay/quest/npc_approach.hpp"
#include "../../src/gameplay/quest/map_groups.hpp"
#include "../../src/gameplay/quest/craft_objective.hpp"
#include "../../src/gameplay/quest/faction_objective.hpp"
#include "../../src/protocol/gameplay_catalog.hpp"
#include <stdexcept>
#include <iostream>
using namespace ktmbot::gameplay::quest;
namespace ser=ktmcore::serialization;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(){try{
    std::string error;
    auto cat=Catalog::load(R"(<Tasks>
<Task ID="27" TaskClass="0" PrevTask="-1" NextTask="12" MinLevel="1" MaxLevel="20" SourceNPC="5" DestNPC="5" TargetType="0" TargetNPC="5"/>
<Task ID="12" TaskClass="0" PrevTask="27" NextTask="-1" MinLevel="1" MaxLevel="20" SourceNPC="5" DestNPC="7" TargetType="8" TargetNPC="7" QuestionTable="Q|A&#xA;#B" Taskaward="11,2,1#11,1"/>
</Tasks>)","config",error);
    check(bool(cat),"catalog");
    ktmcore::session::World w;
    w.character.role=ktmcore::state::Entity({{1,{std::int64_t(7)}}});
    ktmbot::contracts::SessionIdentity id{"b","qa",7,1,1};
    Observed o;o.bind(w,id);
    auto goal=main_goal(*cat,o,1,0,0);check(goal.task&&goal.task->id==27&&!goal.active,"initial goal");
    ktmcore::session::WorldEvent e;e.task=ser::Object{{1,{std::int64_t(20)}},{2,{std::int64_t(27)}}};o.observe(125,e,w,id,1);
    check(main_goal(*cat,o,1,0,0).active,"actual active");
    e.task=std::vector<std::int32_t>{20,27,-2,0,0};o.observe(139,e,w,id,2);
    goal=main_goal(*cat,o,1,0,0);check(goal.task&&goal.task->id==12&&!goal.active,"linked successor not numerical order");
    {   // A stale login entry (last DB row in storage order) must not fork the frontier.
        std::string xml="<Tasks>";
        for(int i=1;i<=5;++i)xml+="<Task ID=\""+std::to_string(i)+"\" TaskClass=\"0\" PrevTask=\""+std::to_string(i>1?i-1:-1)+
            "\" NextTask=\""+std::to_string(i<5?i+1:-1)+"\" MinLevel=\"1\" MaxLevel=\"20\" SourceNPC=\"5\" DestNPC=\"5\" TargetType=\"0\" TargetNPC=\"5\"/>";
        auto chain=Catalog::load(xml+"</Tasks>","config",error);check(bool(chain),"chain catalog");
        ktmcore::session::World v;
        v.character.role=ktmcore::state::Entity({{1,{std::int64_t(7)}},
            {26,{ser::List{ser::Value{ser::Object{{1,{std::int64_t(20)}},{2,{std::int64_t(4)}},{3,{std::int64_t(0)}}}}}}},
            {61,{ser::List{ser::Value{ser::Object{{1,{std::int64_t(0)}},{2,{std::int64_t(2)}}}}}}}});
        Observed q;q.bind(v,id);check(main_goal(*chain,q,1,0,0).active,"active task wins over history");
        ktmcore::session::WorldEvent done;done.task=std::vector<std::int32_t>{20,4,-2,0,0};q.observe(139,done,v,id,2);
        auto next=main_goal(*chain,q,1,0,0);
        check(next.task&&next.task->id==5&&!next.active,"completed task implies its predecessors: frontier stays unique");
    }
    ObservedMenu m;m.dialog.session=id;m.dialog.actor_id=9;m.dialog.template_id=5;m.dialog.choices={12};m.dialog.conversation_id=0;m.dialog.observed_at_monotonic_ms=3;m.params[12]="ACCPECT|STEP1";
    check(talk_decision(*goal.task,nullptr,&m,id,9,5).action==TalkAction::offer,"offer");
    m.params[12]="ACCPECT|STEP2";
    check(talk_decision(*goal.task,nullptr,&m,id,9,5).action==TalkAction::accept,"confirm accept");
    m.params.clear();m.dialog.choices={1,2,100};m.dialog.template_id=7;
    Active active{12,0,21};
    check(talk_decision(*goal.task,&active,&m,id,9,7).choice==2,"quiz");
    check(fixed_items(*goal.task)->at(11)==3,"aggregate awards");
    check(!reward_capacity(*goal.task,w),"unverified bag capacity");
    // Server progress may advance when the Lua dialog opens. Require a
    // single authorized confirmation AND the selected item's actual removal.
    auto n=[](std::int64_t x){return ser::Value{x};};
    auto item=[&](int db,int template_id,int slot= -1,int count=1){
        return ser::Object{{1,n(db)},{2,n(template_id)},{3,n(slot)},{7,n(0)},{9,n(count)}};
    };
    w.character.role=ktmcore::state::Entity({{1,n(7)},{5,n(3)},{12,n(6)},{16,n(100)},{25,n(60)},{7,n(0)},{41,n(0)}});
    check(w.goods.storage.replace(0,{item(91,40),item(92,40)}),"bag fixture");
    Task use;use.id=50;use.target_type=4;use.props="40";use.target_num=1;use.target_map=-1;use.target_position="-1|-1";
    ItemUseRule rule{6,40,0,-1,std::string(64,'a'),"Use"};
    Active pending{50,0,33};o.bind(w,id);w.items.insert(40);
    auto objective=plan_use(use,pending,rule,w,o.serial());check(bool(objective)&&objective->item_db==91,"use actual singleton DB row");
    check(!plan_use(use,pending,ItemUseRule{7,40,0,-1,std::string(64,'a'),"Use"},w,0),"wrong map denied");
    use.target_position="5|6";check(!plan_use(use,pending,rule,w,0),"unsupported positional target denied");use.target_position="-1|-1";
    const auto schema=ktmbot::protocol::gameplay_reference_catalog();
    ser::Object menu{{2,n(40)},{3,n(91)},{4,ser::Value{std::string("Confirm?")}},
        {5,ser::Value{ser::Object{{-1,ser::Value{std::string("Use")}},{-2,ser::Value{std::string("Cancel")}}}}},{7,ser::Value{true}}};
    auto raw=ser::encode_message(*schema,"g2_c_lua_item_dialog",menu);check(bool(raw),"wire item dialog");
    auto ev=w.receive({50030,*raw},*schema,true);o.observe(50030,ev,w,id,10);
    check(o.item_menu().has_value()&&o.item_menu()->identity.id==0&&!o.item_menu()->selectable,"actual item menu: default ID 0, selectable flag with no rewards");
    auto wrong_rule=rule;wrong_rule.choice=1;check(!confirm_use(*objective,wrong_rule,*o.item_menu(),id,w,*schema),"positive Lua wire choice denied");
    auto other=id;other.connection_generation++;
    check(!confirm_use(*objective,rule,*o.item_menu(),other,w,*schema),"stale authority denied");
    auto wrong=*o.item_menu();wrong.identity.item->db=92;
    check(!confirm_use(*objective,rule,wrong,id,w,*schema),"wrong item denied");
    wrong=*o.item_menu();wrong.serial=objective->menu_serial;
    check(!confirm_use(*objective,rule,wrong,id,w,*schema),"old dialog denied");
    auto answer=confirm_use(*objective,rule,*o.item_menu(),id,w,*schema);check(answer&&answer->command==50031,"correct item reply");
    auto decoded=ser::decode_message(*schema,"c2_g_lua_item_dialog",answer->body);
    check(decoded&&wire::number(*decoded,4)==-1,"negative wire selection roundtrip");
    wrong=*o.item_menu();wrong.selectable=true;check(!confirm_use(*objective,rule,wrong,id,w,*schema),"reward selection denied");
    pending.progress=1;check(!used(*objective,&pending,w),"progress without selection not proof");
    objective->selected=true;check(!used(*objective,&pending,w),"progress without consumption not proof");
    check(!confirm_use(*objective,rule,*o.item_menu(),id,w,*schema),"no selection replay");
    check(bool(w.goods.storage.remove(92)),"remove other item");check(!used(*objective,&pending,w),"wrong DB consumption not proof");
    check(w.goods.storage.replace(0,{item(92,40)}),"selected consumed fixture");check(used(*objective,&pending,w),"exact consumption + progress");
    Task transfer;transfer.id=51;transfer.target_type=5;transfer.props="40";transfer.target_num=1;
    transfer.reward_items="40,2#41,1";transfer.experience=5;transfer.bound_silver=10;
    std::map<int,std::int64_t> before{{40,1}};
    w.character.role=ktmcore::state::Entity({{7,n(0)},{41,n(10)}});
    check(w.goods.storage.replace(0,{item(93,40,-1,2),item(94,41)}),"net reward fixture");
    check(rewards_observed(transfer,before,w,5,0,0),"net transfer reward");
    check(!rewards_observed(transfer,before,w,4,0,0),"wrong XP denied");
    check(w.goods.storage.replace(0,{item(93,40,-1,3),item(94,41)}),"unconsumed fixture");
    check(!rewards_observed(transfer,before,w,5,0,0),"missing deduction denied");
    check(w.goods.storage.replace(0,{item(93,40,1,3)}),"equipped fixture");check(unequipped_count(w,40)==0,"equipped not available for transfer");
    // Bounded collision-aware NPC visibility probes, never fabricate an actor.
    ktmbot::gameplay::movement::Grid grid(640,640,std::vector<std::uint8_t>(32*32,1));
    std::size_t attempt=0;
    auto probe=npc_probe(grid,{300,300},{300,300},100,20,attempt,2);
    check(probe&&attempt==1&&grid.walkable(*probe),"first valid probe");
    auto second=npc_probe(grid,{300,300},*probe,100,20,attempt,2);
    check(second&&attempt==2,"second bounded probe");
    check(!npc_probe(grid,{300,300},*second,100,20,attempt,2),"no unbounded probe replay");
    {   // TargetMapCode groups: AutoPath.xml ids, never "any negative means anywhere".
        const auto groups=MapGroups::parse("-1 5 3 8 2 6 4 1 7\n-4 30 31 32 33 34 35 36 37\n-6 38 39 40 41 42 43 44 45\n");
        check(bool(groups),"map groups");
        check(groups->admits(0,6)&&groups->admits(35,35)&&!groups->admits(35,43),"unnamed and exact map");
        check(groups->admits(-4,35)&&!groups->admits(-4,43)&&groups->admits(-6,43)&&!groups->admits(-6,35),"field rings differ");
        check(groups->admits(-1,6)&&!groups->admits(-1,35)&&!groups->admits(-9,35)&&!groups->admits(0,0),"unknown group admits nothing");
        for(auto bad:{"","6 1\n","-4\n","-4 35 35\n","-4 35\n-4 36\n","-4 35 x\n","-4 0\n","\n"})
            check(!MapGroups::parse(bad),"invalid group table denied");
        const HuntPlace places[]={{35,2204,0},{43,2204,0},{43,2204,0},{42,2204,20},{43,2203,0}};
        Task kill;kill.id=137;kill.category=0;kill.target_type=1;kill.target_npc=2204;kill.target_num=15;kill.target_map=-6;
        check(hunt_maps(kill,*groups,places,10)==std::vector<int>{43},"137 hunts on the -6 ring, not on 35");
        check(hunt_maps(kill,*groups,places,20)==(std::vector<int>{43,42}),"level-gated place");
        kill.target_map=0;check(hunt_maps(kill,*groups,places,10)==(std::vector<int>{35,43}),"unnamed map: any reviewed place");
        kill.target_type=0;check(hunt_maps(kill,*groups,places,10).empty(),"talk quest is no hunt");
    }
    const std::string sha(64,'a');
    const auto num=[](std::int64_t x){return ser::Value{x};};
    const auto text=[](const char* s){return ser::Value{std::string(s)};};
    const auto good=[&](int db,int id,int count=1,int slot=-1){
        return ser::Object{{1,num(db)},{2,num(id)},{3,num(slot)},{7,num(0)},{9,num(count)}};
    };
    {   // Crafting (10), quest 144: 1x2384 -> 1x2385 with recipe 1286 of life skill 1.
        const auto rules=parse_craft_rules("2385 1286 1 1 1 0 2384 1 1500 "+sha+"\n3787 1291 6 0 1 0 2385 1 3000 "+sha+"\n");
        check(rules&&rules->size()==2&&rules->at(3787).recipe==1291,"craft rules");
        for(const std::string& bad:std::vector<std::string>{"","2385 1286 1 1 1 0 2385 1 1500 "+sha,"2385 1286 1 2 1 0 2384 1 1500 "+sha,
                      "2385 1286 1 1 1 0 2384 1 1500 zz","2385 1286 1 1 1 0 2384 1 1500 "+sha+" x"})
            check(!parse_craft_rules(bad),"invalid craft rule denied");
        const auto& rule=rules->at(2385);
        Task t;t.id=144;t.category=0;t.target_type=10;t.props="2385";t.target_num=1;t.target_npc=6589;t.experience=5000;
        Active a{144,0,70};
        ktmcore::session::World v;
        const auto role=[&](int level,int bag,int points=0){
            v.character.role=ktmcore::state::Entity({{1,num(7)},{5,num(14)},{7,num(0)},{12,num(6)},{16,num(100)},{22,num(points)},{25,num(bag)},{41,num(0)},
                {56,ser::Value{ser::Object{{1,ser::Value{ser::Object{{1,num(1)},{2,num(level)},{3,num(0)}}}}}}}});
        };
        role(1,60);check(v.goods.storage.replace(0,{good(1,2384)}),"material");
        auto plan=plan_craft(t,a,rule,v);
        check(plan.objective&&plan.objective->material_before==1&&plan.objective->item_before==0,"craft planned");
        const auto action=plan.objective->action();
        check(action.kind==ktmcore::session::PlayAction::Kind::craft&&action.id==1286&&action.profession==1,"core craft action");
        role(0,60);check(!plan_craft(t,a,rule,v).objective,"unlearned life skill denied");
        role(1,1);check(!plan_craft(t,a,rule,v).objective,"full bag denied");
        role(1,60);auto costly=rule;costly.cost=5;check(!plan_craft(t,a,costly,v).objective,"missing points denied");
        role(1,60,5);check(bool(plan_craft(t,a,costly,v).objective),"gather points pay a Gene 1 recipe");
        check(!plan_craft(t,a,rules->at(3787),v).objective,"recipe of another item denied");
        check(!plan_craft(t,Active{144,1,70},rule,v).objective,"finished objective is not crafted again");
        check(v.goods.storage.replace(0,{good(1,2384,1,3)}),"worn");check(!plan_craft(t,a,rule,v).objective,"worn material denied");
        CraftReceipt none,ok,no,late;
        ok.observe(50058,"");check(!ok.finished(),"begin is not finish");ok.observe(50059,"1286:1:0");check(ok.finished(),"finish");
        check(v.goods.storage.replace(0,{good(1,2384)}),"unchanged");
        no.observe(50059,"-1");check(no.rejected(*plan.objective,v)&&!no.ambiguous(*plan.objective,v),"clean refusal");
        late.observe(50058,"");late.observe(50059,"-1");check(late.ambiguous(*plan.objective,v),"refusal after begin is ambiguous");
        check(!none.finished()&&!none.rejected(*plan.objective,v),"silence is not a receipt");
        const Active done{144,1,70};
        check(!crafted(*plan.objective,&done,v),"progress without the product denied");
        check(v.goods.storage.replace(0,{good(2,2385)}),"product");
        check(no.ambiguous(*plan.objective,v),"refusal with a changed bag is ambiguous");
        check(crafted(*plan.objective,&done,v)&&!crafted(*plan.objective,&a,v),"exact product and progress");
        const Active other{144,1,71};check(!crafted(*plan.objective,&other,v),"other task row denied");
        check(v.goods.storage.replace(0,{good(1,2384),good(2,2385)}),"both");check(!crafted(*plan.objective,&done,v),"unspent material denied");
        // The product is kept: the next quest needs it as material.
        check(rewards_observed(t,{{2384,1},{2385,1}},v,5000,0,0),"crafted item stays after turn-in");
        check(supported_main_target(10)&&supported_main_target(9)&&!supported_main_target(7)&&!supported_main_target(11),"supported kinds");
        ObservedMenu menu;menu.dialog=ktmbot::gameplay::npc::Dialog{id,1,9,6777,{},false,0,1};
        check(talk_decision(t,&a,&menu,id,9,6777).action==TalkAction::blocked,"unfinished craft never loops on dialog");
        menu.dialog.choices={144};menu.params[144]="END|STEP1";
        check(talk_decision(t,&done,&menu,id,9,6777).action==TalkAction::turnin,"crafted quest turns in");
    }
    {   // JoinFaction (9), quest 136 with the reviewed Thien Vuong route.
        const std::string row="2 -1 5 6 3501 -22 \"Go TV\" 22 4114 3372 3506 -1 \"Join\" 2532 -102 \"Villages\" -6 \"Thach Co \" 6 5880 861 "+sha;
        const auto rule=FactionRule::parse(row+" 336 3 10061 1 10051 1\n");
        check(rule&&rule->gifts.size()==3&&rule->village.label=="Thach Co ","faction rule");
        check(!FactionRule::parse(row),"gifts required");
        check(!FactionRule::parse(row+" 336 3 336 1"),"duplicate gift denied");
        check(!FactionRule::parse(row+" 336 3 10061 1 10051"),"truncated gift denied");
        check(!FactionRule::parse(row+" 336 4 10061 1 10051 1"),"fewer slots than gifts denied");
        Task t;t.id=136;t.category=0;t.target_type=9;t.target_num=1;t.target_npc=-1;
        Active a{136,0,80};ktmcore::session::World v;
        const auto role=[&](int faction,int map,int sex=0,int bag=60){
            v.character.role=ktmcore::state::Entity({{1,num(7)},{3,num(sex)},{4,num(faction)},{5,num(11)},{12,num(map)},{13,num(4114)},{14,num(3372)},{16,num(100)},{25,num(bag)}});
        };
        check(v.goods.storage.replace(0,{good(1,781)}),"bag");
        const auto menu=[&](int npc,std::int64_t choice,const char* label){
            ObservedMenu m;m.dialog=ktmbot::gameplay::npc::Dialog{id,1,9,npc,{choice},false,0,1};m.labels[choice]=label;return m;
        };
        const auto step=[&](const Active* x,const ObservedMenu* m){return faction_step(t,x,*rule,v,m,id);};
        role(0,6);
        check(step(nullptr,nullptr).step==FactionStep::blocked,"never join before accepting");
        auto d=step(&a,nullptr);check(d.step==FactionStep::open&&d.npc==3501,"open the envoy");
        auto envoy=menu(3501,-22,"Go TV");d=step(&a,&envoy);check(d.step==FactionStep::travel&&d.choice==-22,"travel by envoy");
        auto renamed=menu(3501,-22,"Go elsewhere");check(step(&a,&renamed).step==FactionStep::open,"label must match");
        auto old=envoy;old.dialog.session.connection_generation++;check(step(&a,&old).step==FactionStep::open,"stale menu ignored");
        role(0,35);check(step(&a,nullptr).step==FactionStep::go_home,"walk to the envoy's village first");
        role(0,6,0,5);check(step(&a,nullptr).step==FactionStep::blocked,"five free slots required");
        role(0,6,0,6);check(step(&a,nullptr).step==FactionStep::open,"exactly five free slots");
        auto female=*rule;female.sex_limit=1;role(0,6);check(faction_step(t,&a,female,v,nullptr,id).step==FactionStep::blocked,"sex limit");
        role(0,22);check(arrived(rule->entry,v)&&!arrived(rule->back,v),"exact faction map entry");
        d=step(&a,nullptr);check(d.step==FactionStep::open&&d.npc==3506,"open the grandmaster");
        auto master=menu(3506,-1,"Join");check(step(&a,&master).step==FactionStep::join,"join");
        const auto before=*item_totals(v);
        role(2,22);check(step(&a,nullptr).step==FactionStep::reload,"joined without progress: server recounts at login");
        role(3,22);check(step(&a,nullptr).step==FactionStep::blocked,"other faction");
        role(2,22);const Active done{136,1,80};
        check(!joined(*rule,a,before,&done,v),"gifts must be observed");
        check(v.goods.storage.replace(0,{good(1,781),good(2,10061),good(3,10051),good(4,336),good(5,336),good(6,336)}),"gifts");
        check(joined(*rule,a,before,&done,v)&&!joined(*rule,a,before,&a,v),"faction, progress and gifts");
        d=step(&done,nullptr);check(d.step==FactionStep::open&&d.npc==2532,"open the porter");
        auto first=menu(2532,-102,"Villages");check(step(&done,&first).choice==-102,"village list");
        auto second=menu(2532,-6,"Thach Co ");d=step(&done,&second);check(d.step==FactionStep::back&&d.choice==-6,"home village");
        role(2,6);check(step(&done,nullptr).step==FactionStep::done,"home: turn in");
        ser::Object forced{{1,num(7)},{2,num(-1)},{3,num(22)},{4,num(4114)},{5,num(3372)},{8,num(0)}};
        check(expected_exit(rule->entry,forced,7)&&!expected_exit(rule->back,forced,7)&&!expected_exit(rule->entry,forced,8),"only the asked exit");
    }
    std::cout<<"b2-mainline=PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
