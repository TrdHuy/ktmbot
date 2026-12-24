// make_survival (B4): mọi luật tra GameData lúc chạy, không đọc file luật ghim SHA.
// Ba ca lấy từ lần chạy thật trên QA (bot cấp 12 Minh Giáo chết ở map 38 khi săn quái 2204):
//   1. chết ở map đánh quái không thuộc danh sách tay vẫn hồi sinh về thành theo NewbieVillages;
//   2. thiếu thức ăn khi săn thì mua ở NPC bán (tra offers) rồi ăn, không cần luật food duyệt tay;
//   3. map cấm vật phẩm (MapSetting BanItems) thì không uống bình; map khác thì uống.
#include "../contract/survival.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
using namespace t;
namespace g=ktmbot::gameplay;
struct MockBuyer final : g::Buyer {
    std::vector<g::PurchaseGoal> goals;c::TickResult result=c::TickResult::working;
    bool buy(const g::PurchaseGoal& p)override{goals.push_back(p);return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return result;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
static s::Schema schema(){
    auto out=s::build_schema({
        {"c2_g_client_revive","int",{}},{"cs_spr_use_goods","int *int",{}},
        {"monster_realive_data","int int int int int int int int",{}},
        {"scmap_change","int int int int int int int uint",{}}});
    check(bool(out),"schema thử");return *out;
}
static c::ItemDef medicine(int id,int buff,std::vector<c::ItemEffect> effects){
    c::ItemDef i;i.id=id;i.genre=17;i.buff=buff;i.effects=std::move(effects);i.consumed=true;i.stack=50;return i;
}
// Dữ liệu như config server thật: map 38 đánh quái, map 6 thôn (NewbieVillages 6 7800 3400), Tửu Lầu bán thức ăn 128.
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();
    d->add_map(38,10).type="fight";
    d->add_map(39,10).type="fight";d->maps[39].banned_items={100};
    d->add_map(6).type="village";
    d->add_map(300).type="battle";   // chiến trường: server tự xử lý hồi sinh
    d->villages={{6,{7800,3400}}};
    d->item_list[100]=medicine(100,100021,{{"lifepotion_v",100,5000}});
    d->item_list[128]=medicine(128,100020,{{"lifegrow_v",15,1800000},{"managrow_v",15,1800000}});
    c::ShopOffer food{6,6782,201,201,821,128,50,"bound_silver"};
    d->shop={food};
    return d;
}
static s::Object bag_row(int db,int item,int count){
    return {{1,{I(db)}},{2,{I(item)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{I(count)}},{10,{I(1)}},{11,{I(0)}}};
}
struct Bot {
    std::shared_ptr<Data> d=data();
    MockMover mover;MockBuyer buyer;MockClicks clicks;World w;
    std::unique_ptr<g::Survival> sv;
    std::vector<s::Frame> frames;
    explicit Bot(int map,I hp=100,g::PolicyValues p=policy()){
        w.schema=schema();
        sv=g::survival::make_survival(p,d,{mover,buyer,clicks});
        w.bind(map,500,500,{},12,11);
        auto& role=w.receiver.world.character.role;
        role.set(16,hp);role.set(10,I(0));role.set(15,I(0));role.set(9,I(0));role.set(7,I(0));role.set(41,I(1000));
        role.set(19,I(100));role.set(21,I(100));role.fields.emplace_back(36,s::Value{s::List{}});   // danh sách buff rỗng như role_data thật
        w.receiver.world.goods.storage.replace(0,{});
    }
    // Đưa một gói server qua World thật của core rồi cho survival quan sát (đúng đường của bộ não).
    void feed(int command,s::Bytes body){
        s::Frame frame{command,std::move(body)};
        auto ev=w.receiver.world.receive(frame,w.schema,true,I(w.now));
        w.with([&](c::GameIo& io){sv->observe(frame,ev,io);return 0;});
    }
    void message(int command,std::string_view name,s::Object values){
        auto body=s::encode_message(w.schema,name,values);check(bool(body),"gói server thử");feed(command,std::move(*body));
    }
    void text(int command,const std::string& value){feed(command,s::Bytes(value.begin(),value.end()));}
    bool sent(int command)const{return std::count(w.sent.begin(),w.sent.end(),command)>0;}
};
int main(){try{
    {   // Không chết, đủ máu, không săn: không làm gì.
        Bot b(6);
        check(b.w.tick(*b.sv)==c::TickResult::idle&&!b.sv->needs_control()&&b.w.sent.empty(),"không có việc thì không làm gì");
        check(!b.sv->region_entry(),"không hồi sinh thì không chờ chuyển vùng");
    }
    {   // Khóa ngưỡng có mà sai thì dừng.
        auto p=policy();p["sit_hp_percent"]="0";Bot b(6,100,p);
        check(b.w.tick(*b.sv)==c::TickResult::failed,"ngưỡng ngồi hồi ngoài khoảng thì dừng");
        auto tuned=policy();tuned["sit_hp_percent"]="60";tuned["potion_hp_percent"]="30";Bot o(6,100,tuned);
        check(o.w.tick(*o.sv)==c::TickResult::idle,"ngưỡng trong khoảng thì chạy bình thường");
    }
    {   // Ca 175 số 1: chết ở map 38 (fight, không nằm trong danh sách tay nào) -> về thôn 6 theo NewbieVillages.
        Bot b(38,0);
        check(b.w.tick(*b.sv)==c::TickResult::working&&b.sent(50011),"chết ở map 38 thì gửi hồi sinh về thành (50011)");
        check(b.sv->needs_control(),"đang hồi sinh thì giữ quyền điều khiển");
        b.message(119,"monster_realive_data",{{1,{I(17)}},{2,{I(7800)}},{3,{I(3400)}},{4,{I(0)}},{5,{I(12)}},
                                              {6,{I(20)}},{7,{I(20)}},{8,{I(20)}}});
        b.text(162,"17:6:7800:3400:0:0");
        check(b.w.tick(*b.sv)!=c::TickResult::failed&&b.sent(123),"server báo đổi map về thôn 6 thì trả lời 123");
        b.message(123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(6)}},{4,{I(7800)}},{5,{I(3400)}},{6,{I(0)}},{7,{I(-1)}}});
        auto entry=b.sv->region_entry();
        check(entry&&entry->destination_map==6,"chờ vào vùng ở thôn 6 (điểm hồi sinh tra từ GameData)");
        check(b.sv->status().reason.find("reviewed")==std::string::npos,"không còn lý do 'chưa duyệt'");
    }
    {   // Chết ở chiến trường: server tự đưa về chỗ riêng; bot chờ, không gửi, không dừng.
        Bot b(300,0);
        check(b.w.tick(*b.sv)==c::TickResult::working&&b.w.sent.empty(),"map chiến trường thì không tự hồi sinh");
        check(b.sv->status().reason.find("revive handled by server for map type battle")!=std::string::npos,"lý do ghi loại map");
    }
    {   // Hồi sinh bị tắt theo hành vi: chặn, không dừng.
        Bot b(38,0);c::Behavior off;off.revive=false;b.sv->set_behavior(off);
        check(b.w.tick(*b.sv)!=c::TickResult::failed&&!b.sent(50011),"tắt hồi sinh thì không gửi");
    }
    {   // Ca 175 số 2: đang săn ở map 38, túi không có thức ăn -> mua 128 ở Tửu Lầu (tra offers), rồi ăn.
        Bot b(38);
        const g::ActivityFocus hunt{117,c::QuestTarget::kill_monster,0,false,33};
        b.sv->set_focus(hunt);
        check(b.w.tick(*b.sv)==c::TickResult::working&&b.sv->needs_control(),"thiếu thức ăn thì nắm quyền");
        check(b.buyer.goals.size()==1&&b.buyer.goals[0].offer.item==128&&b.buyer.goals[0].offer.npc==6782&&
              b.buyer.goals[0].count==5&&b.buyer.goals[0].why=="supply task=117","mua đúng món, đúng NPC, đủ mẻ food_batch");
        b.buyer.result=c::TickResult::done;
        b.w.receiver.world.goods.storage.replace(0,{bag_row(9001,128,5)});
        check(b.w.tick(*b.sv)==c::TickResult::working,"Buyer xong thì nhả lượt mua");
        b.w.now+=12000;  // qua thời gian chờ túi đồ được viết lại sau đăng nhập
        b.w.tick(*b.sv);
        check(b.sent(160),"có thức ăn trong túi, thiếu hiệu ứng thì ăn (gửi 160)");
        check(b.buyer.goals.size()==1,"đủ thức ăn thì không mua thêm");
    }
    {   // Thức ăn: không săn, xong tiến độ, nhiệm vụ nói chuyện thì không đi mua.
        Bot b(38);
        check(b.w.tick(*b.sv)==c::TickResult::idle&&b.buyer.goals.empty(),"không săn thì không mua");
        b.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,true,33});b.w.now+=1000;
        check(b.w.tick(*b.sv)==c::TickResult::idle&&b.buyer.goals.empty(),"đủ tiến độ thì không mua");
        b.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::talk,0,false,33});b.w.now+=1000;
        check(b.w.tick(*b.sv)==c::TickResult::idle&&b.buyer.goals.empty(),"nhiệm vụ nói chuyện thì không mua");
    }
    {   // Ca 175 số 3: thuốc bị cấm ở map 39 (BanItems) thì không uống; map 38 không cấm thì uống.
        for(int map:{39,38}){
            Bot b(map,20);
            b.w.receiver.world.goods.storage.replace(0,{bag_row(9002,100,10)});
            b.w.now+=12000;
            for(int i=0;i<3;++i)b.w.tick(*b.sv);
            if(map==39)check(!b.sent(160),"map cấm bình máu thì không gửi 160");
            else check(b.sent(160),"map không cấm, máu dưới ngưỡng thì uống bình (gửi 160)");
        }
    }
    std::cout<<"gameplay-survival=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-survival=FAIL "<<e.what()<<"\n";return 1;}}
