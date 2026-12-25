// Tiêu chí xong của contract trang-bi-theo-cap (economy/AGENTS.md, mục "Trang bị theo cấp"). Chỉ build khi bật
// -DKTMBOT_GEAR_CRITERIA=ON; PR cài đặt bỏ cờ. Dữ liệu chép từ config server thật (ktmbot-qa/bundle/resources/Config,
// đối chiếu ngày 25/12/2026), mỗi dòng ghi nguồn; đây là dữ liệu test, không phải danh sách bot dùng lúc chạy. Bản chạy
// trên chính config thật: tests/gear_real_config_test.cpp.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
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
    d->service_list={weapons,armour};
    d->spots={{6,6777,{5714,2965}},{6,6778,{5990,3110}}};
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
    check(e::slot_by_name("belt")==2&&e::slot_by_name("weapon")==3&&e::slot_by_name("pendant")==9&&e::slot_by_name("horse")==-1,
          "tên vị trí");
    check(e::slot_name(8)=="necklace"&&e::slot_name(10).empty(),"vị trí ra tên");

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
        Mover m;Buyer b;World w;auto o=configured(e::make_outfitter(d,{m,b}),R"("trade_money":"bound_then_silver")");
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
    {   // buy_gear tắt: không mua; gear_slot_priority không có belt: không mua; buy_gear_reserve lớn: không mua.
        for(const char* extra:{R"("buy_gear":false)",R"("gear_slot_priority":["head"])",R"("buy_gear_reserve":1000)"}){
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
    std::cout<<"economy-gear-criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"economy-gear-criteria=FAIL "<<ex.what()<<"\n";return 1;}}
