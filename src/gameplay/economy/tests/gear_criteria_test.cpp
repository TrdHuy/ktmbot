// Tiêu chí xong của contract trang-bi-theo-cap (economy/AGENTS.md, mục "Trang bị theo cấp"). Chỉ build khi bật
// -DKTMBOT_GEAR_CRITERIA=ON; PR cài đặt bỏ cờ. Dữ liệu chép từ config server thật (ktmbot-qa/bundle/resources/Config,
// đối chiếu ngày 25/12/2026), mỗi dòng ghi nguồn; đây là dữ liệu test, không phải danh sách bot dùng lúc chạy. Bản chạy
// trên chính config thật: tests/gear_real_config_test.cpp.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
#include <sstream>
using namespace fake;
namespace e=ktmbot::gameplay::economy;

// Config/KT_Item/BasicItem/*.xml và Crafting/meleeweapon.xml: ItemID, DetailType, Category, Level, ListReqProp,
// ListBasicProp. Đồ trắng đều Price 1, ItemValue 1.
static c::ItemDef item(int id,int detail,int category,int level,std::vector<c::ItemRequirement> req,
                       std::vector<c::ItemBasicProp> basic){
    auto d=equip(id,detail,category,level,1,std::move(req));d.price=1;d.basic=std::move(basic);return d;
}
static c::ItemBasicProp prop(const char* name,int lo,int hi){c::ItemBasicProp p;p.name=name;p.min={lo,-1,-1};p.max={hi,-1,-1};return p;}
static std::vector<c::ItemBasicProp> resist(int lo,int hi){return {prop("damage_series_resist",lo,hi)};}
static std::vector<c::ItemBasicProp> defense(int lo,int hi){return {prop("adddefense_v",lo,hi)};}
static std::vector<c::ItemBasicProp> weapon(int lo,int hi){
    c::ItemBasicProp a=prop("weapondamagemin_v",lo,lo),b=prop("weapondamagemax_v",hi,hi);a.min[2]=a.max[2]=b.min[2]=b.max[2]=0;
    return {a,b};
}
// Một món bán: KT_Shop/ShopTab.xml (ShopID, MoneyType 1 = bạc thường), ShopItem.xml (ID, ItemID), NPC ở map 6
// (MapConfig/shiguzhen/npcs.xml: 6777 Điềm Tửu Thúc mở ShopID 1 bằng lựa chọn 1, 6778 Thẩm Hà Diệp mở ShopID 11 bằng
// lựa chọn 19; LuaScripts/NPC/TuongDuongPhu/DiemTuuThuc.lua, NPC/Common/ThamHaDiep.lua).
static c::ShopOffer sale(int item,int shop,int offer,int npc,int selection,int map=6){
    c::ShopOffer o;o.map=map;o.npc=npc;o.shop=o.tab=shop;o.offer=offer;o.item=item;o.price=1;o.currency="silver";
    o.selections={selection};return o;
}

static std::shared_ptr<Data> real(){
    auto d=std::make_shared<Data>();
    d->add_map(6,"village");d->add_map(38,"fight");
    // Vũ khí (meleeweapon.xml): Triền Thủ Category 11, Kiếm Category 12.
    d->item_list[3727]=item(3727,1,11,1,{{5,10}},weapon(5,10));     // Thô Bố Triền Thủ
    d->item_list[3728]=item(3728,1,11,2,{{5,20}},weapon(25,30));    // La Hán Triền Thủ
    d->item_list[3737]=item(3737,1,12,1,{{5,10}},weapon(5,10));     // Đồng Kiếm
    // Crafting/meleeweapon.xml: Thô Bố Triền Thủ xanh, server tặng khi vào Cái Bang (ItemManager.cs:3001-3100).
    auto gift=item(10151,1,11,1,{{5,10}},weapon(5,10));gift.genre=2;gift.price=300;
    gift.magic={{"addphysicsmagic_p",1},{"castspeed_v",1}};d->item_list[10151]=gift;
    // Áo armor.xml, giày boots.xml, thắt lưng belt.xml, nón helm.xml, hộ uyển cuff.xml (ListReqProp 8 = 0: nam).
    d->item_list[3152]=item(3152,3,1,1,{{5,7},{8,0}},resist(1,5));      // Khinh Giáp
    d->item_list[3153]=item(3153,3,1,2,{{5,17},{8,0}},resist(6,10));    // Tỏa Tử Giáp
    d->item_list[3154]=item(3154,3,1,3,{{5,27},{8,0}},resist(11,15));   // Lưỡng Đang Khải
    d->item_list[3304]=item(3304,7,1,1,{{5,1},{8,0}},resist(1,5));      // Trường Ngoa
    d->item_list[3306]=item(3306,7,1,3,{{5,21},{8,0}},resist(11,15));   // Thị Vệ Ngoa
    d->item_list[3212]=item(3212,8,1,1,{{5,5},{8,0}},resist(1,5));      // Thô Ma Yêu Đái
    d->item_list[3213]=item(3213,8,1,2,{{5,15},{8,0}},resist(6,10));    // Xuyết Giáp Yêu Đái
    d->item_list[3214]=item(3214,8,1,3,{{5,25},{8,0}},resist(11,15));   // Thanh Thú Yêu Đái
    d->item_list[3399]=item(3399,9,1,1,{{5,9},{8,0}},resist(1,5));      // Thanh Đồng Thúc Phát
    d->item_list[3401]=item(3401,9,1,3,{{5,29},{8,0}},resist(11,15));   // Song Diện Khôi
    d->item_list[3375]=item(3375,10,1,1,{{5,3},{8,0}},resist(1,5));     // Đồng Hộ Uyển
    d->item_list[3377]=item(3377,10,1,3,{{5,23},{8,0}},resist(11,15));  // Thích Tường Hộ Uyển
    // Hộ thân phù amulet.xml, nhẫn ring.xml (không yêu cầu giới tính).
    d->item_list[3141]=item(3141,6,1,1,{{5,2}},defense(3,5));           // Hộ Thân Phù
    d->item_list[3143]=item(3143,6,1,3,{{5,22}},defense(13,15));        // Bách Cẩm Phù
    d->item_list[3854]=item(3854,4,1,1,{{5,6}},defense(3,5));           // Đồng Chỉ Hoàn
    d->item_list[3856]=item(3856,4,1,3,{{5,26}},defense(13,15));        // Phân Thủy Giới
    // ItemValueCaculation.xml: List_Equip_Type_Rate, List_Equip_Level, List_Enhance_Value (đồ trắng ra tài phú 0).
    d->table.type_rate={{1,400},{2,400},{3,100},{4,150},{5,150},{6,150},{7,100},{8,100},{9,100},{10,100},{11,150}};
    d->table.level_rate={{1,5},{2,10},{3,20},{4,30},{5,40}};
    d->table.enhance_value={{1,400},{2,1000},{3,3000},{4,12000}};
    // KT_Skill/SkillData.xml + KT_Faction/Faction.xml: Cái Bang (7, Elemental 4) nhánh 1 Chưởng Cái, nhánh 2 Côn Cái.
    auto attack=[&](int id,int limit){c::SkillDef s;s.id=id;s.damage=true;s.target_enemy=true;s.type=5;s.weapon_limit=limit;d->skill_list[id]=s;};
    auto passive=[&](int id){c::SkillDef s;s.id=id;s.type=3;d->skill_list[id]=s;};
    attack(128,11);attack(131,11);attack(134,11);passive(129);passive(130);attack(137,14);
    c::FactionRoute palm;palm.id=1;palm.name="Chưởng Cái";palm.skills={128,129,130,131,134};
    c::FactionRoute staff;staff.id=2;staff.name="Côn Cái";staff.skills={137};
    c::FactionDef f;f.id=7;f.name="Cái Bang";f.element=4;f.routes={palm,staff};d->faction_list={f};
    // ShopItem.xml: 1 (3727, ShopID 1), 426/428 (3212/3214, ShopID 11), 377/378 (3305 không có ở đây, 3306, ShopID 11).
    d->offer_list={sale(3727,1,1,6777,1),sale(3728,1,2,6777,1),sale(3737,2,26,6777,2),
                   sale(3212,11,426,6778,19),sale(3213,11,427,6778,19),sale(3214,11,428,6778,19),sale(3306,11,378,6778,19)};
    c::NpcService weapons;weapons.kind=c::NpcServiceKind::shop;weapons.npc=6777;weapons.map=6;weapons.shop=1;weapons.selections={1};
    c::NpcService armour;armour.kind=c::NpcServiceKind::shop;armour.npc=6778;armour.map=6;armour.shop=11;armour.selections={19};
    // Huyền Tinh cấp 1 (KT_Item/Other: genre 18, detail 1, particular 1, Value 360) và NPC dã luyện ở map 6 (ca bước
    // enhance, luật tiền). Huyền Tinh chỉ bán bằng đồng nên test để sẵn trong túi.
    c::ItemDef crystal;crystal.id=184;crystal.genre=18;crystal.detail=1;crystal.particular=1;crystal.value=360;crystal.price=1;
    d->item_list[184]=crystal;
    c::NpcService forge;forge.kind=c::NpcServiceKind::enhance;forge.npc=6790;forge.map=6;
    d->service_list={weapons,armour,forge};
    d->spots={{6,6777,{5714,2965}},{6,6778,{5990,3110}},{6,6790,{400,400}}};
    d->gate_list.push_back({38,1,{50,50},10,6,{60,60}});
    return d;
}
// Dòng túi có GoodsData.Props (trường 8).
static s::Object row(I db,I item,I slot=-1,const char* props="",I binding=1){
    auto r=goods(db,item,1,slot,0,binding);r.emplace_back(8,s::Value{std::string(props)});return r;
}
// Props mẫu: base64 của ItemGenByteData{BasicPropCount 1, BasicPropValue [d, -1, -1]} như protobuf-net ghi.
static const char* kRoll4="CAEQBBD///////////8BEP///////////wE=";
static const char* kRoll0="CAEQABD///////////8BEP///////////wE=";
static const char* kPacked4="CAESFQT///////////8B////////////AQ==";
static const char* kGreen2="CAEQAhD///////////8BEP///////////wEoATAF";   // thêm GreenPropCount 1, GreenPropValue 5

static bool wants(World& w,g::Outfitter& o){return w.with([&](c::GameIo& io){return o.wants_turn(io);});}
static bool starts(const std::string& text,const std::string& head){return text.rfind(head,0)==0;}
static const std::string kBuy=R"("buy_gear":true,"gear_slot_priority":["weapon","body","head","belt","foot","cuff","amulet","necklace","ring","pendant"],"buy_gear_max_hops":2,"buy_gear_reserve":0,"trade_money":"bound_then_silver")";

int main(){try{
    const auto d=real();
    const e::Wearer palm12{12,7,1,4,0},palm27{27,7,1,4,0};

    // ----- Quy tắc thuần -----
    check(e::rolled_basic(kRoll4)==std::vector<int>{4,-1,-1},"Props: BasicPropValue không packed, -1 là varint 10 byte");
    check(e::rolled_basic(kPacked4)==std::vector<int>{4,-1,-1},"Props: dạng packed");
    check(e::rolled_basic(kGreen2)==std::vector<int>{2,-1,-1},"Props: bỏ qua trường khác");
    check(e::rolled_basic("").empty()&&e::rolled_basic("@@@").empty(),"Props rỗng hoặc hỏng thì rỗng");
    check(e::basic_total(d->item_list.at(3214),{})==11&&e::basic_total(d->item_list.at(3214),{4,-1,-1})==15,
          "chỉ số cơ bản: Min, cộng độ lệch");
    check(e::basic_total(d->item_list.at(3214),{9,-1,-1})==11,"độ lệch ngoài [0, Max - Min] thì coi như 0");
    check(e::basic_total(d->item_list.at(3727),{})==15,"vũ khí: hai thuộc tính Min 5 và 10, PA3 Min 0 không tính");
    check(e::gear_score(*d,{1,3214,0,-1})>e::gear_score(*d,{2,3212,0,-1,{4,-1,-1}}),"cấp món trước chỉ số");
    check(e::gear_score(*d,{1,3214,0,-1,{4,-1,-1}})>e::gear_score(*d,{2,3214,0,-1,{0,-1,-1}}),"cùng mẫu: chỉ số thật cao hơn");
    check(e::equip_value(*d,3214,0)==0&&e::equip_value(*d,3212,0)==0,"đồ trắng tài phú 0 ở mọi cấp (lý do đổi điểm so đồ)");
    check(e::slot_by_name("belt")==2&&e::slot_by_name("weapon")==3&&e::slot_by_name("pendant")==9&&e::slot_by_name("mask")==-1,
          "tên vị trí");
    check(e::slot_name(8)=="necklace"&&e::slot_name(11).empty(),"vị trí ra tên");

    // Ca 1: Cái Bang Chưởng Cái chọn Triền Thủ.
    const auto palm=e::route_weapon_categories(*d,d->faction_list[0].routes[0]);
    check(palm==std::set<int>{11},"Chưởng Cái: WeaponLimit 11 được tính");
    check(e::route_weapon_categories(*d,d->faction_list[0].routes[1])==std::set<int>{14},"Côn Cái: Category 14");
    check(e::weapon_fits(nullptr,palm)&&e::weapon_fits(&d->item_list.at(3727),palm)&&!e::weapon_fits(&d->item_list.at(3737),palm),
          "tay không và Triền Thủ hợp, kiếm không");
    check(!e::weapon_fits(nullptr,{14})&&e::weapon_fits(nullptr,{})&&e::weapon_fits(&d->item_list.at(3737),{}),"ba nhánh của weapon_fits");
    using Picks=std::vector<std::pair<std::int64_t,int>>;
    check(e::better_equipment(*d,palm12,palm,{{1,3737,0,3},{2,3727,0,-1}})==Picks{{2,3}},"cầm kiếm: chọn Triền Thủ trong túi");
    check(e::weapon_to_remove(*d,palm12,palm,{{1,3737,0,3}})==std::optional<std::int64_t>{1},"không có Triền Thủ: tháo kiếm");
    check(!e::weapon_to_remove(*d,palm12,palm,{{1,3737,0,3},{2,3727,0,-1}}),"có Triền Thủ mặc được thì không tháo");
    check(!e::weapon_to_remove(*d,palm12,{14},{{1,3737,0,3}}),"nhánh không cho tay không thì không tháo");

    // Ca 2: bot nam cấp 27 mặc đồ cấp 1, túi có sáu món cấp 3 mặc được, một món cấp 3 chưa đủ cấp, một món cấp 2.
    const std::vector<e::Gear> worn{{1,3152,0,1},{2,3304,0,4},{3,3212,0,2},{4,3375,0,5},{5,3141,0,6},{6,3854,0,7},{7,3399,0,0}};
    auto level27=worn;
    for(auto [db,id]:std::vector<std::pair<I,int>>{{11,3154},{12,3306},{13,3214},{14,3377},{15,3143},{16,3856},{17,3401},{18,3153}})
        level27.push_back({db,id,0,-1});
    check(e::better_equipment(*d,palm27,palm,level27)==Picks{{11,1},{13,2},{12,4},{14,5},{15,6},{16,7}},
          "chọn đúng sáu món cấp 3; nón 3401 cần cấp 29 thì chưa");

    // Ca 3: không bán đồ tốt.
    check(e::surplus_equipment(*d,palm27,level27,{}).empty(),"món cấp cao hơn (kể cả chưa đủ cấp) không bị bán");
    std::vector<e::Gear> after{{11,3154,0,1},{18,3153,0,-1},{17,3401,0,-1},{7,3399,0,0},{20,3214,0,2,{4,-1,-1}},
                               {21,3214,0,-1,{0,-1,-1}},{22,3214,0,-1,{4,-1,-1}},{23,10151,0,-1,{},true},{24,3727,0,-1,{},true}};
    // Giữ: nón 3401 tốt hơn dù chưa đủ cấp, thắt lưng 22 bằng điểm món đang mặc, Triền Thủ xanh khóa 10151 (đồ tặng
    // phái), Triền Thủ trắng 3727 vì vị trí vũ khí đang trống.
    check(e::surplus_equipment(*d,palm27,after,{})==std::vector<std::int64_t>{18,21},
          "chỉ bán áo cấp 2 kém hơn áo đang mặc và thắt lưng cùng mẫu chỉ số thật thấp hơn");
    after.push_back({25,3737,0,-1});after.push_back({26,3212,0,-1,{},true});
    check(e::surplus_equipment(*d,palm27,after,{})==std::vector<std::int64_t>{18,21,26},
          "thắt lưng cấp 1 khóa nhưng không có thuộc tính xanh thì vẫn bán; kiếm ở vị trí vũ khí trống thì giữ");

    // Ca 4: mua thắt lưng khi ô trống.
    e::GearShopping shop;shop.slots={2};shop.map_hops={{6,0}};shop.money={{"silver",100}};shop.allow_silver=true;shop.max_spend=50000;
    auto empty_belt=worn;std::erase_if(empty_belt,[](const e::Gear& x){return x.slot==2;});
    auto buy=e::gear_to_buy(*d,palm27,palm,empty_belt,shop);
    check(buy&&buy->offer.item==3214&&buy->offer.shop==11&&buy->slot==2,"ô thắt lưng trống: mua Thanh Thú Yêu Đái cấp 3 ở ShopID 11");
    check(e::gear_to_buy(*d,palm12,palm,empty_belt,shop)->offer.item==3212,"cấp 12: chỉ mặc được thắt lưng cấp 1");
    check(e::gear_to_buy(*d,palm27,palm,worn,shop)->offer.item==3214,"đang mặc thắt lưng cấp 1: mua cấp 3");
    auto bought=worn;bought.push_back({30,3214,0,-1});
    check(!e::gear_to_buy(*d,palm27,palm,bought,shop),"túi đã có món tốt hơn: không mua thêm");
    auto order=shop;order.slots={4,2};
    check(e::gear_to_buy(*d,palm27,palm,empty_belt,order)->slot==4,"giày đứng trước thì mua giày trước");
    order.slots={};
    check(!e::gear_to_buy(*d,palm27,palm,empty_belt,order),"không có vị trí nào trong danh sách: không mua");
    auto bound=shop;bound.allow_silver=false;bound.money={{"bound_silver",100}};
    check(!e::gear_to_buy(*d,palm27,palm,empty_belt,bound),"chỉ bạc khóa: cửa hàng bạc thường không mua được");
    auto far=shop;far.map_hops={{38,0}};
    check(!e::gear_to_buy(*d,palm27,palm,empty_belt,far),"cửa hàng ở map ngoài map_hops: không mua");
    auto poor=shop;poor.reserve=100;
    check(!e::gear_to_buy(*d,palm27,palm,empty_belt,poor),"giá + tiền giữ lại vượt số dư: không mua");
    auto weapon_slot=shop;weapon_slot.slots={3};
    check(e::gear_to_buy(*d,palm27,palm,worn,weapon_slot)->offer.item==3728,"vũ khí: Triền Thủ cấp cao nhất mặc được, không mua kiếm");

    // ----- Outfitter -----
    {   // Ca 1: cầm kiếm, có Triền Thủ trong túi: 131 mặc Triền Thủ.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}));
        w.bind(6,100,100,12,7,1,0,60,1000,100);w.now+=12000;w.put({row(1,3737,3),row(2,3727)});
        w.tick(*o);
        check(w.count(131)==1&&starts(w.sent.back().body,"17:1:2:3727:"),"Chưởng Cái mặc Triền Thủ thay kiếm");
    }
    {   // Ca 1: không có Triền Thủ: bound_then_silver thì mua ở ShopID 1; bound thì tháo kiếm.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),R"("trade_money":"bound_then_silver","buy_gear_reserve":0)");
        w.bind(6,100,100,12,7,1,0,60,1000,100);w.now+=12000;w.put({row(1,3737,3)});
        w.tick(*o);
        check(b.goals.size()==1&&b.goals[0].offer.item==3727&&b.goals[0].offer.shop==1&&b.goals[0].allow_silver,"mua Thô Bố Triền Thủ");
        Mover m2;Buyer b2;World w2;auto o2=configured(e::make_outfitter(d,{m2,b2}),R"("trade_money":"bound")");
        w2.bind(6,100,100,12,7,1,0,60,1000,100);w2.now+=12000;w2.put({row(1,3737,3)});
        w2.tick(*o2);
        check(b2.goals.empty()&&w2.count(131)==1&&starts(w2.sent.back().body,"17:2:1:3737:"),"không mua được: tháo kiếm");
        w2.put({row(1,3737)});w2.tick(*o2);w2.tick(*o2);
        check(w2.count(131)==1,"kiếm đã về túi: không gửi lại, không mặc lại kiếm");
    }
    {   // Ca 2: bot cấp 27 thay sáu món cấp 3, cách nhau equip_gap_ms. Mỗi gói 131 "17:1:<db>:<item>:<vị trí>:..." được
        // server giả xác nhận: món lên vị trí, món cũ ở vị trí đó về túi.
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}));
        w.bind(6,100,100,27,7,1,0,60,1000,100);w.now+=12000;
        std::map<I,std::pair<I,I>> bag{{1,{3152,1}},{2,{3304,4}},{3,{3212,2}},{4,{3375,5}},{5,{3141,6}},{6,{3854,7}},{7,{3399,0}},
                                       {19,{3728,3}},{11,{3154,-1}},{12,{3306,-1}},{13,{3214,-1}},{14,{3377,-1}},{15,{3143,-1}},
                                       {16,{3856,-1}},{17,{3401,-1}},{18,{3153,-1}}};
        auto show=[&]{std::vector<s::Object> rows;for(auto& [db,x]:bag)rows.push_back(row(db,x.first,x.second));w.put(rows);};
        show();
        std::set<I> items;
        for(int i=0;i<40&&w.count(131)<6;++i){
            const int before=w.count(131);w.tick(*o,1100);
            if(w.count(131)==before)continue;
            std::vector<I> f;std::string body=w.sent.back().body;
            for(std::size_t at=0,next;(next=body.find(':',at))!=std::string::npos;at=next+1)f.push_back(std::stoll(body.substr(at,next-at)));
            check(f.size()>=5&&f[1]==1,"gói 131 mặc");
            for(auto& [db,x]:bag)if(x.second==f[4])x.second=-1;
            bag[f[2]].second=f[4];items.insert(f[3]);show();
        }
        check(w.count(131)==6&&items==std::set<I>{3154,3306,3214,3377,3143,3856},"gửi 131 cho đúng sáu món cấp 3");
        w.tick(*o,1100);w.tick(*o,1100);
        check(w.count(131)==6,"không mặc nón 3401 cần cấp 29, không mặc lại áo cấp 2");
    }
    {   // Ca 3: Outfitter không bán đồ tốt (sell_where here ở map village, túi gần đầy).
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),R"("equip":false,"sell_where":"here")");
        w.bind(6,100,100,27,7,1,0,6,1000,100);w.now+=12000;
        std::map<I,s::Object> rows{{1,row(1,3154,1)},{2,row(2,3153)},{3,row(3,3401)},{4,row(4,3214,2,kRoll4)},
                                   {5,row(5,3214,-1,kRoll0)},{6,row(6,3214,-1,kRoll4)},{7,row(7,10151,-1,"",1)}};
        auto show=[&]{std::vector<s::Object> v;for(auto& [db,r]:rows)v.push_back(r);w.put(v);};
        show();
        std::set<std::string> sold;
        for(int i=0;i<20;++i){
            const int before=w.count(129);w.tick(*o,1000);
            if(w.count(129)==before)continue;
            const auto body=w.sent.back().body;sold.insert(body);rows.erase(std::stoll(body.substr(3)));show();
        }
        check(sold.contains("17:2")&&sold.contains("17:5"),"bán áo cấp 2 và thắt lưng cùng mẫu chỉ số thấp hơn");
        check(!sold.contains("17:3")&&!sold.contains("17:6")&&!sold.contains("17:7"),"giữ nón cấp 3, thắt lưng bằng điểm, Triền Thủ tặng phái");
    }
    {   // Ca 4: ô thắt lưng trống: giao Buyer mua 3214 ở ShopID 11 (một món mỗi lần).
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),kBuy);
        w.bind(6,100,100,27,7,1,0,60,1000,100);w.now+=12000;
        w.put({row(1,3154,1),row(2,3306,4),row(19,3728,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0)});
        check(wants(w,*o),"ô trống có món mua được thì muốn chạy");
        w.tick(*o);
        check(b.goals.size()==1&&b.goals[0].offer.item==3214&&b.goals[0].offer.shop==11&&b.goals[0].allow_silver&&b.goals[0].count==1,
              "mua Thanh Thú Yêu Đái");
    }
    {   // buy_gear tắt: không mua; gear_slot_priority không có belt: không mua; buy_gear_basic_reserve lớn: không mua.
        for(const char* extra:{R"("buy_gear":false)",R"("gear_slot_priority":["head"])",R"("buy_gear_basic_reserve":1000)"}){
            Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),kBuy+","+extra);
            w.bind(6,100,100,27,7,1,0,60,1000,100);w.now+=12000;
            w.put({row(1,3154,1),row(2,3306,4),row(19,3728,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0)});
            w.tick(*o);
            check(b.goals.empty(),std::string("không mua với ")+extra);
        }
    }
    {   // buy_gear_max_hops: đứng ở map 38 (một chặng cổng tới map 6): 0 thì không mua, 1 thì mua.
        for(int hops:{0,1}){
            Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),kBuy+R"(,"buy_gear_max_hops":)"+std::to_string(hops));
            w.bind(38,100,100,27,7,1,0,60,1000,100);w.now+=12000;
            w.put({row(1,3154,1),row(2,3306,4),row(19,3728,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0)});
            w.tick(*o);
            check(b.goals.size()==std::size_t(hops),"buy_gear_max_hops "+std::to_string(hops));
        }
    }
    // ===== Thứ tự bước, dịp mua, luật tiền (owner chốt hướng ưu tiên tăng sức mạnh) =====
    using St=e::GearStep;
    check(e::gear_step_by_name("empty_slot")==St::empty_slot&&!e::gear_step_by_name("repute_x")&&e::gear_step_name(St::bag)=="bag",
          "tên bước");
    // Contract do-danh-vong thêm bước repute giữa upgrade và enhance.
    check(e::gear_steps({})==std::vector<St>{St::weapon,St::bag,St::empty_slot,St::upgrade,St::repute,St::enhance},
          "danh sách rỗng: thứ tự owner chốt (vũ khí, đồ trong túi, ô trống, bậc cao hơn, đồ danh vọng, cường hóa)");
    check(e::gear_steps({"enhance","lạ","empty_slot","enhance"})==
          std::vector<St>{St::enhance,St::empty_slot,St::weapon,St::bag,St::upgrade,St::repute},
          "bước có tên đứng trước, tên lạ và trùng bỏ qua, bước còn lại theo danh mục");
    check(e::gear_occasion_by_name("weak")==e::GearOccasion::weak&&e::gear_occasion_by_name("town")==e::GearOccasion::town&&
          !e::gear_occasion_by_name("always"),"tên dịp mua");
    const e::WeakRule weak{2,60000,90000};
    check(!e::bot_weak({100000},120000,0,weak),"chết một lần chưa đủ weak_deaths 2");
    check(e::bot_weak({100000,150000},155000,0,weak),"chết hai lần trong weak_deaths_window_ms: yếu");
    check(!e::bot_weak({10000,150000},155000,0,weak),"lần chết ngoài khoảng đếm không tính");
    check(e::bot_weak({},155000,90000,weak)&&!e::bot_weak({},155000,89999,weak),"đánh một con từ kill_ms trở lên: yếu");
    check(!e::bot_weak({1,2,3},10,1000000,{0,60000,0}),"weak_deaths 0 và kill_ms 0: không bao giờ yếu");
    check(e::spare_money(1000,300,200,false)==500&&e::spare_money(1000,300,800,false)==0&&e::spare_money(1000,300,0,true)==0,
          "tiền dư cho cường hóa: trừ tiền giữ lại và giá món đang chờ; thiếu thức ăn thì 0");
    {   // GearShopping::need: empty_slot chỉ vị trí trống, upgrade chỉ vị trí đã có món.
        e::GearShopping both=shop;both.slots={2,4};
        auto shoes_worn=empty_belt;   // giày cấp 1 đang mặc (3304), thắt lưng trống
        both.need=e::GearShopping::Need::empty_slot;
        check(e::gear_to_buy(*d,palm27,palm,shoes_worn,both)->slot==2,"lấp ô trống: thắt lưng, bỏ qua giày đang có");
        both.need=e::GearShopping::Need::upgrade;both.slots={2,4};
        check(e::gear_to_buy(*d,palm27,palm,shoes_worn,both)->slot==4,"nâng bậc: giày cấp 3, bỏ qua thắt lưng trống");
    }
    // Đồ cấp 3 của bot cấp 27 trừ thắt lưng và nón (nón cấp 1); vũ khí đúng loại.
    const std::vector<s::Object> ready{row(1,3154,1),row(2,3306,4),row(19,3728,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0)};
    auto fresh=[&](const std::string& extra,I map=6,I level=27,I faction=7,I route=1){
        struct R{std::unique_ptr<Mover> m;std::unique_ptr<Buyer> b;std::unique_ptr<World> w;std::unique_ptr<g::Outfitter> o;};
        R r{std::make_unique<Mover>(),std::make_unique<Buyer>(),std::make_unique<World>(),nullptr};
        r.o=configured(e::make_outfitter(d,{*r.m,*r.b}),kBuy+","+extra);
        r.w->bind(map,100,100,level,faction,route,0,60,1000,100);r.w->now+=12000;
        return r;
    };
    {   // Ca 5 thứ tự bước: cầm kiếm sai loại, ô thắt lưng trống, giày cấp 1 trong khi túi có giày cấp 3.
        auto r=fresh(R"("gear_steps":[])");
        r.w->put({row(1,3154,1),row(2,3304,4),row(12,3306),row(19,3737,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0)});
        r.w->tick(*r.o);
        check(r.b->goals.size()==1&&r.b->goals[0].offer.item==3727,"bước weapon trước: mua Triền Thủ");
        auto q=fresh(R"("gear_steps":["bag","weapon"])");
        q.w->put({row(1,3154,1),row(2,3304,4),row(12,3306),row(19,3737,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0)});
        q.w->tick(*q.o);
        check(q.b->goals.empty()&&q.w->count(131)==1&&starts(q.w->sent.back().body,"17:1:12:3306:"),"bag trước weapon: mặc giày trong túi trước");
        auto t=fresh(R"("gear_steps":["empty_slot","weapon"],"gear_slot_priority":["belt","weapon"])");
        t.w->put({row(1,3154,1),row(2,3306,4),row(19,3737,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0)});
        t.w->tick(*t.o);
        check(t.b->goals.size()==1&&t.b->goals[0].offer.item==3214,"empty_slot trước weapon: mua thắt lưng trước");
    }
    {   // Ca 6 dịp mua. Không có dịp: không mua dù ô trống, vẫn không bỏ việc đang làm.
        auto r=fresh(R"("buy_gear_occasions":[])");r.w->put(ready);
        check(!wants(*r.w,*r.o),"không có dịp: không muốn chạy");
        r.w->tick(*r.o);check(r.b->goals.empty(),"không có dịp: không mua");
        // login: lần đầu thấy nhân vật.
        auto l=fresh(R"("buy_gear_occasions":["login"])");l.w->put(ready);l.w->tick(*l.o);
        check(l.b->goals.size()==1&&l.b->goals[0].offer.item==3214,"login: mua thắt lưng");
        // level_up: cấp lần đầu thấy không tính; cấp tăng thì mở lượt mua.
        auto u=fresh(R"("buy_gear_occasions":["level_up"])");u.w->put(ready);u.w->tick(*u.o);
        check(u.b->goals.empty(),"level_up: chưa lên cấp thì chưa mua");
        u.w->w().character.role.set(5,28);u.w->observe(*u.o,157);u.w->tick(*u.o,1100);
        check(u.b->goals.size()==1&&u.b->goals[0].offer.item==3214,"level_up: vừa lên cấp thì mua");
        // faction_join: phái từ 0 sang 7 thì mở lượt; bước weapon mua Triền Thủ cho nhánh Chưởng Cái.
        auto f=fresh(R"("buy_gear_occasions":["faction_join"])",6,27,0,0);
        f.w->put({row(1,3154,1),row(2,3306,4),row(19,3737,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0),row(3,3214,2)});
        f.w->tick(*f.o);check(f.b->goals.empty(),"chưa vào phái: không mua");
        f.w->w().character.role.set(4,7);f.w->w().character.role.set(45,1);f.w->observe(*f.o,50003);f.w->tick(*f.o,1100);
        check(f.b->goals.size()==1&&f.b->goals[0].offer.item==3727,"faction_join: vừa vào Cái Bang thì mua Triền Thủ");
        // town: ở map loại buy_gear_town_map_types thì mua ở NPC cùng map; map khác (dù trong buy_gear_max_hops) không.
        auto v=fresh(R"("buy_gear_occasions":["town"],"buy_gear_town_map_types":["village"])");v.w->put(ready);v.w->tick(*v.o);
        check(v.b->goals.size()==1,"town: đang ở thôn thì mua");
        auto x=fresh(R"("buy_gear_occasions":["town"],"buy_gear_town_map_types":["village"])",38);x.w->put(ready);x.w->tick(*x.o);
        check(x.b->goals.empty(),"town: đang ở map fight thì không đi về thôn để mua");
        // weak: chết weak_deaths lần trong khoảng đếm, hoặc gặp quái hạ quá lâu (KiemTheMobile#298).
        auto k=fresh(R"("buy_gear_occasions":["weak"],"weak_deaths":2,"weak_deaths_window_ms":600000)",38);
        k.w->put(ready);k.w->tick(*k.o);check(k.b->goals.empty(),"weak: chưa chết thì không mua");
        auto& role=k.w->w().character.role;
        role.set(16,0);k.w->observe(*k.o,166);role.set(16,100);k.w->observe(*k.o,166);k.w->tick(*k.o,1100);
        check(k.b->goals.empty(),"weak: chết một lần chưa đủ");
        role.set(16,0);k.w->observe(*k.o,166);role.set(16,100);k.w->observe(*k.o,166);k.w->tick(*k.o,1100);
        check(k.b->goals.size()==1,"weak: chết hai lần thì được đi một chặng về map 6 mua");
        auto h=fresh(R"("buy_gear_occasions":["weak"],"weak_deaths":0)",38);
        h.w->put(ready);h.o->set_signals({false,3600000});h.w->tick(*h.o);check(h.b->goals.empty(),"weak: đánh lâu tự nó không mở lượt mua");
        // KiemTheMobile#298: Hunter từ chối con quái quá sức thì đi mua ngay; mỗi lần từ chối mở một lượt.
        const auto maxed=[](auto& r){return r.w->with([&](c::GameIo& io){return r.o->maxed(io);});};
        g::OutfitSignals need;need.power_need=1;
        h.o->set_signals(need);h.w->tick(*h.o,1100);
        check(h.b->goals.size()==1&&!maxed(h),"power_need tăng: đi mua ngay, chưa hết cỡ khi còn món mua được");
        auto off=fresh(R"("buy_gear_occasions":["login"],"weak_deaths":0,"buy_gear":false,"equip":false,"enhance":false,"repute_gear":false)",38);
        off.w->put(ready);off.o->set_signals(need);off.w->tick(*off.o,1100);off.w->tick(*off.o,1100);
        check(off.b->goals.empty()&&maxed(off),"mọi việc nâng đồ đều tắt: đã hết cỡ, hoạt động được đi tiếp");
        auto poor=fresh(R"("buy_gear_occasions":["weak"],"weak_deaths":0)",38);need.power_wanted=true;
        poor.w->bind(38,100,100,27,7,1,0,60,0,0);poor.w->put(ready);poor.o->set_signals(need);
        for(int i=0;i<3;++i)poor.w->tick(*poor.o,1100);
        check(poor.b->goals.empty()&&maxed(poor),"không có tiền: đã hết cỡ");
        poor.w->bind(38,100,100,27,7,1,0,60,1000,100);poor.w->put(ready);
        for(int i=0;i<3;++i)poor.w->tick(*poor.o,1100);
        check(poor.b->goals.size()==1&&!maxed(poor),"đang để lại một con mà kiếm đủ tiền: đi mua luôn");
        // Lượt mua đóng khi hết việc: lên cấp lúc đủ đồ, sau đó mất thắt lưng (không dịp mới) thì không mua.
        auto z=fresh(R"("buy_gear_occasions":["level_up"])");
        auto full=ready;full.push_back(row(3,3214,2));z.w->put(full);z.w->tick(*z.o);
        z.w->w().character.role.set(5,28);z.w->observe(*z.o,157);z.w->tick(*z.o,1100);z.w->tick(*z.o,1100);
        z.w->put(ready);z.w->tick(*z.o,1100);z.w->tick(*z.o,1100);
        check(z.b->goals.empty(),"lượt mua đã đóng: không mua khi chưa có dịp mới");
    }
    {   // Ca 7 luật tiền.
        // Tiền giữ lại áp cho cả mua vũ khí: không đủ thì không mua, kỹ năng cho tay không nên tháo kiếm.
        auto r=fresh(R"("buy_gear_basic_reserve":100)");
        r.w->put({row(1,3154,1),row(2,3306,4),row(19,3737,3),row(4,3377,5),row(5,3143,6),row(6,3856,7),row(7,3399,0),row(3,3214,2)});
        r.w->tick(*r.o);
        check(r.b->goals.empty()&&r.w->count(131)==1&&starts(r.w->sent.back().body,"17:2:19:3737:"),
              "bạc 100 mà giữ lại 100: không mua Triền Thủ, tháo kiếm");
        // Cường hóa sau bước 1–4 và chỉ tiêu tiền dư: đủ đồ, đủ Huyền Tinh, NPC dã luyện ở map 6.
        const std::string forge=R"("enhance":true,"enhance_targets":"weapon_only","enhance_map_types":["village"],"enhance_max":4,"enhance_min_prob":100)";
        auto stones=[](std::vector<s::Object> v){for(I db=50;db<54;++db)v.push_back(row(db,184));return v;};
        auto a=fresh(forge);a.w->bind(6,400,400,27,7,1,0,60,1000,100);a.w->npc(902,6790,400,400);a.w->put(stones(ready));a.w->tick(*a.o);
        check(a.b->goals.size()==1&&a.b->goals[0].offer.item==3214&&a.w->count(50004)==0,"còn ô trống mua được: mua trước, chưa cường hóa");
        auto full=ready;full.push_back(row(3,3214,2));
        auto b=fresh(forge);b.w->bind(6,400,400,27,7,1,0,60,1000,100);b.w->npc(902,6790,400,400);b.w->put(stones(full));b.w->tick(*b.o);
        check(b.b->goals.empty()&&b.w->count(50004)==1,"bước 1–4 hết việc: mở NPC dã luyện");
        auto c2=fresh(forge);c2.w->bind(6,400,400,27,7,1,0,60,1000,100);c2.w->npc(902,6790,400,400);c2.w->put(stones(full));
        c2.o->set_signals({true,0});c2.w->tick(*c2.o);
        check(c2.w->count(50004)==0,"thiếu thức ăn hoặc bình: không cường hóa");
        auto r2=fresh(forge+R"(,"buy_gear_reserve":900)");r2.w->bind(6,400,400,27,7,1,0,60,1000,100);r2.w->npc(902,6790,400,400);r2.w->put(stones(full));
        r2.w->tick(*r2.o);
        check(r2.w->count(50004)==0,"tiền công cường hóa làm số dư dưới tiền giữ lại: không cường hóa");
    }
    {   // Ca 8 cổng sẵn sàng: không có dịp mua nào, chỉ cổng. Bot cấp 27 đồ cấp 3, ô thắt lưng trống. (Mặc đồ tốt hơn trong
        // túi là bước bag, chạy cả ngoài lượt: ca 5.)
        auto log=[](auto&& f){std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());f();std::cout.rdbuf(old);return out.str();};
        const std::string gate=R"("buy_gear_occasions":[],"ready_gate":true)";
        auto r=fresh(gate);r.w->put(ready);r.w->tick(*r.o);
        check(!wants(*r.w,*r.o)&&r.b->goals.empty(),"chưa săn: cổng chưa mở, không mua");
        r.o->set_signals({false,0,145,false});
        check(wants(*r.w,*r.o),"bắt đầu nhiệm vụ săn 145: cổng mở, Outfitter giữ lượt trước khi đánh");
        for(int i=0;i<4&&r.b->goals.empty();++i)r.w->tick(*r.o,1100);
        check(r.b->goals.size()==1&&r.b->goals[0].offer.item==3214,"cổng: mua thắt lưng cho ô trống");
        r.b->next=c::TickResult::done;auto full=ready;full.push_back(row(3,3214,2));r.w->put(full);
        const auto text=log([&]{for(int i=0;i<4;++i)r.w->tick(*r.o,1100);});
        check(text.find("main-outfit=READY task=145 result=ready")!=std::string::npos,"cổng đóng: ghi nhật ký đã sẵn sàng");
        check(!wants(*r.w,*r.o),"đủ tiêu chí: trả lượt cho hoạt động");
        r.o->set_signals({false,0,145,false});
        check(!wants(*r.w,*r.o),"cùng nhiệm vụ săn: không mở lại cổng");
        const auto again=log([&]{r.o->set_signals({false,0,146,false});r.w->tick(*r.o,1100);r.w->tick(*r.o,1100);});
        check(again.find("main-outfit=READY task=146 result=ready")!=std::string::npos,"nhiệm vụ săn khác: mở lại, đã đủ thì đóng ngay");
        const auto level=log([&]{r.w->w().character.role.set(5,28);r.w->observe(*r.o,157);(void)wants(*r.w,*r.o);});
        check(level.find("main-outfit=READY-CHECK task=146")!=std::string::npos&&
              level.find("main-outfit=READY task=146 result=ready")!=std::string::npos,"lên cấp: mở lại cổng, đã đủ thì đóng");
        // Thiếu tiền: ghi lý do money; cửa hàng ngoài tầm: no_shop.
        auto m=fresh(gate+R"(,"buy_gear_basic_reserve":100)");m.w->put(ready);m.o->set_signals({false,0,145,false});
        const auto poor=log([&]{for(int i=0;i<3;++i)m.w->tick(*m.o,1100);});
        check(m.b->goals.empty()&&poor.find("main-outfit=READY task=145 result=limited reason=money item=3214 price=1")!=std::string::npos,
              "thiếu tiền: đã tối đa trong khả năng, lý do money");
        auto f=fresh(gate+R"(,"buy_gear_max_hops":0)",38);f.w->put(ready);f.o->set_signals({false,0,145,false});
        const auto far=log([&]{for(int i=0;i<3;++i)f.w->tick(*f.o,1100);});
        check(f.b->goals.empty()&&far.find("main-outfit=READY task=145 result=limited reason=no_shop slots=belt")!=std::string::npos,
              "không có cửa hàng trong tầm: lý do no_shop");
        // Chờ cộng điểm: giữ lượt, không gửi gì; hết điểm thì làm tiếp.
        auto p=fresh(gate);p.w->put(ready);p.o->set_signals({false,0,145,true});
        p.w->tick(*p.o,1100);p.w->tick(*p.o,1100);
        check(wants(*p.w,*p.o)&&p.b->goals.empty()&&p.w->sent.empty(),"còn điểm chưa cộng: giữ lượt, chưa mua");
        p.o->set_signals({false,0,145,false});p.w->tick(*p.o,1100);
        check(p.b->goals.size()==1,"cộng xong điểm: mua thắt lưng");
        auto np=fresh(gate+R"(,"ready_gate_checks":["weapon","bag","empty_slot","upgrade"])");np.w->put(ready);
        np.o->set_signals({false,0,145,true});np.w->tick(*np.o,1100);
        check(np.b->goals.size()==1,"bỏ points: không chờ điểm");
        auto ne=fresh(gate+R"(,"ready_gate_checks":["points","weapon","bag","upgrade"])");ne.w->put(ready);
        ne.o->set_signals({false,0,145,false});
        const auto skip=log([&]{for(int i=0;i<3;++i)ne.w->tick(*ne.o,1100);});
        check(ne.b->goals.empty()&&skip.find("result=ready")!=std::string::npos,"bỏ empty_slot: không mua ô trống trong cổng");
        auto off=fresh(R"("buy_gear_occasions":[],"ready_gate":false)");off.w->put(ready);off.o->set_signals({false,0,145,false});
        off.w->tick(*off.o,1100);
        check(!wants(*off.w,*off.o)&&off.b->goals.empty(),"ready_gate tắt: không mở cổng");
    }
    {   // Ca 9 khoản giữ theo bước (KiemTheMobile#264). Bot có 100 bạc thường, giữ 20 cho đồ cửa hàng thường, 1000 cho cường hóa.
        auto log=[](auto&& f){std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());f();std::cout.rdbuf(old);return out.str();};
        const std::string low=R"("buy_gear_reserve":1000,"buy_gear_basic_reserve":20)";
        auto sword=ready;sword[2]=row(19,3737,3);sword.push_back(row(3,3214,2));      // Đồng Kiếm sai loại, có thắt lưng
        auto a=fresh(low);a.w->put(sword);a.w->tick(*a.o);
        check(a.b->goals.size()==1&&a.b->goals[0].offer.item==3727,"ít bạc: vẫn mua vũ khí đúng loại");
        {   // Cả chuỗi với mặc định, không ghi khóa giữ nào: 500 bạc, cầm kiếm sai loại, tới dịp mua thì mua Triền Thủ rồi mặc vào ô vũ khí.
            Mover m;Buyer buyer;World w;auto o=configured(e::make_outfitter(d,{m,buyer}),R"("sell":false,"enhance":false)");
            w.bind(6,100,100,12,7,1,0,60,0,500);w.now+=12000;
            const std::vector<s::Object> worn_wrong{row(19,3737,3)};w.put(worn_wrong);
            for(int i=0;i<5&&buyer.goals.empty();++i)w.tick(*o,1100);
            check(buyer.goals.size()==1&&buyer.goals[0].offer.item==3727&&buyer.goals[0].offer.currency=="silver","mặc định, 500 bạc: mua vũ khí đúng loại trước");
            auto have=worn_wrong;have.push_back(row(40,3727));
            w.bind(6,100,100,12,7,1,0,60,0,499);w.put(have);buyer.next=c::TickResult::done;w.tick(*o,1100);buyer.next=c::TickResult::working;
            for(int i=0;i<5&&w.count(131)==0;++i)w.tick(*o,1100);
            check(w.recorded("economy.equip",{"db=40","item=3727","slot=3"}),"mua xong thì mặc vào ô vũ khí");
        }
        auto b=fresh(low);b.w->put(ready);b.w->tick(*b.o);
        check(b.b->goals.size()==1&&b.b->goals[0].offer.item==3214,"ít bạc: vẫn lấp ô thắt lưng trống");
        auto worn=ready;worn.push_back(row(3,3212,2));                                // thắt lưng cấp 1, có bán cấp 3
        auto c=fresh(low);c.w->put(worn);c.w->tick(*c.o);
        check(c.b->goals.size()==1&&c.b->goals[0].offer.item==3214,"ít bạc: vẫn nâng cấp thắt lưng");
        auto c2=fresh(R"("buy_gear_reserve":0,"buy_gear_basic_reserve":1000)");c2.w->put(worn);c2.w->tick(*c2.o);
        check(c2.b->goals.empty(),"nâng cấp giữ buy_gear_basic_reserve");
        // Biên: giá 1, bạc 100: giữ 99 thì mua, giữ 100 thì không, cho cả ba bước.
        for(int keep:{99,100})for(const auto& have:{sword,ready,worn}){
            auto r=fresh(R"("buy_gear_reserve":0,"buy_gear_basic_reserve":)"+std::to_string(keep));r.w->put(have);r.w->tick(*r.o);
            check(r.b->goals.empty()==(keep==100),"biên khoản giữ đồ cơ bản "+std::to_string(keep));
        }
        // Lý do money ghi đúng bước đang chờ và khoản giữ của bước đó.
        const std::string gate=R"("buy_gear_occasions":[],"ready_gate":true,)";
        auto ready_log=[&](const std::string& extra,const std::vector<s::Object>& have){
            auto r=fresh(gate+extra);r.w->put(have);r.o->set_signals({false,0,145,false});
            return log([&]{for(int i=0;i<3;++i)r.w->tick(*r.o,1100);});
        };
        const std::string high=R"("buy_gear_reserve":0,"buy_gear_basic_reserve":100)";
        check(ready_log(high,worn).find("reason=money item=3214 price=1 step=upgrade reserve=100")!=std::string::npos,"chờ tiền nâng cấp");
        check(ready_log(high,ready).find("reason=money item=3214 price=1 step=empty_slot reserve=100")!=std::string::npos,"chờ tiền ô trống");
        auto bare=sword;std::erase_if(bare,[](const s::Object& r){return std::any_of(r.begin(),r.end(),[](const auto& f){return f.first==1&&std::get<I>(f.second.data)==19;});});
        check(ready_log(high,bare).find("price=1 step=weapon reserve=100")!=std::string::npos,"chờ tiền vũ khí");
        // Cường hóa giữ buy_gear_reserve, không dùng khoản của đồ cơ bản: đủ đồ, đủ Huyền Tinh, NPC dã luyện cạnh bot.
        auto full=ready;full.push_back(row(3,3214,2));for(I db=50;db<54;++db)full.push_back(row(db,184));
        const std::string forge=R"("enhance":true,"enhance_targets":"weapon_only","enhance_map_types":["village"],"enhance_max":4,"enhance_min_prob":100,)";
        for(bool rich:{false,true}){
            auto r=fresh(forge+(rich?R"("buy_gear_reserve":0,"buy_gear_basic_reserve":1000)":R"("buy_gear_reserve":1000,"buy_gear_basic_reserve":0)"));
            r.w->bind(6,400,400,27,7,1,0,60,1000,100);r.w->npc(902,6790,400,400);r.w->put(full);r.w->tick(*r.o);
            check((r.w->count(50004)==1)==rich,"cường hóa theo buy_gear_reserve");
        }
    }
    std::cout<<"economy-gear-criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"economy-gear-criteria=FAIL "<<ex.what()<<"\n";return 1;}}
