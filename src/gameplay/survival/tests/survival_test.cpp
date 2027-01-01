// make_survival (B4): mọi luật tra GameData lúc chạy, không đọc file luật ghim SHA.
// Ba ca lấy từ lần chạy thật trên QA (bot cấp 12 Minh Giáo chết ở map 38 khi săn quái 2204):
//   1. chết ở map đánh quái không thuộc danh sách tay vẫn hồi sinh về thành theo NewbieVillages;
//   2. thiếu thức ăn khi săn thì mua ở NPC bán (tra offers) rồi ăn, không cần luật food duyệt tay;
//   3. map cấm vật phẩm (MapSetting BanItems) thì không uống bình; map khác thì uống.
// Đổi trạng thái giữa lúc chờ (ca 175 ngày 24/12/2026, bộ não từng dừng hẳn):
//   4. `potion role, level, maxima, map or life changed`: đóng ý định theo túi server, rồi tính lại;
//   5. `inventory reload during pending food use`: như trên với thức ăn.
#include "../contract/survival.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
// Config hành vi của test: mặc định của repo với nhịp như các ca chạy nhanh, cộng ghi đè từng ca.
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
        {"c2_g_client_revive","int",{}},{"c2_g_sprite_change_action","int int int int long",{}},{"cs_spr_use_goods","int *int",{}},{"g2_c_show_revive_frame","text bool",{}},
        {"sprite_life_change_data","int int int int int int int",{}},
        {"monster_realive_data","int int int int int int int int",{}},
        {"scmap_change","int int int int int int int uint",{}},{"g2_c_move_speed_changed","int int",{}}});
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
    d->item_list[111]=medicine(111,100022,{{"manapotion_v",100,5000}});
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
        sv=g::survival::make_survival(d,{mover,buyer,clicks});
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
    // Server mở bảng hồi sinh khi role chết thật (S50010, GameObject_FightProperties.cs:922).
    void revive_frame(){message(50010,"g2_c_show_revive_frame",{{1,{std::string("Địa điểm trọng thương")}},{2,{false}}});}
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
        Bot b(38,0);b.revive_frame();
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
    {   // Ca 175 ngày 26/12/2026 (kttcd55374): đang chờ về thành thì quái chết muộn, server gửi 141 (kinh nghiệm), 131 (túi) và
        // 139 (tiến độ). Bot cũ so cả túi, kinh nghiệm, tiến độ rồi hỏng hẳn. Ca sau: lên cấp trong lúc chờ.
        for(const std::string progress:{"17:12:50:0","17:13:0:0"}){
            Bot b(38,0);
            auto focus=[&](int n){b.sv->set_focus(g::ActivityFocus{361,c::QuestTarget::kill_monster,n,false,9});};
            b.w.receiver.world.goods.storage.replace(0,{bag_row(5,128,30)});focus(3);b.revive_frame();b.w.tick(*b.sv);
            b.message(119,"monster_realive_data",{{1,{I(17)}},{2,{I(7800)}},{3,{I(3400)}},{4,{I(0)}},{5,{I(12)}},
                                                  {6,{I(20)}},{7,{I(20)}},{8,{I(20)}}});
            b.text(162,"17:6:7800:3400:0:0");b.w.tick(*b.sv);
            b.message(123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(6)}},{4,{I(7800)}},{5,{I(3400)}},{6,{I(0)}},{7,{I(-1)}}});
            b.text(141,progress);
            b.w.receiver.world.goods.storage.replace(0,{bag_row(5,128,29)});focus(4);
            check(b.w.with([&](c::GameIo& io){return b.sv->region_entered(io);}),"sống lại đúng thôn 6 thì xác nhận hồi sinh dù kinh nghiệm, túi, tiến độ đổi");
            const auto& done=b.w.finished.back();
            check(done.first==c::RequestPhase::confirmed&&done.second.find(";changed=")!=std::string::npos&&
                  done.second.find(progress=="17:12:50:0"?"xp:0>50":"level:12>13")!=std::string::npos&&
                  done.second.find("progress:3>4")!=std::string::npos&&done.second.find("bag-sha:")!=std::string::npos,"nhật ký ghi thứ đã đổi: "+done.second);
            check(b.w.tick(*b.sv)!=c::TickResult::failed,"bộ não chơi tiếp");
        }
    }
    {   // Đổi phiên giữa lúc chờ hồi sinh vẫn là lỗi thật, có lý do rõ.
        Bot b(38,0);b.revive_frame();b.w.tick(*b.sv);++b.w.id.connection_generation;
        check(b.w.tick(*b.sv)==c::TickResult::failed&&b.sv->status().reason=="recovery failed: recovery authority changed","đổi phiên thì dừng");
        check(b.w.finished.back().first==c::RequestPhase::indeterminate,"ý định hồi sinh cũ không được xác nhận");
    }
    {   // Ca 175 ngày 24/12/2026 (ktt45d0a2b): role mới cấp 1 vừa vào thôn 6, RoleData báo máu 0, chưa có bảng hồi sinh;
        // vài trăm ms sau server báo đủ máu (166). Bot cũ gửi hồi sinh ngay, server bỏ qua (không chết), ý định hết hạn.
        Bot b(6,0);
        check(b.w.tick(*b.sv)!=c::TickResult::failed&&!b.sent(50011),"máu 0 lúc vào game, chưa có bảng hồi sinh: không gửi hồi sinh");
        check(!b.sv->needs_control()&&!b.sv->region_entry(),"không giữ quyền, không chờ chuyển vùng");
        b.message(166,"sprite_life_change_data",{{1,{I(17)}},{2,{I(200)}},{3,{I(100)}},{4,{I(0)}},{5,{I(200)}},{6,{I(100)}},{7,{I(0)}}});
        b.w.now+=1000;
        check(b.w.tick(*b.sv)!=c::TickResult::failed&&!b.sent(50011),"server báo đủ máu: vẫn không hồi sinh");
        // Bảng hồi sinh của phiên đã đóng (máu dương) không còn hiệu lực: chết lần sau phải có bảng mới.
        Bot o(6,0);o.revive_frame();
        o.message(166,"sprite_life_change_data",{{1,{I(17)}},{2,{I(200)}},{3,{I(100)}},{4,{I(0)}},{5,{I(200)}},{6,{I(100)}},{7,{I(0)}}});
        o.w.receiver.world.character.role.set(16,I(0));
        check(o.w.tick(*o.sv)!=c::TickResult::failed&&!o.sent(50011),"bảng hồi sinh đã đóng thì không hồi sinh");
    }
    {   // KiemTheMobile#283: server bỏ im lặng lệnh hồi sinh thì hết hạn đóng ý định, gửi lại, trong trần revive_max; không dừng.
        Bot b(38,0,R"("revive_max":2)");b.revive_frame();b.w.tick(*b.sv);
        auto revives=[&]{return std::count(b.w.sent.begin(),b.w.sent.end(),50011);};
        check(revives()==1,"gửi hồi sinh");
        check(b.w.tick(*b.sv,60000)!=c::TickResult::failed&&b.w.finished.size()==1&&b.w.finished[0].first==c::RequestPhase::indeterminate,"hết hạn: để bộ não đối chiếu, không dừng");
        for(int i=0;i<4;++i)check(b.w.tick(*b.sv)!=c::TickResult::failed,"vẫn chạy");
        check(revives()==2,"còn chết thì hồi sinh lại");
    }
    {   // Ngồi hồi cũng vậy (server bỏ lệnh ngồi khi bị khống chế): ngồi lại, lần sau nghỉ thêm một reply_ms.
        Bot b(6,30);b.w.now+=12000;
        for(int i=0;i<30&&b.w.sent.empty();++i)b.w.tick(*b.sv);
        check(b.w.sent==std::vector<int>{50008},"gửi lệnh ngồi: "+b.sv->status().reason);
        check(b.w.tick(*b.sv,600000)!=c::TickResult::failed&&b.w.finished.size()==1,"hết hạn: không dừng");
        for(int i=0;i<30&&b.w.sent.size()<2;++i)b.w.tick(*b.sv);
        check(b.w.sent.size()==2,"ngồi lại");
    }
    {   // Cửa hàng thức ăn im lặng (Buyer trả idle): không dừng, chờ supply_retry_ms rồi mới mua lại.
        Bot b(38);b.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});b.w.tick(*b.sv);
        b.buyer.result=c::TickResult::idle;check(b.w.tick(*b.sv)==c::TickResult::working&&b.buyer.goals.size()==1,"Buyer bỏ lần mua");
        for(int i=0;i<10;++i)b.w.tick(*b.sv);
        check(b.buyer.goals.size()==1,"chưa tới giờ mua lại");
        b.w.tick(*b.sv,60000);b.w.tick(*b.sv);check(b.buyer.goals.size()==2,"tới giờ thì mua lại");
    }
    {   // Chết ở chiến trường: server tự đưa về chỗ riêng; bot chờ, không gửi, không dừng.
        Bot b(300,0);b.revive_frame();
        check(b.w.tick(*b.sv)==c::TickResult::working&&b.w.sent.empty(),"map chiến trường thì không tự hồi sinh");
        check(b.sv->status().reason.find("revive handled by server for map type battle")!=std::string::npos,"lý do ghi loại map");
    }
    {   // Hồi sinh bị tắt theo hành vi: chặn, không dừng.
        Bot b(38,0,R"("revive":false)");b.revive_frame();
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
    {   // Farm (#331): săn mà không có nhiệm vụ (mã 0) thì vẫn mua thức ăn.
        Bot b(38);b.sv->set_focus(g::ActivityFocus{0,c::QuestTarget::kill_monster,0,false,0});
        check(b.w.tick(*b.sv)==c::TickResult::working&&b.buyer.goals.size()==1&&b.buyer.goals[0].offer.item==128,"đang farm mà thiếu thức ăn thì mua");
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
    {   // Hai món thức ăn có bán, 128 (hồi 15, giá 50) và 129 (hồi 30, giá 80).
        auto bought=[](const std::string& extra){
            Bot b(38,100,extra);
            c::ShopOffer better{6,6782,201,203,823,129,80,"bound_silver"};b.d->shop.push_back(better);
            b.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});
            b.w.tick(*b.sv);
            return b.buyer.goals.empty()?0:b.buyer.goals[0].offer.item;
        };
        check(bought("")==129&&bought(R"("supply_buy_choice":"strongest")")==129,"thức ăn: luôn món hồi nhiều nhất, không theo supply_buy_choice (#308)");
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
        auto sv=g::survival::make_survival(d,{mover,buyer,clicks});sv->set_behavior_config(cfg(R"("supply_retry_ms":5000)"));
        w.bind(38,500,500,{},12,11);w.receiver.world.character.role.set(41,I(1000));
        w.receiver.world.character.role.fields.emplace_back(36,s::Value{s::List{}});w.receiver.world.goods.storage.replace(0,{});
        sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});
        w.tick(*sv);check(buyer.asked==1,"thiếu thức ăn: hỏi Buyer");
        for(int i=0;i<6;++i)w.tick(*sv);   // 3,6 s < 5 s
        check(buyer.asked==1,"chưa hết supply_retry_ms: không hỏi lại");
        w.tick(*sv,2000);check(buyer.asked==2,"hết supply_retry_ms: hỏi lại");
    }
    {   // Ca 4 (log 175: combat-potion=FAIL reason=potion role, level, maxima, map or life changed, sau đó brain-failed).
        // Đang chờ bình thì cộng tiềm năng làm máu tối đa đổi. Túi server cho biết kết quả: bình mất một -> confirmed;
        // hết hạn chờ mà bình còn nguyên -> rejected. Bộ não không dừng, lượt sau tính lại và uống tiếp.
        for(bool used:{true,false}){
            Bot b(38,20);
            b.w.receiver.world.goods.storage.replace(0,{bag_row(9002,100,10)});b.w.now+=12000;
            for(int i=0;i<3&&!b.sent(160);++i)b.w.tick(*b.sv);
            check(b.sent(160),"máu thấp: uống bình");
            auto& role=b.w.receiver.world.character.role;
            role.set(17,I(140));                                        // cộng tiềm năng: máu tối đa 100 -> 140
            if(used)b.w.receiver.world.goods.storage.replace(0,{bag_row(9002,100,9)});
            b.w.observe(*b.sv,166,{});
            std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
            auto r=b.w.tick(*b.sv,100);
            if(!used)for(int i=0;i<10&&b.w.finished.empty();++i)r=b.w.tick(*b.sv,1000);   // tới hạn potion_reply_ms
            std::cout.rdbuf(old);
            check(r!=c::TickResult::failed&&b.w.finished.size()==1,used?"bình đã mất: đóng ngay, không dừng":"bình còn nguyên: đóng khi hết hạn chờ, không dừng");
            check(b.w.finished[0].first==(used?c::RequestPhase::confirmed:c::RequestPhase::rejected),
                  used?"bình mất một: confirmed":"bình còn nguyên: rejected");
            check(b.w.finished[0].second.find("potion-reconciled=bag;why=potion role, level, maxima, map or life changed")!=std::string::npos,
                  "biên nhận ghi lý do và nguồn đối chiếu");
            check(log.str().find("combat-potion=RECONCILED")!=std::string::npos&&log.str().find("FAIL")==std::string::npos,"log RECONCILED, không FAIL");
            const auto before=std::count(b.w.sent.begin(),b.w.sent.end(),160);
            for(int i=0;i<20&&std::count(b.w.sent.begin(),b.w.sent.end(),160)==before;++i){b.w.serve(*b.sv);b.w.tick(*b.sv,1000);}
            check(std::count(b.w.sent.begin(),b.w.sent.end(),160)>before,"máu vẫn dưới ngưỡng: survival tính lại và uống tiếp");
        }
    }
    {   // Ca 5 (log 175: main-quest=FAIL reason=inventory reload during pending food use; no replay, sau đó brain-failed).
        // Đang chờ ăn thì server tải lại túi. Ăn rồi (món mất một, có buff 100020) -> confirmed; hết hạn chờ mà món còn
        // nguyên, không buff -> rejected, rồi ăn lại.
        for(bool eaten:{true,false}){
            Bot b(38);
            b.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});
            b.w.receiver.world.goods.storage.replace(0,{bag_row(9001,128,8)});b.w.now+=12000;
            for(int i=0;i<3&&!b.sent(160);++i)b.w.tick(*b.sv);
            check(b.sent(160),"thiếu buff thức ăn khi săn: ăn");
            auto& role=b.w.receiver.world.character.role;
            if(eaten){
                b.w.receiver.world.goods.storage.replace(0,{bag_row(9001,128,7)});
                for(auto& [tag,value]:role.fields)if(tag==36)
                    value=s::Value{s::List{s::Value{s::Object{{1,{I(100020)}},{2,{I(1)}},{3,{I(1800000)}},{4,{I(1)}}}}}};
            }
            ktmcore::session::WorldEvent reload;reload.goods.reload=true;
            b.w.observe(*b.sv,237,reload);
            std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
            auto r=b.w.tick(*b.sv,100);
            if(!eaten)for(int i=0;i<10&&b.w.finished.empty();++i)r=b.w.tick(*b.sv,1000);   // tới hạn reply_ms
            std::cout.rdbuf(old);
            check(r!=c::TickResult::failed&&b.w.finished.size()==1,eaten?"đã ăn: đóng ngay, không dừng":"chưa ăn: đóng khi hết hạn chờ, không dừng");
            check(b.w.finished[0].first==(eaten?c::RequestPhase::confirmed:c::RequestPhase::rejected),
                  eaten?"món mất một và có buff: confirmed":"món còn nguyên, không buff: rejected");
            check(b.w.finished[0].second.find("reconciled=bag;why=inventory reload during pending food use")!=std::string::npos,
                  "biên nhận ghi lý do và nguồn đối chiếu");
            check(log.str().find("kind=food consumed=")!=std::string::npos&&log.str().find("FAIL")==std::string::npos,"log RECONCILED, không FAIL");
            const auto before=std::count(b.w.sent.begin(),b.w.sent.end(),160);
            for(int i=0;i<30;++i){b.w.serve(*b.sv);b.w.tick(*b.sv,1000);}
            const auto after=std::count(b.w.sent.begin(),b.w.sent.end(),160);
            check(eaten?after==before:after>before,eaten?"đã có buff: không ăn thêm":"chưa ăn: survival tính lại và ăn lại");
        }
    }
    {   // KiemTheMobile#462 (175, 1/1/2027, ktt7cf37fb): server báo món ở ô khác ô bot nhớ (131, chỉ khác vị trí). Trước đây bot dừng hẳn.
        for(bool food:{true,false})for(bool moved:{true,false}){
            const int db=food?9001:9002;
            Bot b(38,food?100:20);if(food)b.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});
            b.w.receiver.world.goods.storage.replace(0,{bag_row(db,food?128:100,8)});b.w.now+=12000;
            for(int i=0;i<3&&!b.sent(160);++i)b.w.tick(*b.sv);
            check(b.sent(160),"gửi lệnh dùng món");
            if(food)for(auto& [tag,value]:b.w.receiver.world.character.role.fields)if(tag==36)
                value=s::Value{s::List{s::Value{s::Object{{1,{I(100020)}},{2,{I(1)}},{3,{I(1800000)}},{4,{I(1)}}}}}};
            std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
            // moved: còn 7 món, ở ô 4. Ngược lại: số lượng về 5, không giải thích được bằng một lần dùng.
            b.feed(131,s::encode_direct(std::array<std::int32_t,8>{0,3,db,-1,0,moved?7:5,moved?4:0,0}));
            auto r=b.w.tick(*b.sv,100);
            for(int i=0;i<10&&b.w.finished.empty()&&r!=c::TickResult::failed;++i)r=b.w.tick(*b.sv,1000);
            std::cout.rdbuf(old);
            check(r!=c::TickResult::failed&&b.w.finished.size()==1,"biên nhận lệch: đóng ý định, không dừng bot");
            check(b.w.finished[0].first==(moved?c::RequestPhase::confirmed:c::RequestPhase::indeterminate),moved?"chỉ đổi ô: đã dùng":"số lượng lạ: chưa rõ");
            check(b.w.finished[0].second.find(moved?"count=8>7 index=0>4":"count=8>5")!=std::string::npos,"nhật ký ghi chỗ lệch: "+b.w.finished[0].second);
            check(std::count(b.w.sent.begin(),b.w.sent.end(),160)==1,"không dùng lần hai");
        }
    }
    {   // KiemTheMobile#308: bot tự ăn món yếu rồi mới có món tốt cùng buff: ăn đè ngay. Server chỉ báo thêm một buff 100020 mới.
        const auto pills=[](Bot& b){return std::count(b.w.sent.begin(),b.w.sent.end(),160);};
        const auto start=[](Bot& b){   // thêm món 130 rồi dựng lại, vì Sống sót đọc danh sách món lúc dựng
            b.d->item_list[130]=medicine(130,100020,{{"lifegrow_v",45,1800000},{"managrow_v",45,1800000}});
            b.sv=g::survival::make_survival(b.d,{b.mover,b.buyer,b.clicks});b.sv->set_behavior_config(cfg());
            b.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});b.w.now+=12000;};
        const auto buff=[](Bot& b,I at){
            for(auto& [tag,value]:b.w.receiver.world.character.role.fields)if(tag==36)
                value=s::Value{s::List{s::Value{s::Object{{1,{I(100020)}},{2,{at}},{3,{I(1800000)}},{4,{I(1)}}}}}};};
        const auto bag=[](Bot& b,int weak,int good){
            std::vector<s::Object> rows{bag_row(9001,128,weak)};if(good)rows.push_back(bag_row(9002,130,good));
            check(b.w.receiver.world.goods.storage.replace(0,std::move(rows)),"túi thử");};
        const auto reload=[](Bot& b){ktmcore::session::WorldEvent ev;ev.goods.reload=true;b.w.observe(*b.sv,237,ev);};
        for(const bool accepted:{true,false}){
            Bot b(38);start(b);bag(b,8,0);
            for(int i=0;i<3&&!pills(b);++i)b.w.tick(*b.sv);
            check(pills(b)==1,"đói: ăn món yếu đang có");bag(b,7,0);buff(b,1);reload(b);b.w.tick(*b.sv,100);
            for(int i=0;i<10;++i)b.w.tick(*b.sv,1000);
            check(pills(b)==1,"chưa có món tốt hơn: không ăn thêm");
            bag(b,7,6);for(int i=0;i<30&&pills(b)==1;++i)b.w.tick(*b.sv,1000);
            check(pills(b)==2,"có món tốt hơn: ăn đè, không chờ hết nửa giờ");
            check(b.w.finished.size()==1,"còn chờ server: buff cũ đang có không phải là đã ăn");
            if(accepted){bag(b,7,5);buff(b,2);reload(b);}
            for(int i=0;i<30;++i)b.w.tick(*b.sv,1000);
            check(b.w.finished.size()==2&&b.w.finished[1].first==(accepted?c::RequestPhase::confirmed:c::RequestPhase::rejected)&&pills(b)==2,
                  accepted?"ăn đè được: thôi":"server không cho đè: chờ buff cũ hết, không gửi mãi");
        }
        Bot unknown(38);start(unknown);bag(unknown,7,6);buff(unknown,1);
        for(int i=0;i<30;++i)unknown.w.tick(*unknown.sv,1000);
        check(!pills(unknown),"không biết buff của món nào (vừa vào game): không ăn phí");
    }
    {   // KiemTheMobile#308 (175, 26/12/2026): đang có buff thức ăn, nội lực 20/100. Trước đây không bao giờ uống bình nội lực.
        const std::string mana=R"("potion_mp_percent":30)";
        auto fed=[](Bot& b,std::vector<s::Object> bag){
            for(auto& [tag,value]:b.w.receiver.world.character.role.fields)if(tag==36)
                value=s::Value{s::List{s::Value{s::Object{{1,{I(100020)}},{2,{I(1)}},{3,{I(1800000)}},{4,{I(1)}}}}}};
            b.w.receiver.world.character.role.set(18,I(20));
            b.w.receiver.world.goods.storage.replace(0,std::move(bag));b.w.now+=12000;
        };
        auto uses=[](Bot& b){return std::count(b.w.sent.begin(),b.w.sent.end(),160);};
        auto drink=[&](Bot& b,int db,I hp,I mp){   // uống một bình, server trả túi và máu, nội lực
            const auto before=uses(b);
            for(int i=0;i<4&&uses(b)==before;++i)b.w.tick(*b.sv);
            check(uses(b)==before+1,"gửi 160 cho bình db="+std::to_string(db));
            b.feed(131,s::encode_direct(std::array<std::int32_t,8>{0,3,db,-1,0,2,0,0}));
            b.message(166,"sprite_life_change_data",{{1,{I(17)}},{2,{hp}},{3,{mp}},{4,{I(0)}},{5,{I(100)}},{6,{I(100)}},{7,{I(100)}}});
            check(b.w.tick(*b.sv,100)!=c::TickResult::failed&&!b.w.finished.empty()&&b.w.finished.back().first==c::RequestPhase::confirmed&&
                  b.w.finished.back().second.find("db="+std::to_string(db)+";")!=std::string::npos,"xác nhận bằng số liệu server db="+std::to_string(db));
        };
        Bot only(38,20,mana);fed(only,{bag_row(9011,111,3)});drink(only,9011,20,60);   // máu cũng thấp nhưng túi chỉ có bình nội lực
        Bot both(38,20,mana);fed(both,{bag_row(9002,100,3),bag_row(9011,111,3)});
        drink(both,9002,90,20);drink(both,9011,90,60);                                 // máu trước, rồi nội lực, không chờ hết 5 giây
        // Vừa hồi sinh ở thôn 6, nhiệm vụ săn còn đó, hết bình nội lực: mua lại 111.
        Bot shop(6,100,mana);shop.d->shop.push_back({6,6782,201,203,681,111,10,"bound_silver"});
        fed(shop,{bag_row(9001,128,5),bag_row(9002,100,5)});
        shop.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});shop.w.tick(*shop.sv);
        check(shop.buyer.goals.size()==1&&shop.buyer.goals[0].offer.item==111&&shop.buyer.goals[0].count==5,"ở thôn, hết bình nội lực: mua lại");
    }
    {   // Contract trang-bi-theo-cap: supplies_short theo ngưỡng mua lại, kể cả khi không săn quái và chưa đủ tiền.
        const std::string food=R"("food_buy":true,"food_min":2,"food_batch":5,"supply_only_when_hunting":true,"potion":false)";
        Bot b(38,100,food);
        auto short_now=[&](Bot& x){return x.w.with([&](c::GameIo& io){return x.sv->supplies_short(io);});};
        check(short_now(b),"túi không có thức ăn: thiếu (không săn quái vẫn tính)");
        b.w.receiver.world.goods.storage.replace(0,{bag_row(9001,128,1)});
        check(short_now(b),"một phần dưới food_min 2: thiếu");
        b.w.receiver.world.goods.storage.replace(0,{bag_row(9001,128,2)});
        check(!short_now(b),"đủ food_min: không thiếu");
        Bot off(38,100,R"("food_buy":false,"potion":false)");
        check(!short_now(off),"food_buy tắt, potion tắt: không xét");
        Bot pot(38,100,R"("food_buy":false,"potion":true,"potion_hp_percent":30,"potion_mp_percent":0,"potion_min":1,"potion_stock":5)");
        check(short_now(pot),"bình máu đang bật mà túi không có: thiếu");
        pot.w.receiver.world.goods.storage.replace(0,{bag_row(9002,100,3)});
        check(!short_now(pot),"có bình máu từ potion_min: không thiếu");
    }
    {   // KiemTheMobile#298: can_restock: thiếu mà lúc này mua được không.
        const std::string food=R"("food_buy":true,"food_min":2,"food_batch":5,"supply_only_when_hunting":false,"potion":false)";
        auto can=[&](Bot& x){return x.w.with([&](c::GameIo& io){return x.sv->can_restock(io);});};
        auto money=[&](Bot& x,I bound,I silver){auto& role=x.w.receiver.world.character.role;role.set(41,bound);role.set(7,silver);};
        Bot b(6,100,food);money(b,100000,0);
        check(can(b),"thiếu thức ăn, đủ tiền, có chỗ bán: mua được");
        money(b,0,0);
        check(!can(b),"hết tiền: không mua được");
        money(b,100000,0);b.w.receiver.world.goods.storage.replace(0,{bag_row(9001,128,5)});
        check(!can(b),"không thiếu thì không cần mua");
        Bot h(6,100,R"("food_buy":true,"food_min":2,"food_batch":5,"supply_only_when_hunting":true,"potion":false)");money(h,100000,0);
        check(!can(h),"chỉ mua khi săn mà đang không săn: lúc này không mua");
        h.sv->set_focus(g::ActivityFocus{117,c::QuestTarget::kill_monster,0,false,33});
        check(can(h),"đang săn: mua được");
    }
    // Tiêu chí của contract nơi hồi sinh do server chọn (KiemTheMobile#381). NewbieVillages chỉ có thôn 6; điểm đã lưu nằm ở thôn 5.
    const auto dead=[](int map){auto b=std::make_unique<Bot>(map,0);b->d->add_map(5).type="village";b->revive_frame();b->w.tick(*b->sv);
        check(b->sent(50011),"chết thì gửi về thành");return b;};
    const auto revived=[](Bot& b,I x,I y,I role=17){b.message(119,"monster_realive_data",{{1,{role}},{2,{x}},{3,{y}},{4,{I(0)}},{5,{I(12)}},
        {6,{I(100)}},{7,{I(20)}},{8,{I(20)}}});};
    const auto speed=[](Bot& b,I role=17){b.message(45019,"g2_c_move_speed_changed",{{1,{role}},{2,{I(12)}}});};
    const auto moved=[](Bot& b,I map,I x,I y){b.message(123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{map}},{4,{x}},{5,{y}},{6,{I(0)}},{7,{I(-1)}}});};
    const auto entered=[](Bot& b){return b.w.with([&](c::GameIo& io){return b.sv->region_entered(io);});};
    const auto closed=[](Bot& b,const std::string& place){return b.w.finished.size()==1&&b.w.finished[0].first==c::RequestPhase::confirmed&&
        b.w.finished[0].second.find(place)!=std::string::npos&&b.w.tick(*b.sv)!=c::TickResult::failed&&!b.sv->needs_control();};
    {   // Về điểm đã lưu, không có trong NewbieVillages. 162 tới muộn hơn 119 một nhịp vẫn chờ, không coi là đã xong.
        const auto b=dead(38);revived(*b,1580,2260);
        check(b->w.tick(*b->sv)!=c::TickResult::failed&&b->w.finished.empty(),"mới có 119: chưa biết có đổi map không, chờ");
        b->text(162,"17:5:1580:2260:0:0");speed(*b);
        check(b->w.tick(*b->sv)!=c::TickResult::failed&&b->sent(123),"server đưa về thôn 5: trả lời 123");
        moved(*b,5,1580,2260);const auto entry=b->sv->region_entry();
        check(entry&&entry->destination_map==5&&entry->cause=="revive"&&entered(*b),"vào thôn 5: đúng lần hồi sinh đang chờ");
        check(closed(*b,";to-map=5;to-x=1580;to-y=2260;"),"xác nhận, nhật ký ghi nơi về thật");
    }
    for(const auto& [map,x,y]:{std::tuple{5,1580,2260},std::tuple{6,7800,3400}}){   // sống lại tại map đang đứng: điểm đã lưu; server cũ
        const auto b=dead(map);revived(*b,x,y);speed(*b,18);b->w.tick(*b->sv);
        check(b->w.finished.empty(),"tốc độ của người khác không nói gì về mình");
        speed(*b);b->w.tick(*b->sv);
        check(closed(*b,";to-map="+std::to_string(map)+";to-x="+std::to_string(x)+";")&&!b->sent(123)&&!b->sv->region_entry(),"sống lại tại chỗ: không đổi map");
    }
    {   // Gói của người khác không phải của mình: bỏ qua, vẫn về thôn 5 được.
        const auto b=dead(38);revived(*b,1,1,18);b->text(162,"18:6:7800:3400:0:0");
        check(b->w.tick(*b->sv)!=c::TickResult::failed&&!b->sent(123)&&b->w.finished.empty(),"gói của người khác: bỏ qua");
        revived(*b,1580,2260);b->text(162,"17:5:1580:2260:0:0");
        check(b->w.tick(*b->sv)!=c::TickResult::failed&&b->sent(123),"gói của mình tới sau vẫn nhận");
    }
    // Gói không khớp nhau: dừng như trước, không trả lời đổi map.
    const auto refused=[&](const char* why,const auto& packets){const auto b=dead(38);packets(*b);
        check(b->w.tick(*b->sv)==c::TickResult::failed&&!b->sent(123)&&b->w.finished.back().first==c::RequestPhase::indeterminate,why);};
    refused("162 trước 119",[&](Bot& b){b.text(162,"17:5:1580:2260:0:0");});
    refused("119 hai lần",[&](Bot& b){revived(b,1580,2260);revived(b,1580,2260);});
    refused("162 hai lần",[&](Bot& b){revived(b,1580,2260);b.text(162,"17:5:1580:2260:0:0");b.text(162,"17:5:1580:2260:0:0");});
    for(const auto* text:{"17:999:1580:2260:0:0","17:5:1581:2260:0:0","17:5:1580:2261:0:0","17:38:1580:2260:0:0","17:5:1580:2260:1:0","17:5:1580:2260:0:1"})
        refused(text,[&](Bot& b){revived(b,1580,2260);b.text(162,text);});   // map lạ, tọa độ khác, chính map đang đứng, hướng khác, cờ khác
    for(const auto& [map,x]:{std::pair{6,1580},std::pair{5,1581}}){
        const auto b=dead(38);revived(*b,1580,2260);b->text(162,"17:5:1580:2260:0:0");b->w.tick(*b->sv);moved(*b,map,x,2260);
        check(!entered(*b)&&b->w.tick(*b->sv)==c::TickResult::failed,"123 khác nơi 162 đã báo: dừng");
    }
    const auto running=[](Bot& b){return b.w.tick(*b.sv)!=c::TickResult::failed;};
    const auto to5=[&](Bot& b,const std::string& why){   // từ 162 tới lúc vào thôn 5
        b.text(162,"17:5:1580:2260:0:0");
        check(running(b)&&b.sent(123),why+": vẫn trả lời đổi map");
        moved(b,5,1580,2260);check(entered(b)&&closed(b,";to-map=5;to-x=1580;to-y=2260;"),why+": xác nhận ở thôn 5");
    };
    {   // Buff hết hạn (luồng khác của server) cũng gửi 45019. Tới trước 119: không tính.
        const auto b=dead(38);speed(*b);revived(*b,1580,2260);
        for(int i=0;i<3;++i)check(running(*b)&&b->w.finished.empty(),"45019 trước 119 không nói server đã làm xong");
        to5(*b,"45019 trước 119");
    }
    {   // Chen giữa 119 và 162, bộ não ra quyết định đúng lúc đó: chưa kết luận là sống lại tại chỗ.
        const auto b=dead(38);revived(*b,1580,2260);speed(*b);
        check(b->w.tick(*b->sv,1)!=c::TickResult::failed&&b->w.finished.empty()&&b->sv->needs_control(),"45019 của buff giữa 119 và 162: còn chờ");
        speed(*b);check(b->w.tick(*b->sv,100)!=c::TickResult::failed&&b->w.finished.empty(),"thêm 45019 vẫn chờ");
        to5(*b,"45019 giữa 119 và 162");
    }
    {   // Đường truyền đứng sau 45019: đồng hồ chạy nhưng chưa có gói nào mới, 162 có thể còn trên đường.
        const auto b=dead(38);revived(*b,1580,2260);speed(*b);
        b->w.quiet=true;for(int i=0;i<2;++i)check(running(*b)&&b->w.finished.empty(),"chưa nghe thêm gì từ server: còn chờ");
        b->w.quiet=false;to5(*b,"162 tới sau lúc đường truyền đứng");
    }
    {   // 162 tới muộn, không có 45019: chờ trong reply_ms, vẫn đổi map.
        const auto b=dead(38);revived(*b,1580,2260);
        for(int i=0;i<3;++i)check(running(*b)&&b->w.finished.empty()&&b->sv->needs_control(),"chưa có 162: chờ");
        to5(*b,"162 muộn");
    }
    {   // Mất 45019 (server được bỏ gói này khi nghẽn): hết reply_ms thì đóng để bộ não đối chiếu theo máu, chơi tiếp, không hồi sinh lại.
        const auto b=dead(5);revived(*b,1580,2260);
        for(int i=0;i<6;++i)check(running(*b),"mất 45019: không dừng");
        check(b->w.finished.size()==1&&b->w.finished[0].first==c::RequestPhase::indeterminate&&!b->sv->needs_control(),"hết reply_ms: thôi chờ");
        check(std::count(b->w.sent.begin(),b->w.sent.end(),50011)==1&&!b->sent(123),"đang sống: không hồi sinh lại");
    }
    for(const bool concluded:{true,false}){   // Chết lại ngay sau khi sống tại chỗ, sau và trước lúc kịp kết luận.
        const auto b=dead(5);revived(*b,1580,2260);speed(*b);
        if(concluded)check(running(*b)&&closed(*b,";to-map=5;"),"sống lại tại chỗ");
        b->w.receiver.world.character.role.set(16,I(0));b->revive_frame();
        for(int i=0;i<8&&std::count(b->w.sent.begin(),b->w.sent.end(),50011)<2;++i)check(running(*b),"chết lại không làm bot dừng");
        check(std::count(b->w.sent.begin(),b->w.sent.end(),50011)==2,"chết lại thì hồi sinh lại");
        if(!concluded)check(b->w.finished[0].first==c::RequestPhase::indeterminate,"lần trước không được xác nhận khi đang chết");
        const auto n=b->w.finished.size();
        revived(*b,1580,2260);speed(*b);
        check(running(*b)&&b->w.finished.size()==n+1&&b->w.finished.back().first==c::RequestPhase::confirmed&&running(*b)&&!b->sv->needs_control(),"lần sau xác nhận bình thường");
    }
    {   // Dòng log để kiểm trên server thật ghi nơi về.
        const auto b=dead(5);revived(*b,1580,2260);speed(*b);
        std::ostringstream log;auto* out=std::cout.rdbuf(log.rdbuf());const bool ok=running(*b);std::cout.rdbuf(out);
        check(ok&&log.str().find("main-recovery=CONFIRMED kind=town-revive role=17 generation=3 map=5 x=1580 y=2260\n")!=std::string::npos,"log nơi về: "+log.str());
    }
    {   // KiemTheMobile#380: mua hụt vì túi hết ô, rồi có ô ngay ở map có bán thì mua luôn, không chờ supply_retry_ms.
        struct Trip {
            Bot b;
            Trip(int map,int used):b(map,100,R"("potion":false,"supply_only_when_hunting":false)"){
                auto& role=b.w.receiver.world.character.role;std::erase_if(role.fields,[](const auto& f){return f.first==25;});
                role.fields.emplace_back(25,s::Value{I(3)});b.buyer.result=c::TickResult::idle;bag(used);b.w.tick(*b.sv);
                check(b.buyer.goals.size()==1,"mua hụt lần đầu");
            }
            void bag(int used){std::vector<s::Object> rows;for(int i=0;i<used;++i)rows.push_back(bag_row(9100+i,777,1));b.w.receiver.world.goods.storage.replace(0,rows);}
            std::size_t tries(int n=3){while(n--)b.w.tick(*b.sv);return b.buyer.goals.size();}
            bool can(){return b.w.with([&](c::GameIo& io){return b.sv->can_restock(io);});}
        };
        Trip t(6,3);check(t.tries()==1&&!t.can(),"túi vẫn đầy: chờ");
        t.bag(2);check(t.can(),"có ô: can_restock đúng ngay");check(t.tries(2)==2,"có ô, đang ở chỗ bán: mua luôn, một lần");
        check(t.tries()==2&&!t.can(),"lần này hỏng dù có ô: chờ supply_retry_ms");
        Trip other(6,2);other.bag(1);check(other.tries()==1,"hỏng vì lý do khác: chờ như cũ");
        Trip far(38,3);far.bag(2);check(far.tries()==1&&!far.can(),"map không bán thức ăn: chờ như cũ");
        Trip done(6,3);done.b.buyer.result=c::TickResult::done;done.bag(2);
        check(done.tries()==2,"mua lại sớm chỉ một lần cho mỗi lần hỏng, kể cả khi lần đó mua được");
        Trip twice(6,3);twice.bag(2);twice.b.buyer.result=c::TickResult::working;twice.b.w.tick(*twice.b.sv);
        twice.bag(3);twice.b.buyer.result=c::TickResult::idle;check(twice.tries()==2,"túi lại đầy đúng lúc mua lại: vẫn là một lần hỏng mới");
        twice.bag(2);check(twice.tries()==3,"lần hỏng mới vì túi đầy: có ô thì được một lần nữa");
    }
    {   // KiemTheMobile#380: thôn 6 bán đắt hơn thôn 5. Hụt vì túi đầy rồi có ô ngay ở 6 thì mua ở 6, không đi sang 5 và không chờ.
        // Món yếu trong túi không che được món đang thiếu, nên can_restock và lúc mua thật nói cùng một điều.
        Bot b(6,100,R"("potion":false,"supply_only_when_hunting":false)");
        b.d->shop={{6,6782,201,201,821,129,60,"bound_silver"},{5,6700,200,200,820,129,50,"bound_silver"}};
        auto& role=b.w.receiver.world.character.role;std::erase_if(role.fields,[](const auto& f){return f.first==25;});role.fields.emplace_back(25,s::Value{I(2)});
        const auto bag=[&](bool full){std::vector<s::Object> rows{bag_row(9000,128,9)};if(full)rows.push_back(bag_row(9001,777,1));b.w.receiver.world.goods.storage.replace(0,rows);};
        const auto ask=[&](bool can){return b.w.with([&](c::GameIo& io){return can?b.sv->can_restock(io):b.sv->supplies_short(io);});};
        bag(true);b.buyer.result=c::TickResult::idle;b.w.tick(*b.sv);b.w.tick(*b.sv);
        check(b.buyer.goals.size()==1&&b.buyer.goals[0].offer.map==5&&!ask(true),"lần đầu tới chỗ rẻ nhất, túi đầy: hụt");
        bag(false);check(ask(false)&&ask(true),"có ô ở map có bán: thiếu, và mua được ngay");
        b.w.tick(*b.sv);b.w.tick(*b.sv);
        check(b.buyer.goals.size()==2&&b.buyer.goals[1].offer.map==6&&b.buyer.goals[1].offer.npc==6782&&b.buyer.goals[1].count==5&&
              b.buyer.goals[1].max_spend==300,"mua đủ suất ở map đang đứng, theo giá ở đó");
    }
    std::cout<<"gameplay-survival=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-survival=FAIL "<<e.what()<<"\n";return 1;}}
