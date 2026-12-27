#include "../../src/gameplay/movement/planner.hpp"
#include "../../src/gameplay/movement/map_route.hpp"
#include "../../src/gameplay/combat/planner.hpp"
#include "../../src/gameplay/combat/quest_hunt.hpp"
#include "../../src/gameplay/loot/planner.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <stdexcept>
#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (0)
#include <memory>
#include <vector>

using namespace ktmbot;
using namespace ktmbot::gameplay;
using namespace ktmcore;

int main() {
    session::World world;
    world.bind({{1,{std::int64_t{17}}},{5,{std::int64_t{1}}},
                {12,{std::int64_t{1}}},{13,{std::int64_t{10}}},{14,{std::int64_t{10}}},
                {16,{std::int64_t{100}}},{18,{std::int64_t{50}}},{25,{std::int64_t{100}}}});
    const contracts::SessionIdentity authority{"bot-1","world",17,2,3};
    const contracts::CoreStateView view{authority,&world,100,false};
    contracts::WorkerBudget worker{authority,3,0,2048,10,true,true,true};
    const auto schema = serialization::build_schema({
        {"sprite_move_data","int int int int int text",{{6,{std::string{}}}}},
        {"scmap_change","int int int int int int int uint",{}},
        {"c2_g_use_skill","int int int int int",{}},
        {"g2_c_use_skill_result","int int int",{}},
        {"skill_result","int int int int int",{}}
    });
    CHECK(schema);

    movement::Terrain terrain;
    terrain.navigation.walkable = [](ktmcore::gameplay::Position p) { return p.x >= 0 && p.y >= 0; };
    terrain.navigation.journey = [](ktmcore::gameplay::Position from, ktmcore::gameplay::Position to,
                                    ktmcore::gameplay::Position) {
        return ktmcore::gameplay::Journey{from,to,std::vector{from,ktmcore::gameplay::Position{from.x,to.y},to}};
    };
    terrain.segment_clear = [](ktmcore::gameplay::Position, ktmcore::gameplay::Position) { return true; };
    auto move = movement::plan_move(view,worker,terrain,{30,20},{8,1,2},*schema,110,2000,"move-1");
    CHECK(move.command && move.command->request.has_side_effect);
    CHECK(move.command->route_distance==30);
    CHECK(movement::route_wait_ms(30,10,120000)==2500);
    CHECK(movement::route_wait_ms(4000,10,120000)>20000);
    CHECK(!movement::route_wait_ms(4000,10,20000));
    CHECK(!movement::route_wait_ms(4000,0,120000));
    CHECK(!movement::route_wait_ms(-1,10,120000));
    // Đường dài hơn một lần đi: cắt chặng trên chính đường đã kiểm, chặng vừa thời gian cho phép.
    {
        const double reach=movement::route_reach(10,60000);
        CHECK(reach>0&&movement::route_wait_ms(reach,10,60000).has_value());
        const std::vector<ktmcore::gameplay::Position> path{{0,0},{1000,0},{1000,5000}};
        const auto leg=movement::route_leg(path,reach);
        CHECK(!movement::route_wait_ms(6000,10,60000));   // cả đường không vừa một lần đi
        CHECK(leg&&leg->x==1000&&leg->y>0&&leg->y<5000);
        CHECK(movement::route_wait_ms(1000+leg->y,10,60000).has_value());
        CHECK(!movement::route_leg(path,0)&&!movement::route_leg({{0,0}},reach));
        CHECK(!movement::route_leg(path,1e9));   // cả đường đã vừa thì không cắt
    }
    CHECK(move.command && move.command->packet.command == 107 &&
           move.command->source_map == 1 && !move.result.succeeded_for(authority));
    terrain.segment_clear = [](ktmcore::gameplay::Position,ktmcore::gameplay::Position) { return false; };
    CHECK(!movement::plan_move(view,worker,terrain,{30,20},{8,1,2},*schema,110,2000,
                                "blocked").command);
    terrain.segment_clear = [](ktmcore::gameplay::Position,ktmcore::gameplay::Position) { return true; };
    worker.worker_owns_lease = false;
    CHECK(!movement::plan_move(view,worker,terrain,{30,20},{8,1,2},*schema,110,2000,
                                "fenced").command);
    worker.worker_owns_lease = true;
    const contracts::CoreStateView stale{authority,&world,100,true};
    CHECK(!movement::plan_move(stale,worker,terrain,{30,20},{8,1,2},*schema,110,2000,
                                "resync").command);

    ktmcore::gameplay::Portal gate{2,"gate",{10,10},2,0,{4,5},4};
    auto p = movement::plan_portal(view,worker,gate,1,*schema,7,110,2000,"gate-1");
    CHECK(p.command && p.command->packet.command == 123 && !p.approach);
    auto request=p.command->request;
    session::World destination;
    destination.bind({{1,{std::int64_t{17}}},{5,{std::int64_t{1}}},
                      {12,{std::int64_t{2}}},{13,{std::int64_t{4}}},{14,{std::int64_t{5}}}});
    auto newer=authority; ++newer.connection_generation;
    contracts::CoreStateView reload{newer,&destination,200,false};
    CHECK(movement::reconciled_portal_entry(request,reload,1,gate));
    auto wrong=reload; wrong.session=authority;
    CHECK(!movement::reconciled_portal_entry(request,wrong,1,gate));
    wrong=reload; ++wrong.session.lease_epoch;
    CHECK(!movement::reconciled_portal_entry(request,wrong,1,gate));
    wrong=reload; wrong.session.world_id="another";
    CHECK(!movement::reconciled_portal_entry(request,wrong,1,gate));
    wrong=reload; wrong.resync_required=true;
    CHECK(!movement::reconciled_portal_entry(request,wrong,1,gate));
    CHECK(!movement::reconciled_portal_entry(request,reload,2,gate));
    destination.character.role.set(13,5);
    CHECK(!movement::reconciled_portal_entry(request,reload,1,gate));
    destination.bind({{1,{std::int64_t{17}}},{5,{std::int64_t{1}}},
                      {12,{std::int64_t{2}}},{14,{std::int64_t{5}}}});
    auto zero_x=gate;zero_x.exit.x=0;
    CHECK(!movement::reconciled_portal_entry(request,reload,1,zero_x));
    movement::PortalEvidence proof;
    proof.begin(std::move(*p.command));
    proof.server_reply(authority,7,true,false);
    CHECK(!proof.result(authority).succeeded_for(authority));
    proof.server_entered(authority,false,2);
    CHECK(!proof.result(authority).succeeded_for(authority));
    proof.server_entered(authority,true,2);
    CHECK(proof.result(authority).succeeded_for(authority));
    proof.clear_completed();
    gate.id = -1;
    CHECK(!movement::plan_portal(view,worker,gate,1,*schema,8,110,2000,"forced").command);
    gate.id = 2;
    gate.position={100,100};
    CHECK(movement::plan_portal(view,worker,gate,1,*schema,9,110,2000,"approach").approach);

    const movement::MapGate direct{1,5,{3,"g",{100,100},4,0,{4,5},100},{100,100}};
    const movement::MapGate via{1,0,{4,"g",{20,20},2,0,{4,5},100},{20,20}};
    const movement::MapGate onward{2,0,{5,"g",{10,10},4,0,{4,5},100},{10,10}};
    const std::vector<movement::MapGate> gates{direct,via,onward};
    const std::vector<ktmcore::gameplay::MapId> goals{4};
    CHECK(movement::next_map_gate(gates,1,1,goals,{10,10})->gate.id==4);
    CHECK(movement::next_map_gate(gates,1,5,goals,{10,10})->gate.id==3);
    CHECK(!movement::next_map_gate(gates,4,5,goals,{10,10}));
    CHECK(!movement::next_map_gate(gates,9,5,goals,{10,10}));
    // Tránh map đi xuyên qua khi còn đường khác; không còn thì đi đường ít chặng nhất và đánh dấu unsafe.
    // Map đích không bao giờ bị tránh.
    {
        const auto shortest=movement::choose_map_route(gates,1,5,goals,{10,10});
        CHECK(shortest.gate->gate.id==3&&!shortest.unsafe&&shortest.path==(std::vector<ktmcore::gameplay::MapId>{1,4}));
        const auto around=movement::choose_map_route(gates,1,1,goals,{10,10},{3});
        CHECK(around.gate->gate.id==4&&!around.unsafe&&around.path==(std::vector<ktmcore::gameplay::MapId>{1,2,4}));
        const auto forced=movement::choose_map_route(gates,1,1,goals,{10,10},{2});
        CHECK(forced.gate->gate.id==4&&forced.unsafe);
        const auto goal=movement::choose_map_route(gates,1,5,goals,{10,10},{4});
        CHECK(goal.gate->gate.id==3&&!goal.unsafe);
        const auto detour=movement::choose_map_route(gates,1,5,goals,{10,10},{2});
        CHECK(detour.gate->gate.id==3&&!detour.unsafe);
    }

    // The server-derived drop is represented in ktmcore's scene before
    // the independent B1 loot planner can propose a side-effect.
    world.population.packs.pending.push_back(std::make_shared<state::Entity>(
        serialization::Object{{1,{std::int64_t{17}}},{2,{std::int64_t{301}}},
          {3,{std::int64_t{10}}},{4,{std::int64_t{10}}},{5,{std::int64_t{405}}},
          {6,{std::int64_t{1000}}},{7,{std::int64_t{-1}}},{9,{std::int64_t{1}}},
          {10,{std::int64_t{0}}},{11,{std::int64_t{0}}}}));
    world.population.packs.advance(5,1000,0);
    ktmcore::gameplay::Pickup picker;
    std::vector drops{ktmcore::gameplay::Drop{301,405,{10,10},0}};
    ktmcore::gameplay::PickupRules rules{true,80,false,0,false,0,true};
    const ktmcore::gameplay::BagCatalog loot_catalog{{405,{"fixture","",false}}};
    auto loot = loot::plan_pickup(view,worker,picker,drops,loot_catalog, {},rules,true,true,
                                  1100,2000,"loot-1");
    CHECK(loot.command && loot.command->action.kind==session::PlayAction::Kind::take);
    CHECK(loot.command->action.db==301 && loot.command->action.id==405);

    // No ability metadata, no cast. Do not invent a newbie skill or target.
    ktmcore::gameplay::Spells book;
    std::vector<ktmcore::gameplay::Learned> learned;
    ktmcore::gameplay::CombatSkills skills{book,{},learned,true,{100,50,0},1100};
    std::vector monsters{ktmcore::gameplay::Monster{42,{12,10},100,1,1,0}};
    ktmcore::gameplay::Population field{monsters,{},{10,10},0,0,false,{}};
    auto cast = combat::plan_cast(view,worker,field,skills,1,100,true,*schema,1100,
                                   2000,"cast-1");
    CHECK(!cast.command && !cast.approach);
    // Projection must come from the active world, not a configured spawn/ID.
    session::World hunt;
    hunt.bind({{1,{std::int64_t{17}}},{5,{std::int64_t{5}}},{12,{std::int64_t{35}}},
               {13,{std::int64_t{10}}},{14,{std::int64_t{10}}},{16,{std::int64_t{100}}},
               {18,{std::int64_t{50}}},{28,{serialization::List{{serialization::Object{
                 {2,{std::int64_t{1}}},{3,{std::int64_t{1}}},{4,{std::int64_t{0}}},{5,{std::int64_t{0}}}}}}}}});
    const contracts::CoreStateView hv{authority,&hunt,110,false};
    const combat::BasicAttackRule rule{35,1,2201,140,0};
    auto monster_record=[](std::int64_t id,std::int64_t code){return std::make_shared<state::Entity>(serialization::Object{
       {1,{id}},{6,{std::int64_t{60}}},{7,{std::int64_t{60}}},{9,{std::int64_t{134}}},
       {11,{code}},{12,{std::int64_t{65535}}},{17,{std::int64_t{0}}}});};
    hunt.population.monsters.emplace(101,monster_record(101,2202));
    auto empty=combat::observed_hunt(rule,hv);CHECK(empty&&empty->monsters.empty());
    hunt.population.monsters.emplace(102,monster_record(102,2201));
    auto seen=combat::observed_hunt(rule,hv);CHECK(seen&&seen->monsters.size()==1&&seen->monsters[0].id==102);
    ktmcore::gameplay::CombatSkills attack{seen->book,{},seen->learned,true,{100,50,0},1000};
    ktmcore::gameplay::Population field2{seen->monsters,{},{10,10},0,0,false,{}};
    auto actual=combat::plan_cast(hv,worker,field2,attack,1,300,true,*schema,110,2000,"hunt-cast");
    CHECK(actual.command&&actual.command->target==102);
    combat::HuntReceipt receipt;receipt.begin(*actual.command);
    session::WorldEvent ack;ack.combat.cast=serialization::Object{{1,{std::int64_t{19}}}};
    receipt.observe(45009,ack,authority,120);CHECK(!receipt.confirmed(120));
    session::WorldEvent damage;damage.combat.hits.push_back({{18,102,4,20,114},false,false,true,60,60});
    receipt.observe(45014,damage,authority,120);CHECK(!receipt.confirmed(120));
    damage.combat.hits[0].hit.source=17;
    receipt.observe(45014,damage,newer,120);CHECK(!receipt.confirmed(120));
    receipt.observe(45014,damage,authority,120);CHECK(receipt.confirmed(120));
    // A stale client HP snapshot is not the authority for a server hit.
    receipt.begin(*actual.command);
    receipt.observe(45009,ack,authority,120);
    damage.combat.hits[0].hit={17,102,4,5,140}; // regen before impact
    receipt.observe(45014,damage,authority,120);CHECK(receipt.confirmed(120));
    receipt.begin(*actual.command);receipt.observe(45009,ack,authority,120);
    damage.combat.hits[0].hit={17,102,1,0,150};
    receipt.observe(45014,damage,authority,120);CHECK(receipt.confirmed(120));
    receipt.begin(*actual.command);
    session::WorldEvent denied;denied.combat.cast=serialization::Object{{1,{std::int64_t{2}}}};
    receipt.observe(45009,denied,newer,120);CHECK(!receipt.denial(120));
    receipt.observe(45009,denied,authority,120);CHECK(receipt.denial(120)==2&&!receipt.confirmed(120));
    receipt.observe(45014,damage,authority,120);CHECK(!receipt.ambiguous()&&receipt.denial(120)==2&&!receipt.confirmed(120)); // #271: đòn bị từ chối không gây gì, kết quả đó của đòn trước
    receipt.begin(*actual.command);receipt.observe(45009,denied,authority,120);
    receipt.observe(45009,denied,authority,120);CHECK(receipt.ambiguous()&&!receipt.denial(120));
    receipt.begin(*actual.command);denied.combat.cast=serialization::Object{};
    receipt.observe(45009,denied,authority,120);CHECK(receipt.ambiguous()&&!receipt.denial(120));
    receipt.begin(*actual.command);denied.combat.cast=serialization::Object{{2,{std::int64_t{100}}}};
    receipt.observe(45009,denied,authority,120);CHECK(receipt.denial(120)==0);
    receipt.begin(*actual.command);denied.combat.cast=serialization::Object{{1,{std::int64_t{8}}}};
    receipt.observe(45009,denied,authority,120);CHECK(receipt.ambiguous()&&!receipt.denial(120));
    receipt.begin(*actual.command);receipt.observe(45009,ack,authority,120);
    damage.combat.hits[0].hit={17,102,4,5,0};receipt.observe(45014,damage,authority,120);
    receipt.observe(45014,damage,authority,120);CHECK(receipt.ambiguous()&&!receipt.confirmed(120));
    // Exercise the real ktmcore decoder: protobuf zero result is omitted.
    receipt.begin(*actual.command);
    auto wire_none=serialization::encode_message(*schema,"g2_c_use_skill_result",serialization::Object{{2,{std::int64_t{10}}}});
    CHECK(wire_none);auto event_none=hunt.receive({45009,*wire_none},*schema,true);
    receipt.observe(45009,event_none,authority,120);CHECK(receipt.denial(120)==0);
    receipt.begin(*actual.command);
    auto wire_ack=serialization::encode_message(*schema,"g2_c_use_skill_result",serialization::Object{{1,{std::int64_t{19}}}});
    auto wire_hit=serialization::encode_message(*schema,"skill_result",serialization::Object{{1,{std::int64_t{17}}},{2,{std::int64_t{102}}},{3,{std::int64_t{4}}},{4,{std::int64_t{10}}},{5,{std::int64_t{0}}}});
    CHECK(wire_ack&&wire_hit);receipt.observe(45009,hunt.receive({45009,*wire_ack},*schema,true),authority,120);
    CHECK(!receipt.confirmed(120));receipt.observe(45014,hunt.receive({45014,*wire_hit},*schema,true),authority,120);
    CHECK(receipt.confirmed(120)&&receipt.hit()->hp==0);
    // Receipt arrival and later verdict time have separate strict fences.
    const auto deadline=actual.command->request.deadline_monotonic_ms;
    damage.combat.hits[0].hit={17,102,4,10,124};
    for(auto late:{deadline,deadline+1}){
        receipt.begin(*actual.command);
        receipt.observe(45009,ack,authority,late);
        CHECK(receipt.ambiguous()&&!receipt.confirmed(deadline-1)&&!receipt.denial(deadline-1));
        receipt.begin(*actual.command);
        receipt.observe(45009,ack,authority,deadline-2);
        receipt.observe(45014,damage,authority,late);
        CHECK(receipt.ambiguous()&&!receipt.confirmed(deadline-1));
        receipt.begin(*actual.command);
        receipt.observe(45014,damage,authority,deadline-2);
        receipt.observe(45009,ack,authority,late);
        CHECK(receipt.ambiguous()&&!receipt.confirmed(deadline-1));
    }
    receipt.begin(*actual.command);
    receipt.observe(45009,ack,authority,deadline-2);
    receipt.observe(45014,damage,authority,deadline-1);
    CHECK(receipt.confirmed(deadline-1));
    CHECK(!receipt.confirmed(deadline)&&!receipt.confirmed(deadline+1));
    receipt.begin(*actual.command);
    denied.combat.cast=serialization::Object{{1,{std::int64_t{2}}}};
    receipt.observe(45009,denied,authority,deadline-1);
    CHECK(receipt.denial(deadline-1)==2);
    CHECK(!receipt.denial(deadline)&&!receipt.denial(deadline+1));
    // Another caster kills the target while this accepted cast is in flight.
    const auto settle=combat::HuntReceipt::death_settle_ms;
    auto slow=*actual.command;slow.request.deadline_monotonic_ms=20000;
    receipt.begin(slow);receipt.target_fell(authority,100);
    CHECK(!receipt.target_lost(100+settle));                            // no ACK yet
    receipt.observe(45009,ack,authority,200);
    CHECK(!receipt.target_lost(200+settle-1)&&receipt.target_lost(200+settle));
    CHECK(!receipt.confirmed(200+settle)&&!receipt.denial(200+settle)&&!receipt.target_lost(20000));
    receipt.observe(45014,damage,authority,300);CHECK(!receipt.target_lost(200+settle)&&receipt.confirmed(300)); // own late result wins
    receipt.begin(slow);receipt.observe(45009,ack,authority,200);
    CHECK(!receipt.target_lost(200+settle));                            // target still alive
    receipt.target_fell(newer,300);CHECK(!receipt.target_lost(300+settle)); // other session
    receipt.begin(slow);receipt.target_fell(authority,100);receipt.observe(45009,denied,authority,200);
    CHECK(!receipt.target_lost(200+settle)&&receipt.denial(300)==2);
    // The server may also answer our swing with a miss on the dead target (live: kind 1, amount 0, hp 0).
    auto miss=damage;miss.combat.hits[0].hit={17,102,1,0,0};
    receipt.begin(slow);receipt.observe(45009,ack,authority,200);receipt.observe(45022,miss,authority,600);
    CHECK(!receipt.ambiguous()&&!receipt.confirmed(600)&&receipt.target_lost(600)&&!receipt.target_lost(20000));
    receipt.observe(45022,miss,authority,700);CHECK(receipt.ambiguous()&&!receipt.target_lost(700));
    // Ca QA 24/12/2026 (nt-chung): một khung 45022 có phần né trên xác trước, rồi đòn 10 sát thương đưa quái về 0.
    auto kill=damage;kill.combat.hits[0].hit={17,102,1,0,0};
    kill.combat.hits.push_back({{17,102,4,10,0},false,false,true,60,60});
    receipt.begin(slow);receipt.observe(45009,ack,authority,200);receipt.observe(45022,kill,authority,600);
    CHECK(!receipt.ambiguous()&&receipt.confirmed(600)&&receipt.hit()->hp==0&&receipt.hit()->amount==10);
    // Né trên xác rồi đòn trúng mà quái còn sống vẫn là mâu thuẫn.
    auto live=kill;live.combat.hits[1].hit={17,102,4,10,50};
    receipt.begin(slow);receipt.observe(45009,ack,authority,200);receipt.observe(45022,live,authority,600);
    CHECK(receipt.ambiguous()&&!receipt.confirmed(600));
    receipt.begin(slow);receipt.observe(45022,miss,authority,100);CHECK(!receipt.target_lost(100)); // no ACK yet
    receipt.observe(45009,denied,authority,200);CHECK(receipt.denial(300)==2&&!receipt.ambiguous()&&!receipt.target_lost(300));
    combat::HuntCooldown cooldown;
    ktmcore::gameplay::Learned ability{1,1,0,100000000000,500,true};
    const auto gap=combat::basic_attack_action_gap_ms();CHECK(gap>=900);
    CHECK(!cooldown.ready(ability.id,ability.start,ability.cooldown,100));
    CHECK(!cooldown.ready(ability.id,ability.start,ability.cooldown,600));
    CHECK(cooldown.ready(ability.id,ability.start,ability.cooldown,601));cooldown.sent(601,gap);
    CHECK(!cooldown.ready(ability.id,ability.start,ability.cooldown,800));ability.start+=500;
    CHECK(!cooldown.ready(ability.id,ability.start,ability.cooldown,801));
    CHECK(!cooldown.ready(ability.id,ability.start,ability.cooldown,601+gap-1));
    CHECK(cooldown.ready(ability.id,ability.start,ability.cooldown,601+gap));
}
