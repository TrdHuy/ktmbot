#include "../../src/gameplay/loot/planner.hpp"
#include "../../src/session/gameplay_catalog.hpp"
#include <iostream>
#include <stdexcept>
using I=std::int64_t;
namespace l=ktmbot::gameplay::loot;
namespace c=ktmbot::contracts;
namespace s=ktmcore::serialization;
static unsigned checks=0;
static void check(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
int main(){
    const std::string config="limit 600 3000 700 4\nfilter 0 0 1 -1 1\nitem 501 0 10 "+std::string(64,'a')+"\nmap 35 501\n";
    auto policy=l::LootPolicy::parse(config);check(bool(policy),"explicit source-derived policy");
    for(const std::string tail:{"unknown 1\n","limit 600 3000 700 4\n","filter 0 0 1 -1 1\n","map 35 501\n","map 6 999\n"})
        check(!l::LootPolicy::parse(config+tail),"unknown, duplicate or unreviewed policy row rejected");
    for(const std::string limit:{"limit 0 3000 700 4","limit 600 0 700 4","limit 600 3000 499 4","limit 600 3000 700 0"}){
        auto text=config; text.replace(0,text.find('\n'),limit);check(!l::LootPolicy::parse(text),"explicit source/policy bounds");
    }
    ktmcore::session::World world;
    world.bind({{1,{I(17)}},{5,{I(5)}},{12,{I(35)}},{13,{I(10)}},{14,{I(10)}},{16,{I(100)}},{25,{I(100)}}});world.items.insert(501);
    auto schema=ktmbot::protocol::gameplay_reference_catalog();
    const c::SessionIdentity authority{"bot","world",17,2,3};
    const c::CoreStateView view{authority,&world,1000,false};
    c::WorkerBudget budget{authority,1,0,4096,1,true,true,true};
    auto raw=s::encode_message(*schema,"new_goods_pack_data",{{1,{I(17)}},{2,{I(301)}},{3,{I(510)}},{4,{I(10)}},
        {5,{I(501)}},{6,{I(1000)}},{7,{I(-1)}},{9,{I(1)}},{10,{I(0)}},{11,{I(0)}}});
    check(bool(raw),"real source packet encodes");world.receive({147,*raw},*schema,true);
    check(world.population.packs.live.empty()&&world.population.packs.pending.size()==1,"147 enters core pending");
    world.population.advance_objects(5);check(world.population.packs.live.empty(),"ordinary advance_objects is not drop advancement");
    world.population.packs.advance(5,1000,0);check(world.population.packs.live.contains(301),"explicit core drop advance");
    const ktmcore::gameplay::BagCatalog catalog{{501,{"fixture","",false}}};
    auto plan=[&](ktmcore::gameplay::Drop drop){ktmcore::gameplay::Pickup picker;
        return l::plan_pickup(view,budget,picker,std::span(&drop,1),catalog,{},policy->selection,true,true,1100,3000,"loot-1");};
    check(!plan({301,501,{10,10},0}).command,"caller-near position cannot override actual far pack");
    auto far=plan({301,501,{510,10},0});check(far.approach&&!far.command,"actual far pack asks for ordinary movement");
    world.character.role.set(13,I(500));
    auto near=plan({301,501,{510,10},0});check(near.command&&near.command->action.db==301&&near.command->action.id==501,"near actual pack builds core take action");
    auto& row=world.population.packs.live.at(301)->fields;
    auto set=[&](int tag,s::Value value){for(auto& field:row)if(field.first==tag){field.second=std::move(value);return;}};
    set(1,{I(99)});check(!plan({301,501,{510,10},0}).command,"another owner's pack unsupported");set(1,{I(17)});
    set(9,{I(50)});check(bool(plan({301,501,{510,10},0}).command),"multi-item pack is taken whole (KiemTheMobile#483)");
    set(9,{I(0)});check(!plan({301,501,{510,10},0}).command,"empty pack unsupported");set(9,{I(1)});
    set(11,{I(1)});check(!plan({301,501,{510,10},0}).command,"enhanced pack unsupported");set(11,{I(0)});
    set(3,{std::string("510")});check(!plan({301,501,{510,10},0}).command,"wrong typed coordinate rejected");set(3,{I(510)});
    check(!plan({301,501,{510,10},1}).command,"caller stars cannot override source stars");
    budget.worker_owns_lease=false;check(!plan({301,501,{510,10},0}).command,"lease gate enforced");
    std::cout<<"B1 loot source planner PASS checks="<<checks<<"\n";
}
