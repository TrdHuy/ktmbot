#pragma once
// Chỗ hẹn lập đội và giờ máy chủ, chung cho đội Hải Tặc và đội hạ trùm chính tuyến (AGENTS.md "Gặp nhau"). Không phải contract.
#include "daily_quest.hpp"
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/state/population.hpp>
#include <algorithm>
#include <optional>
#include <tuple>

namespace ktmbot::gameplay::quest {
// Giờ máy chủ theo gói nhịp tim (23), để câu rao ghi giờ đi (KiemTheMobile#467).
class ServerClock {
    std::int64_t server_ms_=0;std::uint64_t heard_at_=0;
public:
    void observe(const ktmcore::serialization::Frame& frame,std::uint64_t now){
        if(frame.command!=23)return;
        const auto fields=ktmcore::serialization::decode_fields(frame.body);
        if(const auto ms=fields?ktmcore::state::Entity(*fields).number(3):0;ms>0){server_ms_=ms;heard_at_=now;}
    }
    // Mốc at theo đồng hồ now_ms, đổi sang giờ máy chủ; 0 khi chưa biết.
    [[nodiscard]] std::int64_t at(std::uint64_t at)const{return server_ms_?server_ms_+std::int64_t(at-heard_at_):0;}
};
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
