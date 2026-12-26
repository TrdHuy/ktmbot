// Tiêu chí xong của contract KiemTheMobile#308 cho Sống sót (AGENTS.md mục "Nội lực cho chiêu chính, nghỉ khi chết nhiều"). Chỉ build
// khi bật -DKTMBOT_STRONGER_CRITERIA=ON; PR cài đặt bỏ cờ. Giá và mức hồi như medicine.xml thật.
#include "../contract/survival.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <sstream>
using namespace t;
namespace g=ktmbot::gameplay;

struct MockBuyer final : g::Buyer {
    std::vector<g::PurchaseGoal> goals;
    bool buy(const g::PurchaseGoal& p)override{goals.push_back(p);return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
static s::Schema schema(){
    auto out=s::build_schema({{"c2_g_client_revive","int",{}},{"cs_spr_use_goods","int *int",{}},{"g2_c_show_revive_frame","text bool",{}},
        {"monster_realive_data","int int int int int int int int",{}},{"scmap_change","int int int int int int int uint",{}},
        {"sprite_life_change_data","int int int int int int int",{}}});
    check(bool(out),"schema thử");return *out;
}
static c::ItemDef medicine(int id,int buff,int level,std::vector<c::ItemEffect> effects){
    c::ItemDef i;i.id=id;i.genre=17;i.buff=buff;i.req_level=level;i.effects=std::move(effects);i.consumed=true;i.stack=999;return i;
}
static std::shared_ptr<Data> data(){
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
static s::Object row(int db,int item,int count){
    return {{1,{I(db)}},{2,{I(item)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{I(count)}},{10,{I(1)}},{11,{I(0)}}};
}
// Bot cấp 52, nội lực mana/200, đang săn, có buff thức ăn 100020.
struct Bot {
    std::shared_ptr<Data> d=data();MockMover mover;MockBuyer buyer;MockClicks clicks;World w;std::unique_ptr<g::Survival> sv;
    Bot(I mana,std::vector<s::Object> bag,const std::string& extra="",I silver=1000){
        w.schema=schema();sv=g::survival::make_survival(d,{mover,buyer,clicks});
        sv->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"potion_reply_ms":3000)"+(extra.empty()?"":","+extra)+"}"));
        w.bind(38,500,500,{},52,11);auto& role=w.receiver.world.character.role;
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
    bool resting(){return w.with([&](c::GameIo& io){return sv->resting(io);});}
    void message(int command,std::string_view name,s::Object values){
        auto body=s::encode_message(w.schema,name,values);check(bool(body),"gói server thử");feed(command,{body->begin(),body->end()});
    }
    void feed(int command,const std::string& body){
        s::Frame frame{command,{body.begin(),body.end()}};
        auto ev=w.receiver.world.receive(frame,w.schema,true,I(w.now));w.with([&](c::GameIo& io){sv->observe(frame,ev,io);return 0;});
    }
};
int main(){try{
    const std::vector<s::Object> full{row(9001,130,5),row(9002,100,50),row(9011,111,50)};
    check(Bot(140,full).drinks(150),"nội lực 140 < 150 chiêu chính cần: uống dù đang có buff thức ăn");
    check(!Bot(150,full).drinks(150),"đủ một lần dùng chiêu: không uống");
    check(!Bot(60,full).drinks(50),"30% nội lực nhưng chiêu chỉ tốn 50: không uống");
    check(!Bot(0,full).drinks(0),"chiêu chính không tốn nội lực: không uống");
    check(!Bot(0,full,R"("potion_mp_for_skill":false)").drinks(150),"tắt khóa thì không uống");
    {   // Hai bot phái này đang đặt riêng potion_mp_percent 76 (152 trên 200) cho chiêu 69 tốn 150. potion_mp_for_skill thay được: mọi mức
        // nội lực không đủ một chiêu đều uống; ở 150, 151 chiêu vẫn dùng được nên không cần uống.
        for(I mana:{0,50,100,149})
            check(Bot(mana,full).drinks(150)&&Bot(mana,full,R"("potion_mp_for_skill":false,"potion_mp_percent":76)").drinks(150),"uống ở "+std::to_string(mana));
        for(I mana:{150,151,200})check(!Bot(mana,full).drinks(150),"không uống ở "+std::to_string(mana));
    }
    {   // Đi săn không có bình nội lực: mua bình rẻ nhất, đủ potion_stock mặc định 50.
        Bot b(200,{row(9001,130,5),row(9002,100,50)});b.sv->set_mana_need(150);
        check(b.w.with([&](c::GameIo& io){return b.sv->supplies_short(io);}),"thiếu bình nội lực là thiếu đồ dùng");
        const auto lacks=[](Bot& x){return x.w.with([&](c::GameIo& io){return x.sv->lacks(io);});};
        check(lacks(b)==g::Lacks{false,true,false},"nội lực đầy (vừa hồi sinh) mà hết bình: vẫn thiếu bình nội lực");
        Bot has_bottle(20,full);has_bottle.sv->set_mana_need(150);check(!lacks(has_bottle).mana,"nội lực thấp mà còn bình: không thiếu");
        Bot no_need(20,{row(9001,130,5),row(9002,100,50)});no_need.sv->set_mana_need(0);check(!lacks(no_need).mana,"chiêu không tốn nội lực: không cần bình");
        b.w.tick(*b.sv);check(b.buyer.goals.size()==1&&b.buyer.goals[0].offer.item==111&&b.buyer.goals[0].count==50,"mua 50 bình 111");
        Bot none(200,{row(9001,130,5),row(9002,100,50)});none.sv->set_mana_need(0);none.w.tick(*none.sv);
        check(none.buyer.goals.empty(),"chiêu không tốn nội lực thì không mua");
        Bot poor(200,{row(9001,130,5),row(9002,100,50)},"",7);poor.sv->set_mana_need(150);poor.w.tick(*poor.sv);
        check(poor.buyer.goals.size()==1&&poor.buyer.goals[0].count==7,"còn 7 bạc: mua 7 bình thay vì bỏ lượt");
    }
    {   // Thức ăn cùng giá 1 bạc: lấy món hồi nhiều hơn mà cấp dùng được.
        Bot b(200,{row(9002,100,50),row(9011,111,50)});b.w.tick(*b.sv);
        check(b.buyer.goals.size()==1&&b.buyer.goals[0].offer.item==130,"cùng giá: mua 130, không mua 128");
    }
    {   // Chết quá số lần mỗi giờ: vẫn về thành, rồi nghỉ tới khi cửa sổ một giờ trôi qua.
        Bot b(200,full,R"("revive_per_hour":1,"revive_max":1)");check(!b.resting(),"chưa chết: không nghỉ");
        const auto die=[&]{
            b.w.receiver.world.character.role.set(12,I(38));b.w.receiver.world.character.role.set(16,I(0));b.w.sent.clear();
            b.message(50010,"g2_c_show_revive_frame",{{1,{std::string("Trọng thương")}},{2,{false}}});b.w.tick(*b.sv);
            const bool sent=std::count(b.w.sent.begin(),b.w.sent.end(),50011)==1;
            b.message(119,"monster_realive_data",{{1,{I(17)}},{2,{I(7800)}},{3,{I(3400)}},{4,{I(0)}},{5,{I(100)}},{6,{I(100)}},{7,{I(200)}},{8,{I(100)}}});
            b.feed(162,"17:6:7800:3400:0:0");b.w.tick(*b.sv);   // server báo đổi map, bot trả lời 123
            b.message(123,"scmap_change",{{1,{I(17)}},{2,{I(-1)}},{3,{I(6)}},{4,{I(7800)}},{5,{I(3400)}},{6,{I(0)}},{7,{I(-1)}}});
            (void)b.w.with([&](c::GameIo& io){return b.sv->region_entered(io);});return sent;
        };
        check(die()&&b.resting(),"chết lần một: hồi sinh, đủ 1 lần một giờ nên nghỉ");
        check(die(),"chết lần hai trong giờ: vẫn hồi sinh, không nằm chết");
        b.w.now+=3600001;check(!b.resting(),"qua một giờ: đi đánh lại");
    }
    std::cout<<"survival-stronger=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"survival-stronger=FAIL "<<e.what()<<"\n";return 1;}}
