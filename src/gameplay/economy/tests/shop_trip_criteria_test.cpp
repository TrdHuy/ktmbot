// Tiêu chí của contract mua gom ở cửa hàng đang đứng (KiemTheMobile#243, economy/AGENTS.md mục "Mua gom ở cửa hàng đang
// đứng"). Outfitter thật chơi hết một lượt mua; Buyer giả làm xong lần mua thì bot đứng ở đúng NPC đó, có món trong túi và
// bớt tiền. Mã, cấp, yêu cầu, chỉ số, cửa hàng chép từ config server thật (KT_Item/BasicItem, KT_Shop, MapConfig/shiguzhen,
// LuaScripts ThamHaDiep.lua, HachPhieuTinh.lua); đây là dữ liệu test, không phải danh sách bot dùng lúc chạy.
#include "../contract/economy.hpp"
#include "b4_fakes.hpp"
#include <algorithm>
#include <sstream>
using namespace fake;
namespace e=ktmbot::gameplay::economy;

static constexpr int kArmour=6778,kJewel=6779;   // Phòng Cụ, Trang Sức ở map 6
static std::shared_ptr<Data> town(){
    auto d=std::make_shared<Data>();d->add_map(6,"village");
    auto add=[&](int id,int detail,int level,int need,int lo,const char* prop,int npc,int shop,int offer,int selection){
        auto i=equip(id,detail,1,level,1,{{5,need}});i.price=1;
        c::ItemBasicProp p;p.name=prop;p.min={lo,-1,-1};p.max={lo+4,-1,-1};i.basic={p};d->item_list[id]=i;
        c::ShopOffer o;o.map=6;o.npc=npc;o.shop=o.tab=shop;o.offer=offer;o.item=id;o.price=1;o.currency="silver";
        o.selections={selection};d->offer_list.push_back(o);
    };
    const char *resist="damage_series_resist",*defense="adddefense_v";
    add(3152,3,1,7,1,resist,kArmour,10,226,18);add(3153,3,2,17,6,resist,kArmour,10,227,18);   // Khinh Giáp, Tỏa Tử Giáp
    add(3304,7,1,1,1,resist,kArmour,11,376,19);add(3305,7,2,11,6,resist,kArmour,11,377,19);   // Trường Ngoa, Ô Cách Ngoa
    add(3212,8,1,5,1,resist,kArmour,11,426,19);add(3213,8,2,15,6,resist,kArmour,11,427,19);   // Thô Ma, Xuyết Giáp Yêu Đái
    add(3788,5,1,8,3,defense,kJewel,73,1846,1);                                               // Thủy Trích Hạng Liên
    add(3141,6,1,2,3,defense,kJewel,76,1946,4);add(3142,6,2,12,8,defense,kJewel,76,1947,4);   // Hộ Thân Phù, Linh Lung Phù
    for(auto [npc,shop,sel]:{std::tuple{kArmour,11,19},std::tuple{kJewel,73,1}}){
        c::NpcService s;s.kind=c::NpcServiceKind::shop;s.npc=npc;s.map=6;s.shop=shop;s.selections={sel};d->service_list.push_back(s);
    }
    d->spots={{6,kArmour,{5990,3110}},{6,kJewel,{7229,3928}}};
    d->table.type_rate={{3,100},{5,150},{6,150},{7,100},{8,100}};
    d->table.level_rate={{1,5},{2,10},{3,20}};
    return d;
}
static void price(Data& d,int item,I value){for(auto& o:d.offer_list)if(o.item==item)o.price=value;}

struct Slot{int item,at;};   // at: vị trí đang mặc, -1 là trong túi
struct Trip{
    I silver=500,level=14;int bag=60,reserve=20;std::string extra;
    std::vector<Slot> have;
    std::vector<int> bought,shops;   // món đã mua theo thứ tự; NPC đã ghé (mỗi lần đổi NPC một phần tử)
    void run(const std::shared_ptr<Data>& d){
        Mover mover;Buyer buyer;World w;w.now+=12000;
        auto outfit=configured(e::make_outfitter(d,{mover,buyer}),
            R"("sell":false,"enhance":false,"repute_gear":false,"trade_money":"bound_then_silver","buy_gear_basic_reserve":)"+
            std::to_string(reserve)+extra);
        std::map<I,Slot> rows;I next=1;for(auto s:have)rows[next++]=s;
        int x=100,y=100;
        auto show=[&]{
            w.bind(6,x,y,level,0,0,0,bag,0,silver);
            std::vector<s::Object> out;for(auto& [db,s]:rows)out.push_back(goods(db,s.item,1,s.at));
            w.put(out);
        };
        show();
        std::size_t goals=0,sent=0;
        for(int i=0;i<200;++i){
            w.tick(*outfit,1100);buyer.next=c::TickResult::working;
            if(buyer.goals.size()>goals){
                const auto& o=buyer.goals[goals++].offer;
                check(goals<20,"mua không dừng");
                check(std::int64_t(o.price)<=silver-reserve,"mua phạm khoản giữ, món "+std::to_string(o.item));
                const auto used=std::count_if(rows.begin(),rows.end(),[](auto& r){return r.second.at<0;});
                check(used<bag,"mua khi túi đầy, món "+std::to_string(o.item));
                silver-=o.price;rows[next++]={o.item,-1};bought.push_back(o.item);
                if(shops.empty()||shops.back()!=o.npc)shops.push_back(o.npc);
                for(auto& p:d->spots)if(p.npc==o.npc){x=int(p.at.x)+5;y=int(p.at.y);}
                show();buyer.next=c::TickResult::done;
            }
            for(;sent<w.sent.size();++sent)if(w.sent[sent].command==131){   // mặc: "<role>:<thao tác>:<db>:<item>:..."
                std::istringstream in(w.sent[sent].body);std::string part;I db=0;
                for(int k=0;k<3&&std::getline(in,part,':');++k)if(k==2)db=std::stoll(part);
                const int at=e::equip_slot(d->item_list.at(rows.at(db).item));
                for(auto& [other,s]:rows)if(s.at==at)s.at=-1;
                rows.at(db).at=at;show();
            }
        }
    }
};
static std::string text(const std::vector<int>& v){std::string o;for(int x:v)o+=(o.empty()?"":" ")+std::to_string(x);return o;}
static void expect(const std::string& name,Trip t,const std::shared_ptr<Data>& d,const std::vector<int>& bought,const std::vector<int>& shops){
    t.run(d);
    check(t.bought==bought,name+": mua "+text(t.bought)+", mong đợi "+text(bought));
    check(t.shops==shops,name+": ghé "+text(t.shops)+", mong đợi "+text(shops));
}

int main(){try{
    using V=std::vector<int>;
    const Slot boots{3304,4},amulet{3141,6},belt{3212,2},body{3152,1};
    // Ca thật ktt391b118, ktt10decc7: mặc giày 3304, phù 3141, trống thắt lưng và dây chuyền.
    Trip real;real.have={body,boots,amulet};
    expect("ca thật",real,town(),{3212,3305,3788,3142},{kArmour,kJewel});
    // ktt6216719: trống cả áo.
    Trip bare;bare.have={boots,amulet};
    expect("ca thật thêm áo",bare,town(),{3152,3212,3305,3788,3142},{kArmour,kJewel});
    // Thiếu bạc: chỉ đủ hai ô trống thì lấp ô trống như cũ; thừa đúng một món thì gom được món đó.
    auto poor=real;poor.silver=22;
    expect("thiếu bạc",poor,town(),{3212,3788},{kArmour,kJewel});
    auto edge=real;edge.silver=23;
    expect("vừa đủ thêm một món",edge,town(),{3212,3305,3788},{kArmour,kJewel});
    // Túi gần đầy: còn một ô thì ô trống trước (đồ cũ của món nâng cấp chiếm mất ô cuối); còn hai ô thì gom được.
    auto full=real;full.bag=1;
    expect("túi còn một ô",full,town(),{3212,3788,3305},{kArmour,kJewel,kArmour});
    auto two=real;two.bag=2;
    expect("túi còn hai ô",two,town(),{3212,3305,3788,3142},{kArmour,kJewel});
    // Món nâng cấp đắt làm hụt tiền ô trống: giày mua được nếu xét riêng, nhưng sẽ hết tiền mua dây chuyền.
    auto d=town();price(*d,3305,100);price(*d,3788,50);
    auto costly=real;costly.silver=130;
    expect("nâng cấp đắt",costly,d,{3212,3788,3142},{kArmour,kJewel});
    // Áo cấp 2 quá ngân sách thì bỏ qua, vẫn gom giày.
    auto d2=town();price(*d2,3153,1000);
    auto skip=real;skip.level=17;
    expect("bỏ qua món đắt, xét món sau",skip,d2,{3213,3305,3788,3142},{kArmour,kJewel});
    // Chỉ còn nâng cấp ở hai nơi: gom ở nơi đang đứng, trừ khi tiền chỉ đủ món đứng trước.
    Trip up;up.have={body,boots,amulet,belt};
    expect("gom khi chỉ còn nâng cấp",up,town(),{3788,3142,3305},{kJewel,kArmour});
    up.silver=22;
    expect("nâng cấp thiếu bạc giữ thứ tự",up,town(),{3788,3305},{kJewel,kArmour});
    // Ô trống cũng gom: thứ tự vị trí xen kẽ hai cửa hàng.
    Trip mixed;mixed.have={boots};mixed.extra=R"(,"gear_slot_priority":["belt","necklace","body"])";
    expect("gom ô trống",mixed,town(),{3212,3152,3788},{kArmour,kJewel});
    mixed.silver=22;
    expect("ô trống thiếu bạc giữ thứ tự",mixed,town(),{3212,3788},{kArmour,kJewel});
    // Không có dịp mua nào thì vẫn không mua gì.
    auto off=real;off.extra=R"(,"buy_gear_occasions":[])";
    expect("ngoài dịp không mua",off,town(),{},{});
    {   // gear_wishlist: từng vị trí theo thứ tự, phần tử đầu là gear_to_buy.
        const auto t=town();const e::Wearer who{14,0,0,0,0};
        const std::vector<e::Gear> owned{{1,3304,0,4},{2,3141,0,6}};
        e::GearShopping shop;shop.slots={6,2,4,8,0};shop.map_hops={{6,0}};shop.money={{"silver",100}};
        shop.allow_silver=true;shop.max_spend=1000;
        auto items=[&](e::GearShopping::Need need){
            shop.need=need;V out;const auto list=e::gear_wishlist(*t,who,{},owned,shop);
            for(auto& p:list)out.push_back(p.offer.item);
            const auto one=e::gear_to_buy(*t,who,{},owned,shop);
            check(list.empty()==!one&&(!one||(one->offer.item==out[0]&&one->slot==list[0].slot)),"phần tử đầu là gear_to_buy");
            return out;
        };
        check(items(e::GearShopping::Need::empty_slot)==V{3212,3788},"ô trống: thắt lưng, dây chuyền");
        check(items(e::GearShopping::Need::upgrade)==V{3142,3305},"nâng cấp: phù, giày theo slots");
        check(items(e::GearShopping::Need::any)==V{3142,3212,3305,3788},"mọi vị trí theo slots");
        shop.money["silver"]=0;check(items(e::GearShopping::Need::any).empty(),"hết tiền: rỗng");
    }
    std::cout<<"economy-shop-trip-criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& ex){std::cerr<<"economy-shop-trip-criteria=FAIL "<<ex.what()<<"\n";return 1;}}
