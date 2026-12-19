#include "../../src/gameplay/quest/mainline.hpp"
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
    ObservedMenu m;m.dialog.session=id;m.dialog.actor_id=9;m.dialog.template_id=5;m.dialog.choices={12};m.dialog.conversation_id=0;m.dialog.observed_at_monotonic_ms=3;m.params[12]="ACCPECT|STEP1";
    check(talk_decision(*goal.task,nullptr,&m,id,9,5).action==TalkAction::offer,"offer");
    m.params[12]="ACCPECT|STEP2";
    check(talk_decision(*goal.task,nullptr,&m,id,9,5).action==TalkAction::accept,"confirm accept");
    m.params.clear();m.dialog.choices={1,2,100};m.dialog.template_id=7;
    Active active{12,0,21};
    check(talk_decision(*goal.task,&active,&m,id,9,7).choice==2,"quiz");
    check(fixed_items(*goal.task)->at(11)==3,"aggregate awards");
    check(!reward_capacity(*goal.task,w),"unverified bag capacity");
    std::cout<<"b2-mainline=PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
