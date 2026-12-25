#pragma once
#include <algorithm>
#include "planner.hpp"
#include "hunt_cooldown.hpp"
#include <ktmcore/gameplay/combat_state.hpp>
#include "wire.hpp"
#include <ktmcore/session/world.hpp>
#include <cmath>
#include <limits>
#include <map>
#include <string>
#include <tuple>

namespace ktmbot::gameplay::combat {
namespace geo=ktmcore::gameplay;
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
// Retain an admitted target between casts, never across quest/map/authority
// changes. The ID is only a preference: every selection rechecks the current
// observed population, and the normal cast/movement planner still authorizes
// the action. Core Hunt::target supplies quest-aware target retention.
class HuntTarget {
    geo::Hunt hunt_;
    contracts::SessionIdentity authority_;
    int task_=0,map_=0;
    geo::Exclusions denied_;   // mục tiêu server vừa từ chối (ack 0, 7) hoặc không đi tới được: chọn con khác trước
public:
    void reset(){hunt_.clear();authority_={};task_=map_=0;denied_.clear();}
    geo::ActorId select(const geo::Population& scene,const contracts::SessionIdentity& authority,
                        int task,int map,int monster,int radius){
        if(!authority.valid()||task<=0||map<=0||monster<=0||radius<=0){reset();return -1;}
        if(!contracts::same_authority(authority_,authority)||task_!=task||map_!=map){
            reset();authority_=authority;task_=task;map_=map;
        }
        auto valid=[&](geo::ActorId id){
            const auto* mob=scene.monster(id);
            return id>0&&mob&&mob->code==monster&&mob->eligible(scene.camp)&&
                (scene.hero-mob->point).length()<=radius;
        };
        // Core retains an assigned actor without applying the search radius;
        // preserve the host's existing bounded pursuit for retained actors too.
        if(!valid(hunt_.assigned))hunt_.assigned=-1;
        const auto id=hunt_.target(scene,monster,denied_,radius);
        if(valid(id))return id;
        // Mọi con trong tầm đều vừa bị từ chối: như client, thử lại từ đầu thay vì đứng yên.
        if(denied_.empty())return -1;
        denied_.clear();
        const auto again=hunt_.target(scene,monster,{},radius);
        return valid(again)?again:-1;
    }
    // Như client đổi mục tiêu (ChangeAutoFightTarget, KTTCPSkilManager.cs:219-225): bỏ con này, lần chọn sau ưu tiên con khác.
    void denied(geo::ActorId id){
        if(id<=0)return;
        denied_.insert(id);
        if(hunt_.assigned==id)hunt_.assigned=-1;
    }
    // Selection alone must not remember a candidate whose action was rejected.
    void admitted(geo::ActorId id){hunt_.assigned=id>0?id:-1;}
    void confirmed_dead(geo::ActorId id,const contracts::SessionIdentity& authority){
        if(contracts::same_authority(authority_,authority)&&hunt_.assigned==id)hunt_.assigned=-1;
    }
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
// B4: cảnh săn cho đánh bằng kỹ năng. Khác observed_hunt (đòn thường tay không của B1): cho phép đang mặc đồ, lấy
// mọi kỹ năng đã học (cấp > 0) từ danh sách server gửi (role 28); Hunter tự chọn kỹ năng qua attack_skills.
struct LearnedRow { int id=0,level=0,bonus=0; std::int64_t start=0,cooldown=0; };
struct SkillScene {
    std::vector<LearnedRow> learned;
    std::vector<geo::Monster> monsters;
};
inline std::optional<SkillScene> observed_targets(const BasicAttackRule& rule,const contracts::CoreStateView& view){
    if(!rule.valid()||!view.fresh_for(view.session))return {};
    const auto& world=*view.server_state;const auto& role=world.character.role;
    if(role.number(12)!=rule.map||role.number(5)<rule.min_level||role.number(16)<=0)return {};
    const auto* rows=wire::get<wire::List>(role.fields,28);
    if(!rows)return {};
    SkillScene out;
    for(const auto& entry:*rows)if(auto* row=std::get_if<wire::Object>(&entry.data)){
        const auto id=wire::number(*row,2),level=wire::number(*row,3),bonus=wire::number(*row,6,0),
            start=wire::number(*row,4,0),duration=wire::number(*row,5,0);
        if(id<=0||id>INT32_MAX||level<=0||level>100||bonus<0||bonus>100||start<0||duration<0||duration>120000)continue;
        if(std::any_of(out.learned.begin(),out.learned.end(),[&](const auto& l){return l.id==id;}))return {};
        out.learned.push_back({int(id),int(level),int(bonus),start,duration});
    }
    for(const auto& [id,mob]:world.population.monsters){
        if(!mob||id<=0||mob->number(1)!=id||mob->number(11)!=rule.monster||mob->number(17)!=0||mob->number(9)<=0)continue;
        geo::Position point{float(mob->number(6)),float(mob->number(7))};
        if(point.x<0||point.y<0||!point.truncate())continue;
        geo::Monster monster{id,point,mob->number(9),rule.monster,int(mob->number(12)),0};
        if(monster.eligible(int(role.number(51))))out.monsters.push_back(monster);
    }
    return out;
}
// GameServer KTGlobal.MaxAttackActionDuration is 0.8s and the global
// attack-speed addition is 0.1s (KTSkillManager::UseSkill, GS c0f5a92).
// Reuse the core's clamped timing formula at minimum attack speed; this
// is a conservative upper bound on the action gate, not a skill cooldown.
inline std::uint64_t basic_attack_action_gap_ms(){
    return std::uint64_t(geo::SkillTiming::window(0))+100u;
}
// Reviewed GameServer 5f6d937 KTSkillManager.UseSkill_CheckCondition:
// non-success precondition results occur before the skill cost and action.
// ACK carries no request/target ID; only the single pending cast on the
// same socket/generation may consume it. Missing/conflicting evidence is
// indeterminate, not a server denial. HP can regenerate between snapshots.
class HuntReceipt {
    std::int64_t target_=0;
    std::uint64_t deadline_=0;
    contracts::SessionIdentity authority_;
    std::optional<std::int64_t> ack_;
    bool invalid_=false, own_action_=false,missed_dead_=false;
    const char* reason_="awaiting cast receipt";
    std::optional<ktmcore::protocol::Hit> hit_;
    std::optional<std::uint64_t> ack_at_,fell_at_;
    // #239: đạn của chính đòn này (45012/45017, CasterID = role): mã đạn -> lúc server cho đạn bay hết đường. Server
    // chỉ gửi 45013/45018 (nổ) và 45022 (trúng) khi đạn chạm mục tiêu; đạn bay hết đường không chạm ai thì im lặng
    // (KTBulletManager_Logic.cs:62-66, KTBulletManager_FromTo.cs:83, 184-189).
    std::map<std::int64_t,std::uint64_t> bullets_;
    bool exploded_=false,bullet_open_=false,other_hit_=false;
    // #267: lúc muộn nhất server còn giữ đạn đuổi mục tiêu hoặc đạn đứng yên của đòn; 0 khi không biết hạn của đạn đó.
    std::uint64_t open_until_=0,other_at_=0;bool open_unknown_=false;
    std::optional<ktmcore::protocol::Hit> rejected_;   // kết quả đòn làm hỏng biên nhận (#247): để log loại, sát thương, máu
    void invalidate(const char* why,const ktmcore::protocol::Hit* hit=nullptr){
        invalid_=true;reason_=why;if(hit)rejected_=*hit;
    }
    // #247: nhịp độc 0 sát thương, không phải kết quả của một đòn. Đòn đánh chỉ báo Normal/Crit khi máu mục tiêu đã giảm
    // (AlgorithmProperty.cs:1896-1910), nên luôn > 0. Độc thì mỗi 500 ms báo Normal với máu vừa mất, kể cả 0
    // (GameObject_Events.cs:276-302), vì CalcDamage chia nguyên sát thương cho 4: độc 1–3 điểm còn 0. Client chỉ cập nhật
    // máu theo gói (GScene_Network.cs:316, ProcessSkillResult). Máu trong gói đọc lúc gửi cuối khung (KPlayer_Events.cs:1370),
    // nên có thể là 0 khi quái bị kết liễu cùng khung. Loại 5 (Crit) với 0 sát thương server không gửi; loại 0 thì ktmcore đã bỏ.
    static bool empty_poison_tick(const ktmcore::protocol::Hit& h){return h.kind==4&&h.amount==0&&h.hp>=0;}
    static std::int64_t field(const ktmcore::serialization::Object& row,int tag){return wire::number(row,tag);}
    // Gói sau hạn chỉ làm hỏng biên nhận khi nó nói về chính đòn này (ACK, động tác của mình, trúng của mình vào mục
    // tiêu); gói khác (nhịp tim, quái đi) đến sau hạn không phải bằng chứng gì.
    bool about_cast(int command,const ktmcore::session::WorldEvent& event,const contracts::SessionIdentity& authority)const{
        if(command==45009)return true;
        if(command==45010&&event.combat.skill&&wire::number(*event.combat.skill,1)==authority.role_id)return true;
        for(const auto& value:event.combat.hits)
            if(value.hit.source==authority.role_id&&value.hit.target==target_&&!empty_poison_tick(value.hit))return true;
        return false;
    }
public:
    static bool precondition_denial(std::int64_t code){
        // 8 and 9 are enum values without a reviewed pre-action return path.
        return (code>=0&&code<=7)||(code>=10&&code<=18);
    }
    static bool transient_denial(std::int64_t code){return code==0||code==2||code==6||code==7||code==12;}
    // B4: lỗi riêng của kỹ năng vừa dùng (thiếu nội lực, không có, bị động, hồi chiêu, đang cưỡi, sai vũ khí, sai
    // phái/nhánh, thiếu sinh lực/thể lực): Hunter bỏ qua kỹ năng đó một lúc và thử kỹ năng kế.
    static bool skill_denial(std::int64_t code){
        return code==3||code==4||code==5||code==6||code==13||code==14||code==15||code==16||code==17||code==18;
    }
    void begin(const CastCommand& cast){
        authority_=cast.request.session;target_=cast.target;deadline_=cast.request.deadline_monotonic_ms;
        ack_.reset();hit_.reset();rejected_.reset();ack_at_.reset();fell_at_.reset();bullets_.clear();
        open_until_=other_at_=0;open_unknown_=false;
        invalid_=own_action_=missed_dead_=exploded_=bullet_open_=other_hit_=false;reason_="awaiting cast receipt";
    }
    void observe(int command,const ktmcore::session::WorldEvent& event,const contracts::SessionIdentity& authority,
                 std::uint64_t now){
        if(!contracts::same_authority(authority_,authority)||target_<=0||invalid_)return;
        // A late receipt cannot become a fresh cast verdict. Check the host's
        // arrival time independently of the later confirmation tick.
        if(now>=deadline_){if(about_cast(command,event,authority))invalidate("cast receipt deadline elapsed");return;}
        if(command==45012||command==45017){
            for(const auto& row:event.combat.visuals){
                if(field(row,12)!=authority.role_id||field(row,1)<=0)continue;
                // Đạn đuổi mục tiêu (TargetID) hoặc không có đường bay: không biết lúc đạn hết, chỉ chờ tới hạn.
                const double dx=double(field(row,5)-field(row,3)),dy=double(field(row,6)-field(row,4));
                const auto speed=field(row,8);const auto length=std::sqrt(dx*dx+dy*dy);
                if(field(row,7)>0||speed<=0||length<=0){
                    bullet_open_=true;
                    // Server vẫn có hạn cho đạn đó: đuổi mục tiêu tối đa 5 s (KTBulletManager_ChaseTarget.cs:77); đứng yên
                    // thì LifeTime (giây) của gói cộng 0,1 s, tối đa 20 s (KTBulletManager_Static.cs:112, 137).
                    const auto* life=wire::get<double>(row,9);
                    if(field(row,7)>0)open_until_=std::max(open_until_,now+5000);
                    else if(speed<=0&&life&&*life>0)
                        open_until_=std::max(open_until_,now+std::uint64_t(std::min(20000.0,std::ceil(*life*1000.0)+100.0)));
                    else open_unknown_=true;
                    continue;
                }
                bullets_[field(row,1)]=now+std::uint64_t(std::ceil(length*1000.0/double(speed)));
            }
        }
        if(command==45013||command==45018)
            for(const auto& row:event.combat.visuals)if(bullets_.contains(field(row,1)))exploded_=true;
        if(command==45009){
            if(ack_){invalidate("duplicate cast ACK");return;}
            if(!event.combat.cast){invalidate("undecodable cast ACK");return;}
            const auto& row=*event.combat.cast;
            const auto* code=wire::get<std::int64_t>(row,1);
            // Protobuf omits zero fields. An omitted result is None only
            // when the position fields identify a nonempty actual reply.
            const auto* x=wire::get<std::int64_t>(row,2);
            const auto* y=wire::get<std::int64_t>(row,3);
            if(!code&&!x&&!y){invalidate("empty cast ACK");return;}
            ack_=code?*code:0;ack_at_=now;
            if(*ack_!=19&&!precondition_denial(*ack_)){invalidate("unreviewed cast ACK status");return;}
        }
        if(command==45010&&event.combat.skill&&wire::number(*event.combat.skill,1)==authority.role_id)
            own_action_=true;
        for(const auto& value:event.combat.hits){
            const auto& h=value.hit;
            if(value.monster&&h.source==authority.role_id&&h.target!=target_){other_hit_=true;other_at_=now;}
            if(!value.monster||h.source!=authority.role_id||h.target!=target_)continue;
            if(empty_poison_tick(h))continue;   // độc từ đòn trước: không nói gì về đòn đang chờ
            // Damage and HP are server-authored, not a subtraction from
            // potentially stale client HP. A miss can coincide with regen.
            const bool damaged=(h.kind==4||h.kind==5)&&h.amount>0&&h.hp>=0;
            const bool resisted=h.kind>=1&&h.kind<=3&&h.amount==0&&h.hp>0;
            // A miss on zero HP: the swing landed after somebody else's kill (or after
            // an earlier hit of the same multi-hit skill already killed it).
            if(h.kind>=1&&h.kind<=3&&h.amount==0&&h.hp==0){
                if(missed_dead_){invalidate("multiple matching hit outcomes",&h);return;}
                if(hit_){
                    // Đòn trước của cùng kỹ năng đã giết: phần đánh tiếp rơi vào xác. Còn sống thì mâu thuẫn.
                    if(hit_->hp>0){invalidate("miss on dead target after a live hit",&h);return;}
                    continue;
                }
                missed_dead_=true;continue;
            }
            if(!damaged&&!resisted){invalidate("invalid hit outcome",&h);return;}
            // Né trên xác (hp 0) cùng đòn sát thương đưa quái về 0: đòn trúng là đòn kết liễu, phần né rơi vào xác.
            // Server có thể ghi phần né trước trong cùng một khung 45022 (ca nghiệm thu chung, QA 24/12/2026).
            if(missed_dead_&&!(damaged&&h.hp==0)){invalidate("multiple matching hit outcomes",&h);return;}
            // B4: kỹ năng đánh nhiều lần lên cùng mục tiêu: cộng sát thương, giữ HP server báo sau cùng. Chỉ khi mục
            // tiêu còn sống ở lần trước và HP không tăng; trùng lặp sau khi đã về 0 vẫn là bằng chứng mâu thuẫn.
            if(hit_&&(hit_->hp<=0||h.hp>hit_->hp)){invalidate("multiple matching hit outcomes",&h);return;}
            if(hit_){
                auto merged=h;merged.amount=hit_->amount+h.amount;
                if(!damaged)merged.kind=hit_->kind;
                hit_=merged;continue;
            }
            hit_=h;
        }
        if(ack_&&*ack_!=19&&(hit_||missed_dead_||own_action_))invalidate("denial contradicts server action/hit");
    }
    bool confirmed(std::uint64_t now)const{return now<deadline_&&ack_&&*ack_==19&&hit_.has_value()&&!invalid_;}
    bool ambiguous()const{return invalid_;}
    std::optional<std::int64_t> denial(std::uint64_t now)const{
        if(now<deadline_&&!invalid_&&ack_&&precondition_denial(*ack_)&&!hit_&&!own_action_)return ack_;
        return {};
    }
    // The server announces a monster's death at once, but a hit result only
    // after the swing (about 0.4 s live) and only to its own caster. An accepted
    // cast with neither outcome this long after both facts did no damage:
    // somebody else killed the target first.
    static constexpr std::uint64_t death_settle_ms=2000;
    void target_fell(const contracts::SessionIdentity& authority,std::uint64_t now){
        if(contracts::same_authority(authority_,authority)&&target_>0&&now<deadline_&&!fell_at_)fell_at_=now;
    }
    bool target_lost(std::uint64_t now)const{
        return now<deadline_&&!invalid_&&ack_&&*ack_==19&&!hit_&&(missed_dead_||
            (fell_at_&&now-std::max(*ack_at_,*fell_at_)>=death_settle_ms));
    }
    // #239: server nhận đòn (ACK 19, biên nhận không mâu thuẫn) nhưng không có kết quả nào vào mục tiêu. Trả lý do khi
    // bằng chứng server đủ để nói đòn không có hiệu lực, nullptr khi chưa đủ:
    //  - "bullet-missed": mọi đạn của đòn đã bay hết đường server báo (45012: từ, tới, vận tốc), thêm death_settle_ms
    //    như target_lost, mà không đạn nào nổ (45013/45018) và không có trúng: đạn không chạm ai, server im lặng;
    //  - "hit-other-target" (#267): đòn đã trúng quái khác và mọi đạn server báo đã hết đường bay hoặc hết hạn. Đạn xuyên,
    //    đạn của đợt sau chỉ trúng được mục tiêu khi còn bay, nên chờ thêm một cửa sổ động tác (0,9 s, dài hơn nhịp giữa hai
    //    đợt đạn dài nhất của SkillData, BulletRoundTime 9/18 s; đợt mới có 45012 mới và kéo dài hạn này) là đủ. Đòn
    //    không có đạn thì chờ death_settle_ms sau kết quả cuối;
    //  - tới hạn (reply_ms) mà vẫn không có trúng: "hit-other-target" (còn đạn không biết hạn),
    //    "exploded-no-hit", "bullet-missed" hoặc "no-hit". Kết nối vẫn chạy và TCP giữ thứ tự, nên đây không phải mất gói.
    // Không có ACK, ACK khác 19 hay bằng chứng mâu thuẫn thì không phải ca này (vẫn indeterminate/rejected như cũ).
    const char* no_effect(std::uint64_t now)const{
        if(invalid_||!ack_||*ack_!=19||hit_||missed_dead_)return nullptr;
        if(now>=deadline_)return other_hit_?"hit-other-target":exploded_?"exploded-no-hit":
                                 !bullets_.empty()||bullet_open_?"bullet-missed":"no-hit";
        if(other_hit_){
            if(open_unknown_)return nullptr;
            auto end=std::max({*ack_at_,open_until_,other_at_});
            for(const auto& [id,at]:bullets_)end=std::max(end,at);
            const auto settle=bullets_.empty()&&!bullet_open_?death_settle_ms:basic_attack_action_gap_ms();
            return now>=end&&now-end>=settle?"hit-other-target":nullptr;
        }
        if(bullets_.empty()||bullet_open_||exploded_)return nullptr;
        std::uint64_t end=*ack_at_;
        for(const auto& [id,at]:bullets_)end=std::max(end,at);
        return now>=end&&now-end>=death_settle_ms?"bullet-missed":nullptr;
    }
    bool fallen()const{return fell_at_.has_value();}
    bool own_action()const{return own_action_;}
    std::size_t bullets()const{return bullets_.size();}
    const char* reason()const{return reason_;}
    const auto& ack()const{return ack_;}
    const std::optional<std::uint64_t>& ack_at()const{return ack_at_;}
    const std::optional<ktmcore::protocol::Hit>& hit()const{return hit_;}
    // Kết quả bị từ chối và kết quả đã nhận trước đó, dạng "hit-kind=4 damage=0 hp=1164" (#247). Rỗng khi biên nhận hỏng
    // không phải vì một kết quả đòn (ACK trùng, ACK lạ...).
    std::string rejected_text(char between)const{
        auto text=[&](const char* prefix,const ktmcore::protocol::Hit& h){
            return between+std::string(prefix)+"hit-kind="+std::to_string(h.kind)+between+prefix+"damage="+
                std::to_string(h.amount)+between+prefix+"hp="+std::to_string(h.hp);
        };
        if(!rejected_)return {};
        return text("",*rejected_)+(hit_?text("accepted-",*hit_):std::string());
    }
};
}
