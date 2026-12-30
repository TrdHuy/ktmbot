// Nhận quà hằng ngày trong bộ não (KiemTheMobile#386, AGENTS.md mục cùng tên): chỉ tick lúc rảnh tay, trả idle thì hoạt động chạy trong cùng
// nhịp, không bao giờ làm bộ não dừng; một gói nhận quà server không trả lời không chặn hồi sinh, không treo khi nhường người điều khiển.
// Mover, Hunter, Sống sót là bản thật. Map, quái chỉ là dữ liệu test. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../economy/contract/economy.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
static s::Value n(I v){return s::Value{v};}

struct Data final : c::GameData {
    std::string sha=std::string(64,'a');std::vector<c::Gate> none;std::map<int,c::MapInfo> maps;c::AttackSkill basic{1,140,0};
    Data(){for(int id:{6,56}){
        auto& m=maps[id];m.id=id;m.type=id==6?"village":"fight";m.allow_attack=id==56;m.width=9600;m.height=3200;m.cell=20;m.cols=512;m.rows=256;m.walkable.assign(512*256,1);}}
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int)const override{return {};}
    const std::vector<c::Gate>& gates()const override{return none;}
    std::optional<int> seek_range(int)const override{return 600;}
    std::vector<c::MonsterSpawn> spawns(int id)const override{if(id!=2204)return {};return {{56,2204,12,"Quái",true,{{{1000,1000},300,5}}}};}
    const c::AttackSkill* basic_attack()const override{return &basic;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    std::vector<c::RevivePoint> revive_points()const override{return {{6,{7800,2400}}};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
};
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& bot_layer){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},{"bot:bot","bots/bot.json",bot_layer}};
    auto r=c::merge_behavior(schema,layers);
    check(r.ok(),"config hành vi hợp lệ: "+bot_layer);
    return r.config;
}
template<class Base> struct Quiet : Base {
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
};
struct Outfit final : Quiet<g::Outfitter> {   // left: còn bấy nhiêu nhịp trong lượt; giữa hai gói nó không bận
    int& left;explicit Outfit(int& l):left(l){}
    void set_signals(const g::OutfitSignals&)override{}
    bool wants_turn(const c::GameIo&)const override{return left>0;}
    c::TickResult tick(c::GameIo&)override{--left;return c::TickResult::working;}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct Craft final : Quiet<g::Crafter> {
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
// Hoạt động giả: đứng đếm nhịp, đi tới một điểm, hoặc săn quái 2204, qua Mover và Hunter thật.
struct Job final : Quiet<g::Activity> {
    std::string id_="army";g::quest::Ports ports;std::optional<g::MoveGoal> go;bool hunt=false,arrived=false,busy=false;unsigned ticks=0;
    explicit Job(g::quest::Ports p):ports(p){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo& io)override{
        ++ticks;
        if(hunt){(void)ports.hunter.hunt({56,2204,5,0,0,"200"});return ports.hunter.tick(io);}
        if(!go||arrived)return c::TickResult::idle;
        if(!ports.mover.status().busy)check(ports.mover.go(*go),"nhận đích");
        const auto r=ports.mover.tick(io);arrived=ports.mover.arrived();return r;
    }
    c::CapabilityStatus status()const override{return {busy,""};}
};
struct Probe {unsigned ticks=0;c::TickResult answer=c::TickResult::idle;std::vector<std::uint64_t> at;bool fighting=false,walking=false;unsigned bad=0;};
struct FakeGifts final : Quiet<g::Capability> {
    Probe& p;explicit FakeGifts(Probe& x):p(x){}
    c::TickResult tick(c::GameIo& io)override{++p.ticks;p.at.push_back(io.now_ms);p.bad+=p.fighting||p.walking;return p.answer;}
    c::CapabilityStatus status()const override{return {false,"quà hỏng"};}
};
struct Rig {
    std::uint64_t now=1000;int outfit=0;Probe gifts;Job* job=nullptr;
    std::string open,open_kind;unsigned refused=0;std::vector<std::string> closed;std::vector<int> wire;std::vector<std::pair<int,s::Bytes>> out;
    std::shared_ptr<Data> data=std::make_shared<Data>();
    ktmcore::session::Receiver receiver;s::Schema schema;c::SessionIdentity id{"bot","qa",17,2,3};
    std::unique_ptr<c::Brain> brain;I hp=0;bool claims_answered=false;
    explicit Rig(bool real){
        schema=*s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},{"sprite_stop_move","int int int long int int",{}},
            {"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},{"skill_result","int int int int int",{}},
            {"c2_g_client_revive","int",{}},{"g2_c_show_revive_frame","text bool",{}},{"gift","int int text",{}},{"total_day_login_series","*gift text bool int int",{}}});
        receiver.context.active=true;
        g::brain_detail::Children k;
        k.outfitter=[this](std::shared_ptr<const c::GameData>,g::Mover&,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Outfitter>{return std::make_unique<Outfit>(outfit);};
        k.crafter=[](std::shared_ptr<const c::GameData>,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Crafter>{return std::make_unique<Craft>();};
        k.army=[this](std::shared_ptr<const c::GameData>,g::quest::Ports p)->std::unique_ptr<g::Activity>{auto a=std::make_unique<Job>(p);job=a.get();return a;};
        if(!real)k.gifts=[this]()->std::unique_ptr<g::Capability>{return std::make_unique<FakeGifts>(gifts);};
        brain=g::brain_detail::make_brain({},data,k);
        brain->set_behavior_config(behavior(R"({"activity_army":true,"activity_order":["army","main_quest"],"food_buy":false,"food_eat":false,"potion":false,"loot":false,
            "potential_auto":false,"skill_auto":false,"mount_use":false})"));
        s::List learned{s::Value{s::Object{{2,n(1)},{3,n(5)}}}};
        receiver.world.bind({{1,n(17)},{3,n(0)},{4,n(0)},{5,n(35)},{12,n(56)},{13,n(1000)},{14,n(1000)},{16,n(100)},{17,n(100)},{18,n(100)},{19,n(100)},
            {20,n(100)},{21,n(100)},{25,n(60)},{28,s::Value{learned}},{41,n(0)},{7,n(0)},{45,n(1)},{48,n(0)},{50,n(12)},{51,n(1)},{55,n(0)},
            {10,n(0)},{15,n(0)},{9,n(0)},{26,s::Value{s::List{}}},{36,s::Value{s::List{}}}});
        check(receiver.world.goods.storage.replace(0,{}),"túi trống");
    }
    template<class F> void with(F&& f){   // nhật ký như Store: mỗi lúc một ý định, rejected và confirmed phải kèm bằng chứng
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){
            if(!open.empty()){++refused;return false;}
            open=r.intent_id;open_kind=r.capability_id;return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){
            if(o.request.intent_id!=open)return false;
            if(o.phase==c::RequestPhase::indeterminate)return true;
            if(receipt.empty()||(o.evidence==c::Evidence::server&&(!o.server_observed||!o.postcondition_verified)))return false;
            closed.push_back(o.request.capability_id+(o.phase==c::RequestPhase::confirmed?"+":"-"));open.clear();return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> b){out.push_back({command,s::Bytes(b.begin(),b.end())});if(command!=112)wire.push_back(command);return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        f(io);
    }
    void feed(int command,s::Bytes body){
        s::Frame frame{command,std::move(body)};const auto event=receiver.world.receive(frame,schema,true,I(now));
        with([&](c::GameIo& io){brain->observe(frame,event,io);});}
    void message(int command,std::string_view name,s::Object values){
        auto body=s::encode_message(schema,name,values);check(bool(body),"gói server thử");feed(command,std::move(*body));}
    void mob(I life){hp=life;receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,n(101)},{6,n(1060)},{7,n(1000)},{9,n(life)},{11,n(2204)},{12,n(2)}});}
    long count(int command)const{return std::count(wire.begin(),wire.end(),command);}
    void serve(){
        auto sent=std::move(out);out.clear();
        for(const auto& [command,body]:sent){
            if(command==45009&&hp>0){
                message(45009,"g2_c_use_skill_result",{{1,n(19)},{2,n(1000)},{3,n(1000)}});
                hp-=10;gifts.fighting=hp>0;receiver.world.population.monsters[101]->set(9,hp);
                message(45014,"skill_result",{{1,n(17)},{2,n(101)},{3,n(4)},{4,n(10)},{5,n(hp)}});
                if(hp<=0)receiver.world.population.monsters.erase(101);
            }else if(command==553)message(553,"total_day_login_series",{{1,s::Value{s::List{s::Value{s::Object{{1,n(1)},{2,n(1)},{3,{std::string("185,5")}}}}}}},{3,{true}},{4,n(3)},{5,n(0)}});
            else if(command==554&&claims_answered){const std::string text="17:1:1";feed(554,{text.begin(),text.end()});}
        }
        feed(116,{});   // server luôn gửi gói khác, nên trạng thái luôn mới
    }
    void step(){
        now+=50;
        with([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không dừng: "+brain->status().reason);});
        serve();
    }
    void run(std::uint64_t ms){for(const auto end=now+ms;now<end;)step();}
};

static void free_hands(){
    {   // Rảnh: tick mỗi nhịp, trả idle thì hoạt động chạy trong cùng nhịp; working thì hết lượt; failed không làm bộ não dừng.
        Rig r(false);r.run(500);
        check(r.gifts.ticks==10&&r.job->ticks==10,"rảnh: quà và hoạt động cùng nhịp: "+std::to_string(r.gifts.ticks)+"/"+std::to_string(r.job->ticks));
        r.gifts.answer=c::TickResult::working;r.step();check(r.gifts.ticks==11&&r.job->ticks==10,"vừa gửi gói thì hết lượt");
        r.gifts.answer=c::TickResult::failed;r.step();check(r.gifts.ticks==12&&r.job->ticks==11,"quà hỏng: chơi tiếp");
        r.gifts.answer=c::TickResult::idle;r.job->busy=true;r.run(500);check(r.gifts.ticks==12&&r.job->ticks==21,"hoạt động đang bận: không tick");
        r.job->busy=false;r.step();check(r.gifts.ticks==13,"hết bận thì tick lại");
    }
    {   // Giữa lượt mua, bán, mặc của Outfitter, kể cả lúc nó chỉ chờ khoảng giãn.
        Rig r(false);r.run(2000);r.outfit=5;r.step();const auto before=r.gifts.ticks;
        r.run(200);check(r.outfit==0&&r.gifts.ticks==before,"giữa lượt của Outfitter: không tick");
        r.run(100);check(r.gifts.ticks>before,"xong lượt thì tick lại");
    }
    {   // Đang đi bộ.
        Rig r(false);r.run(100);r.job->go=g::MoveGoal{56,{3000,1000},0,"task=1 đi"};r.step();check(r.count(107)==1,"đã đi");
        r.gifts.walking=true;int steps=0;for(;steps<400&&!r.job->arrived;++steps)r.step();
        check(r.job->arrived&&steps>20&&r.gifts.bad==0,"đang đi: không tick, "+std::to_string(steps)+" nhịp");
        r.gifts.walking=false;const auto before=r.gifts.ticks;r.run(200);check(r.gifts.ticks>before,"tới nơi thì tick lại");
    }
    {   // Đang đánh dở một con, kể cả giữa hai đòn khi Hunter không chờ gì.
        Rig r(false);r.run(100);r.mob(100);r.job->hunt=true;bool gap=false;
        for(int i=0;i<2000&&r.hp>0;++i){r.step();gap|=r.gifts.fighting&&!r.brain->status().busy;}
        check(r.hp<=0&&r.count(45009)==10&&gap,"hạ được sau mười đòn, có lúc chờ giữa hai đòn: "+std::to_string(r.count(45009)));
        check(r.gifts.bad==0,"đang đánh: không tick, sai "+std::to_string(r.gifts.bad));
        const auto before=r.gifts.ticks;r.run(1000);check(r.gifts.ticks>before,"hạ xong thì tick lại");
    }
}

// Quà thật, server chỉ có trang tích lũy và im lặng với gói nhận.
static void never_in_the_way(){
    const auto claiming=[](Rig& r){for(int i=0;i<2000&&r.open_kind!="gift.claim";++i)r.step();check(r.open_kind=="gift.claim"&&!r.open.empty(),"đang chờ trả lời gói nhận quà");};
    {   Rig r(true);claiming(r);r.run(16000);
        check(r.open.empty()&&r.closed==std::vector<std::string>{"gift.claim-"}&&r.refused==0,"im lặng: hết hạn thì đóng");
        const auto before=r.job->ticks;r.run(1000);check(r.job->ticks>before,"rồi chơi tiếp");
    }
    {   // Chết đúng lúc đang chờ (như KiemTheMobile#400): không đợi hết hạn, bot hồi sinh được ngay.
        Rig r(true);claiming(r);r.receiver.world.character.role.set(16,0);
        r.message(50010,"g2_c_show_revive_frame",{{1,{std::string("Trọng thương")}},{2,{false}}});
        r.step();check(r.closed==std::vector<std::string>{"gift.claim-"}&&r.refused==0,"nhả ngay ở nhịp thấy mình chết");
        r.run(800);check(r.count(50011)==1&&r.open_kind=="b1.revive.town"&&r.refused==0,"hồi sinh ở lượt quyết định kế của Sống sót (decision_ms), lệnh đang mở: "+r.open_kind);
    }
    {   // Người xin điều khiển lúc đang chờ: nhận được trả lời hoặc hết hạn thì nhường, không treo.
        Rig r(true);claiming(r);r.brain->yield_control(true);r.run(16000);
        check(r.open.empty()&&r.closed==std::vector<std::string>{"gift.claim-"},"nhường xong khi hết hạn");
        const auto sent=r.wire.size();r.run(5000);check(r.wire.size()==sent,"đang nhường thì không gửi gì");
    }
    {   Rig r(true);r.claims_answered=true;for(int i=0;i<2000&&r.closed.empty();++i)r.step();
        check(r.closed==std::vector<std::string>{"gift.claim+"}&&r.refused==0,"có trả lời: đóng được");
        r.with([&](c::GameIo& io){r.brain->control_returned(io);});r.run(20000);check(r.refused==0,"dựng lại sau khi người trả: không lệnh nào bị từ chối");
    }
    {   // Phiên sau: ý định treo của quà đóng được ngay.
        Rig r(true);c::OpenIntent old;old.request.capability_id="gift.claim";old.before_state="page=553;id=1";
        r.with([&](c::GameIo& io){check(r.brain->judge_intent(old,io).phase==c::RequestPhase::rejected,"phiên sau không bị ý định quà giữ lại");});
    }
}

int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: gifts_brain_test <repo>/config\n";return 2;}
    g_config=argv[1];free_hands();never_in_the_way();
    std::cout<<"gameplay-gifts-brain=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-gifts-brain=FAIL "<<e.what()<<"\n";return 1;}}
