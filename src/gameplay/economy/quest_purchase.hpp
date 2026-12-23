#pragma once
// A deliberately narrow B4 capability: a reviewed, unlimited bound-silver
// NPC shop offer. The parent worker owns interaction, durable intent and send.
// No DB queries or QA oracle data reach this code.
#include "core_commands.hpp"
#include "../../../libs/gametypes/src/contract/state.hpp"
#include <ktmcore/session/world.hpp>
#include <algorithm>
#include <limits>
#include <string>

namespace ktmbot::gameplay::economy {
struct QuestShopRule {
    int map=0,npc=0,item=0,offer=0,tab=0;
    std::int64_t choice=0,price=0,max_spend=0;
    std::string config_sha,choice_label;
    int currency=0; // server MoneyType: 0 bound silver, 1 silver
    bool valid()const {
        return map>0&&npc>0&&item>0&&offer>0&&tab>0&&(currency==0||currency==1)&&choice<0&&choice>=INT32_MIN&&
            price>0&&price<=INT32_MAX&&max_spend>=price&&max_spend<=INT32_MAX&&
            config_sha.size()==64&&config_sha.find_first_not_of("0123456789abcdef")==std::string::npos&&
            !choice_label.empty()&&choice_label.size()<=256;
    }
};
namespace purchase_detail {
using Object=ktmcore::serialization::Object;
using List=ktmcore::serialization::List;
inline std::int64_t number(const Object& row,int tag,std::int64_t fallback=0){
    for(const auto& [key,value]:row)if(key==tag){if(auto v=std::get_if<std::int64_t>(&value.data))return *v;return fallback;}
    return fallback;
}
inline const List* list(const Object& row,int tag){
    for(const auto& [key,value]:row)if(key==tag)return std::get_if<List>(&value.data);return nullptr;
}
inline std::optional<inventory::Assets> assets(const contracts::CoreStateView& view,std::uint64_t sequence){
    if(!view.fresh_for(view.session)||!sequence)return {};
    const auto& w=*view.server_state;const auto& r=w.character.role;
    if(r.number(1)!=view.session.role_id||r.number(25)<=0)return {};
    inventory::Assets a;a.session=view.session;a.sequence=sequence;a.server_observed=true;
    // The role load and subsequent core inventory events supply the complete
    // bag, including worn items, and current money fields (RoleData 7,41).
    a.full_bag=a.full_wallet=a.full_equipment=true;a.resync_required=false;a.bag_capacity=r.number(25);
    a.money={{0,r.number(41)},{1,r.number(7)}};
    for(const auto& row:w.goods.storage.rows(0)){
        inventory::Item i;i.db_id=number(row,1);i.template_id=number(row,2);i.slot=number(row,3);
        i.forge=number(row,4);i.site=number(row,7);i.count=number(row,9);i.binding=number(row,10);i.index=number(row,11);
        if(!a.items.emplace(i.db_id,i).second)return {};
    }
    if(!a.complete_for(view.session))return {};
    return a;
}
}
inline bool reviewed_offer(const QuestShopRule& rule,const ktmcore::protocol::Shop& shop){
    using namespace purchase_detail;
    if(!rule.valid())return false;
    const auto& tab=shop.tab();
    // Only the reviewed silver currency, no discount or special currency. The
    // offer must match both the shop-entry ID and the actual item template.
    // ShopTab.MoneyType 0 is omitted on the wire, so absent reads as 0.
    if(number(tab,2)!=rule.tab||number(tab,4)!=rule.currency||number(tab,5)!=0)return false;
    const auto* rows=list(tab,3);if(!rows)return false;
    int matches=0;
    for(const auto& v:*rows)if(const auto* row=std::get_if<Object>(&v.data)){
        if(number(*row,1)!=rule.offer)continue;
        if(number(*row,2)!=rule.item)return false;
        for(int tag:{5,7,8,9,10,11,12,13,14})if(number(*row,tag)!=-1)return false;
        ++matches;
    }
    return matches==1;
}
struct QuestPurchase {
    QuestShopRule rule;
    std::int64_t count=0,before_count=0,before_balance=0;
    std::optional<ktmcore::session::WorldEvent::ShopPurchase> receipt;
    Packet packet;
};
inline std::optional<QuestPurchase> plan_quest_purchase(const QuestShopRule& rule,
        const contracts::CoreStateView& view,const contracts::ProtocolRequest& request,
        std::int64_t required,std::uint64_t sequence){
    if(!view.fresh_for(view.session)||!contracts::same_authority(request.session,view.session)||
       !rule.valid()||required<=0||required>=10000||view.server_state->character.role.number(12)!=rule.map||
       !reviewed_offer(rule,view.server_state->shop))return {};
    auto before=purchase_detail::assets(view,sequence);if(!before)return {};
    const auto held=before->bag_count(rule.item);
    if(held<0||held>=required)return {};
    const auto count=required-held;
    if(count>rule.max_spend/rule.price)return {};
    Quote q;q.action=Action::shop_buy;q.config_sha=rule.config_sha;q.server_offer_observed=true;
    q.server_offer_key="shop:"+std::to_string(rule.tab)+":"+std::to_string(rule.offer);
    q.debit.currency[rule.currency]=count*rule.price;q.target_template=rule.item;q.target_count=count;
    // Conservative one free slot per purchased item, no guessed stack capacity.
    q.minimum_free_slots=count;
    Policy policy;policy.permitted=true;policy.spending_limit[rule.currency]=rule.max_spend;
    Journal journal;
    if(!journal.prepare(request,q,*before,policy))return {};
    auto packet=shop_buy(*journal.active(),view.server_state->shop,rule.offer,count,128);
    if(!packet)return {};
    return QuestPurchase{rule,count,held,before->money.at(rule.currency),{},std::move(*packet)};
}
inline bool purchased(const QuestPurchase& p,const contracts::CoreStateView& view,std::uint64_t sequence){
    if(!p.rule.valid()||p.count<=0||p.count>p.rule.max_spend/p.rule.price||
       p.before_balance<p.count*p.rule.price||p.before_count<0||p.before_count>INT64_MAX-p.count||
       !p.receipt||p.receipt->status!=0||p.receipt->offer!=p.rule.offer||
       p.receipt->remaining!=p.before_balance-p.count*p.rule.price)return false;
    auto after=purchase_detail::assets(view,sequence);if(!after)return false;
    return after->bag_count(p.rule.item)==p.before_count+p.count&&
        after->money.at(p.rule.currency)==p.before_balance-p.count*p.rule.price;
}
} // namespace ktmbot::gameplay::economy
