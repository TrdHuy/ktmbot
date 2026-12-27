// Tiêu chí xong của bộ não cho đội hạ trùm chính tuyến (KiemTheMobile#318, AGENTS.md mục cùng tên): có hẹn thì đi trước activity_order,
// escort tới Follower, hai Squad riêng. Hoạt động, Squad, Follower, Outfitter, Crafter là bản giả. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../quest/contract/quest.hpp"
#include <ktmcore/session/batch.hpp>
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

// Config hành vi thật: schema và mặc định của repo, cộng lớp bot tùy chọn.
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& bot_layer="{}"){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},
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
struct Fake { bool ready=true,meeting=false,busy=false,active=false,escort=false;unsigned ticks=0; };
struct MockActivity final : g::Activity {
    Fake& n;std::string id_;std::function<c::TickResult(c::GameIo&)> escort;
    MockActivity(Fake& f,std::string id,std::function<c::TickResult(c::GameIo&)> e={}):n(f),id_(std::move(id)),escort(std::move(e)){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return n.ready||n.meeting;}
    bool meeting(const c::GameIo&)const override{return n.meeting;}
    void set_active(bool a)override{n.active=a;}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo& io)override{++n.ticks;return n.escort&&escort?escort(io):c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {n.busy,"lý do của "+id_};}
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
    Counts outfit,craft;Fake main,army,pirate,train;SquadCounts first,second;FollowCounts follow;
    g::Squad *pirate_squad=nullptr,*main_squad=nullptr;
    ktmcore::session::Receiver receiver;s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000;std::unique_ptr<c::Brain> brain;
    explicit Rig(const std::string& extra="",bool real_train=false){
        g::brain_detail::Children x;using Game=std::shared_ptr<const c::GameData>;
        x.outfitter=[this](Game,g::Mover&,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Outfitter>{return std::make_unique<MockOutfitter>(outfit);};
        x.crafter=[this](Game,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Crafter>{return std::make_unique<MockCrafter>(craft);};
        x.squad=[this](Game)->std::unique_ptr<g::Squad>{return std::make_unique<MockSquad>(first);};
        x.main_squad=[this](Game)->std::unique_ptr<g::Squad>{return std::make_unique<MockSquad>(second);};
        x.follower=[this](Game,g::social::FollowPorts)->std::unique_ptr<g::social::Follower>{return std::make_unique<MockFollower>(follow);};
        x.army=[this](Game,g::quest::Ports)->std::unique_ptr<g::Activity>{return std::make_unique<MockActivity>(army,"army");};
        x.pirate=[this](Game,g::quest::Ports p)->std::unique_ptr<g::Activity>{pirate_squad=p.squad;return std::make_unique<MockActivity>(pirate,"pirate");};
        x.main_quest=[this](Game,g::quest::Ports p)->std::unique_ptr<g::Activity>{
            main_squad=p.squad;return std::make_unique<MockActivity>(main,"main_quest",p.escort);};
        if(!real_train)x.train=[this](Game,g::activities::TrainPorts)->std::unique_ptr<g::Activity>{return std::make_unique<MockActivity>(train,"train");};
        x.train_on=true;
        brain=g::brain_detail::make_brain({},real_train?std::make_shared<FarmData>():std::make_shared<Data>(),x);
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
        const c::Send send=[](int,std::span<const std::uint8_t>){return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    void tick(int n=1){while(n-->0){now+=100;with([&](c::GameIo& io){return brain->tick(io);});}}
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
    {   // Hai hoạt động cùng có hẹn: giữ cái đang chạy. Hoạt động bị tắt thì hẹn không tính.
        Rig r;r.main.meeting=true;r.tick();check(r.brain->activity()=="main_quest","chính tuyến có hẹn");
        r.pirate.meeting=true;r.tick(25);check(r.brain->activity()=="main_quest","cùng có hẹn: giữ cái đang chạy");
        Rig off;off.brain->set_behavior_config(behavior(R"({"activity_main_quest":false,"activity_army":true,"food_buy":false,"potion":false})"));
        off.main.meeting=true;off.tick(3);check(off.brain->activity()=="army","hoạt động bị tắt: không đi hẹn");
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
    {   // Hai Squad là hai đối tượng, cùng nhận config, gói server, mất kết nối; người trả nhân vật thì dựng lại cả hai.
        Rig r;check(r.main_squad&&r.pirate_squad&&r.main_squad!=r.pirate_squad,"hai Squad khác nhau");
        check(r.first.configs==1&&r.second.configs==1,"cả hai nhận config");
        r.with([&](c::GameIo& io){r.brain->observe({112,{}},{},io);return 0;});check(r.first.observed==1&&r.second.observed==1,"cả hai nhận gói");
        r.brain->interrupted({});check(r.first.interrupted==1&&r.second.interrupted==1,"cả hai biết mất kết nối");
        r.with([&](c::GameIo& io){r.brain->control_returned(io);return 0;});
        check(r.main_squad!=r.pirate_squad&&r.first.configs==2&&r.second.configs==2,"dựng lại cả hai");
        r.tick();check(r.brain->activity()=="army","vẫn chọn việc như thường");
    }
    std::cout<<"gameplay-boss-party=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-boss-party=FAIL "<<e.what()<<"\n";return 1;}}
