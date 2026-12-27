// Luật thuần của đội hạ trùm chính tuyến (KiemTheMobile#318, contract/boss_party.hpp): không gửi gói, không đọc config, không nhớ gì.
#include "contract/boss_party.hpp"
#include <algorithm>
#include <cmath>

namespace ktmbot::gameplay::quest {
std::optional<Meeting> boss_meeting(std::uint64_t now_ms,std::uint64_t every_ms,std::uint64_t wait_ms){
    const auto half=every_ms/2;
    if(!every_ms||now_ms<half)return {};
    const auto begin=(now_ms-half)/every_ms*every_ms+half;
    if(now_ms>=begin+wait_ms)return {};
    return Meeting{begin,begin+wait_ms/2,begin+wait_ms};
}
bool may_help(const std::vector<HelpSpan>& spans,std::uint64_t now_ms,std::uint64_t budget_ms){
    constexpr std::uint64_t day=24*3600*1000ull;
    const auto from=now_ms>day?now_ms-day:0;
    std::uint64_t used=0;
    for(const auto& s:spans){
        const auto a=std::max(s.begin,from),b=std::min(s.end,now_ms);
        if(b>a)used+=b-a;
    }
    return used<budget_ms;
}
int people_needed(std::int64_t hp,std::uint64_t limit_ms,double own,const std::optional<TeamPace>& pace){
    if(hp<=0)return 2;
    // Tốc độ phải có để hạ trong limit_ms chia cho tốc độ mỗi người, làm tròn lên.
    const auto people=[&](double each){
        const double n=std::ceil(double(hp)*1000/double(std::max<std::uint64_t>(limit_ms,1))/each-1e-9);
        return int(std::clamp(n,1.0,1000.0));
    };
    if(pace&&pace->size>0)return pace->rate>0?people(pace->rate/pace->size):pace->size+1;
    return own>0?std::min(people(own),kTeamMax):kTeamMax;
}
Round party_round(int handovers,int size){
    if(handovers<size)return Round::first;
    return handovers<2*size?Round::second:Round::over;
}
bool may_lead(const BossCase& boss,const TeamNow& team,Round round){
    if(team.size<2||round==Round::over)return false;
    if(const auto& l=boss.lost;l&&team.size<=l->size&&team.levels<=l->levels&&boss.mark==l->mark)return false;
    const bool enough=people_needed(boss.hp,boss.limit_ms,boss.own,team.pace)<=team.size;
    if(team.pace)return enough;
    return (!boss.lost&&enough)||round==Round::second;
}
std::int64_t next_leader(const std::vector<std::int64_t>& members,std::int64_t me){
    std::int64_t above=0,first=0;
    for(const auto id:members){
        if(id==me)continue;
        if(!first||id<first)first=id;
        if(id>me&&(!above||id<above))above=id;
    }
    return above?above:first;
}
std::optional<int> leader_target(const std::vector<Sight>& seen,contracts::Point leader){
    const Sight* best=nullptr;double near=0;
    for(const auto& s:seen){
        const double d=std::hypot(double(s.at.x)-leader.x,double(s.at.y)-leader.y);
        if(s.hp<=0||s.hp>=s.hp_max||d>kTeamReach)continue;
        if(!best||s.hp_max>best->hp_max||(s.hp_max==best->hp_max&&d<near)){best=&s;near=d;}
    }
    return best?std::optional(best->monster):std::nullopt;
}
} // namespace ktmbot::gameplay::quest
