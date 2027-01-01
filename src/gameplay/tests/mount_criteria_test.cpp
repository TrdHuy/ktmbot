// Tiêu chí xong của contract thú cưỡi cho bộ não (AGENTS.md mục "Contract thú cưỡi"): Rider, Mover, Hunter, Sống sót thật nối
// với nhau, nhật ký mỗi lúc một ý định, server giả giữ đúng luật 50046 (15 giây, từ chối thì im lặng). Mã ngựa, chiêu, map chỉ là
// dữ liệu test. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../economy/contract/economy.hpp"
#include "../mount/contract/mount.hpp"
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
using Log=std::vector<std::string>;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}
static s::Value n(I v){return s::Value{v};}
static std::string join(const Log& log){std::string o;for(const auto& x:log)o+=(o.empty()?"":" | ")+x;return o;}
constexpr int horse=900;

struct Data final : c::GameData {
    std::string sha=std::string(64,'a');std::vector<c::Gate> none;std::map<int,c::MapInfo> maps;std::map<int,c::ItemDef> list;
    std::map<int,c::SkillDef> skills;std::vector<c::FactionDef> all;c::AttackSkill basic{1,140,0};
    Data(){
        auto& m=maps[56];m.id=56;m.type="village";m.allow_attack=true;m.width=9600;m.height=3200;m.cell=20;m.cols=512;m.rows=256;m.walkable.assign(512*256,1);
        c::ItemDef d;d.id=horse;d.genre=1;d.detail=12;d.ride_speed=30;list[horse]=d;
        auto skill=[&](int id,int need,bool limited){c::SkillDef k;k.id=id;k.type=1;k.damage=k.target_enemy=true;k.require_level=need;k.range=200;
            k.max_level=20;k.horse_limit=limited;skills[id]=k;};
        skill(1,0,false);skill(21,20,true);
        m.team={true,true,true,true,true,true,true};
        c::QuestDef q;q.id=6000;q.kind=int(c::QuestKind::pirate);q.min_level=50;q.max_level=59;q.accept_npc=q.finish_npc=2994;
        q.accept_map=q.finish_map=-2;q.target=c::QuestTarget::kill_monster;q.target_map=56;q.target_id=3003;q.target_count=1;quests[6000]=q;
        c::FactionRoute r;r.id=1;r.skills={21};c::FactionDef f;f.id=11;f.routes={r};all={f};
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::map<int,c::QuestDef> quests;
    std::vector<c::NpcSpot> npcs(int id)const override{if(id==2994)return {{56,2994,{1000,1000}}};return {};}
    std::vector<int> quests_of_kind(int kind)const override{std::vector<int> o;for(const auto& [id,q]:quests)if(q.kind==kind)o.push_back(id);return o;}
    const std::vector<c::Gate>& gates()const override{return none;}
    std::optional<int> seek_range(int)const override{return 600;}   // KiemTheMobile#322: như dữ liệu server
    std::vector<c::MonsterSpawn> spawns(int id)const override{
        if(id==3003)return {{56,3003,55,"Hải tặc",false,{{{6000,1000},1,1}},507800}};
        if(id!=2204)return {};
        return {{56,2204,12,"Quái",true,{{{6000,1000},100,5}}}};
    }
    const c::AttackSkill* basic_attack()const override{return &basic;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{auto it=quests.find(id);return it==quests.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return {};}
    std::vector<c::FactionDef> factions()const override{return all;}
    const c::SkillDef* skill(int id)const override{auto it=skills.find(id);return it==skills.end()?nullptr:&it->second;}
    const c::ItemDef* item(int id)const override{auto it=list.find(id);return it==list.end()?nullptr:&it->second;}
};
static std::filesystem::path g_config;
static std::string slurp(const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream t;t<<in.rdbuf();return t.str();}
static std::shared_ptr<const c::BehaviorConfig> behavior(const std::string& bot_layer){
    c::BehaviorSchema schema;std::string error;
    check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
    const c::BehaviorLayer layers[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")},
        {"test","test.json",R"({"activity_army":false,"army_craft":false,"activity_train":false,"activity_pirate":false,"pirate_party":false,"boss_party":false,)"
        R"("activity_xoyo":false,"activity_you_long":false,"activity_mi_jing":false,"activity_bai_hu_tang":false,"activity_song_jin":false,"activity_faction_battle":false,"activity_lantern":false,"activity_firm":false,"activity_emperor_tomb":false,"activity_family_fuben":false,"activity_military_camp":false,"activity_guild_war":false})"},
                                     {"bot:bot","bots/bot.json",bot_layer}};
    auto r=c::merge_behavior(schema,layers);
    check(r.ok(),"config hành vi hợp lệ: "+bot_layer);
    return r.config;
}
template<class Base> struct Quiet : Base {
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
};
struct QuietOutfit final : Quiet<g::Outfitter> {
    g::OutfitSignals* seen;explicit QuietOutfit(g::OutfitSignals* s):seen(s){}
    void set_signals(const g::OutfitSignals& s)override{*seen=s;}
    bool wants_turn(const c::GameIo&)const override{return false;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct QuietCrafter final : Quiet<g::Crafter> {
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {false,""};}
};
// Đội giả: test đặt view. n người ở map, cách chỗ hải tặc 1000; người cuối ở map last.
struct FakeSquad final : Quiet<g::Squad> {
    g::SquadView seen;
    bool gather(const g::SquadGoal&)override{return true;}
    g::SquadView view(const c::GameIo&)const override{return seen;}
    void leave()override{seen={};}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    c::CapabilityStatus status()const override{return {};}
    void team(int n,int last){
        seen.in_team=seen.complete=true;seen.members.clear();
        for(int i=0;i<n;++i)seen.members.push_back({17+i,52,i+1<n?56:last,{5000,1000},100,100});
    }
};
static const std::string kPirate=R"("activity_pirate":true,"activity_order":["pirate","main_quest"])";
// Hoạt động giả: đi tới một điểm, hoặc săn quái 2204, qua Mover và Hunter thật của bộ não.
struct Job final : Quiet<g::Activity> {
    std::string id_="army";g::quest::Ports ports;std::optional<g::MoveGoal> go;bool hunt=false,arrived=false,busy=false;
    explicit Job(g::quest::Ports p):ports(p){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo& io)override{
        if(hunt){
            check(ports.hunter.hunt({56,2204,5,0,0,"200"}),"nhận mục tiêu săn");
            const auto r=ports.hunter.tick(io);busy=ports.hunter.status().busy;return r;
        }
        if(!go||arrived)return c::TickResult::idle;
        if(!ports.mover.status().busy)check(ports.mover.go(*go),"nhận đích");
        const auto r=ports.mover.tick(io);arrived=ports.mover.arrived();busy=ports.mover.status().busy;return r;
    }
    c::CapabilityStatus status()const override{return {busy,""};}
};
struct Rig {
    std::uint64_t now=1000,last=0;bool mute=false;
    Job* job=nullptr;FakeSquad* squad=nullptr;g::OutfitSignals signals;std::string open;unsigned refused=0;Log closed;std::vector<int> wire;std::vector<std::uint64_t> at,denied;
    std::shared_ptr<Data> data=std::make_shared<Data>();
    ktmcore::session::Receiver receiver;s::Schema schema;c::SessionIdentity id{"bot","qa",17,2,3};
    std::unique_ptr<c::Brain> brain;std::vector<std::pair<int,s::Bytes>> out;
    // activities: khóa chọn hoạt động; mặc định là hoạt động giả ở chỗ Nghĩa Quân.
    explicit Rig(bool riding=false,bool owns=true,I hp=100,
                 const std::string& activities=R"("activity_army":true,"activity_order":["army","main_quest"])"){
        schema=*s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},
            {"sprite_stop_move","int int int long int int",{}},{"c2_g_use_skill","int int int int int",{}},{"c2_g_sprite_change_action","int int int int long",{}},
            {"g2_c_sprite_series_state","int int float int int int",{}}});
        ktmcore::session::install_world_layouts(schema);
        receiver.context.active=true;
        g::brain_detail::Children k;
        k.outfitter=[this](std::shared_ptr<const c::GameData>,g::Mover&,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Outfitter>{return std::make_unique<QuietOutfit>(&signals);};
        k.crafter=[](std::shared_ptr<const c::GameData>,g::Buyer&,g::ClickClock*)->std::unique_ptr<g::Crafter>{return std::make_unique<QuietCrafter>();};
        k.army=[this](std::shared_ptr<const c::GameData>,g::quest::Ports p)->std::unique_ptr<g::Activity>{auto a=std::make_unique<Job>(p);job=a.get();return a;};
        k.squad=[this](std::shared_ptr<const c::GameData>)->std::unique_ptr<g::Squad>{auto made=std::make_unique<FakeSquad>();squad=made.get();return made;};
        brain=g::brain_detail::make_brain({},data,k);
        brain->set_behavior_config(behavior("{"+activities+R"(,"food_buy":false,"food_eat":false,"potion":false,"loot":false,"potential_auto":false,"skill_auto":false})"));
        s::List learned;for(int x:{1,21})learned.push_back(s::Value{s::Object{{2,n(x)},{3,n(5)}}});
        receiver.world.bind({{1,n(17)},{3,n(0)},{4,n(11)},{5,n(35)},{12,n(56)},{13,n(1000)},{14,n(1000)},{16,n(hp)},{17,n(100)},{18,n(100)},{19,n(100)},
            {20,n(100)},{21,n(100)},{25,n(60)},{28,s::Value{learned}},{41,n(0)},{7,n(0)},{45,n(1)},{48,n(0)},{50,n(riding?15:12)},{51,n(1)},{54,s::Value{riding}},{55,n(0)},
            {10,n(0)},{15,n(0)},{9,n(0)},{36,s::Value{s::List{}}}});
        std::vector<s::Object> rows;
        if(owns)rows.push_back({{1,n(9)},{2,n(horse)},{3,n(10)},{4,n(0)},{7,n(0)},{9,n(1)},{10,n(1)},{11,n(0)}});
        check(receiver.world.goods.storage.replace(0,std::move(rows)),"túi giả");
    }
    template<class F> void with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){
            if(!open.empty()){++refused;return false;}
            open=r.intent_id;return true;
        };
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){
            if(o.request.intent_id!=open)return false;
            if(o.phase==c::RequestPhase::indeterminate)return true;
            if(receipt.empty())return false;
            closed.push_back(o.request.capability_id+(o.phase==c::RequestPhase::confirmed?"+":o.phase==c::RequestPhase::rejected?"-":"~"));open.clear();return true;
        };
        const c::Send send=[&](int command,std::span<const std::uint8_t> b){
            out.push_back({command,s::Bytes(b.begin(),b.end())});if(command!=112){wire.push_back(command);at.push_back(now);}return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        f(io);
    }
    void feed(int command,s::Bytes body){
        s::Frame frame{command,std::move(body)};
        const auto event=receiver.world.receive(frame,schema,true,I(now));
        with([&](c::GameIo& io){brain->observe(frame,event,io);});
    }
    void stun(double seconds){
        auto body=s::encode_message(schema,"g2_c_sprite_series_state",{{1,n(17)},{2,n(6)},{3,s::Value{seconds}},{4,n(1)}});
        check(bool(body),"gói khống chế");feed(45021,std::move(*body));
    }
    // Bot cấp 52 đủ điều kiện Hải Tặc.
    void pirate(I prestige=21){
        role().set(5,52);role().set(47,prestige);
        with([&](c::GameIo& io){brain->observe({104,{}},{},io);});
    }
    void quest(){   // server giao nhiệm vụ hải tặc (125)
        ktmcore::session::WorldEvent ev;ev.task=s::Object{{1,n(90)},{2,n(6000)},{3,n(0)}};
        with([&](c::GameIo& io){brain->observe({125,{}},ev,io);});
    }
    void boss(){
        receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,n(101)},{6,n(6000)},{7,n(1000)},{9,n(507800)},{11,n(3003)},{12,n(2)}});
    }
    ktmcore::state::Entity& role(){return receiver.world.character.role;}
    bool riding(){return g::mount::riding(receiver.world);}
    void serve(){
        auto sent=std::move(out);out.clear();
        for(const auto& [command,body]:sent){
            if(command!=50046)continue;
            if(mute||(last&&now-last<15000)){denied.push_back(now);continue;}   // KT_TCPHandler_Action.cs: chỉ gửi dòng thông báo
            last=now;const bool on=!riding();role().set(50,on?15:12);
            const std::string text=std::string("17:")+(on?"1":"0");feed(50046,s::Bytes(text.begin(),text.end()));
        }
        feed(116,{});   // server luôn gửi gói khác, nên trạng thái luôn mới
    }
    void run(std::uint64_t ms){
        for(const auto end=now+ms;now<end;){
            now+=50;
            with([&](c::GameIo& io){check(brain->tick(io)!=c::TickResult::failed,"bộ não không dừng: "+brain->status().reason);});
            serve();
        }
    }
    void go(int x){job->arrived=false;job->go=g::MoveGoal{56,{x,1000},0,"task=1 đi"};}
    std::uint64_t arrive(){const auto from=now;for(int i=0;i<2000&&!job->arrived;++i)run(50);check(job->arrived,"tới nơi");return now-from;}
    long count(int command)const{return std::count(wire.begin(),wire.end(),command);}
    std::size_t first(int command)const{return std::size_t(std::find(wire.begin(),wire.end(),command)-wire.begin());}
    void quiet(const std::string& what){check(refused==0&&open.empty(),what+": không ý định nào treo hay bị từ chối: "+join(closed));}
};

int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: mount_criteria_test <repo>/config\n";return 2;}
    g_config=argv[1];
    std::ostringstream log;auto* old=std::cout.rdbuf(log.rdbuf());
    struct Restore{std::streambuf* old;~Restore(){std::cout.rdbuf(old);}} restore{old};
    std::uint64_t foot=0;
    {   // Chưa có ngựa: đi như trước. 5000 px / 180 = 27,8 giây.
        Rig r(false,false);r.go(6000);foot=r.arrive();
        check(r.count(50046)==0&&foot>=27700&&foot<=28500,"đi bộ "+std::to_string(foot)+" ms");r.quiet("đi bộ");
    }
    {   // Có ngựa: lên trước khi đi, nhanh hơn hẳn.
        Rig r;r.go(6000);const auto ride=r.arrive();
        check(r.riding()&&r.count(50046)==1&&r.first(50046)<r.first(107)&&ride*100<foot*82,"cưỡi "+std::to_string(ride)+" ms");
        check(r.closed.front()=="mount.toggle+","ý định lên ngựa confirmed: "+join(r.closed));r.quiet("cưỡi");
        // Quãng ngắn tiếp theo: vẫn cưỡi, không lên xuống.
        r.go(6300);r.arrive();check(r.count(50046)==1,"không đổi trạng thái cho quãng ngắn");
    }
    {   // Server im lặng: đi bộ tiếp sau mount_reply_ms, ý định đóng rejected, không treo, không hỏi dồn.
        Rig r;r.mute=true;r.go(9000);r.run(3200);
        check(r.count(107)==1&&r.closed==Log{"mount.toggle-"},"đi bộ sau khi chờ: "+join(r.closed));
        r.run(20000);check(r.denied.size()<=2,"thử lại thưa: "+std::to_string(r.denied.size()));
        r.arrive();r.quiet("im lặng");
    }
    {   // Vào lại game khi đang cưỡi, quái ngay trước mặt.
        Rig r(true);r.run(200);r.job->hunt=true;
        r.receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,n(101)},{6,n(1060)},{7,n(1000)},{9,n(320)},{11,n(2204)},{12,n(2)}});
        for(int i=0;i<60&&!r.count(45009);++i)r.run(50);
        check(r.count(45009)==1&&r.count(50046)==1&&r.first(50046)<r.first(45009)&&!r.riding(),
              "vào lại game đang cưỡi: xuống ngựa ngay rồi mới ra chiêu HorseLimit");
        check(r.denied.empty(),"server nhận lệnh xuống");
    }
    {   // Vừa bị cho xuống ngựa (tháo Mã bài) mà phải đi rất xa: đi bộ ngay, hết 15 giây thì lên giữa đường.
        Rig r(true);r.feed(116,{});
        r.out.push_back({50046,{}});r.serve();check(!r.riding(),"đã xuống");
        r.go(9000);r.run(1000);check(r.count(107)==1&&r.count(50046)==0,"còn khóa: đi bộ ngay");
        r.arrive();check(r.count(50046)==1&&r.count(413)==1&&r.count(107)==2&&r.riding()&&r.denied.empty(),"hết khóa thì lên giữa đường");
        check(r.role().number(13)==9000,"tới đúng đích");r.quiet("lên giữa đường");
    }
    {   // Cưỡi tới bãi quái: tới nơi đã hết 15 giây, xuống được ngay.
        Rig r;r.job->hunt=true;
        for(int i=0;i<1200&&!r.count(107);++i)r.run(50);
        check(r.riding(),"tới bãi xa thì cưỡi");
        r.receiver.world.population.monsters[101]=std::make_shared<ktmcore::state::Entity>(s::Object{
            {1,n(101)},{6,n(6050)},{7,n(1000)},{9,n(320)},{11,n(2204)},{12,n(2)}});
        for(int i=0;i<1200&&!r.count(45009);++i)r.run(50);
        check(r.count(45009)==1&&!r.riding()&&r.count(50046)==2&&r.denied.empty(),"xuống ngựa đúng lúc: "+join(r.closed));
        check(r.role().number(13)>5700,"cưỡi tới tận chỗ quái");
    }
    {   // Đang choáng: server bỏ lệnh, bot không gửi.
        Rig r;r.stun(1.0);r.go(6000);r.run(500);check(r.count(50046)==0,"choáng: chưa lên ngựa");
        r.arrive();check(r.denied.empty(),"không lệnh nào bị bỏ");r.quiet("choáng");
    }
    {   // Máu thấp ở thôn: xuống ngựa rồi mới ngồi, như client.
        Rig r(true,true,30);r.run(3000);
        check(r.count(50046)==1&&r.count(50008)==1&&r.first(50046)<r.first(50008)&&!r.riding(),"xuống trước khi ngồi: "+std::to_string(r.wire.size()));
    }
    {   // Chết rồi hồi sinh: server giữ trạng thái cưỡi. Bot không gửi 50046 lúc chết, sống lại vẫn cưỡi, đi tiếp không đổi gì.
        Rig r(true);r.role().set(16,0);r.go(9000);r.run(2000);
        check(r.count(50046)==0,"chết: không lên xuống ngựa");
        r.role().set(16,100);r.feed(116,{});
        for(int i=0;i<600&&!r.count(107);++i)r.run(50);
        check(r.count(107)>=1&&r.count(50046)==0&&r.riding(),"sống lại đang cưỡi: đi luôn");
    }
    // ----- Gặp Hải Tặc: hoạt động Hải Tặc thật, đội giả -----
    {   // Một mình: cưỡi tới bãi hải tặc, xuống ngựa rồi mới ra chiêu HorseLimit.
        Rig r(false,true,100,kPirate);r.pirate();r.quest();
        for(int i=0;i<1200&&!r.count(107);++i)r.run(50);
        check(r.brain->activity()=="pirate"&&r.riding(),"đi săn hải tặc: cưỡi ngựa");
        r.boss();for(int i=0;i<1200&&!r.count(45009);++i)r.run(50);
        check(r.count(45009)==1&&!r.riding()&&r.count(50046)==2&&r.denied.empty(),"tới nơi xuống ngựa rồi đánh: "+join(r.closed));
        check(r.role().number(13)>5500,"cưỡi tới tận chỗ hải tặc");check(r.refused==0,"săn hải tặc: không ý định nào bị từ chối");
    }
    {   // Theo đội: cưỡi tới điểm tập kết, đứng chờ người cuối 60 giây không lên xuống, đủ người thì xuống đánh.
        Rig r(false,true,100,kPirate+R"(,"pirate_party":true)");r.pirate();r.squad->team(4,8);r.run(2000);
        check(r.count(50046)==0&&r.count(107)==0,"đang ở chỗ hẹn: đứng yên");
        r.quest();for(int i=0;i<1200&&!(r.count(107)&&r.role().number(13)>=4900);++i)r.run(50);
        check(r.riding()&&r.count(50046)==1,"cưỡi tới điểm tập kết");
        r.run(3000);const auto moves=r.count(107);r.run(60000);
        check(r.count(50046)==1&&r.count(107)==moves&&r.count(45009)==0&&r.denied.empty()&&r.riding(),"chờ đồng đội: không lên xuống ngựa, không đi lại");
        r.squad->team(4,56);r.boss();for(int i=0;i<1200&&!r.count(45009);++i)r.run(50);
        check(r.count(45009)==1&&!r.riding()&&r.count(50046)==2,"đủ người: xuống ngựa rồi đánh: "+join(r.closed));check(r.refused==0,"tập kết: không ý định nào bị từ chối");
    }
    {   // Giờ hẹn (10 phút đầu mỗi giờ) và lúc ở trong đội: Outfitter giữ tiền, không đi đổi bạc. Ngoài giờ thì như thường.
        const auto held=[](const std::string& extra,std::uint64_t now,I prestige,bool team){
            Rig r(false,true,100,kPirate+extra);r.now=now;r.pirate(prestige);if(team)r.squad->team(4,8);r.run(200);return r.signals.supplies_short;
        };
        const std::string party=R"(,"pirate_party":true)";
        check(held(party,3600000,21,false),"tới giờ hẹn: giữ tiền");
        check(!held(party,3600000+700000,21,false),"hết giờ hẹn: thôi giữ");
        check(held(party,3600000+700000,21,true),"đang ở đội tự lập: giữ tiền");
        check(!held(party,3600000,0,false),"không đủ uy danh nên không tới hẹn: không giữ");
        check(!held("",3600000,21,false),"không đi theo đội: không có giờ hẹn");
        Rig off(false,true,100,R"("pirate_party":true)");off.now=3600000;off.pirate();off.run(200);check(!off.signals.supplies_short,"Hải Tặc tắt: không có giờ hẹn");
    }
    {   // Uy danh: mặc định đổi bạc xong vẫn nhận được Hải Tặc.
        const auto keep=behavior("{}")->integer("mount_exchange_prestige_keep");
        const auto ready=[](I prestige){Rig r(false,true,100,kPirate);r.pirate(prestige);r.run(100);return r.brain->activity()=="pirate";};
        check(ready(20)&&!ready(19),"Hải Tặc cần đúng 20 uy danh");
        for(I have=0;have<60;++have){
            const int units=g::economy::exchange_units(939,1000000,have,keep);
            check(!units||ready(have-units),"đổi bạc từ "+std::to_string(have)+" uy danh vẫn làm được Hải Tặc");
        }
        check(g::economy::exchange_units(939,1000000,21,keep)==1,"21 uy danh của nhiệm vụ 342 đủ đổi một phần");
    }
    {   // Phán quyết ý định của phiên trước: hết hiệu lực, không chặn bot vào lại.
        Rig r;c::OpenIntent old_one;old_one.request.capability_id="mount.toggle";old_one.before_state="want=1;riding=0";
        r.with([&](c::GameIo& io){check(r.brain->judge_intent(old_one,io).phase==c::RequestPhase::rejected,"phiên cũ: đóng");});
    }
    std::cout.rdbuf(old);
    std::cout<<"gameplay-mount=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-mount=FAIL "<<e.what()<<"\n";return 1;}}
