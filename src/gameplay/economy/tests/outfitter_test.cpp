// make_outfitter (B4) với GameData, GameIo, Mover, Buyer giả: mặc vũ khí đúng loại kỹ năng nhánh trước mọi việc,
// thiếu thì mua; bán đồ thừa chỉ ở map cho bán; cường hóa gửi 50047 sau khi mở NPC dã luyện.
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
    c::NpcService shop;shop.kind=c::NpcServiceKind::shop;shop.npc=6783;shop.map=6;shop.shop=202;shop.selections={-40};
    c::NpcService forge;forge.kind=c::NpcServiceKind::enhance;forge.npc=6790;forge.map=6;
    d->service_list={shop,forge};
    d->spots={{6,6782,{200,200}},{6,6783,{300,300}},{6,6790,{400,400}}};
    return d;
}
static c::Behavior only(bool equip,bool sell,bool enhance){
    c::Behavior b;b.equip=equip;b.sell=sell;b.enhance=enhance;return b;
}
int main(){try{
    {   // Minh Giáo nhánh 1 (kỹ năng 194 cần Category 16) có chùy trong túi: gửi 131 mặc chùy trước mọi việc khác.
        Mover m;Buyer b;World w;auto o=e::make_outfitter(policy(),data(),{m,b});
        w.bind(38,100,100,12,11,1);w.now+=12000;
        w.put({goods(1,11,1,3),goods(2,10),goods(4,21)});
        check(w.with([&](c::GameIo& io){return o->wants_turn(io);}),"có chùy chưa mặc thì muốn chạy");
        w.tick(*o);
        check(w.count(131)==1&&w.sent.back().body=="17:1:2:10:3:0:1:2:","mặc chùy vào vị trí vũ khí trước, dù mũ ở vị trí nhỏ hơn");
        w.put({goods(1,11),goods(2,10,1,3),goods(4,21)});
        w.tick(*o);
        check(w.count(131)==1,"server báo chùy đã ở vị trí 3: xác nhận, chưa gửi gì thêm");
        w.tick(*o);
        check(w.count(131)==2&&w.sent.back().body=="17:1:4:21:0:0:1:4:","rồi mới mặc mũ, cách lần trước ít nhất equip_gap_ms");
    }
    {   // Không có vũ khí đúng loại: mua qua Buyer món rẻ nhất mặc được (bỏ chùy cần cấp 20 dù rẻ hơn).
        Mover m;Buyer b;World w;auto o=e::make_outfitter(policy(),data(),{m,b});
        w.bind(38,100,100,12,11,1);w.now+=12000;w.put({goods(1,11,1,3)});
        w.tick(*o);
        check(b.goals.size()==1&&b.goals[0].offer.item==10&&b.goals[0].count==1&&w.sent.empty(),"giao Buyer mua chùy mặc được");
        b.next=c::TickResult::done;w.tick(*o);
        check(!o->status().busy,"mua xong thì nhả lượt");
    }
    {   // Bán đồ thừa chỉ ở map village; túi còn ít hơn sell_free_slots ô.
        Mover m;Buyer b;World w;auto o=e::make_outfitter(policy(),data(),{m,b});o->set_behavior(only(false,true,false));
        const std::vector<s::Object> rows{goods(5,22,1,0),goods(6,23),goods(7,128,5),goods(8,128,5)};
        w.bind(38,300,300,12,11,1,0,3);w.now+=12000;w.put(rows);
        check(!w.with([&](c::GameIo& io){return o->wants_turn(io);}),"map fight thì không bán");
        w.bind(6,300,300,12,11,1,0,3,1000);w.put(rows);w.npc(901,6783,300,300);
        w.now+=1000;
        check(w.with([&](c::GameIo& io){return o->wants_turn(io);}),"map village có đồ thừa thì muốn bán");
        w.tick(*o);
        check(w.count(50004)==1,"mở hội thoại NPC cửa hàng");
        w.menu(*o,901,{-40});w.tick(*o);w.tick(*o);
        check(w.count(50006)==1,"chọn lựa chọn mở cửa hàng");
        w.shop(*o,202,0,{});w.tick(*o);w.tick(*o);
        check(w.count(129)==1&&w.sent.back().body=="17:6","bán mũ kém hơn mũ đang mặc");
        w.put({goods(5,22,1,0),goods(7,128,5),goods(8,128,5)});w.w().character.role.set(41,1010);
        w.tick(*o);w.tick(*o);
        check(w.count(129)==1&&!o->status().busy,"server xác nhận (món mất, bạc khóa tăng price/2) rồi thôi");
    }
    {   // Cường hóa: đủ Huyền Tinh cho 100%, mở NPC dã luyện rồi gửi 50047.
        Mover m;Buyer b;World w;auto o=e::make_outfitter(policy(),data(),{m,b});o->set_behavior(only(false,false,true));
        w.bind(6,400,400,12,11,1);w.now+=12000;w.npc(902,6790,400,400);
        w.put({goods(2,10,1,3),goods(50,184),goods(51,184),goods(52,184),goods(53,184),goods(54,184)});
        w.tick(*o);
        check(w.count(50004)==1&&w.count(50047)==0,"mở NPC dã luyện trước");
        w.menu(*o,902,{});w.tick(*o);w.tick(*o);
        check(w.count(50047)==1,"gửi 50047 sau khi NPC mở hội thoại");
        w.observe(*o,50047,{},"1");w.tick(*o);
        check(!o->status().busy,"server trả 1: xong một lần");
    }
    {   // Thiếu Huyền Tinh: mua đủ một loại qua Buyer (4 viên 360 cho cost 1440).
        Mover m;Buyer b;World w;auto o=e::make_outfitter(policy(),data(),{m,b});o->set_behavior(only(false,false,true));
        w.bind(6,400,400,12,11,1);w.now+=12000;w.put({goods(2,10,1,3)});
        w.tick(*o);
        check(b.goals.size()==1&&b.goals[0].offer.item==184&&b.goals[0].count==4,"mua 4 Huyền Tinh");
    }
    std::cout<<"economy-outfitter=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"economy-outfitter=FAIL "<<ex.what()<<"\n";return 1;}}
