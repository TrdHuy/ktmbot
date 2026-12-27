// Tiêu chí xong của contract do-danh-vong (economy/AGENTS.md, mục "Đồ danh vọng"). Chỉ build khi bật
// -DKTMBOT_REPUTE_CRITERIA=ON; PR cài đặt bỏ cờ. Dữ liệu chép từ config server thật (ktmbot-qa/bundle/resources,
// đối chiếu ngày 25/12/2026), mỗi dòng ghi nguồn; dòng "giả" là dữ liệu dựng cho một nhánh luật. Đây là dữ liệu test,
// không phải danh sách bot dùng lúc chạy. Bản chạy trên chính config thật: tests/repute_real_config_test.cpp.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
#include <sstream>
using namespace fake;
namespace e=ktmbot::gameplay::economy;

// KT_Item/Crafting/pendant.xml: bội danh vọng Nghĩa Quân (DetailType 11, Genre 2, ListReqProp 5 cấp, 8 giới tính).
static c::ItemDef pendant(int id,int level,int req,int price){
    auto d=equip(id,11,1,level,1,{{5,req},{8,0}});d.genre=2;d.price=price;return d;
}
// Món bán ở NPC Quân Nhu 2711 (MapConfig/shiguzhen/npcs.xml, map 6), lựa chọn 1 (NPC/Common/QuanQuanNhu.lua).
static c::ShopOffer quan(int item,int shop,int offer,int price,int repute,int level,int faction){
    c::ShopOffer o;o.map=6;o.npc=2711;o.shop=o.tab=shop;o.offer=offer;o.item=item;o.price=price;o.currency="silver";
    o.selections={1};o.bind=1;o.repute=repute;o.repute_level=level;o.faction=faction;
    o.restricted=repute!=-1||faction!=0;return o;
}

static std::shared_ptr<Data> real(){
    auto d=std::make_shared<Data>();
    d->add_map(6,"village");
    d->item_list[12440]=pendant(12440,4,34,1500);   // Ngọc Thiền Bội
    d->item_list[12441]=pendant(12441,5,44,3000);   // Long Ngư Bội
    d->item_list[3820]=pendant(3820,2,10,1);         // giả: bội thường cấp 2
    d->offer_list={
        quan(12440,46,1294,1500,101,2,7),   // ShopItem 1294, ShopTab 46 Cái Bang-Nhiệm vụ môn phái
        quan(12441,46,1295,3000,101,3,7),   // ShopItem 1295
        quan(12440,37,1180,1500,101,2,1),   // giả: cùng vật phẩm ở ShopTab 37 (phái 1)
        quan(12440,46,2001,1500,201,1,7),   // giả: cùng vật phẩm cần danh vọng loại khác (201)
        quan(3820,46,9003,1,-1,-1,7)};      // giả: món thường của cửa hàng phái
    auto honor=quan(12441,46,9001,3000,-1,-1,7);honor.other_limits=true;d->offer_list.push_back(honor);   // giả: cần Honor
    c::FactionRoute palm;palm.id=1;palm.name="Chưởng Cái";
    c::FactionDef f;f.id=7;f.name="Cái Bang";f.element=4;f.routes={palm};d->faction_list={f};
    for(int shop:{46,37}){
        c::NpcService s;s.kind=c::NpcServiceKind::shop;s.npc=2711;s.map=6;s.shop=shop;s.selections={1};s.faction=shop==46?7:1;
        d->service_list.push_back(s);
    }
    d->spots={{6,2711,{6370,3330}}};
    d->table.type_rate={{11,150}};d->table.level_rate={{1,5},{2,10},{3,20},{4,30},{5,40}};
    return d;
}
// RoleData.Repute (role tag 59): List<ReputeInfo{1 DBID, 2 Level, 3 Exp}>.
static void repute(World& w,std::vector<std::pair<I,I>> levels){
    s::List list;for(auto [id,lv]:levels)list.push_back(s::Value{s::Object{{1,n(id)},{2,n(lv)},{3,n(0)}}});
    auto& f=w.w().character.role.fields;std::erase_if(f,[](const auto& p){return p.first==59;});f.push_back({59,s::Value{list}});
}
static std::string logged(auto&& f){std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());f();std::cout.rdbuf(old);return out.str();}

int main(){try{
    const auto d=real();
    const auto& offers=d->offer_list;
    auto offer=[&](int id)->const c::ShopOffer&{for(auto& o:offers)if(o.offer==id)return o;throw std::runtime_error("offer");};

    // ----- Quy tắc thuần -----
    {
        World w;w.bind(6,100,100,34,7,1);
        repute(w,{{101,2},{201,5}});
        auto& f=w.w().character.role.fields;
        for(auto& [tag,v]:f)if(tag==59)std::get<s::List>(v.data).push_back(s::Value{s::Object{{1,n(301)}}});   // thiếu Level
        check(e::repute_levels(w.w())==std::map<int,int>{{101,2},{201,5}},"repute_levels: DBID -> Level, mục thiếu Level bỏ qua");
        World none;none.bind(6,100,100,34,7,1);
        check(e::repute_levels(none.w()).empty(),"chưa có danh vọng: rỗng");
    }
    check(e::offer_open(offer(1294),7,{{101,2}})&&!e::offer_open(offer(1294),7,{{101,1}})&&!e::offer_open(offer(1294),7,{}),
          "offer_open: đủ mức mới mở; không có mục DBID là chưa đủ");
    check(!e::offer_open(offer(1294),1,{{101,9}})&&e::offer_open(offer(1180),1,{{101,2}}),"offer_open: cửa hàng phái khác thì không");
    check(!e::offer_open(offer(9001),7,{{101,9}}),"offer_open: other_limits thì không");
    check(e::offer_open(offer(9003),7,{})&&!e::offer_open(offer(9003),1,{}),"offer_open: món thường của cửa hàng phái");
    check(e::repute_kinds({"101","201","abc","101","0","-3",""})==std::vector<int>{101,201},"repute_kinds: số nguyên dương, bỏ trùng");

    // Ca R1: gear_to_buy need = repute.
    const e::Wearer cai34{34,7,1,4,0},cai44{44,7,1,4,0},lam34{34,1,1,1,0};
    e::GearShopping shop;shop.slots={9};shop.map_hops={{6,0}};shop.money={{"silver",100000}};shop.allow_silver=true;
    shop.max_spend=50000;shop.need=e::GearShopping::Need::repute;
    auto pick=[&](const e::Wearer& who,std::map<int,int> lv,std::vector<int> kinds={},std::vector<e::Gear> owned={},
                  std::int64_t silver=100000){
        auto s=shop;s.repute=std::move(lv);s.repute_kinds=std::move(kinds);s.money["silver"]=silver;
        auto p=e::gear_to_buy(*d,who,{},owned,s);return p?p->offer.offer:0;
    };
    check(pick(cai34,{{101,2}})==1294,"đủ mức 2: Ngọc Thiền Bội ở cửa hàng Cái Bang");
    check(pick(cai44,{{101,3}})==1295,"đủ mức 3, cấp 44: món bậc cao hơn");
    check(pick(cai34,{{101,3}})==1294,"cấp 34 chưa mặc được Long Ngư Bội: giữ món cấp 4");
    check(pick(cai34,{{101,1}})==0&&pick(cai34,{})==0,"chưa đủ mức hoặc chưa có danh vọng: không mua");
    check(pick(lam34,{{101,2}})==1180,"phái 1: chỉ cửa hàng của phái 1");
    check(pick(cai34,{{101,2},{201,1}})==1294,"kinds rỗng: ngang điểm thì (map, npc, shop, offer) nhỏ hơn");
    check(pick(cai34,{{101,2},{201,1}},{201,101})==2001,"kinds: loại đứng trước được chọn khi ngang điểm");
    check(pick(cai34,{{101,2},{201,1}},{201})==2001&&pick(cai34,{{101,2}},{301})==0,"kinds: chỉ các loại có trong danh sách");
    check(pick(cai34,{{101,2}},{},{},1499)==0,"không đủ tiền: không mua");
    check(pick(cai34,{{101,2}},{},{{1,12440,0,9}})==0,"đang mặc món bằng điểm: không mua");
    {   // need khác repute: không chọn món cần danh vọng; món thường của cửa hàng phái thì được.
        auto s=shop;s.need=e::GearShopping::Need::empty_slot;s.repute={{101,9}};
        auto p=e::gear_to_buy(*d,cai34,{},{},s);
        check(p&&p->offer.offer==9003,"lấp ô trống: món thường của cửa hàng phái, không lấy món danh vọng");
        check(!e::gear_to_buy(*d,lam34,{},{},s),"phái khác: không mua ở cửa hàng phái 7");
    }

    // Ca R2: Outfitter, bước repute (dịp login, luật tiền).
    const std::string base=R"("buy_gear":true,"gear_slot_priority":["pendant"],"buy_gear_max_hops":2,"buy_gear_reserve":0,)"
                           R"("trade_money":"bound_then_silver","buy_gear_occasions":["login"],"repute_gear":true)";
    auto fresh=[&](const std::string& extra,I silver=5000,I faction=7){
        struct R{std::unique_ptr<Mover> m;std::unique_ptr<Buyer> b;std::unique_ptr<World> w;std::unique_ptr<g::Outfitter> o;};
        R r{std::make_unique<Mover>(),std::make_unique<Buyer>(),std::make_unique<World>(),nullptr};
        r.o=configured(e::make_outfitter(d,{*r.m,*r.b}),base+(extra.empty()?"":","+extra));
        r.w->bind(6,100,100,34,faction,1,0,60,1000,silver);r.w->now+=12000;
        r.w->put({goods(1,3820,1,9)});
        return r;
    };
    {
        auto r=fresh("");repute(*r.w,{{101,2}});
        const auto text=logged([&]{r.w->tick(*r.o);});
        check(r.b->goals.size()==1&&r.b->goals[0].offer.offer==1294&&r.b->goals[0].offer.shop==46&&r.b->goals[0].offer.npc==2711,
              "đủ mức: giao Buyer mua Ngọc Thiền Bội ở Quân Nhu");
        check(text.find("main-outfit=REPUTE item=12440 repute=101 need=2 have=2 offer=1294 shop=46")!=std::string::npos,
              "nhật ký ghi món danh vọng: "+text);
    }
    {
        auto r=fresh(R"("repute_gear":false)");repute(*r.w,{{101,2}});r.w->tick(*r.o);
        check(r.b->goals.empty(),"repute_gear tắt: không mua");
        auto q=fresh("");repute(*q.w,{{101,1}});q.w->tick(*q.o);
        check(q.b->goals.empty(),"chưa đủ mức: không mua");
        auto x=fresh(R"("repute_gear_kinds":["201"])");repute(*x.w,{{101,2}});x.w->tick(*x.o);
        check(x.b->goals.empty(),"repute_gear_kinds không có 101: không mua");
    }
    {   // Thứ tự bước: ô bội trống thì bước empty_slot mua bội thường trước.
        auto r=fresh("");repute(*r.w,{{101,2}});r.w->put({});r.w->tick(*r.o);
        check(r.b->goals.size()==1&&r.b->goals[0].offer.offer==9003,"empty_slot đứng trước repute");
        auto q=fresh(R"("gear_steps":["repute","weapon","bag","empty_slot","upgrade","enhance"])");repute(*q.w,{{101,2}});q.w->put({});
        q.w->tick(*q.o);
        check(q.b->goals.size()==1&&q.b->goals[0].offer.offer==1294,"repute đứng trước trong gear_steps thì làm trước");
    }
    {   // Luật tiền: thiếu thức ăn, bình thì không tiêu cho đồ danh vọng; chỉ tiêu tiền dư sau buy_gear_reserve.
        auto r=fresh("");repute(*r.w,{{101,2}});r.o->set_signals({true,0,0,false});r.w->tick(*r.o);
        check(r.b->goals.empty(),"thiếu thức ăn, bình: không mua đồ danh vọng");
        auto q=fresh(R"("buy_gear_reserve":100)",1550);repute(*q.w,{{101,2}});q.w->tick(*q.o);
        check(q.b->goals.empty(),"1550 bạc, giữ 100: không đủ 1500");
        auto x=fresh(R"("buy_gear_reserve":100)",1600);repute(*x.w,{{101,2}});x.w->tick(*x.o);
        check(x.b->goals.size()==1&&x.b->goals[0].offer.offer==1294,"1600 bạc, giữ 100: mua");
    }
    {   // Ngoài dịp: không đi mua.
        auto r=fresh(R"("buy_gear_occasions":[])");repute(*r.w,{{101,2}});r.w->tick(*r.o);
        check(r.b->goals.empty(),"ngoài dịp: không mua đồ danh vọng");
    }

    // Ca R3: Buyer mua món cần danh vọng khi server báo đủ mức và đúng phái.
    auto buyer=[&](I faction,std::vector<std::pair<I,I>> lv){
        struct R{std::unique_ptr<Mover> m;std::unique_ptr<World> w;std::unique_ptr<g::Buyer> b;};
        R r{std::make_unique<Mover>(),std::make_unique<World>(),nullptr};
        r.b=configured(e::make_buyer(d,{*r.m}));
        r.w->bind(6,100,100,34,faction,1,0,60,1000,5000);repute(*r.w,lv);r.w->tick(*r.b);
        return r;
    };
    auto goal=[&](int offer_id){
        g::PurchaseGoal g;g.offer.item=12440;g.offer.currency="silver";g.offer.offer=offer_id;g.count=1;g.allow_silver=true;
        g.why="test";return g;
    };
    {
        auto r=buyer(7,{{101,2}});
        check(r.b->buy(goal(1294)),"Buyer: đủ mức, đúng phái thì nhận món 1294");
        auto q=buyer(7,{{101,1}});
        check(!q.b->buy(goal(1294))&&q.b->status().reason.find("no shop offer")!=std::string::npos,"Buyer: chưa đủ mức thì không nhận");
        auto x=buyer(1,{{101,2}});
        check(!x.b->buy(goal(1294)),"Buyer: cửa hàng phái khác thì không nhận");
        check(x.b->buy(goal(0)),"Buyer: không chỉ định món thì chọn món của phái mình (1180)");
    }
    std::cout<<"economy-repute-criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"economy-repute-criteria=FAIL "<<ex.what()<<"\n";return 1;}}
