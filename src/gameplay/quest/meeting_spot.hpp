#pragma once
// Chỗ hẹn lập đội, chung cho đội Hải Tặc và đội hạ trùm chính tuyến (AGENTS.md "Gặp nhau"). Không phải contract.
#include "daily_quest.hpp"
#include <algorithm>
#include <optional>
#include <tuple>

namespace ktmbot::gameplay::quest {
// NPC trong npcs đứng ở map có mã nhỏ nhất mà cấp vào được và cho lập, mời, vào đội. Bot nào cũng tính ra cùng chỗ.
template<class Npcs> [[nodiscard]] std::optional<contracts::NpcSpot> meeting_spot(const contracts::GameData& data,const Npcs& npcs,
                                                                                 std::int64_t level){
    std::optional<contracts::NpcSpot> best;
    const auto key=[](const contracts::NpcSpot& x){return std::tuple{x.map,x.npc,x.at.x,x.at.y};};
    for(const int npc:npcs)for(const auto& s:data.npcs(npc)){
        const auto* m=data.map(s.map);
        if(s.npc!=npc||!walkable(m,{float(s.at.x),float(s.at.y)})||m->copy_scene||m->level>level||
           !m->team.create||!m->team.invite||!m->team.join)continue;
        if(!best||key(s)<key(*best))best=s;
    }
    return best;
}
} // namespace ktmbot::gameplay::quest
