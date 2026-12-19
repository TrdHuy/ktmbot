#include "../../src/gameplay/progression/core_snapshot.hpp"
#include "../../src/gameplay/skills/core_plan.hpp"
#include <ktmcore/serialization/message.hpp>
#include <cstdlib>
#include <iostream>

namespace p=ktmbot::gameplay::progression;
namespace b=ktmbot::gameplay::build;
namespace s=ktmbot::gameplay::skills;
namespace c=ktmbot::contracts;
namespace k=ktmcore;
static void check(bool x,const char* name) {if (!x) {std::cerr << "FAIL " << name << '\n';std::exit(1);}}
int main() {
    // Synthetic wire-shaped server snapshot, not a live GameServer test.
    k::session::World world;
    k::serialization::Object skill{{2,{std::int64_t{101}}},{3,{std::int64_t{0}}},
                                   {6,{std::int64_t{0}}},{7,{true}}};
    k::serialization::List skills{{skill}};
    world.bind({{1,{std::int64_t{123}}},{4,{std::int64_t{2}}},{5,{std::int64_t{12}}},
                {9,{std::int64_t{321}}},{45,{std::int64_t{0}}},
                {28,{skills}},{49,{std::int64_t{3}}}});
    c::CoreStateView view{{"botB3","QA",123,5,1},&world,200,false};
    auto snap=p::from_core(view,0,190,p::AttributeEvent{view.session,{{8,7,6,5},5},194},true);
    check(snap.fresh_for(view.session) && snap.level==12 && snap.skills_loaded &&
          snap.skill_points==3 && snap.skill(101) && snap.skill(101)->can_study,
          "from_core consumes authoritative role and 45000");
    b::Catalog catalog{"sha-config",{{2,{2,-1,1,{{7,true,{101}}}}}}};
    b::Preference wanted;wanted.faction=2;wanted.branch=7;wanted.skills={{101,2}};
    k::gameplay::Faction faction{"test faction",1,{{7,"test route",{101}}}};
    k::gameplay::Spells book;
    k::gameplay::Skill def;def.id=101;def.faction=2;def.route=7;
    def.requirement=1;def.maximum=5;def.name="test";
    book.skills[101]=def;
    auto plan=s::plan_with_core(snap,catalog,wanted,faction,book,1);
    check(plan && plan->branch==7 && plan->points_after==1 &&
          plan->additions.size()==1 && plan->additions[0].first==101 &&
          plan->additions[0].second==2,"ktmcore SkillTree chooses server-bounded allocation");
    auto core_action=s::to_core_action(*plan);
    check(core_action.kind==k::session::PlayAction::Kind::distribute && core_action.id==7 &&
          core_action.changes.size()==1 && core_action.changes[0].first==101,
          "ktmcore PlayAction carries route and skill deltas");
    auto stats=b::plan_attributes(snap,b::Preference{2,7,{2,1,1,0},{}},4);
    check(stats && stats->total==4,"attributes use observed 5 points with cap 4");
    k::serialization::Schema schema;
    auto frame=s::attribute_packet(schema,123,*stats);
    check(frame && frame->command==516,"ktmcore Outgoing encodes 516");
    auto decoded=k::serialization::decode_fields(frame->body);
    check(decoded && p::detail::number(*decoded,1)==123 &&
          p::detail::number(*decoded,2)==2 && p::detail::number(*decoded,3)==1 &&
          p::detail::number(*decoded,4)==1,"516 protobuf tags and amounts");
    view.session.connection_generation++;
    view.resync_required=true; // worker must flag old World cache as stale
    auto denied=p::from_core(view,0,190);
    check(!denied.fresh_for(view.session),"generation/role state must not cross reconnect");
    std::cout << "b3-core=PASS (synthetic ktmcore projection, not live E2E)\n";
}
