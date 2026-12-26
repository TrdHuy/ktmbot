// Tiêu chí xong của contract thú cưỡi cho economy (AGENTS.md mục "Mã bài"): Mã bài so theo tốc cưỡi, mua bằng bạc theo cách mua
// trang bị, không bao giờ bằng đồng, không bán con đang cần. Giá, cấp chép từ horse.xml và ShopTab 22 của config thật.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
#include <sstream>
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
    // ----- Bạc thường để mua ngựa (AGENTS.md "Bạc thường để mua ngựa") -----
    check(e::exchange_units(939,30000,21,20)==1&&e::exchange_units(10001,30000,22,20)==2,"đổi ít phần nhất đủ bù");
    check(e::exchange_units(0,30000,99,0)==0&&e::exchange_units(-5,30000,99,0)==0,"không thiếu thì không đổi");
    check(e::exchange_units(939,30000,20,20)==0&&e::exchange_units(939,30000,0,0)==0&&e::exchange_units(939,30000,1,0)==1,"giữ uy danh");
    check(e::exchange_units(939,9999,99,0)==0&&e::exchange_units(939,10000,99,0)==1,"đủ bạc khóa dư");
    check(e::exchange_units(50000,99999,99,0)==5&&e::exchange_units(50001,99999,99,0)==0,"một lần tối đa 5 phần");
    shop.need=e::GearShopping::Need::empty_slot;shop.money.clear();
    buy=e::cheapest_mount(*d,high,{},shop);check(buy&&buy->offer.item==1&&buy->slot==10,"con rẻ nhất, không phải con nhanh nhất, không xét số dư");
    check(!e::cheapest_mount(*d,high,{{11,1}},shop)&&!e::cheapest_mount(*d,high,{{11,1,0,10}},shop),"đã có con mặc được");
    check(bool(e::cheapest_mount(*d,low,{{13,3}},shop)),"con chưa đủ cấp không tính là có");
    shop.map_hops={{6,0}};check(!e::cheapest_mount(*d,high,{},shop),"tiệm ngoài tầm");
    // Chủ Thương Hội (NPC 800 của test, từ nhiệm vụ Thương Hội) ở thành 24; bot đứng cạnh.
    const auto city=[&]{
        auto x=data();c::QuestDef q;q.id=9001;q.kind=int(c::QuestKind::firm);q.accept_npc=800;x->quest_list[9001]=q;
        x->spots.push_back({24,800,{100,100}});x->spots.push_back({24,700,{100,100}});return x;
    }();
    struct Run {
        Mover m;Buyer b;World w;std::unique_ptr<g::Outfitter> o;
        Run(std::shared_ptr<Data> x,I prestige,I bound,I silver,const std::string& extra="",int map=24):o(configured(e::make_outfitter(x,{m,b}),extra)){
            w.bind(map,100,100,50,1,1,0,60,bound,silver);w.w().character.role.set(47,prestige);w.now+=12000;w.put({});w.npc(55,800,100,100);
        }
        void money(I bound,I silver,I prestige){auto& r=w.w().character.role;r.set(41,bound);r.set(7,silver);r.set(47,prestige);}
        // Tới lúc gói chọn số tiền đã gửi.
        void to_exchange(){
            w.tick(*o);
            for(auto [menu,choice]:std::vector<std::pair<std::vector<I>,I>>{{{1,2,2525,5,4},5},{{100,200,300,400,500,4},100}}){
                w.menu(*o,55,menu);
                const auto want=w.w().dialog_reply(w.schema,{5,55,{}},choice,-1);check(bool(want),"gói trả lời mẫu");
                w.tick(*o);w.tick(*o);
                check(w.sent.back().body==std::string(want->body.begin(),want->body.end()),"chọn đúng "+std::to_string(choice));
            }
        }
    };
    {   // Đủ uy danh và bạc khóa: mở NPC, chọn 5, chọn 100, rồi mua ngựa bằng bạc vừa đổi.
        Run r(city,21,46904,1481);r.to_exchange();
        check(r.w.recorded("economy.exchange",{"amount=10000","before-silver=1481","before-bound=46904","before-prestige=21"}),"ghi ý định đổi bạc");
        check(r.b.goals.empty()&&r.m.goals.empty(),"chưa có bạc thì chưa mua");
        r.money(36904,11481,20);r.w.tick(*r.o);r.w.tick(*r.o);r.w.tick(*r.o);
        check(r.b.goals.size()==1&&r.b.goals[0].offer.item==1,"đổi xong thì mua ngựa");
    }
    const auto log=[](auto&& f){std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());f();std::cout.rdbuf(old);return out.str();};
    const auto idle=[&](Run& r,const std::string& why){
        for(int i=0;i<5;++i)r.w.tick(*r.o);
        check(r.w.started.empty()&&r.m.goals.empty()&&r.b.goals.empty(),why);
        check(!r.w.with([&](c::GameIo& io){return r.o->wants_turn(io);}),why+": không giữ lượt");
    };
    {Run r(city,20,46904,1481);idle(r,"uy danh 20: giữ cho Hải Tặc");}
    {Run r(city,0,46904,1481);idle(r,"chưa có uy danh");}
    {Run r(city,0,46904,1481,"",6);idle(r,"thiếu uy danh: không đi về thành");}
    {Run r(city,99,10999,1481);idle(r,"bạc khóa phải còn buy_gear_reserve");}
    {Run r(city,99,46904,1481,R"("mount_exchange":false)");idle(r,"tắt mount_exchange");}
    {Run r(city,99,46904,1481,R"("trade_money":"bound")");idle(r,"chỉ dùng bạc khóa");}
    {Run r(data(),99,46904,1481);idle(r,"không có Chủ Thương Hội");}
    {   // Chủ Thương Hội chỉ có ở thôn 6, từ thành 24 không có cổng sang.
        const auto x=std::make_shared<Data>(*city);x->spots={{6,800,{100,100}}};
        Run r(x,99,46904,1481);idle(r,"Chủ Thương Hội ngoài tầm: không đi");
    }
    {   // Bộ não bảo giữ tiền (thiếu thức ăn, tới giờ hẹn Hải Tặc): không đi đổi; hết thì đổi.
        Run r(city,21,46904,1481);r.o->set_signals({true,0,0,false});
        check(log([&]{idle(r,"đang giữ tiền: không đi đổi bạc");}).find("main-mount=")==std::string::npos,"không báo nhầm là thiếu bạc khóa");
        r.o->set_signals({});r.w.w().character.role.set(5,51);r.w.tick(*r.o);r.w.tick(*r.o);
        check(r.w.recorded("economy.npc-open",{"npc=800"}),"hết giữ tiền, có dịp mua: đi đổi");
    }
    {Run r(city,99,46904,2420);r.w.tick(*r.o);check(r.b.goals.size()==1&&r.w.started.empty(),"đủ bạc thường: mua luôn, không đổi");}
    {   // Server từ chối bằng một hội thoại khác: thôi trong phiên, không gửi lại.
        Run r(city,21,46904,1481);r.to_exchange();const auto sent=r.w.sent.size();
        r.w.menu(*r.o,55,{});for(int i=0;i<12;++i)r.w.tick(*r.o);
        check(r.w.sent.size()==sent&&r.b.goals.empty(),"từ chối: không đổi lại");
    }
    {   // Server im lặng: hết giờ thì thôi, vẫn trả lượt.
        Run r(city,21,46904,1481);r.to_exchange();const auto sent=r.w.sent.size();
        for(int i=0;i<12;++i)r.w.tick(*r.o);
        check(r.w.sent.size()==sent&&!r.w.with([&](c::GameIo& io){return r.o->wants_turn(io);}),"im lặng: không đổi lại, trả lượt");
    }
    {   // Nói rõ còn thiếu gì, một dòng tới khi con số đổi; cổng sẵn sàng không vì ngựa mà báo limited.
        Run r(city,0,46904,1481);r.o->set_signals({false,0,145,false});
        const auto text=log([&]{for(int i=0;i<5;++i)r.w.tick(*r.o);});
        const std::string need="main-mount=NEED item=1 price=2400 have=1481 short=939 prestige=0 prestige-need=21 bound=46904 bound-need=11000 reason=prestige";
        check(text.find(need)!=std::string::npos&&text.find("main-mount=",text.find(need)+1)==std::string::npos,"một dòng NEED: "+text);
        check(text.find("main-outfit=READY task=145 result=ready")!=std::string::npos,"cổng sẵn sàng không xét ngựa: "+text);
        r.w.put({goods(9,1,1,10)});
        check(log([&]{for(int i=0;i<3;++i)r.w.tick(*r.o);}).find("main-mount=READY")!=std::string::npos,"có ngựa rồi: READY");
    }
    {Run r(city,99,9000,1481);check(log([&]{r.w.tick(*r.o);}).find("reason=bound_silver")!=std::string::npos,"thiếu bạc khóa");}
    {Run r(data(),99,46904,1481);check(log([&]{r.w.tick(*r.o);}).find("reason=far")!=std::string::npos,"không có Chủ Thương Hội trong tầm");}
    {   // Chưa đủ tiền mua ngựa thì cường hóa bằng bạc thường vẫn làm (chỉ giữ buy_gear_reserve).
        const auto x=std::make_shared<Data>(*city);
        x->item_list[20]=equip(20,3,1,1,1);x->table.type_rate={{3,100}};x->table.enhance_value={{1,400}};
        c::ItemDef stone;stone.id=184;stone.genre=18;stone.detail=1;stone.particular=1;stone.value=360;stone.price=1;x->item_list[184]=stone;
        c::NpcService forge;forge.kind=c::NpcServiceKind::enhance;forge.npc=790;forge.map=24;x->service_list.push_back(forge);
        x->spots.push_back({24,790,{100,100}});
        Run r(x,0,0,1481,R"("enhance_targets":"weapon_then_others")");r.w.npc(56,790,100,100);
        std::vector<s::Object> bag{goods(1,20,1,1)};for(I db=50;db<54;++db)bag.push_back(goods(db,184));
        r.w.put(bag);r.w.tick(*r.o);
        check(r.w.recorded("economy.npc-open",{"npc=790"}),"thiếu tiền mua ngựa không hoãn cường hóa");
    }
    std::cout<<"economy-mount=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"economy-mount=FAIL "<<e.what()<<"\n";return 1;}}
