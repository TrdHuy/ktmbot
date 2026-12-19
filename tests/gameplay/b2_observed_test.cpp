#include "../../src/gameplay/quest/observed.hpp"
#include <iostream>
#include <stdexcept>
using namespace ktmbot::gameplay::quest;
namespace ser=ktmcore::serialization;
void check(bool value,const char* name){if(!value)throw std::runtime_error(name);}
int main(){try{
    ktmcore::session::World world;
    world.character.role=ktmcore::state::Entity({{1,{std::int64_t(12)}}});
    ktmbot::contracts::SessionIdentity id{"bot","qa",12,1,2};
    Observed observed;observed.bind(world,id);
    check(observed.valid_for(id),"bind");
    ktmcore::session::WorldEvent event;
    event.task=ser::Object{{1,{std::int64_t(33)}},{2,{std::int64_t(100)}}};
    observed.observe(125,event,world,id,1);
    check(observed.active(100)&&observed.active(100)->db_id==33,"server accepted");
    event.task=std::vector<std::int32_t>{99,100,-2,0,0};
    observed.observe(139,event,world,id,2);
    check(!observed.completed(100),"wrong db cannot complete");
    event.task=std::vector<std::int32_t>{33,100,1,0,0};
    observed.observe(139,event,world,id,3);
    check(observed.active(100)->progress==1,"progress");
    event.task=std::vector<std::int32_t>{33,100,-2,0,0};
    auto stale=id;stale.connection_generation=1;
    observed.observe(139,event,world,stale,4);
    check(!observed.completed(100),"old connection rejected");
    observed.observe(139,event,world,id,5);
    check(observed.completed(100)&&!observed.active(100),"server completion");
    world.population.residents[7]=std::make_shared<ktmcore::state::Entity>(ser::Object{{1,{std::int64_t(7)}},{2,{std::int64_t(6786)}}});
    event={};
    event.dialog_row=ser::Object{{2,{std::int64_t(7)}},{4,{ser::Object{{100,{std::string("quest")}}}}}};
    observed.observe(50005,event,world,id,6);
    check(observed.menu()&&observed.menu()->dialog.conversation_id==0,"dialog zero valid");
    check(ktmbot::gameplay::npc::select(observed.menu()->dialog,id,6786,7,100).kind==ktmbot::gameplay::npc::Selection::Kind::choice,"live selection");
    observed.observe(50033,{},world,id,7);
    check(!observed.menu(),"closed dialog invalidated");
    world.population.residents[0]=std::make_shared<ktmcore::state::Entity>(ser::Object{{2,{std::int64_t(6777)}}});
    event={};event.dialog_row=ser::Object{{4,{ser::Object{{105,{std::string("quest")}}}}}};
    observed.observe(50005,event,world,id,8);
    check(observed.menu()&&observed.menu()->dialog.actor_id==0&&observed.menu()->dialog.template_id==6777,"omitted protobuf NPC ID zero");
    check(ktmbot::gameplay::npc::select(observed.menu()->dialog,id,6777,0,105).kind==ktmbot::gameplay::npc::Selection::Kind::choice,"NPC zero selectable");
    check(ktmbot::gameplay::npc::select(observed.menu()->dialog,id,6777,-1,105).kind==ktmbot::gameplay::npc::Selection::Kind::none,"negative actor denied");
    observed.observe(50033,{},world,id,9);
    namespace c=ktmbot::contracts;
    using I=std::int64_t;
    const TurnInBaseline before{100,1,0,500};
    const c::ProtocolRequest pending{id,"qa.quest.complete","i-100",10,true};
    c::CoreStateView view{id,&world,8,false};
    check(!reconciled_fixed_xp_turn_in(before,pending,view,observed),"same connection not recovery");
    auto next=id;++next.connection_generation;
    view.session=next;
    auto load_role=[&](I xp,bool persisted,bool still_active){
        ser::Object role{{1,{I(12)}},{5,{I(1)}},{9,{xp}}};
        if(persisted)role.push_back({61,{ser::List{{ser::Object{{2,{I(100)}}}}}}});
        if(still_active)role.push_back({26,{ser::List{{ser::Object{{1,{I(33)}},{2,{I(100)}}}}}}});
        world.character.role=ktmcore::state::Entity(std::move(role));
        observed.bind(world,next);
    };
    load_role(500,false,true);
    event.task=std::vector<std::int32_t>{33,100,-2,0,0};
    observed.observe(139,event,world,next,9);
    check(!reconciled_fixed_xp_turn_in(before,pending,view,observed),"live completion is not persistence proof");
    load_role(500,true,true);
    check(!reconciled_fixed_xp_turn_in(before,pending,view,observed),"conflicting task state fails closed");
    load_role(0,true,false);
    check(!reconciled_fixed_xp_turn_in(before,pending,view,observed),"missing reward fails closed");
    load_role(1000,true,false);
    check(!reconciled_fixed_xp_turn_in(before,pending,view,observed),"duplicate reward fails closed");
    load_role(500,true,false);
    check(reconciled_fixed_xp_turn_in(before,pending,view,observed),"new role load proves one turn-in");
    view.resync_required=true;
    check(!reconciled_fixed_xp_turn_in(before,pending,view,observed),"stale map state cannot commit");
    view.resync_required=false;
    view.session.world_id="other";
    check(!reconciled_fixed_xp_turn_in(before,pending,view,observed),"wrong world cannot commit");
    std::cout<<"b2-observed=PASS\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
