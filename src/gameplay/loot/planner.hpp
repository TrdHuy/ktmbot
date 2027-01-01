#pragma once

#include "../../../libs/gametypes/src/contract/budget.hpp"
#include "../../../libs/gametypes/src/contract/capability.hpp"
#include <ktmcore/gameplay/pickup.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <ktmcore/session/world.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <map>
#include <set>
#include <sstream>
#include <span>
#include <string>
#include <utility>

namespace ktmbot::gameplay::loot {

struct LootRule {
    int item=0;
    bool equipment=false;
    int max_stack=0;
    std::string source_sha;
    bool valid()const {
        return item>0&&max_stack>0&&source_sha.size()==64&&
            source_sha.find_first_not_of("0123456789abcdef")==std::string::npos;
    }
};
// Selection policy is explicit. Metadata/permissions come from the reviewed
// normal monster-drop catalog; this initial capability takes one owned item.
struct LootPolicy {
    ktmcore::gameplay::PickupRules selection{};
    std::uint64_t reply_ms=0,request_gap_ms=0;
    unsigned max_requests=0;
    std::map<int,LootRule> items;
    std::set<std::pair<int,int>> permissions;
    // B4: dựng từ GameData (mọi vật phẩm có ItemDef), không ràng buộc map x vật phẩm; permissions bỏ qua.
    bool any_map=false;
    bool allowed(int map,int item)const{return any_map?items.contains(item):permissions.contains({map,item});}
    bool valid()const {
        // Khoảng cách nhặt tối thiểu 500 như LastPickUpDropItemTicks của server (GoodsPackManager).
        if(!selection.enabled||selection.radius<=0||selection.radius>6000||
           selection.minimum_level<0||selection.minimum_level>20||
           selection.minimum_stars < -1||selection.minimum_stars>100||
           (!selection.crystals&&!selection.equipment&&!selection.other)||
           reply_ms<1000||reply_ms>60000||request_gap_ms<500||request_gap_ms>60000||
           !max_requests||max_requests>1024||items.empty()||items.size()>4096||
           (!any_map&&permissions.empty())||permissions.size()>16384)return false;
        for(const auto& [map,item]:permissions)if(map<=0||!items.contains(item))return false;
        for(const auto& [id,rule]:items){
            if(id!=rule.item||!rule.valid())return false;
            if(any_map)continue;
            bool allowed=false;for(const auto& [map,item]:permissions)allowed|=item==id;
            if(!allowed)return false;
        }
        return true;
    }
    static std::optional<LootPolicy> parse(std::string_view text){
        LootPolicy out;bool limit=false,filter=false;std::istringstream input{std::string(text)};
        std::string line;
        while(std::getline(input,line)){
            std::istringstream row(line);std::string kind,extra;if(!(row>>kind))continue;
            if(kind=="limit"){
                if(limit||!(row>>out.selection.radius>>out.reply_ms>>out.request_gap_ms>>out.max_requests)||(row>>extra))return {};
                limit=true;
            }else if(kind=="filter"){
                int crystals,equipment,other;
                if(filter||!(row>>crystals>>out.selection.minimum_level>>equipment>>out.selection.minimum_stars>>other)||
                   (row>>extra)||crystals<0||crystals>1||equipment<0||equipment>1||other<0||other>1)return {};
                filter=true;out.selection.crystals=crystals;out.selection.equipment=equipment;out.selection.other=other;
            }else if(kind=="item"){
                LootRule rule;int equipment;
                if(!(row>>rule.item>>equipment>>rule.max_stack>>rule.source_sha)||(row>>extra)||
                   equipment<0||equipment>1||out.items.size()>=4096)return {};
                rule.equipment=equipment;
                if(!out.items.emplace(rule.item,std::move(rule)).second)return {};
            }else if(kind=="map"){
                int map,item;if(!(row>>map>>item)||(row>>extra)||out.permissions.size()>=16384||
                    !out.permissions.emplace(map,item).second)return {};
            }else return {};
        }
        out.selection.enabled=limit&&filter;
        return out.valid()?std::optional{std::move(out)}:std::nullopt;
    }
};
namespace loot_detail {
using Object=ktmcore::serialization::Object;
using Item=ktmcore::protocol::Item;
inline std::optional<std::int64_t> number(const Object& row,int tag){
    std::optional<std::int64_t> out;
    for(const auto& [key,value]:row)if(key==tag){
        if(out)return {};const auto* n=std::get_if<std::int64_t>(&value.data);if(!n)return {};out=*n;
    }
    return out;
}
inline std::optional<Item> item(const Object& row){
    for(int tag:{1,2,3,4,7,9,10,11}){
        auto n=number(row,tag);if(!n||*n<INT32_MIN||*n>INT32_MAX)return {};
    }
    Item out{*number(row,1),*number(row,2),*number(row,3),*number(row,4),
        *number(row,7),*number(row,9),*number(row,10),*number(row,11)};
    if(out.db<=0||out.id<=0||out.slot < -1||out.forge<0||out.site!=0||out.count<=0||
       out.binding<0||out.binding>1||out.index < -1||(out.slot==-1&&out.index<0))return {};
    return out;
}
inline bool same_instance(const Item& a,const Item& b){
    return a.db==b.db&&a.id==b.id&&a.slot==b.slot&&a.forge==b.forge&&a.site==b.site&&
        a.binding==b.binding&&a.index==b.index;
}
using Inventory=std::map<std::int64_t,Item>;
inline std::optional<Inventory> inventory(const ktmcore::session::World& world){
    Inventory out;std::set<std::int64_t> bag_indices;
    for(const auto& row:world.goods.storage.rows(0)){
        auto value=item(row);if(!value||out.size()>=4096||!out.emplace(value->db,*value).second)return {};
        if(value->slot==-1&&!bag_indices.insert(value->index).second)return {};
    }
    return out;
}
inline std::string hex(std::string_view s){
    constexpr char digits[]="0123456789abcdef";std::string out;out.reserve(s.size()*2);
    for(unsigned char b:s){out+=digits[b>>4];out+=digits[b&15];}return out;
}
}
struct PackSnapshot {
    std::int64_t auto_id=0,owner=0,item=0,x=0,y=0,created_ms=0,team=0,count=0,stars=0,forge=0;
    bool operator==(const PackSnapshot&)const=default;
};
// team: mã đội mình đang ở, chỉ khi được chỉ định món (Looter::take): server cho cả đội nhặt món mang mã đội đó ngay
// (GoodsPackManager.CanOpenGoodsPack). -1 thì chỉ món của mình.
inline std::optional<PackSnapshot> observed_pack(const ktmcore::state::Entity& row,
                                                const contracts::SessionIdentity& session,
                                                std::int64_t team=-1){
    using loot_detail::number;
    for(int tag:{1,2,3,4,5,6,7,9,10,11})if(!number(row.fields,tag))return {};
    PackSnapshot p{*number(row.fields,2),*number(row.fields,1),*number(row.fields,5),
        *number(row.fields,3),*number(row.fields,4),*number(row.fields,6),*number(row.fields,7),
        *number(row.fields,9),*number(row.fields,10),*number(row.fields,11)};
    // Một gói có thể chứa nhiều cái (thẻ 9): trùm Vượt ải gia tộc rơi 50 Đồng Tiền Cổ một gói. Chưa cường hóa.
    // Ownership is observed, never inferred from a kill or a team membership.
    if(p.auto_id<=0||p.auto_id>INT32_MAX||(p.owner!=session.role_id&&(team<0||p.team!=team))||p.item<=0||p.item>INT32_MAX||
       p.x<0||p.x>INT32_MAX||p.y<0||p.y>INT32_MAX||p.created_ms<=0||p.team < -1||p.team>INT32_MAX||
       p.count<=0||p.count>INT32_MAX||p.stars<0||p.stars>INT32_MAX||p.forge!=0)return {};
    return p;
}

struct LootCommand {
    contracts::ProtocolRequest request;
    ktmcore::session::PlayAction action;
    std::int64_t auto_id{}, goods_id{};
    PackSnapshot pack;
};
struct LootPlan {
    contracts::CapabilityResult result;
    std::optional<ktmcore::gameplay::Position> approach;
    std::int64_t approach_id = 0;   // đồ rơi cần đi tới (approach)
    std::optional<LootCommand> command;
};

// GameServer's command 150 is role:autoID:goodsID. Rather than defining a
// second wire encoder, return the official ktmcore::session::PlayAction::take.
// Worker/Chat0 dispatches it via ktmcore::session::perform() exactly once.
[[nodiscard]] inline LootPlan plan_pickup(const contracts::CoreStateView& observed,
                                           const contracts::WorkerBudget& budget,
                                           ktmcore::gameplay::Pickup& picker,
                                           std::span<const ktmcore::gameplay::Drop> observed_drops,
                                           const ktmcore::gameplay::BagCatalog& catalog,
                                           ktmcore::gameplay::Goods inventory,
                                           const ktmcore::gameplay::PickupRules& rules,
                                           bool fighting, bool idle,
                                           std::uint64_t now_ms,
                                           std::uint64_t deadline_ms,
                                           std::string intent_id,
                                           std::int64_t team=-1) {
    LootPlan plan;
    if (!budget.can_dispatch(observed)) { plan.result.reason = "worker/state gate rejected loot"; return plan; }
    const auto& world = *observed.server_state;
    const auto& role = world.character.role;
    using loot_detail::number;
    const auto actor=number(role.fields,1),map=number(role.fields,12),hp=number(role.fields,16),
        x=number(role.fields,13),y=number(role.fields,14),capacity=number(role.fields,25);
    if (actor!=observed.session.role_id||!map||*map<=0||!hp||*hp<=0||!x||!y||
        *x<0||*x>INT32_MAX||*y<0||*y>INT32_MAX||!capacity||*capacity<=0||*capacity>INT32_MAX||
        now_ms>INT64_MAX||deadline_ms <= now_ms ||
        intent_id.empty()) {
        plan.result.reason = "invalid loot/map authority or deadline";
        return plan;
    }
    auto current_inventory=loot_detail::inventory(world);
    if(!current_inventory||current_inventory->size()!=inventory.size()){
        plan.result.reason="pickup inventory projection mismatch";return plan;
    }
    std::int64_t occupied=0;std::set<std::int64_t> ids;
    for(const auto& row:inventory){
        auto actual=current_inventory->find(row.db);
        if(actual==current_inventory->end()||!ids.insert(row.db).second||
           !loot_detail::same_instance(row,actual->second)||row.count!=actual->second.count){
            plan.result.reason="pickup inventory projection mismatch";return plan;
        }
        occupied+=row.slot<0;
    }
    // Pinned ProcessGetThing requires IsHaveSpace(1), including stack merges.
    if(occupied>=*capacity){plan.result.reason="observed server bag capacity exhausted";return plan;}
    // GameServer accepts a pickup at <=100 units; Client prefers <=50.
    // Select within the configured scan radius, then approach before dispatch.
    if (rules.radius < 0) { plan.result.reason = "invalid pickup search radius"; return plan; }
    const ktmcore::gameplay::Position hero{float(role.number(13)),float(role.number(14))};
    const auto auto_id = picker.choose(std::int64_t(now_ms),hero,observed_drops,
                                        catalog,inventory,rules,fighting,idle);
    if (auto_id <= 0) { plan.result.reason = "no eligible nearby server drop"; return plan; }
    auto it = std::find_if(observed_drops.begin(),observed_drops.end(),[&](const auto& d){
        return d.id == auto_id;
    });
    if (it == observed_drops.end() || it->item <= 0) {
        plan.result.reason = "selected drop is invalid";
        return plan;
    }
    // Require an actual server-authored drop in ktmcore::session::World. Some
    // incoming drops first sit in .pending. The host must explicitly call
    // population.packs.advance(); advance_objects() does NOT advance drops.
    if (!world.population.packs.live.contains(auto_id)) {
        plan.result.reason = "server drop not committed to active scene";
        return plan;
    }
    // A mismatch is an unsafe projection; request a fresh snapshot instead.
    const auto& pack = world.population.packs.live.at(auto_id);
    const auto actual=pack?observed_pack(*pack,observed.session,team):std::nullopt;
    if (!actual||actual->auto_id!=auto_id||actual->item!=it->item||
        !catalog.contains(it->item)||!std::isfinite(it->point.x)||!std::isfinite(it->point.y)||
        it->point.x!=float(actual->x)||it->point.y!=float(actual->y)||it->stars!=actual->stars) {
        plan.result.reason = "server drop contents, ownership or coordinates mismatch";
        return plan;
    }
    if ((hero-it->point).length() > 50) {
        plan.approach = it->point;
        plan.approach_id = auto_id;
        plan.result.phase = contracts::CapabilityPhase::ready;
        plan.result.reason = "approach selected drop using B1 movement";
        return plan;
    }
    ktmcore::session::PlayAction action{ktmcore::session::PlayAction::Kind::take};
    action.db = auto_id;
    action.id = it->item;
    contracts::ProtocolRequest request{observed.session,"b1.loot.take",std::move(intent_id),
                                       deadline_ms,true};
    if (!request.valid()) { plan.result.reason = "invalid pickup authority"; return plan; }
    plan.command = LootCommand{std::move(request),std::move(action),auto_id,it->item,*actual};
    plan.result.phase = contracts::CapabilityPhase::ready;
    plan.result.reason = "loot request prepared; server inventory not verified";
    return plan;
}
} // namespace ktmbot::gameplay::loot
