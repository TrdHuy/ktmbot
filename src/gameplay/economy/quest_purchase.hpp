#pragma once
// Mua một món ở cửa hàng NPC đang mở, theo đúng ShopOffer lấy từ GameData::offers() (B4: không còn file luật
// cửa hàng ghim SHA). Gói 128 do ktmcore dựng (protocol::Shop::buy); tiền phải trả tính như
// ShopManager.BuyItem (KiemThe/Core/Shop/ShopManager.cs:270-318): t = n * price; t -= discount * t / 100.
// Chỉ bạc khóa (MoneyType 0) và bạc (MoneyType 1); đồng không bao giờ được tiêu.
#include "core_commands.hpp"
#include "contract/economy.hpp"
#include "../../../libs/gametypes/src/contract/state.hpp"
#include "../../../libs/gametypes/src/contract/game_data.hpp"
#include <ktmcore/session/world.hpp>
#include <algorithm>
#include <limits>
#include <string>

namespace ktmbot::gameplay::economy {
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
// Số món trong túi (Site 0, không đang mặc) theo ItemID.
inline std::int64_t bag_count(const ktmcore::session::World& w,std::int64_t item){
    std::int64_t n=0;
    for(const auto& row:w.goods.storage.rows(0))
        if(number(row,7)==0&&number(row,3,-1)<0&&number(row,2)==item)n+=number(row,9);
    return n;
}
inline std::int64_t free_slots(const ktmcore::session::World& w){
    std::int64_t used=0;
    for(const auto& row:w.goods.storage.rows(0))if(number(row,7)==0&&number(row,3,-1)<0)++used;
    return w.character.role.number(25)-used;
}
}
// MoneyType của ShopTab: 0 bạc khóa (RoleData 41), 1 bạc (RoleData 7); -1 nếu không được tiêu.
inline int money_type(const std::string& currency){return currency=="bound_silver"?0:currency=="silver"?1:-1;}
inline int balance_tag(int money){return money==0?41:7;}
inline std::int64_t shop_cost(std::int64_t price,int discount,std::int64_t count){
    std::int64_t t=count*price;
    if(discount>0)t-=discount*t/100;
    return t;
}
// Cửa hàng server đang mở đúng là ShopTab của offer: đúng ShopID, MoneyType, Discount và có đúng một ShopItem
// cùng ID bán đúng ItemID.
inline bool live_offer(const contracts::ShopOffer& o,const ktmcore::protocol::Shop& shop){
    using namespace purchase_detail;
    const auto& tab=shop.tab();
    const int money=money_type(o.currency);
    if(money<0||tab.empty()||number(tab,2)!=o.shop||number(tab,4)!=money||number(tab,5)!=o.discount)return false;
    const auto* rows=list(tab,3);if(!rows)return false;
    int matches=0;
    for(const auto& v:*rows)if(const auto* row=std::get_if<Object>(&v.data)){
        if(number(*row,1)!=o.offer)continue;
        if(number(*row,2)!=o.item)return false;
        ++matches;
    }
    return matches==1;
}
struct ShopPurchase {
    contracts::ShopOffer offer;
    int money=0;
    std::int64_t count=0,cost=0,before_count=0,before_balance=0;
    std::optional<ktmcore::session::WorldEvent::ShopPurchase> receipt;
    Packet packet;
};
// Món có điều kiện danh vọng, phái: cùng luật offer_open với lúc chọn món (contract do-danh-vong).
// Mua thêm tối đa batch món để túi có required món. Không vượt cap (tổng tiền), không vượt số dư, đủ ô trống.
inline std::optional<ShopPurchase> plan_purchase(const contracts::ShopOffer& offer,const contracts::CoreStateView& view,
        const contracts::ProtocolRequest& request,std::int64_t required,std::int64_t batch,std::int64_t cap,
        std::string* why=nullptr){
    auto no=[&](const char* reason)->std::optional<ShopPurchase>{if(why)*why=reason;return std::nullopt;};
    if(!view.fresh_for(view.session)||!contracts::same_authority(request.session,view.session)||!request.valid())
        return no("stale authority");
    const auto& w=*view.server_state;const auto& role=w.character.role;
    const int money=money_type(offer.currency);
    if(money<0||offer.price<0||offer.offer<=0||offer.item<=0||
       !offer_open(offer,view.joined_faction(),repute_levels(w)))return no("offer not purchasable");
    if(role.number(1)!=view.session.role_id||role.number(12)!=offer.map||!live_offer(offer,w.shop))return no("shop tab not verified");
    const auto held=purchase_detail::bag_count(w,offer.item);
    if(held>=required)return no("already held");
    const auto count=std::min<std::int64_t>(required-held,std::max<std::int64_t>(batch,1));
    const auto cost=shop_cost(offer.price,offer.discount,count);
    const auto balance=role.number(balance_tag(money));
    if(cost>cap)return no("spending limit");
    if(cost>balance)return no("insufficient money");
    if(purchase_detail::free_slots(w)<1)return no("insufficient bag slots");
    auto text=w.shop.buy(view.session.role_id,offer.offer,count);
    if(!text)return no("core rejected shop buy");
    auto packet=ascii_packet(128,*text);
    if(!packet)return no("core rejected shop buy");
    return ShopPurchase{offer,money,count,cost,held,balance,{},std::move(*packet)};
}
// Server xác nhận đúng món (128 "0:CountLess:offer"), túi tăng đúng số món, ví giảm đúng số tiền.
inline bool purchased(const ShopPurchase& p,const contracts::CoreStateView& view){
    if(!view.fresh_for(view.session)||!p.receipt||p.receipt->status!=0||p.receipt->offer!=p.offer.offer||
       p.receipt->remaining!=p.before_balance-p.cost)return false;
    const auto& w=*view.server_state;
    return purchase_detail::bag_count(w,p.offer.item)==p.before_count+p.count&&
        w.character.role.number(balance_tag(p.money))==p.before_balance-p.cost;
}
} // namespace ktmbot::gameplay::economy
