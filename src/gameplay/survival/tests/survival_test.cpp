// make_survival (B4): mọi luật tra GameData lúc chạy, không đọc file luật ghim SHA.
// Ba ca lấy từ lần chạy thật trên QA (bot cấp 12 Minh Giáo chết ở map 38 khi săn quái 2204):
//   1. chết ở map đánh quái không thuộc danh sách tay vẫn hồi sinh về thành theo NewbieVillages;
//   2. thiếu thức ăn khi săn thì mua ở NPC bán (tra offers) rồi ăn, không cần luật food duyệt tay;
//   3. map cấm vật phẩm (MapSetting BanItems) thì không uống bình; map khác thì uống.
#include "../contract/survival.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
// Config hành vi của test: mặc định của repo với nhịp như policy() cũ của harness, cộng ghi đè từng ca.
static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"potion_reply_ms":3000)"+(extra.empty()?"":","+extra)+"}");
}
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
    // Món thứ hai cùng loại để thử lựa chọn supply_use_choice, supply_buy_choice (chỉ có trong túi, cửa hàng khi ca test thêm).
    d->item_list[101]=medicine(101,100022,{{"lifepotion_v",40,5000}});
    d->item_list[129]=medicine(129,100023,{{"lifegrow_v",30,1800000}});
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
    explicit Bot(int map,I hp=100,const std::string& extra="",bool configured=true){
        w.schema=schema();
        sv=g::survival::make_survival({},d,{mover,buyer,clicks});
        if(configured)sv->set_behavior_config(cfg(extra));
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
    {   // Chưa nhận config hành vi thì dừng (không có giá trị dự phòng); có config thì chạy bình thường.
        Bot b(6,100,"",false);
        check(b.w.tick(*b.sv)==c::TickResult::failed&&!b.sv->status().reason.empty(),"chưa nhận config thì dừng");
        Bot o(6,100,R"("sit_hp_percent":60,"potion_hp_percent":30)");
        check(o.w.tick(*o.sv)==c::TickResult::idle,"config hợp lệ thì chạy bình thường");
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
        Bot b(38,0,R"("revive":false)");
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
    {   // sit_map_types: máu 30% ở thôn 6. Mặc định (village, city, faction) thì ngồi hồi; chỉ city thì không ngồi.
        Bot b(6,30);b.w.now+=12000;b.w.tick(*b.sv);
        check(b.sv->needs_control()&&b.sv->status().reason.empty(),"thôn thuộc sit_map_types: bắt đầu ngồi hồi (chờ ổn định rồi ngồi)");
        Bot o(6,30,R"("sit_map_types":["city"])");o.w.now+=12000;o.w.tick(*o.sv);
        check(!o.sv->needs_control()&&o.w.sent.empty(),"thôn không thuộc sit_map_types: không ngồi");
        Bot x(6,30,R"("sit_hp_percent":20)");x.w.now+=12000;x.w.tick(*x.sv);
        check(!x.sv->needs_control()&&x.w.sent.empty(),"máu 30% không dưới sit_hp_percent 20: không ngồi");
    }
    {   // potion_hp_percent: máu 20% ở map 38 có bình. Ngưỡng 10 thì không uống; ngưỡng 50 thì uống.
        auto drink=[](const std::string& extra){
            Bot b(38,20,extra);b.w.receiver.world.goods.storage.replace(0,{bag_row(9002,100,10)});b.w.now+=12000;
            for(int i=0;i<3;++i)b.w.tick(*b.sv);
            return b.sent(160);
        };
        check(!drink(R"("potion_hp_percent":10)"),"máu 20% không dưới potion_hp_percent 10: không uống");
        check(drink(R"("potion_hp_percent":50)"),"máu 20% dưới potion_hp_percent 50: uống");
        check(!drink(R"("potion":false)"),"potion = false: không uống");
    }
    {   // supply_use_choice: túi có bình 100 (hồi 100) và 101 (hồi 40). strongest uống 100, weakest uống 101.
        auto used=[](const std::string& extra){
            Bot b(38,20,extra);
            b.w.receiver.world.goods.storage.replace(0,{bag_row(9002,100,10),bag_row(9003,101,10)});b.w.now+=12000;
            std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
            for(int i=0;i<3&&!b.sent(160);++i)b.w.tick(*b.sv);
            std::cout.rdbuf(old);
            const auto text=log.str();
            return text.find("item=100 db=9002")!=std::string::npos?9002:text.find("item=101 db=9003")!=std::string::npos?9003:0;
        };
        check(used("")==9002,"supply_use_choice = strongest: uống bình hồi nhiều nhất");
        check(used(R"("supply_use_choice":"weakest")")==9003,"supply_use_choice = weakest: uống bình hồi ít nhất");
    }
    {   // potion_min, potion_stock: đang săn, đủ thức ăn, có 2 bình máu. potion_min 1 (mặc định) thì không mua; potion_min 3
        // thì mua cho đủ potion_stock 5 (mua thêm 3).
        auto buy=[](const std::string& extra){
            auto b=std::make_unique<Bot>(38,100,extra);
            c::ShopOffer potion{6,6782,201,202,822,100,10,"bound_silver"};b->d->shop.push_back(potion);
            b->w.receiver.world.goods.storage.replace(0,{bag_row(9001,128,5),bag_row(9002,100,2)});
            b->sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});
            b->w.tick(*b->sv);
            return b;
        };
        auto none=buy("");check(none->buyer.goals.empty(),"còn 2 bình, potion_min 1: không mua");
        auto some=buy(R"("potion_min":3)");
        check(some->buyer.goals.size()==1&&some->buyer.goals[0].offer.item==100&&some->buyer.goals[0].count==5,
              "còn 2 bình, potion_min 3: mua cho đủ potion_stock 5");
    }
    {   // supply_buy_choice: hai món thức ăn có bán, 128 (hồi 15, giá 50) và 129 (hồi 30, giá 80). cheapest mua 128,
        // strongest mua 129.
        auto bought=[](const std::string& extra){
            Bot b(38,100,extra);
            c::ShopOffer better{6,6782,201,203,823,129,80,"bound_silver"};b.d->shop.push_back(better);
            b.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});
            b.w.tick(*b.sv);
            return b.buyer.goals.empty()?0:b.buyer.goals[0].offer.item;
        };
        check(bought("")==128,"supply_buy_choice = cheapest: món rẻ nhất");
        check(bought(R"("supply_buy_choice":"strongest")")==129,"supply_buy_choice = strongest: món hồi nhiều nhất");
    }
    {   // supply_only_when_hunting: không săn, túi không có thức ăn. Bật (mặc định) thì không mua; tắt thì mua.
        Bot on(38);on.w.tick(*on.sv);check(on.buyer.goals.empty(),"supply_only_when_hunting = true: không săn thì không mua");
        Bot off(38,100,R"("supply_only_when_hunting":false)");off.w.tick(*off.sv);
        check(off.buyer.goals.size()==1&&off.buyer.goals[0].offer.item==128,"supply_only_when_hunting = false: thiếu là mua");
    }
    {   // supply_retry_ms: Buyer từ chối thì chờ supply_retry_ms mới thử lại; đổi config lúc chạy áp ở quyết định kế.
        struct Refuse final : g::Buyer {
            unsigned asked=0;
            bool buy(const g::PurchaseGoal&)override{++asked;return false;}
            int count_in_bag(int)const override{return 0;}
            c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
            void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
            void interrupted(const c::FinishIntent&)override{}
            c::CapabilityStatus status()const override{return {false,"bận"};}
        };
        auto d=data();MockMover mover;Refuse buyer;MockClicks clicks;World w;w.schema=schema();
        auto sv=g::survival::make_survival({},d,{mover,buyer,clicks});sv->set_behavior_config(cfg(R"("supply_retry_ms":5000)"));
        w.bind(38,500,500,{},12,11);w.receiver.world.character.role.set(41,I(1000));
        w.receiver.world.character.role.fields.emplace_back(36,s::Value{s::List{}});w.receiver.world.goods.storage.replace(0,{});
        sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});
        w.tick(*sv);check(buyer.asked==1,"thiếu thức ăn: hỏi Buyer");
        for(int i=0;i<6;++i)w.tick(*sv);   // 3,6 s < 5 s
        check(buyer.asked==1,"chưa hết supply_retry_ms: không hỏi lại");
        w.tick(*sv,2000);check(buyer.asked==2,"hết supply_retry_ms: hỏi lại");
    }
    std::cout<<"gameplay-survival=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-survival=FAIL "<<e.what()<<"\n";return 1;}}
