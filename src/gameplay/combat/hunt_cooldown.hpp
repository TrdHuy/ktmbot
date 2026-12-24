#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <tuple>

namespace ktmbot::gameplay::combat {
// Local timing gate for the source-reviewed basic attack only. The server
// sends a cooldown update only for a positive skill cooldown. A normal
// attack still has the independent server-wide attack-speed action gate.
class HuntCooldown {
    std::optional<std::tuple<int,std::int64_t,std::int64_t>> stamp_;
    std::uint64_t until_=0, action_until_=0;
    bool waiting_update_=false;
    static std::uint64_t after(std::uint64_t now,std::uint64_t delay){
        constexpr auto max=std::numeric_limits<std::uint64_t>::max();
        return delay>max-now?max:now+delay;
    }
public:
    // A fresh authoritative snapshot replaces the old skill stamp. Do not
    // discard the action gate for the same role merely because it reconnected.
    void reset(){stamp_.reset();until_=0;waiting_update_=false;}
    bool ready(int skill,std::int64_t start,std::int64_t duration,std::uint64_t now){
        if(skill<=0||start<0||duration<0||duration>120000)return false;
        const auto key=std::tuple{skill,start,duration};
        if(!stamp_||key!=*stamp_){
            stamp_=key;waiting_update_=false;
            until_=after(now,std::uint64_t(start?duration:0));
        }
        return !waiting_update_&&now>=until_&&now>=action_until_;
    }
    // B4: kỹ năng có thời gian hồi chờ server báo mốc hồi mới; quá hạn mà không có thì thôi chờ.
    bool waiting()const{return waiting_update_;}
    void give_up_update(){waiting_update_=false;}
    // A conclusive precondition rejection did not start a skill cooldown.
    // Preserve a conservative action gate while refreshing the world.
    void defer(std::uint64_t now,std::uint64_t action_gap_ms){
        action_until_=std::max(action_until_,after(now,action_gap_ms));
    }
    // Called only after the exact role/target's cast ACK and hit outcome have
    // confirmed a new action. Never called on a timeout or ambiguous result.
    void sent(std::uint64_t now,std::uint64_t action_gap_ms){
        if(!stamp_||!action_gap_ms){
            waiting_update_=true;
            action_until_=std::numeric_limits<std::uint64_t>::max();
            return;
        }
        waiting_update_=std::get<2>(*stamp_)>0;
        action_until_=std::max(action_until_,after(now,action_gap_ms));
    }
};
}
