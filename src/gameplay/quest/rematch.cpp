// Luật thuần "thua thì mạnh lên rồi mới đánh lại" (contract/quest.hpp, KiemTheMobile#308), dùng chung cho chính tuyến và Hải Tặc.
#include "contract/quest.hpp"
#include <deque>
#include <tuple>

namespace ktmbot::gameplay::quest {
Rematch rematch(const Defeat& defeat,const Condition& now,int stronger_percent){
    const auto& at=defeat.at;
    const bool changed=now.level!=at.level||now.hp_max!=at.hp_max||now.gear!=at.gear;
    if(changed&&defeat.strongest>0&&now.dps*double(now.hp_max)>=defeat.strongest*(1+double(stronger_percent)/100))return Rematch::again;
    const auto& was=at.lacks;const auto& is=now.lacks;
    if(!defeat.refill_used&&(was.hp_potion||was.mana||was.food||at.points_left)){
        const bool still=(was.hp_potion&&is.hp_potion)||(was.mana&&is.mana)||(was.food&&is.food)||(at.points_left&&now.points_left);
        return still?Rematch::refill:Rematch::again;
    }
    return Rematch::grow;
}

std::optional<TrainingGround> training_ground(const ktmbot::contracts::GameData& data,int from,int level,int below,
                                              const std::set<int>& avoid_maps){
    std::map<int,int> hops{{from,0}};
    for(std::deque<int> next{from};!next.empty();next.pop_front())
        for(const auto& g:data.gates()){
            const auto* to=g.from_map==next.front()?data.map(g.to_map):nullptr;
            if(to&&!to->copy_scene&&to->level<=level&&hops.emplace(g.to_map,hops[next.front()]+1).second)next.push_back(g.to_map);
        }
    std::optional<TrainingGround> best;std::tuple<int,int,int,int> best_key;
    for(const auto& [id,far]:hops){
        const auto* map=data.map(id);
        if(!map||!map->allow_attack||avoid_maps.contains(id))continue;
        for(const auto& s:data.map_spawns(id)){
            if(!s.ordinary||s.areas.empty()||s.level<level-below||s.level>level)continue;
            const std::tuple key{-s.level,far,id,s.monster};
            if(!best||key<best_key){best=TrainingGround{id,s.monster,s.level};best_key=key;}
        }
    }
    return best;
}
} // namespace ktmbot::gameplay::quest
