#include "town.hpp"
#include "movement/contract/movement.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ktmbot::gameplay::brain_detail {
std::vector<MoveGoal> town_spots(const contracts::GameData& data,const contracts::BehaviorConfig& config,int map,contracts::Point here,int level){
    using Kind=contracts::NpcServiceKind;
    const auto& types=config.list("sit_map_types");
    std::set<int> seen;std::map<int,std::vector<contracts::Point>> spots;
    for(const auto kind:{Kind::shop,Kind::repair,Kind::enhance,Kind::travel,Kind::join_faction})
        for(const auto& s:data.services(kind)){
            if(s.npc<=0||!seen.insert(s.npc).second)continue;
            for(const auto& n:data.npcs(s.npc)){
                const auto* m=data.map(n.map);
                if(m&&!m->copy_scene&&std::find(types.begin(),types.end(),m->type)!=types.end())spots[n.map].push_back(n.at);
            }
        }
    int to=map;auto from=here;
    if(!spots.contains(map)){
        std::vector<int> goals;for(const auto& [id,at]:spots)goals.push_back(id);
        const movement::RouteRules rules{level,int(config.integer("route_danger_margin")),config.flag("route_travel"),
            config.integer("route_travel_max_price"),{}};
        const auto plan=movement::plan_route(data,map,here,goals,rules);
        if(plan.legs.empty())return {};
        to=plan.legs.back().to_map;from=plan.legs.back().arrive;
    }
    auto& near=spots[to];
    const auto away=[&](contracts::Point p){return std::hypot(double(p.x-from.x),double(p.y-from.y));};
    std::stable_sort(near.begin(),near.end(),[&](auto a,auto b){return away(a)<away(b);});
    std::vector<MoveGoal> out;
    for(const auto& at:near)out.push_back({to,at,0,"too-strong=wait-in-town"});
    return out;
}
} // namespace ktmbot::gameplay::brain_detail
