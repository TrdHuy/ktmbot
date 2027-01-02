#pragma once
// Chọn chiêu tấn công cho Hunter và Duelist: cùng một luật (AGENTS.md combat), tách từ hunter.cpp để hai bên không lệch nhau.
#include "contract/blast.hpp"
#include "contract/combat.hpp"
#include "quest_hunt.hpp"
#include <algorithm>
#include <charconv>
#include <functional>
#include <set>
#include <string_view>
#include <vector>

namespace ktmbot::gameplay::combat {
// cast_shortage với nội lực server thật sự trừ: chiêu cho mượn tốn ít hơn config (KiemTheMobile#517). dojo rỗng thì y như cast_shortage.
inline std::optional<int> shortage(const contracts::GameData& data,const std::optional<contracts::DojoDef>& dojo,const contracts::CoreStateView& view,
        const LearnedRow& row,const Vitals& vitals){
    constexpr int not_enough_mana=3;   // KTSkillManager.UseSkillResult
    const auto code=cast_shortage(data,row.id,row.level,row.bonus,vitals);
    if(code!=not_enough_mana||!dojo)return code;
    const auto cost=data.skill(row.id)->cost[std::size_t(row.level+row.bonus-1)];
    return vitals.mp<trial_cost(*dojo,view.dojo,row.id,row.lent,cost,view.server_state->character.role.number(19))?code:std::nullopt;
}
inline int number_of(std::string_view text){int n=0;(void)std::from_chars(text.data(),text.data()+text.size(),n);return n;}
inline std::vector<int> configured_skills(const contracts::BehaviorConfig& config,std::string_view key){
    std::vector<int> out;for(const auto& v:config.list(key))out.push_back(number_of(v));return out;}
struct Candidate { int id=0,range=0,type=5,weapon=0,max_level=1,require=0; bool plain=false; LearnedRow learned; };   // plain: đòn thường
// Trạng thái server báo đủ để biết kỹ năng nào dùng được (contract CastContext).
// Trong Thiên Võ Đường: phái, nhánh đang thử lấy ở 50155, vì đổi phái thử giữa phiên server không gửi lại thẻ 4, 45 (thấy trên server thử, KiemTheMobile#517).
inline CastContext cast_context(const contracts::GameData& data,const contracts::BehaviorConfig& config,const contracts::CoreStateView& view,const std::vector<LearnedRow>& learned){
    CastContext ctx;const auto& world=*view.server_state;const auto& role=world.character.role;const auto role_id=view.session.role_id;
    const auto* trial=view.trying()&&view.dojo->faction>0?view.dojo:nullptr;
    for(const auto& l:learned)ctx.learned[l.id]=l.level;
    ctx.faction=trial?trial->faction:int(role.number(4));
    for(const auto& row:world.goods.storage.rows(0)){
        // GoodsData.Using == emEQUIPPOS_WEAPON (3): vũ khí đang mặc; loại vũ khí là ItemData.Category.
        if(wire::number(row,3,-1)!=3)continue;
        const auto* item=data.item(int(wire::number(row,2)));
        ctx.weapon_category=item?item->category:-1;
    }
    // Nhánh như Builder chọn (AGENTS build): nhánh server đã ghi (RoleData.SubID, trường 45); chưa có thì build_branch
    // khác 0 và phái có nhánh đó; nếu không, nhánh có kỹ năng riêng đã học; chưa có thì theo build_branch_auto.
    for(const auto& f:data.factions())if(f.id==ctx.faction&&!f.routes.empty()){
        const int current=trial?trial->route:int(role.number(45)),wanted=int(config.integer("build_branch"));
        for(const auto& r:f.routes)if(current>0&&r.id==current)ctx.route=r.id;
        for(const auto& r:f.routes)if(!ctx.route&&wanted>0&&r.id==wanted)ctx.route=r.id;
        auto only=[&](int skill,const contracts::FactionRoute& mine){
            for(const auto& r:f.routes)if(&r!=&mine&&std::find(r.skills.begin(),r.skills.end(),skill)!=r.skills.end())return false;
            return true;
        };
        for(const auto& r:f.routes)for(int id:r.skills)
            if(!ctx.route&&ctx.learned.contains(id)&&ctx.learned.at(id)>0&&only(id,r))ctx.route=r.id;
        const auto& by=config.choice("build_branch_auto");
        for(const auto& r:f.routes)
            if(!ctx.route&&((by=="physical"&&r.physical)||(by=="magic"&&!r.physical)))ctx.route=r.id;
        if(!ctx.route)ctx.route=f.routes[std::size_t(role_id>0?role_id:0)%f.routes.size()].id;
    }
    return ctx;
}
// Chiêu tấn công của phái, không có đòn thường, theo hunt_skill_order rồi tới chỉ định của người quản lý (choose_skills).
// measured: thứ tự theo sát thương đo được; không có thì như strongest.
inline std::vector<int> faction_skills(const contracts::GameData& data,const contracts::BehaviorConfig& config,const CastContext& ctx,
        const std::function<std::vector<int>(const std::vector<int>&)>& measured={}){
    auto ids=attack_skills(data,ctx);
    if(data.basic_attack()&&!ids.empty())ids.pop_back();
    const auto& order=config.choice("hunt_skill_order");
    const auto chosen=[&](const std::vector<int>& in){
        return choose_skills(in,order=="basic_only"?std::vector<int>{}:configured_skills(config,"skill_priority"),configured_skills(config,"skill_off"));};
    if(order=="measured")return chosen(measured?measured(ids):ids);
    if(order!="route_order")return chosen(ids);
    const contracts::FactionRoute* route=nullptr;
    const auto factions=data.factions();
    for(const auto& f:factions)if(f.id==ctx.faction)for(const auto& r:f.routes)if(r.id==ctx.route)route=&r;
    if(route)std::stable_sort(ids.begin(),ids.end(),[&](int a,int b){
        const auto rank=[&](int id){return std::find(route->skills.begin(),route->skills.end(),id);};return rank(a)<rank(b);});
    return chosen(ids);
}
// Thêm đòn thường theo loại vũ khí và đòn thường GameData vào sau ids; bỏ chiêu chưa học và chiêu không có tầm.
inline std::vector<Candidate> attack_candidates(const contracts::GameData& data,const CastContext& ctx,const std::vector<LearnedRow>& learned,
        std::vector<int> ids){
    const auto* basic=data.basic_attack();
    if(basic)ids.push_back(basic->id);
    std::vector<int> extra;
    if(ctx.weapon_category>0&&ctx.weapon_category!=11){
        std::set<int> routed;
        for(const auto& f:data.factions())for(const auto& r:f.routes)routed.insert(r.skills.begin(),r.skills.end());
        for(const auto& l:learned){
            const auto* def=data.skill(l.id);
            if(!def||routed.contains(l.id)||(basic&&basic->id==l.id)||!def->damage||!def->target_enemy||
               def->type==3||def->type==-1||def->aura||def->weapon_limit!=ctx.weapon_category||
               (def->horse_limit&&ctx.riding))continue;
            if(std::find(ids.begin(),ids.end(),l.id)==ids.end())extra.push_back(l.id);
        }
        auto at=basic&&!ids.empty()&&ids.back()==basic->id?ids.end()-1:ids.end();
        ids.insert(at,extra.begin(),extra.end());
    }
    std::vector<Candidate> out;
    for(int id:ids){
        auto row=std::find_if(learned.begin(),learned.end(),[&](const auto& l){return l.id==id;});
        if(row==learned.end())continue;   // server chưa báo đã học (45000): không dùng
        Candidate c;c.id=id;c.learned=*row;
        c.plain=(basic&&basic->id==id)||std::find(extra.begin(),extra.end(),id)!=extra.end();
        if(const auto* def=data.skill(id)){
            c.range=def->range;c.type=def->type>0?def->type:5;c.weapon=def->weapon_limit;
            c.max_level=std::max(def->max_level,1);c.require=def->require_level;
        }
        if(basic&&basic->id==id){c.range=basic->range;if(!data.skill(id)){c.weapon=11;c.require=basic->min_level;}}
        if(c.range<=20||c.range>1000)continue;
        out.push_back(c);
    }
    return out;
}
} // namespace ktmbot::gameplay::combat
