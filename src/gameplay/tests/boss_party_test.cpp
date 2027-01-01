// Tiêu chí xong của bộ não cho đội hạ trùm chính tuyến (KiemTheMobile#318, AGENTS.md mục cùng tên): có hẹn thì đi trước activity_order,
// escort tới Follower, hai Squad riêng. Hoạt động, Squad, Follower, Outfitter, Crafter là bản giả. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../quest/contract/quest.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <ktmcore/session/batch.hpp>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <utility>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}

struct Data : c::GameData {
    std::string sha=std::string(64,'d');std::vector<c::Gate> none;std::map<int,c::MapInfo> maps;
    c::AttackSkill attack{1,200,0};
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int)const override{return {};}
    const std::vector<c::Gate>& gates()const override{return none;}
    std::optional<int> seek_range(int)const override{return 600;}   // KiemTheMobile#322: như dữ liệu server
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return &attack;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
};
// Có một bãi quái ngay map đang đứng, cho train thật.
struct FarmData final : Data {
    c::MonsterSpawn mob;
    FarmData(){
        c::MapInfo m;m.id=6;m.allow_attack=true;maps[6]=m;
        mob.map=6;mob.monster=2025;mob.level=25;mob.name="Quái";mob.ordinary=true;mob.max_hp=1675;mob.areas={{{100,100},100,20}};
    }
    std::vector<c::MonsterSpawn> spawns(int m)const override{return m==mob.monster?std::vector{mob}:std::vector<c::MonsterSpawn>{};}
    std::vector<c::MonsterSpawn> map_spawns(int m)const override{return m==mob.map?std::vector{mob}:std::vector<c::MonsterSpawn>{};}
};

// Thức ăn, bình có bán ở NPC map khác.
constexpr int kFood=130,kBottle=100;constexpr I kFed=100020;
struct ShopData final : Data {
    std::map<int,c::ItemDef> list;std::optional<c::XoyoDef> valley;
    std::optional<c::XoyoDef> xoyo()const override{return valley;}
    ShopData(){
        c::MapInfo m;m.id=6;m.allow_attack=true;m.width=m.height=640;m.cell=20;m.cols=m.rows=32;m.walkable.assign(32*32,1);maps[6]=m;
        const auto medicine=[&](int id,int buff,c::ItemEffect e){c::ItemDef d;d.id=id;d.genre=17;d.buff=buff;d.effects={e};d.consumed=true;d.stack=50;d.price=1;list[id]=d;};
        medicine(kFood,int(kFed),{"lifegrow_v",15,1800000});medicine(kBottle,100021,{"lifepotion_v",100,5000});
    }
    const c::ItemDef* item(int id)const override{const auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
    std::vector<c::ItemDef> items()const override{std::vector<c::ItemDef> o;for(const auto& [id,d]:list)o.push_back(d);return o;}
    std::vector<c::ShopOffer> offers(int id)const override{
        c::ShopOffer o;o.map=1;o.npc=6782;o.shop=201;o.offer=id;o.item=id;o.price=1;o.currency="bound_silver";return {o};
    }
};

// Config hành vi thật: schema và mặc định của repo, cộng lớp bot tùy chọn.
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& bot_layer="{}"){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    // Tắt nhận quà hằng ngày (#386): ca ở đây đếm từng nhịp, từng gói; phần quà có gifts_brain_test.cpp.
    // Tắt các hoạt động mặc định đang bật: ca nào cần hoạt động nào thì tự bật.
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},{"test","test.json",
        R"({"gift_claim":false,"mail_claim":false,"activity_army":false,"army_craft":false,"activity_train":false,"activity_pirate":false,"pirate_party":false,"boss_party":false,)"
        R"("activity_xoyo":false,"activity_you_long":false,"activity_mi_jing":false,"activity_bai_hu_tang":false,"activity_song_jin":false,"activity_faction_battle":false,"activity_lantern":false,"activity_firm":false,"activity_emperor_tomb":false,"activity_family_fuben":false,"activity_military_camp":false,"activity_guild_war":false})"},
                                     {"bot:bot","bots/bot.json",bot_layer}};
    auto r=c::merge_behavior(schema,layers);
    check(r.ok(),"config hành vi hợp lệ: "+bot_layer);
    return r.config;
}
struct Counts { g::OutfitSignals signals; unsigned ticks=0,observed=0,configs=0,interrupted=0; bool wants=false,job=false,busy=false;
                 std::shared_ptr<const c::BehaviorConfig> config; };
struct MockOutfitter final : g::Outfitter {
    Counts& n;explicit MockOutfitter(Counts& c):n(c){}
    bool wants_turn(const c::GameIo&)const override{return n.wants;}
    void set_signals(const g::OutfitSignals& x)override{n.signals=x;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> cfg)override{++n.configs;n.config=std::move(cfg);}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {false,"outfitter giả"};}
};
struct MockCrafter final : g::Crafter {
    Counts& n;explicit MockCrafter(Counts& c):n(c){}
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    bool spare_work(const c::GameIo&)override{if(!n.job)return false;n.job=false;n.busy=true;return true;}   // busy tới khi test cho xong
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> cfg)override{++n.configs;n.config=std::move(cfg);}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return n.busy?c::TickResult::working:c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {n.busy,"crafter giả"};}
};
// Hoạt động giả: ready, meeting, busy do test đặt.
struct Fake { std::string gives; bool ready=true,meeting=false,helping=false,unfinished=false,busy=false,active=false,escort=false,hunting=false,accepts=false;unsigned ticks=0; };   // accepts: nhận lời ngay ở lượt tới
struct MockActivity final : g::Activity {
    Fake& n;std::string id_;std::function<c::TickResult(c::GameIo&)> escort;
    MockActivity(Fake& f,std::string id,std::function<c::TickResult(c::GameIo&)> e={}):n(f),id_(std::move(id)),escort(std::move(e)){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return n.ready||n.meeting;}
    bool meeting(const c::GameIo&)const override{return n.meeting;}
    bool helping(const c::GameIo&)const override{return n.helping;}
    bool unfinished(const c::GameIo&)const override{return n.unfinished;}
    std::string gives(int item,const c::GameIo&)const override{return item==489?n.gives:"";}
    void set_active(bool a)override{n.active=a;}
    std::optional<g::ActivityFocus> focus()const override{
        return n.hunting?std::optional{g::ActivityFocus{0,c::QuestTarget::kill_monster,0,false,0}}:std::nullopt;
    }
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo& io)override{++n.ticks;if(std::exchange(n.accepts,false))n.unfinished=n.busy=true;return n.escort&&escort?escort(io):c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {n.busy,"lý do của "+id_};}
};
// Thương Hội giả (KiemTheMobile#388): hỏi nguồn món qua cổng bộ não nối, báo số ô cần.
struct MockErrand final : g::BattleErrand {
    g::BattleWant want(const c::GameIo&)const override{return {};}
    c::TickResult visit(c::GameIo&)override{return c::TickResult::idle;}
    void leave(c::GameIo&)override{}
};
struct MockFirm final : g::Activity {
    mutable std::string fight;MockErrand work;g::BattleErrand* errand()override{return &work;}
    std::string& found;int& slots;g::quest::Ports ports;std::string id_="firm";
    MockFirm(std::string& f,int& s,g::quest::Ports p):found(f),slots(s),ports(std::move(p)){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo& io)const override{found=ports.source(489,io);fight=ports.battle?ports.battle({},io):"chưa nối";return false;}
    int bag_slots()const override{return slots;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct SquadCounts { unsigned observed=0,configs=0,interrupted=0,ticks=0;bool in_team=false; };
struct MockSquad final : g::Squad {
    SquadCounts& n;explicit MockSquad(SquadCounts& c):n(c){}
    bool gather(const g::SquadGoal&)override{return true;}
    g::SquadView view(const c::GameIo&)const override{g::SquadView v;v.in_team=n.in_team;return v;}
    void leave()override{}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{++n.configs;}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {};}
};
// Người nghe chat giả (KiemTheMobile#468): chỉ đếm nhịp.
struct MockDesk final : g::HelpDesk {
    unsigned& ticks;explicit MockDesk(unsigned& n):ticks(n){}
    bool ask(const g::HelpAsk&)override{return false;}
    void stop_asking()override{}
    int coming()const override{return 0;}
    std::vector<g::HelpCall> calls(const c::GameIo&)const override{return {};}
    Answer answer(const std::string&,int,const c::GameIo&)override{return Answer::closed;}
    c::TickResult tick(c::GameIo&)override{++ticks;return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
// Tiêu Dao Cốc giả (KiemTheMobile#387): trả lời 162 trong tick như bản thật.
struct MockValley final : g::Activity {
    Fake& n;std::string id_;explicit MockValley(Fake& f,std::string id="xoyo"):n(f),id_(std::move(id)){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return n.ready;}
    bool meeting(const c::GameIo&)const override{return n.meeting;}
    std::string battles(const c::QuestDef&,const c::GameIo&)const override{return n.gives;}
    void set_active(bool a)override{n.active=a;}
    std::optional<g::ActivityFocus> focus()const override{
        return n.hunting?std::optional{g::ActivityFocus{0,c::QuestTarget::kill_monster,0,false,0}}:std::nullopt;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo& io)override{++n.ticks;if(io.view.server_state->transition.waiting())(void)io.send(123,{});return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {n.busy,"trong ải"};}
};
// escort thì bận (đang đi) tới khi được tick thường, như bản thật dừng Mover.
struct FollowCounts { bool wants=false,busy=false;unsigned ticks=0,escorts=0; };
struct MockFollower final : g::social::Follower {
    FollowCounts& n;explicit MockFollower(FollowCounts& c):n(c){}
    bool following(const c::GameIo&)const override{return n.wants;}
    c::TickResult escort(c::GameIo&)override{++n.escorts;n.busy=true;return c::TickResult::working;}
    c::TickResult tick(c::GameIo&)override{++n.ticks;n.busy=false;return n.wants?c::TickResult::working:c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {n.busy,""};}
};
struct Rig {
    std::string firm_found;int firm_slots=0;
    Counts outfit,craft;Fake main,army,pirate,train,valley,duel,tomb,help,field;unsigned heard=0;g::HelpDesk *firm_desk=nullptr,*help_desk=nullptr;g::Squad *firm_squad=nullptr,*help_squad=nullptr;const MockFirm* firm=nullptr;g::Looter* field_looter=nullptr;g::BattleErrand* field_errand=nullptr;SquadCounts fourth;SquadCounts first,second,third;FollowCounts follow;
    g::Squad *pirate_squad=nullptr,*main_squad=nullptr,*valley_squad=nullptr;
    ktmcore::session::Receiver receiver;s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000;std::unique_ptr<c::Brain> brain;
    std::vector<int> sent;
    explicit Rig(const std::string& extra="",bool real_train=false,std::shared_ptr<const c::GameData> data={}){
        g::brain_detail::Children x;using Game=std::shared_ptr<const c::GameData>;
        x.outfitter=[this](Game,g::Mover&,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Outfitter>{return std::make_unique<MockOutfitter>(outfit);};
        x.crafter=[this](Game,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Crafter>{return std::make_unique<MockCrafter>(craft);};
        x.squad=[this](Game)->std::unique_ptr<g::Squad>{return std::make_unique<MockSquad>(first);};
        x.main_squad=[this](Game)->std::unique_ptr<g::Squad>{return std::make_unique<MockSquad>(second);};
        x.xoyo_squad=[this](Game)->std::unique_ptr<g::Squad>{return std::make_unique<MockSquad>(third);};
        x.xoyo=[this](Game,g::activities::XoyoPorts p)->std::unique_ptr<g::Activity>{valley_squad=&p.squad;return std::make_unique<MockValley>(valley);};
        x.you_long=[this](Game,g::activities::YouLongPorts)->std::unique_ptr<g::Activity>{return std::make_unique<MockValley>(duel,"you_long");};
        x.emperor_tomb=[this](Game,g::activities::EmperorTombPorts)->std::unique_ptr<g::Activity>{return std::make_unique<MockValley>(tomb,"emperor_tomb");};
        valley.ready=duel.ready=tomb.ready=help.ready=false;
        x.desk=[this](Game)->std::unique_ptr<g::HelpDesk>{return std::make_unique<MockDesk>(heard);};
        x.help_squad=[this](Game)->std::unique_ptr<g::Squad>{return std::make_unique<MockSquad>(fourth);};
        x.help=[this](Game,g::activities::HelpPorts p)->std::unique_ptr<g::Activity>{help_desk=&p.desk;help_squad=&p.squad;return std::make_unique<MockActivity>(help,"help");};
        x.follower=[this](Game,g::social::FollowPorts)->std::unique_ptr<g::social::Follower>{return std::make_unique<MockFollower>(follow);};
        x.army=[this](Game,g::quest::Ports)->std::unique_ptr<g::Activity>{return std::make_unique<MockActivity>(army,"army");};
        x.pirate=[this](Game,g::quest::Ports p)->std::unique_ptr<g::Activity>{pirate_squad=p.squad;return std::make_unique<MockActivity>(pirate,"pirate");};
        x.main_quest=[this](Game,g::quest::Ports p)->std::unique_ptr<g::Activity>{
            main_squad=p.squad;return std::make_unique<MockActivity>(main,"main_quest",p.escort);};
        if(!real_train)x.train=[this](Game,g::activities::TrainPorts)->std::unique_ptr<g::Activity>{return std::make_unique<MockActivity>(train,"train");};
        x.firm=[this](Game,g::quest::Ports p)->std::unique_ptr<g::Activity>{firm_desk=p.desk;firm_squad=p.squad;auto f=std::make_unique<MockFirm>(firm_found,firm_slots,std::move(p));firm=f.get();return f;};
        x.song_jin=[this](Game,g::activities::SongJinPorts p)->std::unique_ptr<g::Activity>{field_looter=p.looter;field_errand=p.errand;return std::make_unique<MockValley>(field,"song_jin");};
        field.ready=false;
        x.train_on=true;
        brain=g::brain_detail::make_brain({},data?data:real_train?std::make_shared<FarmData>():std::make_shared<Data>(),x);
        receiver.world.bind({{1,{I(17)}},{4,{I(3)}},{5,{I(25)}},{12,{I(6)}},{13,{I(100)}},{14,{I(100)}},{16,{I(100)}},
            {17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{51,{I(1)}}});
        brain->set_behavior_config(behavior(R"({"activity_main_quest":true,"activity_army":true,"activity_pirate":true,
            "activity_order":["army","pirate","main_quest"],"food_buy":false,"potion":false,"activity_check_ms":1000)"+extra+"}"));
    }
    void nothing_else(){main.ready=army.ready=pirate.ready=false;}
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[](const c::ProtocolRequest&,const std::string&){return true;};
        const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t>){sent.push_back(command);return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    // Server báo đưa bot sang map (162), rồi đặt bot ở đó.
    void push(int map){
        const auto text="17:"+std::to_string(map)+":100:100:0:0";const s::Bytes body(text.begin(),text.end());
        auto ev=receiver.world.receive({162,body},schema,true,I(now));
        with([&](c::GameIo& io){brain->observe({162,body},ev,io);return 0;});
    }
    std::optional<c::RegionEntry> land(int map){
        const auto entry=brain->region_entry();receiver.world.character.role.set(12,I(map));receiver.world.transition={};return entry;}
    bool entered(){return with([&](c::GameIo& io){return brain->region_entered(io);});}
    void tick(int n=1){while(n-->0){now+=100;with([&](c::GameIo& io){return brain->tick(io);});}}
};
// Trong chuyến đi hạ trùm, chính tuyến luôn báo đang săn (1193f1f). Túi có foods phần thức ăn, bottles bình; fed: đang có hiệu ứng thức ăn.
struct Supply : Rig {
    Supply(int foods,int bottles,bool fed,std::shared_ptr<ShopData> shop=std::make_shared<ShopData>(),const std::string& extra=""):Rig("",false,std::move(shop)){
        schema=*s::build_schema({{"cs_spr_use_goods","int *int",{}}});receiver.context.active=true;main.meeting=main.hunting=true;
        auto& w=receiver.world;w.character.role.set(41,1000);
        if(fed)w.character.role.fields.push_back({36,s::Value{s::List{s::Value{s::Object{{1,{kFed}},{2,{I(1)}},{3,{I(0)}},{4,{I(1800000)}}}}}}});
        std::vector<s::Object> rows;
        for(const auto& [item,count]:{std::pair{kFood,foods},std::pair{kBottle,bottles}})
            if(count)rows.push_back({{1,{I(9000+item)}},{2,{I(item)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{I(count)}},{10,{I(1)}},{11,{I(item)}}});
        check(w.goods.storage.replace(0,std::move(rows)),"túi giả");
        brain->set_behavior_config(behavior(R"({"activity_main_quest":true,"loot":false,"supply_retry_ms":5000)"+extra+"}"));
        with([&](c::GameIo& io){brain->observe({112,{}},{},io);return 0;});
    }
    // Số lần đi mua trong n nhịp.
    int shopping(int n=30){
        std::ostringstream out;auto* old=std::cout.rdbuf(out.rdbuf());
        try{tick(n);}catch(...){std::cout.rdbuf(old);throw;}
        std::cout.rdbuf(old);const auto log=out.str();int count=0;
        for(auto i=log.find("main-supply=QUEUED");i!=log.npos;i=log.find("main-supply=QUEUED",i+1))++count;
        return count;
    }
    bool ate()const{return std::ranges::count(sent,160)>0;}
};
int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: boss_party_test <repo>/config\n";return 2;}
    g_config=argv[1];
    {   // Có hẹn thì đi trước activity_order; việc đang bận thì chờ xong; hết hẹn thì trở lại thứ tự cũ.
        Rig r;r.tick();check(r.brain->activity()=="army","chưa có hẹn: theo activity_order");
        check(!r.outfit.signals.supplies_short,"chưa có hẹn: Outfitter làm như thường");
        r.army.busy=true;r.main.meeting=true;r.tick(15);
        check(r.brain->activity()=="army"&&r.main.ticks==0,"việc đang bận: chờ xong");
        check(r.outfit.signals.supplies_short,"có hẹn: Outfitter giữ tiền, không đi xa");
        r.army.busy=false;r.tick(11);check(r.brain->activity()=="main_quest"&&r.main.active&&!r.army.active,"rảnh thì đi hẹn dù Nghĩa Quân đứng trước");
        r.tick(30);check(r.brain->activity()=="main_quest","suốt lúc có hẹn: vẫn là chính tuyến");
        r.main.meeting=false;r.tick();check(r.brain->activity()=="army","hết hẹn: về thứ tự cũ ngay");
    }
    {   // Thương Hội (KiemTheMobile#388): nguồn món là hoạt động đang bật đầu tiên có món; số ô cần tới Outfitter; tắt thì thôi.
        const std::string on=R"(,"activity_firm":true,"activity_order":["army","pirate","firm","main_quest"])";
        Rig r;r.brain->set_behavior_config(behavior(R"({"activity_army":true,"activity_pirate":true,"activity_main_quest":true,"food_buy":false,"potion":false)"+on+"}"));
        r.pirate.gives="Hải Tặc";r.main.gives="Chính tuyến";r.firm_slots=2;r.tick(12);
        check(r.firm_found=="Hải Tặc"&&r.outfit.signals.bag_slots==2,"hỏi theo thứ tự hoạt động, báo số ô");
        r.brain->set_behavior_config(behavior(R"({"activity_army":true,"activity_pirate":false,"activity_main_quest":true,"food_buy":false,"potion":false)"+on+"}"));
        r.tick(12);check(r.firm_found=="Chính tuyến","hoạt động tắt thì không tính");
        r.brain->set_behavior_config(behavior(R"({"activity_army":true,"activity_firm":false,"food_buy":false,"potion":false})"));r.tick(12);check(r.outfit.signals.bag_slots==0,"tắt Thương Hội: không đòi ô");
    }
    {   // Thương Hội trong Tống Kim (KiemTheMobile#466): bộ não nối hai bên; Tống Kim tắt thì không tính là còn trận.
        const auto keys=[](const char* on){return behavior(std::string(R"({"activity_firm":true,"activity_army":false,"activity_pirate":false,"activity_main_quest":false,"food_buy":false,"potion":false,"activity_order":["firm","song_jin"],"activity_song_jin":)")+on+"}");};
        Rig r;r.field.gives="trận Tống Kim 19 giờ";r.brain->set_behavior_config(keys("true"));r.tick(12);
        check(r.field_looter&&r.field_errand==const_cast<MockFirm*>(r.firm)->errand(),"Tống Kim có Looter và việc của Thương Hội");
        check(r.firm->fight=="trận Tống Kim 19 giờ","Thương Hội hỏi được còn trận nào");
        r.brain->set_behavior_config(keys("false"));r.tick(12);check(r.firm->fight.empty(),"Tống Kim tắt: không còn trận");
    }
    {   // Hai hoạt động cùng có hẹn: giữ cái đang chạy. Hoạt động bị tắt thì hẹn không tính.
        Rig r;r.main.meeting=true;r.tick();check(r.brain->activity()=="main_quest","chính tuyến có hẹn");
        r.pirate.meeting=true;r.tick(25);check(r.brain->activity()=="main_quest","cùng có hẹn: giữ cái đang chạy");
        Rig off;off.brain->set_behavior_config(behavior(R"({"activity_main_quest":false,"activity_army":true,"food_buy":false,"potion":false})"));
        off.main.meeting=true;off.tick(3);check(off.brain->activity()=="army","hoạt động bị tắt: không đi hẹn");
    }
    {   // Hải Tặc có hẹn (KiemTheMobile#363): Nghĩa Quân đứng trước, sẵn sàng lại giữa chuyến thì chờ; hết hẹn mới tới lượt.
        Rig r;r.army.ready=false;r.pirate.meeting=true;r.tick();check(r.brain->activity()=="pirate","Hải Tặc đang đi cùng đội");
        r.army.ready=true;r.tick(30);check(r.brain->activity()=="pirate"&&r.pirate.active&&r.army.ticks==0,"Nghĩa Quân sẵn sàng giữa chuyến: chờ");
        r.main.meeting=true;r.tick(15);check(r.brain->activity()=="pirate","giờ hẹn hạ trùm mở: chuyến Hải Tặc đi tiếp");
        r.main.meeting=r.pirate.meeting=false;r.tick();check(r.brain->activity()=="army","xong chuyến: tới lượt Nghĩa Quân");
    }
    {   // Đang đánh dở hải tặc một mình (KiemTheMobile#363): Nghĩa Quân, chính tuyến thường, hẹn đi giúp đều chờ; hẹn hạ trùm của chính mình thì đi.
        Rig r;r.army.ready=r.main.ready=false;r.tick();check(r.brain->activity()=="pirate","đánh hải tặc một mình");
        r.pirate.unfinished=true;r.army.ready=r.main.ready=true;r.tick(30);check(r.brain->activity()=="pirate"&&r.army.ticks==0,"Nghĩa Quân sẵn sàng: chờ");
        r.main.meeting=r.main.helping=true;r.tick(30);check(r.brain->activity()=="pirate"&&r.main.ticks==0,"hẹn đi giúp: chờ");
        r.main.helping=false;r.tick(2);check(r.brain->activity()=="main_quest"&&!r.pirate.active,"bot kẹt trùm: bỏ dở, tới hẹn");
        r.tick(30);check(r.brain->activity()=="main_quest","suốt chuyến hạ trùm: không quay lại hải tặc");
        r.main.meeting=false;r.tick();check(r.brain->activity()=="pirate","xong chuyến: quay lại con đang dở trước Nghĩa Quân");
        r.pirate.unfinished=false;r.tick();check(r.brain->activity()=="army","hết dở: theo activity_order");
        Rig busy;busy.army.ready=busy.main.ready=false;busy.tick();busy.pirate.unfinished=busy.pirate.busy=busy.main.meeting=true;busy.tick(15);
        check(busy.brain->activity()=="pirate","đang chờ server: xong gói đó mới đi hẹn");
    }
    const std::string farm=R"(,"activity_train":true)";
    {   // Đang farm (KiemTheMobile#331) mà tới giờ hẹn: chọn chính tuyến ngay, đánh nốt con đang đánh rồi mới đi; xong chuyến thì về farm.
        Rig r(farm);r.nothing_else();r.tick(3);check(r.brain->activity()=="train"&&r.train.active&&r.train.ticks>0,"hết việc: đi farm");
        r.train.busy=true;r.main.meeting=true;r.tick();
        check(r.brain->activity()=="main_quest"&&!r.train.active&&r.main.ticks==0,"tới giờ hẹn: báo train thôi ngay, chưa đi khi train còn đánh dở");
        const auto finishing=r.train.ticks;r.tick(2);check(r.train.ticks==finishing+2&&r.main.ticks==0,"train đánh nốt");
        r.train.busy=false;r.tick();check(r.main.ticks==1&&r.main.active,"xong con đó thì đi hẹn");
        const auto left=r.train.ticks;r.tick(30);check(r.brain->activity()=="main_quest"&&r.train.ticks==left,"suốt chuyến: không quay lại farm");
        r.main.meeting=false;r.tick();check(r.brain->activity()=="train"&&r.train.active&&r.train.ticks==left+1,"xong chuyến: về farm ngay");
    }
    {   // Đi giúp người nhờ qua chat (KiemTheMobile#468): chỉ khi farm hoặc đứng không; nghe thì vẫn farm, nhận lời xong mới đổi việc.
        Rig r(farm);check(r.firm_desk&&r.firm_desk==r.help_desk&&r.firm_squad&&r.help_squad&&r.firm_squad!=r.help_squad,"một người nghe chung, hai Squad riêng");
        r.help.ready=true;r.tick(15);check(r.brain->activity()=="army"&&!r.help.active&&r.heard==15,"đang làm việc của mình: không được nhận lời, vẫn nghe ở mọi nhịp");
        r.nothing_else();r.army.busy=true;r.tick(2);check(!r.help.active,"việc dở chưa xong: chưa rảnh");r.army.busy=false;r.tick(12);
        const auto farmed=r.train.ticks;const auto listened=r.help.ticks;r.tick(5);
        check(r.brain->activity()=="train"&&r.help.active&&r.help.ticks==listened+5&&r.train.ticks==farmed+5,"rảnh: vừa farm vừa chờ lượt trả lời");
        // 175, 01/01/2027 17:56, kttcd55374: nhận lời lúc đòn đánh còn chờ trả lời, cùng nhịp đó đi luôn nên bước đi bị nhật ký từ chối và bot dừng.
        const auto before=r.help.ticks;r.help.accepts=r.train.busy=true;r.tick();
        check(r.help.ticks==before+1&&r.help.unfinished,"nhận lời: hết nhịp, chưa đi");
        r.tick();check(r.brain->activity()=="help"&&!r.train.active&&r.help.ticks==before+1,"nhận lời xong: đổi việc ngay, farm đánh nốt");
        const auto left=r.help.ticks;r.tick();check(r.help.ticks==left,"đánh nốt con đang đánh đã");r.train.busy=false;r.tick();check(r.help.ticks==left+1&&r.help.active,"rồi đi");
        r.army.ready=true;r.tick(30);check(r.brain->activity()=="help"&&r.help.active,"việc thường sẵn sàng giữa chuyến: chờ");
        r.pirate.meeting=r.pirate.helping=true;r.tick(15);check(r.brain->activity()=="help","hẹn đi giúp đội khác: chờ");
        r.pirate.helping=false;r.tick(2);check(r.brain->activity()=="pirate"&&!r.help.active&&r.pirate.ticks==0,"hẹn của mình: cho help rời đội trước");
        r.help.unfinished=r.help.busy=false;r.tick();check(r.pirate.ticks>0,"rời xong thì đi hẹn");
        Rig meet(farm);meet.nothing_else();meet.help.ready=true;meet.tick(3);check(meet.help.active,"đang farm");meet.first.in_team=true;meet.tick(2);check(!meet.help.active,"đang ở đội tự lập: không nhận lời");
        Rig none;none.nothing_else();none.help.ready=true;none.tick(3);check(none.brain->activity().empty()&&none.help.active,"đứng không cũng là rảnh");
        Rig stay(farm);stay.nothing_else();stay.tick(3);stay.help.unfinished=stay.help.busy=true;stay.outfit.wants=true;stay.tick(3);check(stay.outfit.ticks==0&&stay.help.ticks>0,"đang giúp thì không bỏ đi mua bán");
    }
    {   // Đang chế đồ lúc rảnh (train thật gọi Crafter::spare_work): làm nốt món đang chế, đi hẹn, xong thì về farm.
        Rig r(farm,true);r.nothing_else();r.craft.job=true;r.tick(3);
        check(r.brain->activity()=="train"&&r.craft.busy&&r.craft.ticks>0&&r.main.ticks==0,"rảnh: chế đồ trước khi ra bãi");
        r.main.meeting=true;r.tick();const auto making=r.craft.ticks;r.tick(2);
        check(r.brain->activity()=="main_quest"&&r.main.ticks==0&&r.craft.ticks==making+2,"tới giờ hẹn: làm nốt món đang chế");
        r.craft.busy=false;r.tick(2);check(r.main.ticks>0&&r.craft.ticks==making+2,"chế xong thì đi hẹn, không nhận món mới");
        r.craft.job=true;r.tick(15);check(r.craft.job,"suốt chuyến: không chế thêm");
        r.main.meeting=false;r.tick();check(r.brain->activity()=="train"&&r.craft.busy&&!r.craft.job,"xong chuyến: về farm, chế tiếp");
    }
    {   // Chuyến đã tan mà chưa rời được đội (map không cho): đang làm việc khác vẫn xin rời lại, không chen việc đang bận.
        for(const bool training:{false,true}){
            Rig r(farm);if(training)r.nothing_else();r.tick();check(r.second.ticks==0,"không ở đội: không đụng tới Squad");
            r.second.in_team=true;r.tick(3);check(r.brain->activity()==(training?"train":"army")&&r.second.ticks==3,"còn ở đội cũ: hỏi rời lại");
            r.craft.busy=true;r.tick(2);check(r.second.ticks==3,"con khác đang chờ server: chưa hỏi");
            r.craft.busy=false;r.main.meeting=true;r.tick(3);check(r.second.ticks==3,"đang trong chuyến: chính tuyến tự lo Squad");
        }
    }
    {   // escort tới đúng Follower, và Follower không bị dừng giữa đường; thôi gọi thì được tick để dừng Mover.
        Rig r;r.main.meeting=r.main.escort=true;r.tick(5);
        check(r.follow.escorts==5&&r.follow.ticks==0,"gọi escort mỗi nhịp: Follower không bị tick thường, đã gọi "+std::to_string(r.follow.escorts));
        r.main.escort=false;r.tick(2);check(r.follow.ticks==1&&!r.follow.busy,"thôi gọi: Follower được tick để dừng Mover");
    }
    {   // Ở đội tự lập nào cũng không chạy phần theo đội trưởng của follow_leader.
        for(const bool main:{false,true}){
            Rig r;r.follow.wants=true;(main?r.second:r.first).in_team=true;r.tick();
            check(r.brain->activity()=="army"&&r.follow.ticks==0,"đang ở đội tự lập: hoạt động tự lo việc đi");
            (main?r.second:r.first).in_team=false;r.tick();check(r.brain->activity()=="follow_leader","rời đội: lại theo đội trưởng");
        }
    }
    {   // Mua dự trữ trước khi vào đội; đã vào đội thì không bỏ đi mua khi còn no hoặc còn món để ăn (chuyến 13:50 ngày 28/12/2026).
        Supply before(1,5,true);check(before.shopping()==1,"trên đường tới chỗ hẹn: thiếu thì mua");
        Supply last(1,5,true);last.second.in_team=true;check(last.shopping()==0,"trong đội, còn một món: không đi mua");
        Supply hungry(1,5,false);hungry.second.in_team=true;check(hungry.shopping()==0&&hungry.ate(),"trong đội, hết hiệu ứng, còn một món: ăn món đó");
        Supply full(0,5,true);full.second.in_team=true;check(full.shopping()==0,"trong đội, vừa ăn món cuối: chưa đi mua");
        Supply bottle(3,0,true);bottle.second.in_team=true;check(bottle.shopping()==0,"trong đội, còn thức ăn mà hết bình: không đi mua");
        Supply empty(0,5,false);empty.second.in_team=true;check(empty.shopping()==1,"trong đội, hết sạch: vẫn đi mua như cũ");
        last.second.in_team=false;check(last.shopping(60)==1,"tan đội: đi mua bù");
        // QA 175, 07:23:37 ngày 29/12/2026, ktt6216719 (task 6012): vừa ăn món 130, hết bình 100, hải tặc còn 461.960 máu. Hôm đó bot
        // bỏ đi mua; nay trong đội nào do bot lập cũng ở lại đánh.
        Supply boss(0,0,true);boss.second.in_team=true;check(boss.shopping()==0,"chuyến hạ trùm, còn hiệu ứng thức ăn, hết bình: ở lại");
        Supply sea(2,0,true);sea.first.in_team=true;check(sea.shopping()==0,"đội Hải Tặc, hết bình, còn thức ăn");
        Supply pirate(1,5,true);pirate.first.in_team=true;check(pirate.shopping()==0,"đội Hải Tặc, còn một món");
        Supply ate(0,0,true);ate.first.in_team=true;check(ate.shopping()==0,"đội Hải Tặc, còn hiệu ứng thức ăn: ở lại");
        Supply none(0,5,false);none.first.in_team=true;check(none.shopping()==1,"đội Hải Tặc, hết sạch thức ăn: đi mua");
        Supply solo(2,0,true);solo.main.meeting=false;solo.pirate.unfinished=solo.pirate.hunting=true;check(solo.shopping()==1,"đánh hải tặc một mình: đi mua rồi quay lại, như cũ");
    }
    {   // Hai Squad là hai đối tượng, cùng nhận config, gói server, mất kết nối; người trả nhân vật thì dựng lại cả hai.
        Rig r;check(r.main_squad&&r.pirate_squad&&r.main_squad!=r.pirate_squad,"hai Squad khác nhau");
        check(r.first.configs==1&&r.second.configs==1,"cả hai nhận config");
        r.with([&](c::GameIo& io){r.brain->observe({112,{}},{},io);return 0;});check(r.first.observed==1&&r.second.observed==1,"cả hai nhận gói");
        r.brain->interrupted({});check(r.first.interrupted==1&&r.second.interrupted==1,"cả hai biết mất kết nối");
        r.with([&](c::GameIo& io){r.brain->control_returned(io);return 0;});
        check(r.main_squad!=r.pirate_squad&&r.first.configs==2&&r.second.configs==2,"dựng lại cả hai");
        r.tick();check(r.brain->activity()=="army","vẫn chọn việc như thường");
    }
    const std::string valley=R"(,"activity_xoyo":true)";
    {   // Tiêu Dao Cốc (KiemTheMobile#387): có hẹn thì đi trước, trong lượt không việc nào chen, Outfitter không được lượt.
        Rig r(valley);r.valley.ready=r.valley.meeting=true;r.tick();check(r.brain->activity()=="xoyo"&&r.outfit.signals.supplies_short,"tới giờ hẹn: đi trước Nghĩa Quân");
        check(r.valley_squad&&r.valley_squad!=r.main_squad&&r.valley_squad!=r.pirate_squad,"Squad riêng");
        r.valley.busy=r.outfit.wants=r.main.meeting=true;const auto before=r.valley.ticks;r.tick(30);
        check(r.brain->activity()=="xoyo"&&r.outfit.ticks==0&&r.main.ticks==0&&r.valley.ticks==before+30,"trong lượt: chỉ có nó");
        r.valley.busy=r.valley.ready=r.valley.meeting=r.main.meeting=false;r.tick();check(r.outfit.ticks==1,"hết lượt: Outfitter lại có lượt");
        Rig off;off.valley.ready=off.valley.meeting=true;off.tick(3);check(off.brain->activity()=="army","công tắc tắt: không đi");
    }
    {   // Server đưa đi: trả lời ngay cả khi đang ngã, báo đúng nơi đến, một lần đổi map một lần báo.
        Rig r(valley);r.valley.ready=r.valley.meeting=r.valley.busy=true;r.tick();r.receiver.world.character.role.set(16,I(0));
        for(const int map:{298,298,304}){
            const auto sent=std::ranges::count(r.sent,123);r.push(map);r.tick();
            check(std::ranges::count(r.sent,123)==sent+1,"trả lời 162 trong nhịp kế, trước Sống sót");
            const auto entry=r.land(map);check(entry&&entry->destination_map==map&&entry->cause=="xoyo","báo nơi đến");
            check(r.entered()&&!r.brain->region_entry(),"đúng lần đổi map đang chờ, xong thì quên");
        }
        Rig mute(valley);mute.valley.ready=mute.valley.meeting=mute.valley.busy=true;mute.tick();mute.push(298);mute.tick(5);
        mute.valley.ready=mute.valley.meeting=mute.valley.busy=false;const auto idle=mute.army.ticks;mute.tick(5);
        check(mute.army.ticks==idle,"đang chờ server trả lời: chưa ai chen");
        mute.tick(310);check(mute.army.ticks>idle,"server im lặng: bot làm việc khác, không chờ mãi");
        Rig other(valley);other.push(298);other.tick(3);check(!other.brain->region_entry()&&other.sent.empty(),"không trong lượt: không nhận là của mình");
        check(!other.entered(),"server tự chuyển");
    }
    {   // Trong ải hết sạch thức ăn cũng không đi mua; ngoài ải thì có.
        for(const int inside:{2,1,0}){
            auto shop=std::make_shared<ShopData>();shop->maps[6].copy_scene=inside==1;shop->valley.emplace().waiting_map=inside==2?6:304;
            Supply r(0,5,false,shop,R"(,"activity_xoyo":true)");r.main.meeting=r.main.ready=r.main.hunting=false;r.valley.ready=r.valley.meeting=r.valley.busy=r.valley.hunting=true;
            check(r.shopping()==(inside?0:1),inside?"trong ải, khu chờ: không đi mua":"ngoài ải: đi mua như thường");
        }
        Supply hungry(3,5,false,std::make_shared<ShopData>(),R"(,"activity_xoyo":true)");hungry.main.meeting=hungry.main.ready=hungry.main.hunting=false;
        hungry.valley.ready=hungry.valley.meeting=hungry.valley.busy=hungry.valley.hunting=true;(void)hungry.shopping();check(hungry.ate(),"trong lượt Sống sót vẫn chạy: ăn");
    }
    {   // Tan rồi mà chưa rời được đội: xin rời lại. Ở đội đó thì không theo đội trưởng.
        Rig r(valley);r.third.in_team=true;r.follow.wants=true;r.tick(3);check(r.third.ticks==3&&r.follow.ticks==0&&r.brain->activity()=="army","đội Tiêu Dao Cốc cũng là đội tự lập");
        r.with([&](c::GameIo& io){r.brain->control_returned(io);return 0;});check(r.third.configs==2,"người trả nhân vật: dựng lại");
        for(const auto* kind:{"xoyo.talk","xoyo.enter","xoyo.map"}){
            c::OpenIntent open;open.request.capability_id=kind;
            check(r.with([&](c::GameIo& io){return r.brain->judge_intent(open,io);}).phase==c::RequestPhase::rejected,"vào lại game: ý định cũ hết hiệu lực");
        }
    }
    {   // Du Long Các (KiemTheMobile#389): trong phụ bản không ai chen, trả lời server đưa đi, có hẹn khác thì được bảo thôi.
        const std::string on=R"(,"activity_you_long":true)";
        Rig off;off.duel.ready=true;off.tick(3);check(off.brain->activity()=="army"&&off.duel.ticks==0&&!off.duel.active,"công tắc tắt: không đi");
        Rig r(on);r.nothing_else();r.duel.ready=true;r.tick();check(r.brain->activity()=="you_long"&&r.duel.active&&!r.outfit.signals.appointment,"đi, không tính là có hẹn");
        r.duel.busy=r.duel.hunting=r.outfit.wants=true;r.push(1665);r.tick();check(std::ranges::count(r.sent,123)==1&&r.outfit.ticks==0,"trả lời 162, Outfitter không chen");
        const auto entry=r.land(1665);check(entry&&entry->destination_map==1665&&entry->cause=="you_long"&&r.entered(),"báo nơi đến");
        r.main.ready=r.main.meeting=true;const auto before=r.duel.ticks;r.tick(20);
        check(!r.duel.active&&r.duel.ticks==before+20&&r.main.ticks==0,"có hẹn khác: bảo thôi, đánh nốt");
        r.duel.busy=r.duel.hunting=r.duel.ready=r.outfit.wants=false;r.tick(15);check(r.brain->activity()=="main_quest","ra rồi thì đi hẹn");
        for(const auto* kind:{"you_long.talk","you_long.fight","you_long.award","you_long.map"}){
            c::OpenIntent open;open.request.capability_id=kind;
            check(r.with([&](c::GameIo& io){return r.brain->judge_intent(open,io);}).phase==c::RequestPhase::rejected,"vào lại game: ý định cũ hết hiệu lực");
        }
    }
    {   // Tần Lăng (KiemTheMobile#397): như Du Long Các, và đang đi tới NPC thì cũng giữ lượt.
        const std::string on=R"(,"activity_emperor_tomb":true)";
        Rig off;off.tomb.ready=true;off.tick(3);check(off.brain->activity()=="army"&&off.tomb.ticks==0&&!off.tomb.active,"công tắc tắt: không đi");
        Rig r(on);r.nothing_else();r.tomb.ready=true;r.tick();check(r.brain->activity()=="emperor_tomb"&&r.tomb.active&&!r.outfit.signals.appointment,"đi, không tính là có hẹn");
        r.tomb.busy=r.outfit.wants=true;r.tick();check(r.outfit.ticks==0,"đang đi tới NPC: Outfitter không chen");
        r.tomb.hunting=true;r.push(1536);r.tick();check(std::ranges::count(r.sent,123)==1&&r.outfit.ticks==0,"trả lời 162");
        const auto entry=r.land(1536);check(entry&&entry->destination_map==1536&&entry->cause=="emperor_tomb"&&r.entered(),"báo nơi đến");
        r.main.ready=r.main.meeting=true;const auto before=r.tomb.ticks;r.tick(20);
        check(!r.tomb.active&&r.tomb.ticks==before+20&&r.main.ticks==0,"có hẹn khác: bảo thôi, chờ nó ra");
        r.tomb.busy=r.tomb.hunting=r.tomb.ready=r.outfit.wants=false;r.tick(15);check(r.brain->activity()=="main_quest","ra rồi thì đi hẹn");
        for(const auto* kind:{"emperor_tomb.talk","emperor_tomb.choose","emperor_tomb.map","emperor_tomb.revive"}){
            c::OpenIntent open;open.request.capability_id=kind;
            check(r.with([&](c::GameIo& io){return r.brain->judge_intent(open,io);}).phase==c::RequestPhase::rejected,"vào lại game: ý định cũ hết hiệu lực");
        }
    }
    {   // KiemTheMobile#380: Outfitter phân biệt được thiếu thức ăn với có hẹn.
        Supply r(0,0,false);r.main.meeting=r.main.hunting=false;r.tick();   // không săn thì chưa đi mua, nhưng vẫn là thiếu
        check(r.outfit.signals.supplies_short&&!r.outfit.signals.appointment,"chỉ thiếu thức ăn: không phải có hẹn");
        r.main.meeting=true;r.tick();check(r.outfit.signals.supplies_short&&r.outfit.signals.appointment,"có hẹn");
        Rig full;full.tick();check(!full.outfit.signals.appointment,"không hẹn");
        full.main.meeting=true;full.tick();check(full.outfit.signals.supplies_short&&full.outfit.signals.appointment,"có hẹn, đủ thức ăn: vẫn giữ tiền");
    }
    std::cout<<"gameplay-boss-party=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-boss-party=FAIL "<<e.what()<<"\n";return 1;}}
