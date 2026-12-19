#pragma once
#include "planner.hpp"
#include "../movement/grid.hpp"
#include "../quest/observed.hpp"
#include <limits>
#include <tuple>

namespace ktmbot::gameplay::combat {
namespace geo=ktmcore::gameplay;
namespace wire=ktmbot::gameplay::quest::wire;
// A deliberately narrow first PvE capability: reviewed, cost-free, unarmed
// basic attack against a quest's actual monster template. Static spawn points
// may guide travel, never serve as actor identities or proof of a kill.
struct BasicAttackRule {
    int map=0,skill=0,monster=0,range=0,min_level=0;
    bool valid()const{return map>0&&skill>0&&monster>0&&range>20&&range<=1000&&min_level>=0;}
};
struct HuntScene {
    geo::Spells book;
    std::vector<geo::Learned> learned;
    std::vector<geo::Monster> monsters;
};
inline std::optional<HuntScene> observed_hunt(const BasicAttackRule& rule,
                      const contracts::CoreStateView& view){
    if(!rule.valid()||!view.fresh_for(view.session))return {};
    const auto& world=*view.server_state;const auto& role=world.character.role;
    if(role.number(12)!=rule.map||role.number(5)<rule.min_level||role.number(16)<=0)return {};
    // Do not infer an equipped weapon category from item ID; the first slice
    // is unarmed only. Fail closed on unknown or equipped bag slots.
    for(const auto& item:world.goods.storage.rows(0))if(wire::number(item,3,0)>=0)return {};
    const auto* rows=wire::get<wire::List>(role.fields,28);
    if(!rows)return {};
    HuntScene out;
    for(const auto& entry:*rows)if(auto* row=std::get_if<wire::Object>(&entry.data)){
        if(wire::number(*row,2)!=rule.skill)continue;
        auto level=wire::number(*row,3),bonus=wire::number(*row,6),start=wire::number(*row,4),duration=wire::number(*row,5);
        if(level!=1||bonus!=0||start<0||duration<0||duration>120000||!out.learned.empty())return {};
        out.learned.push_back({rule.skill,int(level),int(bonus),start,duration,true});
    }
    if(out.learned.size()!=1)return {};
    geo::Skill skill;skill.id=rule.skill;skill.type=5;skill.weapon=11;skill.radius=rule.range;
    skill.target="enemy";skill.cost_type=1;skill.maximum=1;skill.requirement=rule.min_level;
    // Only the source-validated cost-free basic attack is accepted by the
    // resource loader. Unknown curves or equipped skills are not supported.
    out.book.skills.emplace(skill.id,std::move(skill));
    for(const auto& [id,mob]:world.population.monsters){
        if(!mob||id<=0||mob->number(1)!=id||mob->number(11)!=rule.monster||mob->number(17)!=0||mob->number(9)<=0)continue;
        geo::Position point{float(mob->number(6)),float(mob->number(7))};
        if(point.x<0||point.y<0||!point.truncate())continue;
        geo::Monster monster{id,point,mob->number(9),rule.monster,int(mob->number(12)),0};
        if(monster.eligible(int(role.number(51))))out.monsters.push_back(monster);
    }
    return out;
}
// Server cooldown stamps use DateTime.Now.Ticks/ms, not our monotonic
// clock. On each change wait the entire reported duration from observation;
// conservative even when a prior cooldown has already partly elapsed.
class HuntCooldown {
    std::optional<std::tuple<int,std::int64_t,std::int64_t>> stamp_;
    std::uint64_t until_=0;
    bool waiting_update_=false;
public:
    void reset(){stamp_.reset();until_=0;waiting_update_=false;}
    bool ready(geo::Learned& learned,std::uint64_t now){
        auto key=std::tuple{learned.id,learned.start,learned.cooldown};
        if(!stamp_||key!=*stamp_){
            stamp_=key;waiting_update_=false;
            until_=now+std::uint64_t(learned.start?learned.cooldown:0);
        }
        if(waiting_update_||now<until_)return false;
        // Cooling has been independently satisfied against a conservative
        // local deadline. Use that same clock for ktmcore's validation.
        learned.start=0;learned.cooldown=0;return true;
    }
    void sent(){waiting_update_=true;}
};
// ACK Success=19 in the pinned GameServer; Miss=1 / Adjust=2 / Immune=3
// are distinct explicit hit outcomes. A success ACK alone proves no damage.
class HuntReceipt {
    std::int64_t target_=0,hp_=0;
    contracts::SessionIdentity authority_;
    bool accepted_=false,observed_=false,invalid_=false;
    std::optional<ktmcore::protocol::Hit> hit_;
public:
    void begin(const CastCommand& cast){authority_=cast.request.session;target_=cast.target;hp_=cast.target_hp_before;accepted_=observed_=invalid_=false;hit_.reset();}
    void observe(int command,const ktmcore::session::WorldEvent& event,const contracts::SessionIdentity& authority){
        if(!contracts::same_authority(authority_,authority)||target_<=0||invalid_)return;
        if(command==45009&&event.combat.cast){
            if(observed_){invalid_=true;return;}
            observed_=true;accepted_=wire::number(*event.combat.cast,1)==19;
            if(!accepted_)invalid_=true;
        }
        for(const auto& value:event.combat.hits){
            const auto& h=value.hit;
            if(!value.monster||h.source!=authority.role_id||h.target!=target_)continue;
            const bool damaged=(h.kind==4||h.kind==5)&&h.amount>0&&h.hp>=0&&h.hp<hp_;
            const bool resisted=h.kind>=1&&h.kind<=3&&h.amount==0&&h.hp==hp_;
            if(damaged||resisted){if(hit_)invalid_=true;else hit_=h;}
        }
    }
    bool confirmed()const{return accepted_&&hit_.has_value()&&!invalid_;}
    bool rejected()const{return invalid_;}
    const std::optional<ktmcore::protocol::Hit>& hit()const{return hit_;}
};
}
