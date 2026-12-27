// Ngựa chưa đủ tiền không chiếm tiền của lượt mua gom (KiemTheMobile#243 gặp #287, AGENTS.md "Không cản việc khác").
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
using namespace fake;
namespace e=ktmbot::gameplay::economy;

int main(){try{
    auto d=std::make_shared<Data>();d->add_map(6,"village");
    auto sell=[&](c::ItemDef item,int npc,int price){
        c::ShopOffer o;o.map=6;o.npc=npc;o.shop=o.tab=npc;o.offer=item.id;o.item=item.id;o.price=price;o.currency="silver";o.selections={1};
        d->offer_list.push_back(o);d->item_list[item.id]=std::move(item);
    };
    auto horse=equip(3,12,1,1,2400,{{5,1}});horse.ride_speed=30;
    sell(equip(1,3,1,1,1),701,1);sell(equip(2,8,1,1,1),700,1);sell(horse,702,2400);   // áo ở xa, đai ở tiệm đang đứng, ngựa ở xa
    for(int npc:{700,701,702}){c::NpcService s;s.kind=c::NpcServiceKind::shop;s.npc=s.shop=npc;s.map=6;s.selections={1};d->service_list.push_back(s);}
    d->spots={{6,700,{100,100}},{6,701,{500,500}},{6,702,{500,100}}};
    auto first=[&](I silver){
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),R"("mount_exchange":false)");
        w.bind(6,100,100,30,0,0,0,60,0,silver);w.now+=12000;w.put({});w.tick(*o);
        check(b.goals.size()==1,"mua một món");return b.goals[0].offer.item;
    };
    check(first(500)==2,"chưa đủ tiền mua ngựa: vẫn mua gom đai ở tiệm đang đứng");
    check(first(5000)==2,"đủ tiền mua ngựa: cũng mua gom");
    std::cout<<"economy-mount-budget=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"economy-mount-budget=FAIL "<<e.what()<<"\n";return 1;}}
