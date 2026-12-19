#pragma once
#include "grid.hpp"
#include "portal.hpp"
#include <ktmcore/gameplay/graph.hpp>
#include <set>
#include <map>
#include <tuple>

namespace ktmbot::gameplay::movement {
// Shared, source-backed map graph. Only loaded collision maps, level-eligible
// destinations and gates with walkable approaches/exits may enter the graph.
struct MapGate {
    int from=0,min_level=0;
    ktmcore::gameplay::Portal gate;
    ktmcore::gameplay::Position approach;
    bool valid(const std::map<int,std::shared_ptr<const Grid>>& grids,float tolerance)const {
        using namespace ktmcore::gameplay;
        return from>0&&gate.destination>0&&from!=gate.destination&&gate.id>=0&&min_level>=0&&
            std::isfinite(gate.radius)&&gate.radius>tolerance&&
            (approach-gate.position).length()+tolerance<gate.radius&&
            grids.contains(from)&&grids.contains(gate.destination)&&
            grids.at(from)->walkable(approach)&&grids.at(gate.destination)->walkable(Position::from(gate.exit));
    }
};
inline const MapGate* next_map_gate(const std::vector<MapGate>& gates,int from,int level,
                                   std::span<const ktmcore::gameplay::MapId> goals,
                                   ktmcore::gameplay::Position here){
    using namespace ktmcore::gameplay;
    if(from<=0||level<=0||goals.empty()||std::find(goals.begin(),goals.end(),from)!=goals.end())return nullptr;
    MapGraph graph;
    for(const auto& edge:gates)if(edge.min_level<=level)graph.add(edge.from,edge.gate.destination,1);
    const auto path=graph.path(from,goals);
    if(path.size()<2||path.front()!=from)return nullptr;
    const MapGate* best=nullptr;
    for(const auto& edge:gates)if(edge.from==from&&edge.gate.destination==path[1]&&edge.min_level<=level){
        if(!best||(edge.approach-here).length()<(best->approach-here).length())best=&edge;
    }
    return best;
}
}
