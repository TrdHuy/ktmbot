// Tiêu chí xong của contract thú cưỡi cho economy (AGENTS.md mục "Mã bài"): Mã bài so theo tốc cưỡi, mua bằng bạc theo cách mua
// trang bị, không bao giờ bằng đồng, không bán con đang cần. Giá, cấp chép từ horse.xml và ShopTab 22 của config thật.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
using namespace fake;
namespace e=ktmbot::gameplay::economy;

static c::ItemDef horse(int id,int level,int need,int speed,int price){
    auto d=equip(id,12,1,level,price,{{5,need}});d.price=price;d.ride_speed=speed;return d;
}
static c::ShopOffer sale(int item,int offer,int price,const char* currency,int map){
    c::ShopOffer o;o.map=map;o.npc=700;o.shop=o.tab=22;o.offer=offer;o.item=item;o.price=price;o.currency=currency;o.selections={33};return o;
}
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(24,"city");d->add_map(6,"village");
    d->item_list[1]=horse(1,1,1,30,2400);d->item_list[2]=horse(2,2,60,50,36000);d->item_list[3]=horse(3,3,60,95,1);
    d->item_list[4]=horse(4,1,1,140,1);   // chỉ bán bằng đồng
    d->item_list[5]=horse(5,9,1,10,1);    // bậc mẫu cao mà chậm
    d->offer_list={sale(1,831,2400,"silver",24),sale(2,833,36000,"silver",24),sale(4,5039,1,"coin",24)};
    d->gate_list.push_back({6,1,{50,50},10,24,{60,60}});
    c::NpcService shop;shop.kind=c::NpcServiceKind::shop;shop.npc=700;shop.map=24;shop.shop=22;shop.selections={33};d->service_list={shop};
    return d;
}
using Pairs=std::vector<std::pair<I,int>>;
int main(){try{
    const auto d=data();const e::Wearer low{30,1,1,0,0},high{70,1,1,0,0};
    check(e::slot_by_name("horse")==10&&e::slot_name(10)=="horse","vị trí horse");
    // Mặc con nhanh nhất đủ cấp, không theo bậc của mẫu.
    check(e::better_equipment(*d,low,{},{{11,1},{12,5},{13,3}})==Pairs{{11,10}},"cấp 30: Táo Hồng Mã nhanh hơn con bậc cao mà chậm");
    check(e::better_equipment(*d,high,{},{{11,1,0,10},{13,3}})==Pairs{{13,10}},"cấp 70: đổi sang con nhanh nhất");
    check(e::better_equipment(*d,low,{},{{11,1,0,10},{12,5}}).empty(),"không đổi sang con chậm hơn");
    // Không bán con đang mặc, con nhanh hơn chưa đủ cấp, hay khi chưa mặc con nào; con chậm hơn thì bán.
    check(e::surplus_equipment(*d,low,{{11,1,0,10},{12,5},{13,3}},{})==std::vector<I>{12},"chỉ bán con chậm hơn con đang mặc");
    check(e::surplus_equipment(*d,low,{{11,1}},{}).empty(),"chưa mặc con nào: không bán");
    // Mua: chỉ bạc, đủ cấp, trong trần tiền.
    e::GearShopping shop;shop.slots={10};shop.map_hops={{24,1}};shop.allow_silver=true;shop.max_spend=50000;
    shop.money={{"silver",3000},{"coin",1000000}};shop.need=e::GearShopping::Need::empty_slot;
    auto buy=e::gear_to_buy(*d,high,{},{},shop);
    check(buy&&buy->offer.item==1&&buy->offer.currency=="silver"&&buy->slot==10,"mua con rẻ vừa tiền, không đụng tới đồng");
    shop.money["silver"]=2000;check(!e::gear_to_buy(*d,high,{},{},shop),"không đủ bạc: không mua, dù thừa đồng");
    shop.money["silver"]=40000;shop.need=e::GearShopping::Need::upgrade;
    buy=e::gear_to_buy(*d,high,{},{{11,1,0,10}},shop);check(buy&&buy->offer.item==2,"đủ cấp, đủ tiền: nâng lên con nhanh hơn");
    check(!e::gear_to_buy(*d,low,{},{{11,1,0,10}},shop),"chưa đủ cấp: không mua");
    {   // Outfitter với config mặc định: ô ngựa trống, đứng ở thôn cách thành một chặng, đủ bạc thì giao Buyer mua.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}));
        w.bind(6,100,100,30,1,1,0,60,0,3000);w.now+=12000;w.put({});w.tick(*o);
        check(b.goals.size()==1&&b.goals[0].offer.item==1&&b.goals[0].count==1&&b.goals[0].allow_silver,"mua Mã bài bằng bạc");
    }
    {   // Có sẵn trong túi: mặc (131, vị trí 10), không mua.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}));
        w.bind(6,100,100,30,1,1,0,60,0,3000);w.now+=12000;w.put({goods(9,1)});w.tick(*o);
        check(b.goals.empty()&&w.count(131)==1&&w.sent.back().body.starts_with("17:1:9:1:10:"),"mặc con có sẵn trong túi");
    }
    std::cout<<"economy-mount=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"economy-mount=FAIL "<<e.what()<<"\n";return 1;}}
