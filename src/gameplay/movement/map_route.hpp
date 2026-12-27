#pragma once
#include "grid.hpp"
#include "portal.hpp"
#include "../../../libs/gametypes/src/contract/game_data.hpp"
#include <ktmcore/gameplay/graph.hpp>
#include <algorithm>
#include <bit>
#include <limits>
#include <optional>
#include <span>
#include <vector>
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
// Đường qua cổng tới một trong các map đích. avoid: map không nên đi xuyên qua (không áp cho map đích). Đi vào map
// trong avoid tốn hơn mọi đường không qua avoid, nên đường chọn đi xuyên qua ít map avoid nhất rồi mới tới ít chặng
// nhất; còn phải đi xuyên qua map avoid thì đánh dấu unsafe để Mover ghi lý do vào log.
struct MapRoute {
    const MapGate* gate=nullptr;              // cổng đầu tiên phải qua từ map hiện tại
    std::vector<ktmcore::gameplay::MapId> path; // from ... goal
    bool unsafe=false;                        // đi xuyên qua ít nhất một map trong avoid
};
inline MapRoute choose_map_route(const std::vector<MapGate>& gates,int from,int level,
                                 std::span<const ktmcore::gameplay::MapId> goals,
                                 ktmcore::gameplay::Position here,const std::set<int>& avoid={}){
    using namespace ktmcore::gameplay;
    MapRoute out;
    if(from<=0||level<=0||goals.empty()||std::find(goals.begin(),goals.end(),from)!=goals.end())return out;
    auto is_goal=[&](int map){return std::find(goals.begin(),goals.end(),map)!=goals.end();};
    // Đường đơn qua N map có tối đa N chặng, nên mỗi map avoid tốn N+1 thì một map avoid đắt hơn mọi đường không qua
    // map avoid. N bị chặn để tổng N*(N+1) không tràn int32 của MapGraph.
    std::set<int> maps;
    for(const auto& edge:gates){maps.insert(edge.from);maps.insert(edge.gate.destination);}
    const auto detour=std::int32_t(std::min<std::size_t>(maps.size()+1,40'000));
    MapGraph graph;
    for(const auto& edge:gates){
        const int to=edge.gate.destination;
        if(edge.min_level>level)continue;
        graph.add(edge.from,to,avoid.contains(to)&&!is_goal(to)?detour:1);
    }
    auto path=graph.path(from,goals);
    if(path.size()<2||path.front()!=from)return out;
    out.unsafe=std::any_of(path.begin()+1,path.end()-1,[&](MapId m){return avoid.contains(m);});
    for(const auto& edge:gates)if(edge.from==from&&edge.gate.destination==path[1]&&edge.min_level<=level){
        if(!out.gate||(edge.approach-here).length()<(out.gate->approach-here).length())out.gate=&edge;
    }
    if(!out.gate)return {};
    out.path=std::move(path);
    return out;
}
inline const MapGate* next_map_gate(const std::vector<MapGate>& gates,int from,int level,
                                   std::span<const ktmcore::gameplay::MapId> goals,
                                   ktmcore::gameplay::Position here){
    return choose_map_route(gates,from,level,goals,here).gate;
}

// Lưới va chạm và cổng dựng từ GameData (chép GridSet/gates_from của QuestResources). Dùng chung cho Mover và probe
// config thật, để probe in đúng đồ thị cổng Mover dùng.
namespace collision {
inline int padded(int extent){return int(std::bit_ceil(unsigned((extent-1)/20+1)));}
inline bool usable(const contracts::MapInfo& m){
    return m.cell==20&&m.width>0&&m.height>0&&m.width<=81920&&m.height<=81920&&
        m.cols==padded(m.width)&&m.rows==padded(m.height)&&m.walkable.size()==std::size_t(m.cols)*std::size_t(m.rows);
}
inline bool walkable(const contracts::MapInfo& m,ktmcore::gameplay::Position p){
    if(!usable(m)||!std::isfinite(p.x)||!std::isfinite(p.y)||p.x<0||p.y<0||p.x>=m.width||p.y>=m.height)return false;
    const int x=int(p.x/20),y=int(p.y/20);
    return x<m.cols-1&&y<m.rows-1&&m.walkable[std::size_t(x)*m.rows+y]==1;
}
inline const contracts::MapInfo* info(const contracts::GameData* data,int map){
    if(!data)return nullptr;const auto* m=data->map(map);return m&&usable(*m)?m:nullptr;
}
inline std::vector<MapGate> gates(const contracts::GameData* data,float tolerance){
    namespace geo=ktmcore::gameplay;
    std::vector<MapGate> out;std::set<std::pair<int,int>> ids;
    if(!data)return out;
    for(const auto& g:data->gates()){
        const auto* from=info(data,g.from_map);const auto* to=info(data,g.to_map);
        if(!from||!to||to->copy_scene||g.from_map==g.to_map||g.radius<=tolerance)continue;
        if(!walkable(*to,{float(g.arrive.x),float(g.arrive.y)}))continue;
        const geo::Position centre{float(g.at.x),float(g.at.y)};
        std::optional<geo::Position> best;float distance=std::numeric_limits<float>::max();
        auto consider=[&](geo::Position p){
            const auto d=(p-centre).length();
            if(d+tolerance<g.radius&&d<distance&&walkable(*from,p)){best=p;distance=d;}
        };
        consider(centre);
        for(int dx=-g.radius;dx<=g.radius;dx+=20)for(int dy=-g.radius;dy<=g.radius;dy+=20)
            consider({float(g.at.x+dx),float(g.at.y+dy)});
        if(!best||!ids.emplace(g.from_map,g.code).second)continue;
        MapGate edge;edge.from=g.from_map;edge.min_level=std::max(0,to->level);
        edge.gate.id=g.code;edge.gate.destination=g.to_map;edge.gate.position=centre;
        edge.gate.exit={g.arrive.x,g.arrive.y};edge.gate.radius=g.radius;edge.approach=*best;
        if(g.code>=0&&g.from_map>0&&g.to_map>0)out.push_back(std::move(edge));
    }
    return out;
}
} // namespace collision
}
