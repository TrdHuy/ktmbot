// make_outfitter (B4) với GameData, GameIo, Mover, Buyer giả: mặc vũ khí đúng loại kỹ năng nhánh trước mọi việc,
// thiếu thì mua; bán đồ thừa chỉ ở map cho bán; cường hóa gửi 50047 sau khi mở NPC dã luyện. Mọi lựa chọn lấy từ config
// hành vi dựng bằng tests/behavior_fixture.hpp (mặc định behavior.default.json + khóa đổi trong từng ca).
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
using namespace fake;
namespace e=ktmbot::gameplay::economy;

static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    d->add_map(6,"village");d->add_map(38,"fight");
    d->item_list[10]=equip(10,1,16,3,100);              // chùy
    d->item_list[11]=equip(11,1,12,3,300);              // kiếm
    d->item_list[12]=equip(12,1,16,3,50,{{5,20}});      // chùy cần cấp 20
    d->item_list[21]=equip(21,9,0,1,80);
    d->item_list[22]=equip(22,9,0,1,200);
    d->item_list[23]=equip(23,9,0,1,10);
    d->item_list[24]=equip(24,9,0,1,500,{{8,1}});      // mũ chỉ cho giới tính 1: nhân vật giới tính 0 không bao giờ mặc được
    c::ItemDef food;food.id=128;food.genre=17;food.stack=5;d->item_list[128]=food;
    c::ItemDef crystal;crystal.id=184;crystal.genre=18;crystal.detail=1;crystal.particular=1;crystal.value=360;crystal.price=1;
    d->item_list[184]=crystal;
    d->table.type_rate={{1,400},{9,100}};d->table.level_rate={{1,100},{3,200}};d->table.enhance_value={{1,400}};
    c::SkillDef s194;s194.id=194;s194.damage=true;s194.target_enemy=true;s194.type=1;s194.weapon_limit=16;
    d->skill_list[194]=s194;
    c::FactionRoute mace;mace.id=1;mace.skills={194};
    c::FactionDef f;f.id=11;f.name="Minh Giáo";f.element=2;f.routes={mace};d->faction_list={f};
    auto offer=[](int item,int shop,int id,int price){
        c::ShopOffer o;o.map=6;o.npc=6782;o.shop=o.tab=shop;o.offer=id;o.item=item;o.price=price;o.currency="bound_silver";return o;
    };
    d->offer_list={offer(10,201,1,20),offer(12,201,2,5),offer(184,203,3,1)};
    c::NpcService shop;shop.kind=c::NpcServiceKind::shop;shop.npc=6783;shop.map=6;shop.shop=202;shop.selections={40};
    c::NpcService forge;forge.kind=c::NpcServiceKind::enhance;forge.npc=6790;forge.map=6;
    d->service_list={shop,forge};
    d->spots={{6,6782,{200,200}},{6,6783,{300,300}},{6,6790,{400,400}}};
    return d;
}
// Chỉ bật đúng các việc của ca test; extra là các khóa đổi thêm.
static std::string only(bool equip,bool sell,bool enhance,const std::string& extra=""){
    auto b=[](bool v){return v?"true":"false";};
    // buy_gear_reserve 0: ca test không xét luật tiền của contract trang-bi-theo-cap (tiền giữ lại cho thức ăn, bình).
    return std::string(R"("buy_gear_reserve":0,"equip":)")+b(equip)+R"(,"sell":)"+b(sell)+R"(,"enhance":)"+b(enhance)+
           (extra.empty()?"":","+extra);
}
static bool wants(World& w,g::Outfitter& o){return w.with([&](c::GameIo& io){return o.wants_turn(io);});}
// Túi khi bán: mũ 22 đang mặc (giá trị 200), mũ 23 kém hơn (10), mũ 24 không bao giờ mặc được, hai chồng thức ăn.
static std::vector<s::Object> sell_rows(I forge24=0){
    return {goods(5,22,1,0),goods(6,23),goods(9,24,1,-1,forge24),goods(7,128,5),goods(8,128,5)};
}
int main(){try{
    {   // Chưa nhận config hành vi: không xin lượt, tick failed với lý do, không gửi gì.
        Mover m;Buyer b;World w;auto o=e::make_outfitter(data(),{m,b});
        w.bind(38,100,100,12,11,1);w.now+=12000;w.put({goods(1,11,1,3),goods(2,10)});
        check(!wants(w,*o),"chưa có config thì không xin lượt");
        check(w.tick(*o)==c::TickResult::failed&&o->status().reason.find("set_behavior_config")!=std::string::npos&&w.sent.empty(),
              "chưa có config thì tick failed với lý do");
    }
    {   // Minh Giáo nhánh 1 (kỹ năng 194 cần Category 16) có chùy trong túi: gửi 131 mặc chùy trước mọi việc khác.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}));
        w.bind(38,100,100,12,11,1);w.now+=12000;
        w.put({goods(1,11,1,3),goods(2,10),goods(4,21)});
        check(wants(w,*o),"có chùy chưa mặc thì muốn chạy");
        w.tick(*o);
        check(w.count(131)==1&&w.sent.back().body=="17:1:2:10:3:0:1:2:","mặc chùy vào vị trí vũ khí trước, dù mũ ở vị trí nhỏ hơn");
        w.put({goods(1,11),goods(2,10,1,3),goods(4,21)});
        w.tick(*o);
        check(w.count(131)==1,"server báo chùy đã ở vị trí 3: xác nhận, chưa gửi gì thêm");
        w.tick(*o);
        check(w.count(131)==2&&w.sent.back().body=="17:1:4:21:0:0:1:4:","rồi mới mặc mũ, cách lần trước ít nhất equip_gap_ms");
    }
    {   // equip tắt: có đồ tốt hơn cũng không mặc.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),only(false,false,false));
        w.bind(38,100,100,12,11,1);w.now+=12000;w.put({goods(1,11,1,3),goods(2,10)});
        check(!wants(w,*o)&&w.tick(*o)==c::TickResult::idle&&w.sent.empty(),"equip tắt thì không mặc");
    }
    {   // equip_gap_ms: món thứ hai chỉ mặc khi đủ khoảng cách từ lần mặc trước.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),R"("equip_gap_ms":5000)");
        w.bind(38,100,100,12,11,1);w.now+=12000;w.put({goods(1,11,1,3),goods(2,10),goods(4,21)});
        w.tick(*o);w.put({goods(1,11),goods(2,10,1,3),goods(4,21)});w.tick(*o);
        w.tick(*o);w.tick(*o);
        check(w.count(131)==1,"chưa đủ 5000 ms thì chưa mặc mũ");
        w.tick(*o,4000);
        check(w.count(131)==2,"đủ 5000 ms thì mặc mũ");
    }
    {   // Không có vũ khí đúng loại: mua qua Buyer món rẻ nhất mặc được (bỏ chùy cần cấp 20 dù rẻ hơn). Contract
        // trang-bi-theo-cap: lượt mua (dịp login) chỉ tới NPC trong buy_gear_max_hops chặng, nên đứng ở map 6 có NPC bán;
        // ghi rõ trade_money bound vì PR mặc định đổi sang bound_then_silver.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),R"("trade_money":"bound","buy_gear_reserve":0)");
        w.bind(6,100,100,12,11,1);w.now+=12000;w.put({goods(1,11,1,3)});
        w.tick(*o);
        check(b.goals.size()==1&&b.goals[0].offer.item==10&&b.goals[0].count==1&&w.sent.empty(),"giao Buyer mua chùy mặc được");
        check(!b.goals[0].allow_silver,"trade_money bound: chỉ bạc khóa");
        b.next=c::TickResult::done;w.tick(*o);
        check(!o->status().busy,"mua xong thì nhả lượt");
    }
    {   // trade_money bound_then_silver: cho Buyer trả bạc thường khi hết bạc khóa.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),R"("trade_money":"bound_then_silver","buy_gear_reserve":0)");
        w.bind(6,100,100,12,11,1);w.now+=12000;w.put({goods(1,11,1,3)});
        w.tick(*o);
        check(b.goals.size()==1&&b.goals[0].allow_silver,"bound_then_silver: cho dùng bạc thường");
    }
    {   // buy_weapon tắt: thiếu vũ khí đúng loại cũng không mua. Tắt cường hóa (mặc định bật) để chỉ xét việc mua vũ khí.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),R"("buy_weapon":false,"enhance":false)");
        w.bind(38,100,100,12,11,1);w.now+=12000;w.put({goods(1,11,1,3)});
        check(!wants(w,*o),"buy_weapon tắt thì không xin lượt");
        w.tick(*o);
        check(b.goals.empty()&&w.sent.empty(),"buy_weapon tắt thì không giao Buyer");
    }
    {   // sell_where npc_same_map: bán đồ thừa chỉ ở map village, tới NPC cửa hàng; túi còn ít hơn sell_free_slots ô.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),
            only(false,true,false,R"("sell_where":"npc_same_map","sell_kinds":["worse"])"));
        w.bind(38,300,300,12,11,1,0,4);w.now+=12000;w.put(sell_rows());
        check(!wants(w,*o),"map fight thì không bán");
        w.bind(6,300,300,12,11,1,0,4,1000);w.put(sell_rows());w.npc(901,6783,300,300);
        w.now+=1000;
        check(wants(w,*o),"map village có đồ thừa thì muốn bán");
        w.tick(*o);
        check(w.count(50004)==1,"mở hội thoại NPC cửa hàng");
        w.menu(*o,901,{-40});w.tick(*o);w.tick(*o);
        check(w.count(50006)==1,"chọn lựa chọn mở cửa hàng");
        w.shop(*o,202,0,{});w.tick(*o);w.tick(*o);
        check(w.count(129)==1&&w.sent.back().body=="17:6","bán mũ kém hơn mũ đang mặc");
        check(w.recorded("economy.sell",{"db=6","before-balance=1000","money-type=0","gain=10"}),"ghi ví và số tiền sẽ nhận");
        w.put({goods(5,22,1,0),goods(9,24),goods(7,128,5),goods(8,128,5)});w.w().character.role.set(41,1010);
        w.tick(*o);w.tick(*o);
        check(w.count(129)==1&&!o->status().busy,"server xác nhận (món mất, bạc khóa tăng price/2) rồi thôi; sell_kinds worse giữ mũ 24");
    }
    {   // Tiệm gần nhất không có đường tới (NPC đứng trong ô không đi được): nhớ, bán ở tiệm khác, hết tiệm thì thôi.
        // Trước đây bot chọn lại đúng tiệm đó mãi, đi qua lại cổng hơn nửa giờ.
        auto d=data();
        c::NpcService other;other.kind=c::NpcServiceKind::shop;other.npc=6784;other.map=6;other.shop=202;other.selections={40};
        d->service_list.push_back(other);d->spots.push_back({6,6784,{900,900}});
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),
            only(false,true,false,R"("sell_where":"npc_same_map","sell_kinds":["worse"])"));
        w.bind(6,100,100,12,11,1,0,4,1000);w.now+=12000;w.put(sell_rows());
        m.accept=false;w.tick(*o);w.now+=5000;
        m.accept=true;w.tick(*o);
        check(!m.goals.empty()&&m.goals.back().at.x==900,"tiệm gần không tới được thì đi tiệm khác");
        Mover none;none.accept=false;World v;auto last=configured(e::make_outfitter(d,{none,b}),
            only(false,true,false,R"("sell_where":"npc_same_map","sell_kinds":["worse"])"));
        v.bind(6,100,100,12,11,1,0,4,1000);v.now+=12000;v.put(sell_rows());
        for(int i=0;i<4;++i){v.tick(*last);v.now+=5000;}
        check(!wants(v,*last),"không tiệm nào tới được thì nhả lượt cho việc khác");
    }
    {   // sell_where here: bán ngay tại chỗ, không đi tới NPC hay mở cửa hàng (server không kiểm NPC, khoảng cách).
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_where":"here")"));
        w.bind(6,100,100,12,11,1,0,4,1000);w.now+=12000;w.put(sell_rows());
        w.tick(*o);
        check(w.count(129)==1&&w.sent.back().body=="17:6"&&w.count(50004)==0&&m.goals.empty(),"bán tại chỗ, không mở NPC");
        w.put({goods(5,22,1,0),goods(9,24),goods(7,128,5),goods(8,128,5)});w.w().character.role.set(41,1010);
        w.tick(*o);w.tick(*o);
        check(w.count(129)==2&&w.sent.back().body=="17:9","rồi bán mũ không bao giờ mặc được (sell_kinds mặc định có unwearable)");
    }
    {   // Vũ khí nhánh cần (chùy 10, Category 16 cho kỹ năng 194) không bán dù rẻ hơn kiếm 11 đang mặc sai loại; chưa biết
        // nhánh (vừa vào phái, server chưa báo RoleData 45) thì giữ mọi vũ khí; đang mặc đúng loại thì món kém hơn vẫn bán.
        auto rows=[](int worn){return std::vector<s::Object>{goods(1,worn,1,3),goods(2,10),goods(3,12),goods(7,128,5),goods(8,128,5)};};
        Mover m;Buyer b;
        World known;known.bind(6,100,100,12,11,1,0,4,1000);known.now+=12000;known.put(rows(11));
        auto o=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_where":"here")"));
        check(!wants(known,*o),"mặc kiếm sai loại: giữ cả hai chùy, không bán");
        World unknown;unknown.bind(6,100,100,12,11,0,0,4,1000);unknown.now+=12000;unknown.put(rows(11));
        auto o2=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_where":"here")"));
        check(!wants(unknown,*o2),"chưa biết nhánh: giữ mọi vũ khí");
        World fits;fits.bind(6,100,100,12,11,1,0,4,1000);fits.now+=12000;fits.put({goods(1,10,1,3),goods(3,12),goods(4,11),goods(7,128,5),goods(8,128,5)});
        auto o3=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_where":"here")"));
        fits.tick(*o3);
        check(fits.count(129)==1&&fits.sent.back().body=="17:3","mặc chùy đúng loại: bán chùy 12 kém hơn như cũ");
    }
    {   // Món mục tiêu của nhiệm vụ không phải đồ thừa. Ca thật 25/12 (ktt3f74187): nhiệm vụ 145 "Chế tạo Huyễn Kiếm"
        // (TaskType 10, PropsName 3787), bot chế xong, Outfitter bán ngay vì kém món đang mặc, rồi bị cách ly.
        auto d=data();c::QuestDef q;q.id=145;q.target=c::QuestTarget::crafting;q.target_items={{23,1}};d->quest_list[145]=q;
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(false,true,false,R"("sell_where":"here")"));
        w.bind(6,100,100,12,11,1,0,4,1000);w.now+=12000;w.put(sell_rows());
        w.tick(*o);
        check(w.count(129)==1&&w.sent.back().body=="17:9","mũ 23 là món của nhiệm vụ 145: giữ, chỉ bán mũ 24 không mặc được");
    }
    {   // sell_where here ở map không thuộc sell_map_types: không bán.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_where":"here")"));
        w.bind(38,100,100,12,11,1,0,4,1000);w.now+=12000;w.put(sell_rows());
        check(!wants(w,*o)&&w.tick(*o)==c::TickResult::idle&&w.sent.empty(),"map fight thì không bán tại chỗ");
    }
    {   // sell_kinds: chỉ unwearable thì giữ mũ kém hơn; rỗng thì không bán gì.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_kinds":["unwearable"])"));
        w.bind(6,100,100,12,11,1,0,4,1000);w.now+=12000;w.put(sell_rows());
        w.tick(*o);
        check(w.count(129)==1&&w.sent.back().body=="17:9","chỉ unwearable: bán mũ 24, giữ mũ 23");
        auto none=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_kinds":[])"));
        check(!wants(w,*none),"sell_kinds rỗng: không bán gì");
    }
    {   // sell_forged tắt: giữ món đã cường hóa.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),
            only(false,true,false,R"("sell_kinds":["unwearable"],"sell_forged":false)"));
        w.bind(6,100,100,12,11,1,0,4,1000);w.now+=12000;w.put(sell_rows(1));
        check(!wants(w,*o),"sell_forged tắt: mũ 24 cường hóa 1 được giữ");
        o->set_behavior_config(cfg(only(false,true,false,R"("sell_kinds":["unwearable"],"sell_forged":true)")));
        check(wants(w,*o),"đổi config lúc chạy: sell_forged bật thì bán");
    }
    {   // sell_free_slots: túi còn đủ ô trống thì không bán.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_free_slots":0)"));
        w.bind(6,100,100,12,11,1,0,4,1000);w.now+=12000;w.put(sell_rows());
        check(!wants(w,*o),"sell_free_slots 0: không bao giờ thiếu ô, không bán");
    }
    {   // sell_where travel_to_shop: đứng ở map không bán được thì đi tới NPC cửa hàng ở map bán được gần nhất.
        auto d=data();d->gate_list.push_back({38,1,{50,50},10,6,{60,60}});
        Mover m;Buyer b;World w;
        auto near=configured(e::make_outfitter(d,{m,b}),only(false,true,false,R"("sell_where":"npc_same_map")"));
        w.bind(38,100,100,12,11,1,0,4,1000);w.now+=12000;w.put(sell_rows());
        check(!wants(w,*near),"npc_same_map: map fight thì không bán");
        auto o=configured(e::make_outfitter(d,{m,b}),only(false,true,false,R"("sell_where":"travel_to_shop")"));
        check(wants(w,*o),"travel_to_shop: muốn đi bán");
        w.tick(*o);
        check(m.goals.size()==1&&m.goals[0].map==6&&m.goals[0].at.x==300&&w.sent.empty(),"đi tới NPC cửa hàng ở map 6");
    }
    {   // KiemTheMobile#490: bán cả lô. Trước đây vừa đủ ô là thôi, nhặt thêm một món lại đi bán.
        auto d=data();d->gate_list.push_back({38,1,{50,50},10,6,{60,60}});
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(false,true,false,R"("sell_where":"travel_to_shop")"));
        w.bind(38,100,100,12,11,1,0,8,1000);w.now+=12000;w.put(sell_rows());   // 2 món thừa, còn 4 ô trống
        check(!wants(w,*o),"ít đồ thừa mà còn ô trống: nhặt tiếp, chưa đi");
        World full;auto go=configured(e::make_outfitter(d,{m,b}),only(false,true,false,R"("sell_where":"travel_to_shop")"));
        full.bind(38,100,100,12,11,1,0,6,1000);full.now+=12000;full.put(sell_rows());   // 2 món thừa, còn 2 ô trống
        check(wants(full,*go),"đồ thừa bằng số ô trống: đi bán");
        World town;auto all=configured(e::make_outfitter(data(),{m,b}),only(false,true,false,R"("sell_where":"here")"));
        town.bind(6,100,100,12,11,1,0,8,1000);town.now+=12000;town.put(sell_rows());
        town.tick(*all);check(town.count(129)==1,"còn dưới 5 ô: bắt đầu bán");
        town.put({goods(5,22,1,0),goods(9,24),goods(7,128,5),goods(8,128,5)});town.w().character.role.set(41,1010);
        town.tick(*all);town.tick(*all);
        check(town.count(129)==2,"đã đủ 5 ô vẫn bán nốt món thừa còn lại");
    }
    {   // KiemTheMobile#284: nhiệm vụ đã xong, thưởng 7 món, còn 6 ô trống (trên sell_free_slots 5). Bán bớt cho đủ rồi thôi.
        auto award=[](I need){auto d=data();c::QuestDef q;q.id=286;q.target_count=2;for(I i=0;i<need;++i)q.reward.items.push_back({186,1});d->quest_list[286]=q;
            d->gate_list.push_back({38,1,{50,50},10,6,{60,60}});return d;};
        auto at=[](World& w,int map,I progress){w.bind(map,100,100,12,11,1,0,10,1000);w.now+=12000;w.put(sell_rows());
            w.w().character.role.fields.emplace_back(26,s::Value{s::List{s::Value{s::Object{{1,n(33)},{2,n(286)},{3,n(progress)}}}}});};
        const auto here=only(false,true,false,R"("sell_where":"here")");
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(award(7),{m,b}),here);at(w,6,2);
        std::ostringstream said;auto* old=std::cout.rdbuf(said.rdbuf());
        w.tick(*o);std::cout.rdbuf(old);
        check(w.count(129)==1&&w.sent.back().body=="17:6","thiếu ô nhận thưởng: bán đồ thừa tại chỗ");
        check(said.str().find("main-outfit=BAG-FULL free=6 need=7 action=selling\n")!=std::string::npos,"báo đang đi bán: "+said.str());
        w.put({goods(5,22,1,0),goods(9,24),goods(7,128,5),goods(8,128,5)});w.w().character.role.set(41,1010);
        World enough;auto same=configured(e::make_outfitter(award(6),{m,b}),here);at(enough,6,2);
        check(!wants(enough,*same),"đúng bằng số ô trống: không bán");
        World early;auto wait=configured(e::make_outfitter(award(7),{m,b}),here);at(early,6,1);
        check(!wants(early,*wait),"chưa đủ tiến độ: chưa bán");
        ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,286,2,0,0};early.observe(*wait,139,ev);early.now+=600;
        check(wants(early,*wait),"server báo đủ tiến độ: bán");
        ev.task=std::vector<std::int32_t>{33,286,-2,0,0};early.observe(*wait,139,ev);early.now+=600;
        check(!wants(early,*wait),"đã trả: thôi");
        // Ca thật: NPC trả nhiệm vụ ở hang (map 71), không bán được tại chỗ.
        Mover walk;World cave;auto go=configured(e::make_outfitter(award(7),{walk,b}),here);at(cave,38,2);
        cave.tick(*go);check(walk.goals.size()==1&&walk.goals[0].map==6&&cave.count(129)==0,"map không bán được: đi tới map bán được gần nhất");
        auto told=[&](World& world,auto& out,const std::string& line){
            std::ostringstream heard;auto* before=std::cout.rdbuf(heard.rdbuf());
            const bool turn=wants(world,out);world.now+=2000;const bool again=wants(world,out);std::cout.rdbuf(before);
            const auto text=heard.str();const auto first=text.find(line);
            check(!turn&&!again&&first!=std::string::npos&&text.find(line,first+1)==std::string::npos,"báo một lần "+line+": "+text);
        };
        World off;auto no=configured(e::make_outfitter(award(7),{m,b}),only(false,false,false));at(off,38,2);
        told(off,*no,"main-outfit=BAG-FULL free=6 need=7 action=off\n");
        World junkless;auto none=configured(e::make_outfitter(award(9),{m,b}),here);at(junkless,38,2);
        junkless.put({goods(5,22,1,0),goods(7,128,5),goods(8,128,5)});
        told(junkless,*none,"action=no-junk\n");
    }
    {   // Thiếu ô mà không tới được tiệm nào (không có cổng từ hang): báo, không đi.
        auto d=data();c::QuestDef q;q.id=286;q.target_count=2;for(I i=0;i<7;++i)q.reward.items.push_back({186,1});d->quest_list[286]=q;
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(false,true,false));
        w.bind(38,100,100,12,11,1,0,10,1000);w.now+=12000;w.put(sell_rows());
        w.w().character.role.fields.emplace_back(26,s::Value{s::List{s::Value{s::Object{{1,n(33)},{2,n(286)},{3,n(2)}}}}});
        std::ostringstream said;auto* old=std::cout.rdbuf(said.rdbuf());const bool turn=wants(w,*o);std::cout.rdbuf(old);
        check(!turn&&said.str().find("action=no-shop\n")!=std::string::npos,"không có nơi bán: "+said.str());
    }
    {   // Hết thiếu ô thì báo BAG-OK đúng một lần (#284).
        auto d=data();c::QuestDef q;q.id=286;q.target_count=2;for(I i=0;i<7;++i)q.reward.items.push_back({186,1});d->quest_list[286]=q;
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(false,true,false));
        w.bind(38,100,100,12,11,1,0,10,1000);w.now+=12000;w.put(sell_rows());
        w.w().character.role.fields.emplace_back(26,s::Value{s::List{s::Value{s::Object{{1,n(33)},{2,n(286)},{3,n(2)}}}}});
        std::ostringstream said;auto* old=std::cout.rdbuf(said.rdbuf());
        (void)wants(w,*o);w.w().character.role.set(25,20);w.now+=2000;(void)wants(w,*o);w.now+=2000;(void)wants(w,*o);
        std::cout.rdbuf(old);
        const auto text=said.str();const auto ok=text.find("main-outfit=BAG-OK\n");
        check(ok!=std::string::npos&&text.find("main-outfit=BAG-OK",ok+1)==std::string::npos,"báo hết thiếu ô: "+text);
    }
    {   // Cường hóa: đủ Huyền Tinh cho 100%, mở NPC dã luyện rồi gửi 50047.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),only(false,false,true));
        w.bind(6,400,400,12,11,1);w.now+=12000;w.npc(902,6790,400,400);
        w.put({goods(2,10,1,3),goods(50,184),goods(51,184),goods(52,184),goods(53,184),goods(54,184)});
        w.tick(*o);
        check(w.count(50004)==1&&w.count(50047)==0,"mở NPC dã luyện trước");
        w.menu(*o,902,{});w.tick(*o);w.tick(*o);
        check(w.count(50047)==1,"gửi 50047 sau khi NPC mở hội thoại");
        check(w.recorded("economy.enhance",{"db=2","forge=0","money-type=0","before-balance=1000","stones=4","stone-dbs=50|51|52|53"}),
              "ghi ví và từng viên đá dùng: "+w.started.back());
        w.observe(*o,50047,{},"1");w.tick(*o);
        check(!o->status().busy,"server trả 1: xong một lần");
    }
    {   // enhance_max 0: không cường hóa; enhance_map_types không có village: không dùng NPC ở map 6.
        Mover m;Buyer b;World w;w.bind(6,400,400,12,11,1);w.now+=12000;w.npc(902,6790,400,400);
        w.put({goods(2,10,1,3),goods(50,184),goods(51,184),goods(52,184),goods(53,184),goods(54,184)});
        auto zero=configured(e::make_outfitter(data(),{m,b}),only(false,false,true,R"("enhance_max":0)"));
        check(!wants(w,*zero),"enhance_max 0: không cường hóa");
        auto city=configured(e::make_outfitter(data(),{m,b}),only(false,false,true,R"("enhance_map_types":["city"])"));
        check(!wants(w,*city),"enhance_map_types chỉ city: NPC ở village không dùng");
    }
    {   // enhance_targets: chỉ mặc mũ (không vũ khí) thì weapon_only không cường hóa gì, weapon_then_others cường hóa mũ.
        Mover m;Buyer b;World w;w.bind(6,400,400,12,11,1);w.now+=12000;w.npc(902,6790,400,400);
        w.put({goods(4,21,1,0),goods(50,184),goods(51,184),goods(52,184),goods(53,184),goods(54,184)});
        auto weapon=configured(e::make_outfitter(data(),{m,b}),only(false,false,true,R"("enhance_targets":"weapon_only")"));
        check(!wants(w,*weapon),"weapon_only: không cường hóa mũ");
        auto all=configured(e::make_outfitter(data(),{m,b}),only(false,false,true,R"("enhance_targets":"weapon_then_others")"));
        check(wants(w,*all),"weapon_then_others: cường hóa mũ khi không có vũ khí");
    }
    {   // Đang đi qua cổng tới NPC dã luyện thì mất kết nối (đổi map phải đăng nhập lại): Mover còn chặng dở và chỉ đối
        // chiếu khi được tick ở phiên mới. Outfitter giữ lượt đi để tick Mover, không bỏ rơi nó (bot đứng yên mãi).
        // Contract trang-bi-theo-cap: NPC dã luyện phải trong buy_gear_max_hops chặng (cổng 38 -> 6).
        auto d=data();d->gate_list.push_back({38,1,{50,50},10,6,{60,60}});
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),only(false,false,true,R"("buy_gear_max_hops":1)"));
        w.bind(38,100,100,12,11,1);w.now+=12000;
        w.put({goods(2,10,1,3),goods(50,184),goods(51,184),goods(52,184),goods(53,184),goods(54,184)});
        m.busy=true;w.tick(*o);
        check(m.goals.size()==1&&m.goals[0].map==6&&o->status().busy,"đi tới NPC dã luyện ở map 6");
        o->interrupted({});
        check(o->status().busy,"mất kết nối giữa chặng: vẫn giữ lượt đi");
        const int before=m.ticks;w.tick(*o);
        check(m.ticks==before+1&&m.goals.size()==1,"phiên mới: tick Mover để đối chiếu cổng, không xin đường mới");
        m.busy=false;w.tick(*o);
        check(!o->status().busy,"Mover xong chặng thì nhả lượt đi");
        Mover idle;World w2;auto o2=configured(e::make_outfitter(data(),{idle,b}),only(false,false,true));
        w2.bind(38,100,100,12,11,1);w2.now+=12000;
        w2.put({goods(2,10,1,3),goods(50,184),goods(51,184),goods(52,184),goods(53,184),goods(54,184)});
        w2.tick(*o2);o2->interrupted({});
        check(!o2->status().busy,"Mover không còn chặng dở: mất kết nối thì bỏ việc, lập lại kế hoạch ở phiên mới");
    }
    {   // Thiếu Huyền Tinh: mua đủ một loại qua Buyer (4 viên 360 cho cost 1440).
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(data(),{m,b}),only(false,false,true));
        w.bind(6,400,400,12,11,1);w.now+=12000;w.put({goods(2,10,1,3)});
        w.tick(*o);
        check(b.goals.size()==1&&b.goals[0].offer.item==184&&b.goals[0].count==4,"mua 4 Huyền Tinh");
    }
    std::cout<<"economy-outfitter=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"economy-outfitter=FAIL "<<ex.what()<<"\n";return 1;}}
