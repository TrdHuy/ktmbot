// Luật thuần "thua thì mạnh lên rồi mới đánh lại" (contract/quest.hpp, KiemTheMobile#308), dùng chung cho chính tuyến và Hải Tặc.
#include "contract/quest.hpp"
#include <algorithm>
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

std::int64_t kill_exp(int self,int monster){
    // DefaultExpPerLevel: server lấy khóa đầu tiên lớn hơn cấp quái, nên mức áp cho mọi cấp dưới khóa đó.
    static constexpr std::pair<int,std::int64_t> table[]={{9,50},{19,100},{29,150},{39,200},{49,300},{59,400},{69,500},{79,650},
        {89,800},{99,850},{109,900},{119,950},{129,1000},{139,1100},{150,1250}};
    std::int64_t full=0;
    for(const auto& [below,exp]:table)if(monster<below){full=exp;break;}
    // _CalcPlayerExpByLevel, chia nguyên như server.
    const int above=self-monster;
    std::int64_t got=full*2/5;
    if(self>=100)got=monster>=90?full:1;
    else if(above<-13)got=1;
    else if(above<-5)got=full*(14+above)/10;
    else if(above<=5)got=full;
    else if(above<=20)got=full*(30-above)/25;
    return std::max<std::int64_t>(got,1);
}

std::optional<TrainingGround> training_ground(const ktmbot::contracts::GameData& data,int from,int level,const Pace& pace,
                                              const std::set<int>& avoid_maps){
    std::map<int,int> hops{{from,0}};
    for(std::deque<int> next{from};!next.empty();next.pop_front())
        for(const auto& g:data.gates()){
            const auto* to=g.from_map==next.front()?data.map(g.to_map):nullptr;
            if(to&&!to->copy_scene&&to->level<=level&&hops.emplace(g.to_map,hops[next.front()]+1).second)next.push_back(g.to_map);
        }
    const bool measured=pace.dps>0&&pace.between_s>0;
    std::map<int,std::int64_t> lightest;   // cấp -> máu ít nhất của quái thường ở mọi map tới được
    if(!measured)for(const auto& [id,far]:hops)for(const auto& s:data.map_spawns(id))if(s.ordinary&&!s.areas.empty()&&s.max_hp>0){
        auto& hp=lightest.try_emplace(s.level,s.max_hp).first->second;hp=std::min(hp,s.max_hp);
    }
    const auto too_heavy=[&](const auto& s){
        return std::any_of(lightest.upper_bound(s.level),lightest.end(),[&](const auto& x){return x.second<s.max_hp;});
    };
    std::optional<TrainingGround> best;std::tuple<double,double,int,int,int> best_key;
    for(const auto& [id,far]:hops){
        const auto* map=data.map(id);
        if(!map||!map->allow_attack||avoid_maps.contains(id))continue;
        for(const auto& s:data.map_spawns(id)){
            const auto exp=kill_exp(level,s.level);
            if(!s.ordinary||s.areas.empty()||s.max_hp<=0||s.level>level||exp<=1||too_heavy(s))continue;
            const double hp=double(s.max_hp),kept=double(exp)/double(kill_exp(s.level,s.level));
            const std::tuple key{measured?-double(exp)/(hp/pace.dps+pace.between_s):-kept,measured?0:-double(exp)/hp,far,id,s.monster};
            if(!best||key<best_key){best=TrainingGround{id,s.monster,s.level};best_key=key;}
        }
    }
    return best;
}
} // namespace ktmbot::gameplay::quest
