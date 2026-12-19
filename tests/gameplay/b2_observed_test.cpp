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
    std::cout<<"b2-observed=PASS\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
