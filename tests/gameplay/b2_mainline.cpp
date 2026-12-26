#include "../../src/gameplay/quest/item_objective.hpp"
#include "../../src/gameplay/quest/npc_approach.hpp"
#include "../../src/gameplay/movement/grid.hpp"
#include "../../src/session/gameplay_catalog.hpp"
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
    {   // KiemTheMobile#284, ktt521c663 nhiệm vụ 286: 92 món trong túi, 10 món đang mặc, túi 100 ô, thưởng 186,1. Server đếm món không
        // mặc (KTGlobal.IsHaveSpace), nên còn 8 ô. Mỗi món thưởng một ô, đúng bằng số ô trống thì vẫn nhận.
        auto bag=[&](int carried,int worn){
            std::vector<ser::Object> rows;
            for(int i=0;i<carried;++i)rows.push_back(item(1000+i,40));
            for(int i=0;i<worn;++i)rows.push_back(item(2000+i,41,i));   // vị trí mặc bắt đầu từ 0
            check(w.goods.storage.replace(0,std::move(rows)),"bag fixture");
        };
        Task award;award.id=286;award.reward_items="186,1";
        w.character.role.set(25,std::int64_t(100));
        bag(92,10);check(reward_capacity(award,w)&&free_slots(w)==8,"worn equipment takes no bag slot");
        bag(99,10);check(reward_capacity(award,w),"one award, exactly one free slot");
        bag(100,10);check(!reward_capacity(award,w),"full bag");
        award.reward_items="186,1#187,5#188,1";
        bag(97,10);check(reward_capacity(award,w),"three awards, exactly three free slots");
        bag(98,10);check(!reward_capacity(award,w),"three awards, two free slots; stack counts do not matter");
        award.reward_items="40,1";
        bag(100,10);check(!reward_capacity(award,w),"server never counts stacking into an existing row");
        award.reward_items.clear();check(reward_capacity(award,w),"no item award needs no slot");
        w.character.role.set(25,std::int64_t(60));check(w.goods.storage.replace(0,{item(91,40),item(92,40)}),"bag fixture");
    }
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
    std::cout<<"b2-mainline=PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
