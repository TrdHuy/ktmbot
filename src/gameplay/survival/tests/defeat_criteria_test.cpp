// Tiêu chí xong của contract KiemTheMobile#308 cho Sống sót (AGENTS.md mục "Nội lực cho chiêu chính, nghỉ khi chết nhiều"). Chỉ build khi bật
// -DKTMBOT_DEFEAT_CRITERIA=ON; PR cài đặt bỏ cờ. Giá và mức hồi như medicine.xml thật.
#include "../contract/survival.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;
namespace {
struct MockBuyer final : g::Buyer {
    std::vector<g::PurchaseGoal> goals;
    bool buy(const g::PurchaseGoal& p)override{goals.push_back(p);return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
s::Schema schema(){
    auto out=s::build_schema({{"c2_g_client_revive","int",{}},{"cs_spr_use_goods","int *int",{}},{"g2_c_show_revive_frame","text bool",{}},
        {"monster_realive_data","int int int int int int int int",{}},{"scmap_change","int int int int int int int uint",{}},
        {"sprite_life_change_data","int int int int int int int",{}}});
    check(bool(out),"schema thử");return *out;
}
c::ItemDef medicine(int id,int buff,int level,std::vector<c::ItemEffect> effects){
    c::ItemDef i;i.id=id;i.genre=17;i.buff=buff;i.req_level=level;i.effects=std::move(effects);i.consumed=true;i.stack=999;return i;
}
std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(38,10).type="fight";d->add_map(6).type="village";d->villages={{6,{7800,3400}}};
    d->item_list[100]=medicine(100,100021,0,{{"lifepotion_v",100,5000}});
    d->item_list[111]=medicine(111,100022,0,{{"manapotion_v",100,5000}});
    d->item_list[113]=medicine(113,100022,50,{{"manapotion_v",300,5000}});
    d->item_list[128]=medicine(128,100020,0,{{"lifegrow_v",15,1800000},{"managrow_v",15,1800000}});
    d->item_list[130]=medicine(130,100020,50,{{"lifegrow_v",45,1800000},{"managrow_v",45,1800000}});
    int offer=800;for(auto [item,price]:std::vector<std::pair<int,int>>{{100,1},{111,1},{113,60},{128,1},{130,1}})
        d->shop.push_back(c::ShopOffer{6,6782,201,201,offer++,item,price,"bound_silver",{}});
    return d;
}
s::Object row(int db,int item,int count){
    return {{1,{I(db)}},{2,{I(item)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{I(count)}},{10,{I(1)}},{11,{I(0)}}};
}
// Bot nội lực mana/200, đang săn, có buff thức ăn 100020.
struct Bot {
    std::shared_ptr<Data> d=data();MockMover mover;MockBuyer buyer;MockClicks clicks;World w;std::unique_ptr<g::Survival> sv;
    Bot(I mana,std::vector<s::Object> bag,const std::string& extra="",I silver=1000,I level=52){
        w.schema=schema();sv=g::survival::make_survival(d,{mover,buyer,clicks});
        sv->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"potion_reply_ms":3000)"+(extra.empty()?"":","+extra)+"}"));
        w.bind(38,500,500,{},level,11);auto& role=w.receiver.world.character.role;
        role.set(18,mana);role.set(19,I(200));role.set(10,I(0));role.set(15,I(0));role.set(9,I(0));role.set(7,I(0));role.set(41,silver);role.set(21,I(100));
        role.fields.emplace_back(36,s::Value{s::List{s::Value{s::Object{{1,{I(100020)}},{2,{I(1)}},{3,{I(1800000)}},{4,{I(1)}}}}}});
        check(w.receiver.world.goods.storage.replace(0,std::move(bag)),"túi thử");
        sv->set_focus(g::ActivityFocus{361,c::QuestTarget::kill_monster,0,false,33});
    }
    bool drinks(int need){
        w.now+=12000;std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
        for(int i=0;i<4&&!std::count(w.sent.begin(),w.sent.end(),160);++i){sv->set_mana_need(need);w.tick(*sv);}
        std::cout.rdbuf(old);return log.str().find("item=111 db=9011")!=std::string::npos;
    }
    bool lacks(){return w.with([&](c::GameIo& io){return sv->supplies_short(io);});}
    void message(int command,std::string_view name,s::Object values){
        auto body=s::encode_message(w.schema,name,values);check(bool(body),"gói server thử");feed(command,{body->begin(),body->end()});
    }
    void feed(int command,const std::string& body){
        s::Frame frame{command,{body.begin(),body.end()}};
        auto ev=w.receiver.world.receive(frame,w.schema,true,I(w.now));w.with([&](c::GameIo& io){sv->observe(frame,ev,io);return 0;});
    }
    void die(){
        auto& role=w.receiver.world.character.role;role.set(12,I(38));role.set(16,I(0));w.sent.clear();
        message(50010,"g2_c_show_revive_frame",{{1,{std::string("Trọng thương")}},{2,{false}}});
    }
    // Chết rồi server đưa về thôn 6. false: bot không gửi lệnh hồi sinh.
    bool die_and_return(){
        die();w.tick(*sv);const bool sent=std::count(w.sent.begin(),w.sent.end(),50011)==1;
        message(119,"monster_realive_data",{{1,{I(17)}},{2,{I(7800)}},{3,{I(3400)}},{4,{I(0)}},{5,{I(100)}},{6,{I(100)}},{7,{I(200)}},{8,{I(100)}}});
        feed(162,"17:6:7800:3400:0:0");w.tick(*sv);   // server báo đổi map, bot trả lời 123
        message(123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(6)}},{4,{I(7800)}},{5,{I(3400)}},{6,{I(0)}},{7,{I(-1)}}});
        (void)w.with([&](c::GameIo& io){return sv->region_entered(io);});return sent;
    }
    // Sống sót giữ mọi nhịp, kể cả nhịp giữa hai decision_ms, nên bộ não không cho hoạt động nào chạy; mà không báo bận.
    bool resting(){return w.tick(*sv)==c::TickResult::working&&w.tick(*sv,50)==c::TickResult::working&&!sv->status().busy;}
};
void supplies(){
    const std::vector<s::Object> full{row(9001,130,5),row(9002,100,50),row(9011,111,50)},dry{row(9001,130,5),row(9002,100,50)};
    // Thay được potion_mp_percent 76 đang đặt riêng cho hai bot (chiêu 69 tốn 150 trên 200).
    for(I mana:{0,50,100,149})check(Bot(mana,full).drinks(150),"không đủ một lần chiêu chính: uống dù đang no, nội lực "+std::to_string(mana));
    for(I mana:{150,151,200})check(!Bot(mana,full).drinks(150),"đủ một lần chiêu chính: không uống, nội lực "+std::to_string(mana));
    check(!Bot(60,full).drinks(50),"30 % nội lực nhưng chiêu chỉ tốn 50: không uống");
    check(!Bot(0,full).drinks(0),"chiêu chính không tốn nội lực: không uống");
    check(Bot(60,full,R"("potion_mp_percent":76)").drinks(50),"đặt thêm phần trăm thì uống sớm hơn");
    check(!Bot(0,full,R"("potion":false)").drinks(150),"tắt tự uống bình thì không uống");

    Bot b(200,dry);b.sv->set_mana_need(150);check(b.lacks(),"hết bình nội lực là thiếu đồ dùng, dù nội lực đang đầy vì vừa hồi sinh");
    b.w.tick(*b.sv);check(b.buyer.goals.size()==1&&b.buyer.goals[0].offer.item==111&&b.buyer.goals[0].count==50,"mua bình rẻ nhất cho đủ 50");
    Bot none(200,dry);none.sv->set_mana_need(0);check(!none.lacks(),"chiêu không tốn nội lực: không cần bình");
    none.w.tick(*none.sv);check(none.buyer.goals.empty(),"và không mua");
    Bot poor(200,dry,"",7);poor.sv->set_mana_need(150);poor.w.tick(*poor.sv);
    check(poor.buyer.goals.size()==1&&poor.buyer.goals[0].count==7,"còn 7 bạc: mua 7 bình thay vì bỏ lượt");
    Bot broke(200,dry,"",0);broke.sv->set_mana_need(150);broke.w.tick(*broke.sv);check(broke.buyer.goals.empty(),"hết bạc: không mua");

    // Thức ăn: luôn món tốt nhất cấp hiện tại dùng được.
    const std::vector<s::Object> hungry{row(9002,100,50),row(9011,111,50)};
    Bot high(200,hungry);high.w.tick(*high.sv);check(high.buyer.goals.size()==1&&high.buyer.goals[0].offer.item==130,"cấp 52: mua loại hồi 45");
    Bot low(200,hungry,"",1000,20);low.w.tick(*low.sv);check(low.buyer.goals.size()==1&&low.buyer.goals[0].offer.item==128,"cấp 20 chưa dùng được loại đó: mua loại hồi 15");
    const auto eats=[](std::vector<s::Object> bag,I silver,int price,const std::string& extra=""){
        Bot b(200,std::move(bag),extra,silver);b.d->shop.back().price=price;b.w.tick(*b.sv);
        return b.buyer.goals.empty()?0:b.buyer.goals[0].offer.item;
    };
    check(eats(hungry,1000,20)==130,"món tốt đắt hơn vẫn mua món tốt, không so giá");
    check(eats(hungry,1000,20,R"("supply_buy_choice":"cheapest")")==130,"supply_buy_choice chỉ cho bình");
    check(eats(hungry,10,20)==128,"không đủ tiền món tốt: mua món tốt nhất đủ tiền");
    auto weak=hungry;weak.push_back(row(9001,128,20));
    check(eats(weak,1000,1)==130,"còn nhiều món yếu, vừa đủ cấp món tốt: đi mua món tốt");
    check(eats(weak,0,1)==0,"hết tiền thì ăn tạm món yếu, không đi mua");
}
void rest(){
    const std::vector<s::Object> full{row(9001,130,5),row(9002,100,50),row(9011,111,50)};
    Bot b(200,full,R"("revive_per_hour":2,"revive_max":1)");const auto first=b.w.now;
    check(b.die_and_return()&&!b.resting(),"chết lần một: về thành, đi tiếp");
    check(b.die_and_return()&&b.resting()&&!b.sv->status().reason.empty(),"đủ 2 lần trong giờ: vẫn về thành, rồi nghỉ và nói lý do");
    check(b.die_and_return()&&b.resting(),"chết nữa trong lúc đó: vẫn hồi sinh, không nằm chết. revive_max 1 chỉ đếm cho từng lần chết");
    b.w.now=first+3500000;check(b.resting(),"chưa qua một giờ: còn nghỉ");
    b.w.now+=3700000;check(!b.resting(),"trong một giờ gần nhất không còn lần nào: đi tiếp");

    // Server bỏ qua lệnh hồi sinh: gửi tối đa revive_max lần, một giờ sau thử tiếp.
    Bot x(200,full,R"("revive_max":2)");x.die();
    const auto asked=[&]{return std::count(x.w.sent.begin(),x.w.sent.end(),50011);};
    for(int i=0;i<200;++i)x.w.tick(*x.sv);
    check(asked()==2,"gửi đúng 2 lần");
    x.w.now+=3600000;for(int i=0;i<200;++i)x.w.tick(*x.sv);
    check(asked()==4,"một giờ sau thử tiếp, không nằm chết mãi");
}
}
int main(){try{
    supplies();rest();
    std::cout<<"survival-defeat=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"survival-defeat=FAIL "<<e.what()<<"\n";return 1;}}
