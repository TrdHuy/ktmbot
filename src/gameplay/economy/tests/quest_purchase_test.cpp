// Mua theo ShopOffer của GameData (B4): ShopTab đang mở phải khớp ShopID, MoneyType, Discount và ShopItem; gói 128
// do ktmcore dựng; xác nhận bằng biên nhận 128, túi và ví đúng loại tiền.
#include "../quest_purchase.hpp"
#include <iostream>
#include <stdexcept>
using namespace ktmbot;
namespace e=gameplay::economy;
namespace s=ktmcore::serialization;
static s::Value n(std::int64_t i){return s::Value{i};}
static void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
int main(){try{
    ktmcore::session::World w;
    w.bind({{1,n(7)},{5,n(4)},{12,n(6)},{25,n(60)},{41,n(1250)},{7,n(0)}});
    const contracts::SessionIdentity id{"bot","qa",7,1,1};
    const contracts::CoreStateView view{id,&w,10,false};
    const contracts::ProtocolRequest request{id,"economy.buy","purchase-1",1000,true};
    contracts::ShopOffer offer;offer.map=6;offer.npc=6782;offer.shop=offer.tab=201;offer.offer=821;offer.item=128;
    offer.price=1;offer.currency="bound_silver";
    s::Object row{{1,n(821)},{2,n(128)}};
    w.shop.open({{2,n(201)},{3,s::Value{s::List{{row}}}},{4,n(0)},{5,n(0)}});
    check(e::live_offer(offer,w.shop),"ShopTab khớp ShopOffer");
    auto plan=e::plan_purchase(offer,view,request,2,10,100);
    check(bool(plan)&&plan->count==2&&plan->cost==2&&plan->packet.opcode==128,"mua đủ số còn thiếu");
    check(std::string(plan->packet.body.begin(),plan->packet.body.end())=="7:821:2:201:-1","gói 128 dùng mã ShopItem, không phải ItemID");
    check(e::plan_purchase(offer,view,request,5,2,100)->count==2,"mỗi gói tối đa Stack");
    auto wrong=offer;wrong.offer=128;check(!e::plan_purchase(wrong,view,request,2,10,100),"mã ShopItem sai");
    check(!e::plan_purchase(offer,view,request,2,10,1),"trần chi tiêu");
    auto coin=offer;coin.currency="coin";check(!e::plan_purchase(coin,view,request,2,10,100),"không tiêu đồng");
    auto discount=offer;discount.discount=50;check(!e::live_offer(discount,w.shop),"Discount khác ShopTab");
    auto wrong_session=request;wrong_session.session.connection_generation++;
    check(!e::plan_purchase(offer,view,wrong_session,2,10,100),"quyền cũ");
    auto item=[](int db,int count){return s::Object{{1,n(db)},{2,n(128)},{3,n(-1)},{4,n(0)},{7,n(0)},{9,n(count)},{10,n(1)},{11,n(0)}};};
    check(w.goods.storage.replace(0,{item(9,2)}),"túi giả");w.character.role.set(41,1248);
    check(!e::purchased(*plan,view),"chỉ thay đổi túi/ví mà chưa có biên nhận thì chưa đủ");
    plan->receipt=ktmcore::session::WorldEvent::ShopPurchase{0,1248,128};check(!e::purchased(*plan,view),"biên nhận sai món");
    plan->receipt=ktmcore::session::WorldEvent::ShopPurchase{0,1248,821};check(e::purchased(*plan,view),"đúng tiền và đúng món");
    w.character.role.set(41,1249);check(!e::purchased(*plan,view),"trừ tiền sai");
    w.shop.close();check(!e::live_offer(offer,w.shop),"cửa hàng đã đóng");
    {   // Quán bạc (MoneyType 1) có giảm giá: trừ RoleData 7 theo t -= discount * t / 100.
        ktmcore::session::World v;
        v.bind({{1,n(7)},{5,n(4)},{12,n(6)},{25,n(60)},{41,n(3)},{7,n(900)}});
        const contracts::CoreStateView sview{id,&v,10,false};
        auto silver=offer;silver.shop=21;silver.currency="silver";silver.price=10;silver.discount=10;
        v.shop.open({{2,n(21)},{3,s::Value{s::List{{row}}}},{4,n(1)},{5,n(10)}});
        check(e::live_offer(silver,v.shop)&&!e::live_offer(offer,v.shop),"ShopTab bạc chỉ khớp món bạc");
        auto p=e::plan_purchase(silver,sview,request,5,10,1000);
        check(p&&p->count==5&&p->cost==45&&p->before_balance==900,"5 * 10 - 10% = 45 bạc");
        check(v.goods.storage.replace(0,{item(9,5)}),"túi giả");v.character.role.set(7,855);
        p->receipt=ktmcore::session::WorldEvent::ShopPurchase{0,855,821};
        check(e::purchased(*p,sview),"xác nhận bằng bạc thường");
        v.character.role.set(7,4);v.goods.storage.replace(0,{});
        check(!e::plan_purchase(silver,sview,request,10,10,1000),"không đủ bạc");
    }
    {   // Món danh vọng (restricted) ở cửa hàng phái: mua được khi đủ mức và đúng phái, như offer_open.
        ktmcore::session::World v;
        const auto repute=[&](std::int64_t level){
            auto& f=v.character.role.fields;std::erase_if(f,[](const auto& x){return x.first==59;});
            f.push_back({59,s::Value{s::List{{s::Value{s::Object{{1,n(101)},{2,n(level)}}}}}}});};
        v.bind({{1,n(7)},{4,n(1)},{5,n(4)},{12,n(6)},{25,n(60)},{41,n(9000)},{7,n(0)}});
        const contracts::CoreStateView rview{id,&v,10,false};
        auto gear=offer;gear.shop=gear.tab=37;gear.offer=1254;gear.item=12400;gear.price=5000;
        gear.repute=101;gear.repute_level=4;gear.faction=1;gear.restricted=true;
        v.shop.open({{2,n(37)},{3,s::Value{s::List{{s::Object{{1,n(1254)},{2,n(12400)}}}}}},{4,n(0)},{5,n(0)}});
        std::string why;
        repute(4);auto p=e::plan_purchase(gear,rview,request,1,1,9000,&why);
        check(p&&p->count==1&&p->cost==5000,"đủ danh vọng thì mua được");
        repute(3);check(!e::plan_purchase(gear,rview,request,1,1,9000,&why)&&why=="offer not purchasable","thiếu danh vọng");
        repute(4);v.character.role.set(4,7);check(!e::plan_purchase(gear,rview,request,1,1,9000),"cửa hàng phái khác");
        v.character.role.set(4,1);auto honor=gear;honor.other_limits=true;
        check(!e::plan_purchase(honor,rview,request,1,1,9000),"còn điều kiện khác thì không mua");
    }
    std::cout<<"b4-quest-purchase=PASS\n";return 0;
}catch(const std::exception& ex){std::cerr<<ex.what()<<'\n';return 1;}}
