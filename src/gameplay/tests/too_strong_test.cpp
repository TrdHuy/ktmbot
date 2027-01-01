// Tiêu chí xong của contract "Quái quá sức" cho bộ não (KiemTheMobile#298, AGENTS.md mục cùng tên): đưa tình trạng sức mạnh cho mọi hoạt động,
// báo Outfitter, chọn việc khác, hết việc thì về thành một lần rồi đứng yên trong game. Hoạt động, Outfitter, Crafter là bản giả (trừ ca uống bình của farm); Mover,
// Hunter, Sống sót là bản thật. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../quest/contract/quest.hpp"
#include "../economy/contract/economy.hpp"
#include "../town.hpp"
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

// Bãi quái 59 có cổng về thôn 6; thôn có hai NPC, bãi quái cũng có một NPC không được chọn.
struct Data : c::GameData {
    std::string sha=std::string(64,'d');std::map<int,c::MapInfo> maps;std::vector<c::Gate> all_gates{{59,1,{1000,1000},100,6,{1000,1000}}};
    c::AttackSkill attack{1,200,0};
    Data(){for(int id:{6,59}){
        c::MapInfo m;m.id=id;m.width=m.height=4000;m.cols=m.rows=256;m.walkable.assign(256*256,1);m.type=id==6?"village":"fight";m.allow_attack=id==59;
        maps[id]=m;}}
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int npc)const override{
        if(npc==10)return {{6,10,{3000,3000}},{59,10,{1100,1100}}};
        if(npc==11)return {{6,11,{1500,1000}}};
        return {};
    }
    std::vector<c::NpcService> services(c::NpcServiceKind kind)const override{
        std::vector<c::NpcService> out;
        if(kind==c::NpcServiceKind::shop)for(int npc:{10,11}){c::NpcService x;x.kind=kind;x.npc=npc;x.map=6;out.push_back(x);}
        return out;
    }
    const std::vector<c::Gate>& gates()const override{return all_gates;}
    std::optional<int> seek_range(int)const override{return 600;}   // KiemTheMobile#322: như dữ liệu server
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return &attack;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
};

// Thêm quái cấp 25 ở map 59, cổng đi và về, và một loại bình tinh lực.
struct FarmData final : Data {
    c::MonsterSpawn mob;c::ItemDef bottle;
    FarmData(){
        all_gates.push_back({6,1,{3000,1000},100,59,{1000,1000}});
        mob.map=59;mob.monster=2025;mob.level=25;mob.name="Quái";mob.ordinary=true;mob.max_hp=1675;mob.areas={{{1500,1000},100,20}};
        bottle.id=16001;bottle.genre=18;bottle.stack=20;bottle.energy.gather=10;
    }
    std::vector<c::MonsterSpawn> spawns(int m)const override{return m==mob.monster?std::vector{mob}:std::vector<c::MonsterSpawn>{};}
    std::vector<c::MonsterSpawn> map_spawns(int m)const override{return m==mob.map?std::vector{mob}:std::vector<c::MonsterSpawn>{};}
    const c::ItemDef* item(int id)const override{return id==bottle.id?&bottle:nullptr;}
};

// Chính tuyến thật: đang làm nhiệm vụ 254 (hạ quái 418) ngay ở map 59; bình máu 100 không ai bán.
struct QuestData final : Data {
    c::QuestDef task;c::MonsterSpawn mob;c::ItemDef bottle;
    QuestData(){
        task.id=254;task.min_level=1;task.max_level=150;task.accept_npc=task.finish_npc=11;task.accept_map=task.finish_map=6;
        task.target=c::QuestTarget::kill_monster;task.target_map=59;task.target_id=418;task.target_count=1;task.reward.exp=1000;
        mob.map=59;mob.monster=418;mob.level=25;mob.name="Vô Ưu Tử";mob.ordinary=true;mob.max_hp=1000;mob.areas={{{1300,1000},100,1}};
        bottle.id=100;bottle.genre=17;bottle.buff=100021;bottle.consumed=true;bottle.stack=50;bottle.effects={{"lifepotion_v",100,5000}};
    }
    const c::QuestDef* quest(int id)const override{return id==task.id?&task:nullptr;}
    std::vector<int> main_line()const override{return {task.id};}
    std::vector<c::MonsterSpawn> spawns(int m)const override{return m==mob.monster?std::vector{mob}:std::vector<c::MonsterSpawn>{};}
    std::vector<c::MonsterSpawn> map_spawns(int m)const override{return m==mob.map?std::vector{mob}:std::vector<c::MonsterSpawn>{};}
    const c::ItemDef* item(int id)const override{return id==bottle.id?&bottle:nullptr;}
    std::vector<c::ItemDef> items()const override{return {bottle};}
};

// KiemTheMobile#308: như trên, trùm 418 cấp 45 nên không đáng farm; map 59 còn quái 2025 vừa sức.
struct FarmQuestData final : Data {
    c::QuestDef task;std::vector<c::MonsterSpawn> mobs;
    FarmQuestData(){
        all_gates.push_back({6,1,{3000,1000},100,59,{1000,1000}});
        task.id=254;task.min_level=1;task.max_level=150;task.accept_npc=task.finish_npc=11;task.accept_map=task.finish_map=6;
        task.target=c::QuestTarget::kill_monster;task.target_map=59;task.target_id=418;task.target_count=1;task.reward.exp=1000;
        c::MonsterSpawn x;x.map=59;x.monster=418;x.level=45;x.name="Vô Ưu Tử";x.ordinary=true;x.max_hp=1000;x.areas={{{1300,1000},100,1}};mobs.push_back(x);
        x.monster=2025;x.level=20;x.name="Quái";x.areas={{{2600,1000},100,20}};mobs.push_back(x);
    }
    const c::QuestDef* quest(int id)const override{return id==task.id?&task:nullptr;}
    std::vector<int> main_line()const override{return {task.id};}
    std::vector<c::MonsterSpawn> spawns(int m)const override{std::vector<c::MonsterSpawn> o;for(auto& x:mobs)if(x.monster==m)o.push_back(x);return o;}
    std::vector<c::MonsterSpawn> map_spawns(int m)const override{return m==59?mobs:std::vector<c::MonsterSpawn>{};}
};
// KiemTheMobile#316: 398 đã xong, nhiệm vụ chính kế tiếp (399) đòi cấp 60.
struct LevelData final : Data {
    std::map<int,c::QuestDef> tasks;
    LevelData(){c::QuestDef q;q.id=398;q.min_level=50;q.max_level=150;q.next=399;q.accept_npc=q.finish_npc=11;q.accept_map=q.finish_map=6;
        q.target=c::QuestTarget::talk;tasks[398]=q;q.id=399;q.prev=398;q.next=0;q.min_level=60;tasks[399]=q;}
    const c::QuestDef* quest(int id)const override{const auto it=tasks.find(id);return it==tasks.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return {398,399};}
};
// KiemTheMobile#338: một món thức ăn, một tiệm ở map 6 bán bằng bạc khóa.
struct ShopData final : Data {
    c::ItemDef food;c::ShopOffer offer;
    ShopData(){
        food.id=128;food.genre=17;food.buff=100020;food.consumed=true;food.stack=5;food.price=20;food.effects={{"lifegrow_v",15,1800000}};
        offer.map=6;offer.npc=11;offer.shop=offer.tab=201;offer.offer=821;offer.item=128;offer.price=20;offer.currency="bound_silver";offer.selections={31};
    }
    std::vector<c::ShopOffer> offers(int item)const override{return item==food.id?std::vector{offer}:std::vector<c::ShopOffer>{};}
    const c::ItemDef* item(int id)const override{return id==food.id?&food:nullptr;}
    std::vector<c::ItemDef> items()const override{return {food};}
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
struct Counts { unsigned ticks=0,configs=0,observed=0,interrupted=0; bool maxed=true,wants=false; I short_silver=0; g::OutfitSignals signals; std::shared_ptr<const c::BehaviorConfig> config; };
struct MockOutfitter final : g::Outfitter {
    Counts& n;explicit MockOutfitter(Counts& c):n(c){}
    bool wants_turn(const c::GameIo&)const override{return n.wants;}
    bool maxed(const c::GameIo&)const override{return n.maxed;}
    void set_signals(const g::OutfitSignals& x)override{n.signals=x;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,"outfitter giả"};}
};
struct MockCrafter final : g::Crafter {
    Counts& n;explicit MockCrafter(Counts& c):n(c){}
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    I silver_short()const override{return n.short_silver;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> cfg)override{++n.configs;n.config=std::move(cfg);}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {false,"crafter giả"};}
};
// Hoạt động giả: ready và power_need do test đặt; nhớ PowerState bộ não đưa.
struct Fake { bool ready=true,active=false,busy=false;unsigned ticks=0,powers=0;std::optional<g::TooStrong> need;g::PowerState power;
              std::string memo,recalled;bool readable=true; };
struct MockActivity final : g::Activity {
    Fake& n;std::string id_;MockActivity(Fake& f,std::string id):n(f),id_(std::move(id)){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return n.ready;}
    void set_active(bool a)override{n.active=a;}
    void set_power(const g::PowerState& p)override{n.power=p;++n.powers;}
    std::optional<g::TooStrong> power_need()const override{return n.need;}
    std::string memory()const override{return n.memo;}
    bool recall(const std::string& saved,const c::GameIo&)override{n.recalled=saved;return n.readable;}
    std::optional<g::ActivityFocus> focus()const override{return g::ActivityFocus{254,c::QuestTarget::kill_monster,0,false,77};}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {n.busy,"lý do của "+id_};}
};
static g::TooStrong boss(int count){g::TooStrong x;x.map=59;x.monster=418;x.hp=111150;x.need_ms=370500;x.limit_ms=120000;x.count=count;return x;}
struct Rig {
    Counts outfit,craft;Fake army,pirate,train;
    ktmcore::session::Receiver receiver;s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000;unsigned sent=0;std::vector<int> commands;std::vector<s::Frame> frames;
    std::unique_ptr<c::Brain> brain;
    explicit Rig(const std::string& extra="",bool train_on=true,bool real=false,std::shared_ptr<const c::GameData> given={}){
        g::brain_detail::Children children;
        children.outfitter=[this](std::shared_ptr<const c::GameData>,g::Mover&,g::Buyer&,g::ClickClock*)
            ->std::unique_ptr<g::Outfitter>{return std::make_unique<MockOutfitter>(outfit);};
        children.crafter=[this](std::shared_ptr<const c::GameData>,g::Buyer&,g::ClickClock*)
            ->std::unique_ptr<g::Crafter>{return std::make_unique<MockCrafter>(craft);};
        children.army=[this](std::shared_ptr<const c::GameData>,g::quest::Ports)
            ->std::unique_ptr<g::Activity>{return std::make_unique<MockActivity>(army,"army");};
        children.pirate=[this](std::shared_ptr<const c::GameData>,g::quest::Ports)
            ->std::unique_ptr<g::Activity>{return std::make_unique<MockActivity>(pirate,"pirate");};
        children.train=[this](std::shared_ptr<const c::GameData>,g::activities::TrainPorts ports)
            ->std::unique_ptr<g::Activity>{check(ports.crafter,"train nhận Crafter chung");return std::make_unique<MockActivity>(train,"train");};
        children.train_on=train_on;
        if(real){   // train và Crafter thật
            children.train={};
            children.crafter=[](std::shared_ptr<const c::GameData> d,g::Buyer& b,g::ClickClock* k){return g::economy::make_crafter(std::move(d),{b,k});};
        }
        brain=g::brain_detail::make_brain({},given?given:real?std::make_shared<FarmData>():std::make_shared<Data>(),children);
        schema=*s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},{"sprite_stop_move","int int int long int int",{}},{"cs_spr_use_goods","int *int",{}}});
        s::List skills{s::Value{s::Object{{2,{I(1)}},{3,{I(1)}}}}};   // chưa có danh sách kỹ năng thì Hunter chưa biết bot mạnh cỡ nào
        receiver.world.bind({{1,{I(17)}},{4,{I(3)}},{5,{I(25)}},{12,{I(6)}},{13,{I(1000)}},{14,{I(1000)}},{16,{I(100)}},
            {17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{50,{I(10)}},{51,{I(1)}},{28,{std::move(skills)}}});
        // Tắt chính tuyến: việc chỉ còn hai hoạt động giả. Tắt thức ăn, bình để không thiếu gì.
        brain->set_behavior_config(behavior(R"({"activity_main_quest":false,"activity_army":true,"activity_pirate":true,"activity_order":["army","pirate"],
            "food_buy":false,"potion":false,"activity_check_ms":1000)"+extra+"}"));
    }
    void at(I map,I x,I y){auto& role=receiver.world.character.role;role.set(12,map);role.set(13,x);role.set(14,y);}
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[](const c::ProtocolRequest&,const std::string&){return true;};
        const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
        const c::Send send=[this](int command,std::span<const std::uint8_t> body){
            ++sent;commands.push_back(command);frames.push_back({command,s::Bytes(body.begin(),body.end())});return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(){now+=600;return with([&](c::GameIo& io){return brain->tick(io);});}
};
struct Log { std::ostringstream text;std::streambuf* old;Log():old(std::cout.rdbuf(text.rdbuf())){}~Log(){std::cout.rdbuf(old);}
    int count(const std::string& what)const{int n=0;const auto all=text.str();for(auto i=all.find(what);i!=all.npos;i=all.find(what,i+1))++n;return n;} };
int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: too_strong_test <repo>/config\n";return 2;}
    g_config=argv[1];
    {   // Nối tín hiệu: hoạt động nào cũng nhận PowerState trước khi được hỏi ready; Outfitter biết số lần và đang có việc phải dừng.
        Rig r;(void)r.tick();
        check(r.army.powers==1&&r.pirate.powers==1&&r.brain->activity()=="army","mỗi nhịp đưa tình trạng sức mạnh cho mọi hoạt động");
        check(r.outfit.signals.power_need==0&&!r.outfit.signals.power_wanted&&!r.army.power.maxed,"chưa có con nào quá sức: không báo Outfitter");
        check(r.army.power.mark.level==25,"dấu sức mạnh lấy từ Hunter");
        r.army.need=boss(3);r.army.ready=false;r.outfit.maxed=false;(void)r.tick();
        check(r.outfit.signals.power_need==3&&r.outfit.signals.power_wanted&&!r.army.power.maxed,"có con quá sức: báo Outfitter, chưa nâng hết");
        check(r.brain->activity()=="pirate","chuyển sang việc khác ngay, không chờ activity_check_ms");
        check(r.army.power.can_measure&&!r.pirate.power.can_measure,"việc khác đang làm được thì nó đo lại tốc độ cho con đang để lại");
        r.outfit.maxed=true;(void)r.tick();
        check(r.army.power.maxed,"Outfitter hết việc: đã nâng hết cỡ");
        r.army.need.reset();r.army.ready=true;(void)r.tick();
        check(r.outfit.signals.power_need==3&&!r.outfit.signals.power_wanted,"số lần không giảm trong phiên, thôi cần nâng");
        check(r.brain->activity()=="army","được đánh lại thì quay về ngay");
    }
    {   // Hết việc: chưa nâng hết thì chờ; nâng hết thì về thành một lần rồi đứng yên; có việc trở lại thì làm ngay.
        Rig r;Log log;
        r.army.need=boss(1);r.army.ready=r.pirate.ready=false;r.outfit.maxed=false;
        for(int i=0;i<5;++i)(void)r.tick();
        check(r.sent==0&&log.count("reason=too-strong")==0,"còn đang nâng: chưa đi đâu");
        r.outfit.maxed=true;for(int i=0;i<3;++i)(void)r.tick();
        check(r.sent>0&&r.brain->activity().empty(),"nâng hết cỡ, hết việc: đi về chỗ NPC gần nhất, đã gửi "+std::to_string(r.sent)+"\n"+log.text.str());
        check(r.brain->status().reason=="lý do của army","lý do là của hoạt động đang phải dừng");
        for(int i=0;i<15;++i)(void)r.tick();
        check(r.receiver.world.character.role.number(13)==1500,"tới cạnh NPC");
        const auto moved=r.sent;for(int i=0;i<30;++i)(void)r.tick();
        check(r.sent==moved,"tới nơi thì đứng yên, không gửi gì thêm");
        check(log.count("activity=none reason=too-strong task=254 monster=418 map=59\n")==1,"ghi log một lần");
        check(r.brain->status().reason.find("FAIL")==std::string::npos,"bộ não không dừng, bot vẫn trong game");
        const auto before=r.pirate.ticks;r.pirate.ready=true;for(int i=0;i<4;++i)(void)r.tick();
        check(r.brain->activity()=="pirate"&&r.pirate.ticks>before,"có việc trở lại thì làm ngay");
        r.pirate.ready=false;r.at(6,2500,2500);for(int i=0;i<6;++i)(void)r.tick();
        check(log.count("reason=too-strong")==2&&r.sent>moved,"hết việc lần nữa: về lại một lần nữa");
    }
    {   // Đang trên đường về mà có việc: thôi đi, làm việc đó. Người chết thì để Sống sót lo.
        Rig r;Log log;r.army.need=boss(1);r.army.ready=r.pirate.ready=false;for(int i=0;i<3;++i)(void)r.tick();
        r.pirate.ready=true;r.now+=1000;for(int i=0;i<60&&!r.pirate.ticks;++i)(void)r.tick();
        check(r.pirate.ticks>0,"có việc giữa đường: thôi về thành");
        Rig dead;dead.army.need=boss(1);dead.army.ready=dead.pirate.ready=false;dead.receiver.world.character.role.set(16,0);
        for(int i=0;i<3;++i)(void)dead.tick();
        check(log.count("reason=too-strong")==1,"đang chết: không về thành");
    }
    {   // Không có con nào quá sức mà hết việc: như trước, không tự về thành.
        Rig r;Log log;r.army.ready=r.pirate.ready=false;for(int i=0;i<10;++i)(void)r.tick();
        check(r.sent==0&&log.count("reason=too-strong")==0,"hết việc vì lý do khác: hành vi cũ");
    }
    const std::string on=R"(,"activity_train":true)";
    {   // Farm (KiemTheMobile#331): luôn cuối, chỉ khi không hoạt động nào khác sẵn sàng.
        Rig r(on);(void)r.tick();
        check(r.brain->activity()=="army"&&!r.train.active&&r.train.ticks==0,"có việc khác: không farm");
        check(r.army.power.can_measure&&r.train.powers==1,"train cũng nhận tình trạng sức mạnh, và là việc đo lại được tốc độ");
        Log log;r.army.ready=r.pirate.ready=false;for(int i=0;i<3;++i)(void)r.tick();
        check(r.brain->activity()=="train"&&r.train.active&&r.train.ticks>0&&log.count("activity=train\n")==1,"hết việc: đi farm\n"+log.text.str());
        check(r.brain->status().reason=="lý do của train","câu trạng thái là của train");
        r.craft.short_silver=1234;(void)r.tick();check(r.outfit.signals.craft_silver==1234&&r.outfit.signals.hunt_task==254,"Outfitter biết Crafter thiếu bạc");
        // Nhường: train đánh nốt con đang đánh; Outfitter và Sống sót vẫn chen được; hoạt động mới chỉ bắt đầu khi train xong.
        r.train.busy=true;r.pirate.ready=true;const auto before=r.pirate.ticks;for(int i=0;i<3;++i)(void)r.tick();
        const auto finishing=r.train.ticks;(void)r.tick();
        check(!r.train.active&&r.train.ticks==finishing+1&&r.pirate.ticks==before,"có việc khác: báo train thôi, để nó đánh nốt");
        r.outfit.wants=true;(void)r.tick();check(r.outfit.ticks==1&&r.train.ticks==finishing+1,"train đánh nốt không chặn lượt đồ đạc");r.outfit.wants=false;
        r.train.busy=false;(void)r.tick();check(r.brain->activity()=="pirate"&&r.pirate.ticks==before+1,"xong thì việc mới chạy");
        const auto idle=r.train.ticks;for(int i=0;i<5;++i)(void)r.tick();check(r.train.ticks==idle,"đang làm việc khác thì train đứng yên");
    }
    {   // Có trùm để lại mà farm được: không về thành, nói rõ đang chờ đủ sức.
        Rig r(on);Log log;r.army.need=boss(1);r.army.ready=r.pirate.ready=false;for(int i=0;i<6;++i)(void)r.tick();
        check(r.brain->activity()=="train"&&r.sent==0&&log.count("reason=too-strong")==0,"farm thay vì đứng chờ ở thành");
        check(r.brain->status().reason=="lý do của train, chờ đủ sức đánh quái 418","câu trạng thái: "+r.brain->status().reason);
        r.train.ready=false;for(int i=0;i<6;++i)(void)r.tick();
        check(r.brain->activity().empty()&&log.count("reason=too-strong")==1,"hết bãi để farm: về thành như luật cũ");
    }
    {   // Bộ não, train và Crafter thật: hết việc thì uống hết bình trong túi, rồi mới ra bãi.
        Rig r(on+R"(,"army_craft":true,"craft_allow_cost":true)",true,true);Log log;r.army.ready=r.pirate.ready=false;
        auto& world=r.receiver.world;int bottles=2;I points=0;
        const auto bag=[&]{
            std::vector<s::Object> rows;
            if(bottles)rows.push_back({{1,{I(1001)}},{2,{I(16001)}},{3,{I(-1)}},{4,{I(0)}},{6,{std::string("1900-01-01 12:00:00")}},{7,{I(0)}},{9,{I(bottles)}},{10,{I(1)}},{11,{I(1001)}}});
            check(world.goods.storage.replace(0,std::move(rows)),"túi giả");world.character.role.set(22,points);
            r.with([&](c::GameIo& io){r.brain->observe({130,{}},{},io);return 0;});
        };
        bag();std::size_t seen=0,moved=0;
        for(int i=0;i<200&&log.count("main-hunt=")+log.count("main-step=QUEUED")==0&&!moved;++i){
            (void)r.tick();
            for(;seen<r.commands.size();++seen){
                if(r.commands[seen]==160){check(bottles>0,"không dùng món đã hết");--bottles;points+=10;bag();}
                else if(!moved){moved=seen+1;check(bottles==0,"chưa uống xong thì chưa đi, gói "+std::to_string(r.commands[seen])+"\n"+log.text.str());}
            }
        }
        check(log.count("craft=DRINK item=16001")==2&&bottles==0&&points==20,"train gọi spare_work, Crafter uống cả hai bình\n"+log.text.str());
        check(moved>0&&r.brain->activity()=="train"&&log.count("train=SPOT map=59 monster=2025 level=25 area=0 mode=normal")==1,"uống xong thì đi ra bãi\n"+log.text.str());
        Rig off(R"(,"army_craft":true,"craft_allow_cost":true)",true,true);off.army.ready=off.pirate.ready=false;
        for(int i=0;i<30;++i)(void)off.tick();check(off.commands.empty(),"tắt activity_train thì đứng yên như cũ");
    }
    {   // Tắt (mặc định), hoặc contract chưa bật: y như trước khi có farm.
        const auto play=[](Rig& r){
            Log log;std::string ran;
            for(int i=0;i<40;++i){
                r.army.ready=i<6;r.pirate.ready=i>=20&&i<26;if(i==8)r.army.need=boss(1);
                (void)r.tick();ran+=r.brain->activity()+"/"+std::to_string(r.sent)+"/"+std::to_string(r.army.power.can_measure)+";";
            }
            check(r.train.ticks==0&&!r.train.active&&log.count("train")==0,"không tick, không log train");
            return ran+log.text.str();
        };
        Rig off,unready("",true),unlisted(on,false);unready.train.ready=false;
        const auto plain=play(off);check(plain==play(unready)&&plain==play(unlisted),"tắt activity_train thì mọi bước như cũ");
        check(plain.find("reason=too-strong")!=std::string::npos,"ca này có cả lúc về thành đứng chờ");
    }
    {   // Chỗ đứng: NPC ở map thôn, thành, phái; gần nhất trước. Ở bãi quái thì theo đường đi thật về map gần nhất.
        const Data data;const auto cfg=behavior();
        auto spots=g::brain_detail::town_spots(data,*cfg,6,{1200,1000},25);
        check(spots.size()==2&&spots[0].at.x==1500&&spots[1].at.x==3000,"cùng map: NPC gần nhất trước");
        spots=g::brain_detail::town_spots(data,*cfg,59,{1200,1200},25);
        check(spots.size()==2&&spots[0].map==6&&spots[0].at.x==1500,"ở bãi quái: về thôn, không chọn NPC đứng ở bãi quái");
        check(g::brain_detail::town_spots(data,*behavior(R"({"sit_map_types":["city"]})"),59,{1200,1200},25).empty(),"không có map hợp loại: không đi");
    }
    {   // Bot chết là thua một lần (KiemTheMobile#308), chính tuyến, Hunter, Sống sót thật: chết lúc hết bình, có bình lại thì đánh lại một lần, chết
        // nữa thì sang việc khác tới khi lên cấp.
        Rig r("",true,false,std::make_shared<QuestData>());Log log;
        r.brain->set_behavior_config(behavior(R"({"activity_pirate":true,"activity_order":["main_quest","pirate"],"food_buy":false,"potion_mp_percent":0,"activity_check_ms":1000})"));
        auto& role=r.receiver.world.character.role;r.at(59,1000,1000);
        role.fields.emplace_back(26,s::Value{s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(254)}},{3,{I(0)}}}}}});
        const auto bottles=[&](int n){
            std::vector<s::Object> rows;
            if(n)rows.push_back({{1,{I(1001)}},{2,{I(100)}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},{9,{I(n)}},{10,{I(1)}},{11,{I(0)}}});
            check(r.receiver.world.goods.storage.replace(0,std::move(rows)),"túi giả");};
        const auto see=[&]{r.with([&](c::GameIo& io){r.brain->observe({166,{}},{},io);return 0;});};
        const auto die=[&]{role.set(16,I(0));see();for(int i=0;i<3;++i)(void)r.tick();role.set(16,I(100));see();};
        const auto beat=[&](int n){for(int i=0;i<n;++i)(void)r.tick();};
        const auto say=[&](const char* what){return std::string(what)+" | "+r.brain->activity()+" | "+r.brain->status().reason+"\n"+log.text.str();};
        bottles(0);see();beat(4);const auto main=r.brain->activity();
        check(!main.empty()&&main!="pirate"&&log.count("main-power=")==0,say("đang làm chính tuyến"));
        die();check(log.count("main-power=REFUSE")==1&&log.count("why=defeat")>=1,say("chết là thua"));
        beat(4);check(r.brain->activity()=="pirate"&&log.count("main-power=RETRY")==0,say("chưa mua được bình: làm việc khác"));
        const auto other=r.pirate.ticks;beat(50);check(r.pirate.ticks>=other+50&&log.count("main-power=RETRY")==0,say("không đứng im, không đánh lại y như cũ"));
        bottles(5);beat(4);
        check(r.brain->activity()==main&&log.count("by=refilled")==1,say("đủ bình: đánh lại"));
        bottles(0);beat(1);die();bottles(5);beat(100);
        check(r.brain->activity()=="pirate"&&log.count("main-power=REFUSE")==2&&log.count("main-power=RETRY")==1,say("chết nữa: để lại, dù lần này cũng hết bình"));
        role.set(5,I(26));r.pirate.ready=false;beat(4);check(r.brain->activity()==main&&log.count("main-power=RETRY")==2,say("lên cấp, không còn việc khác để đo sức: quay lại"));
    }
    {   // KiemTheMobile#308: để lại trùm, không còn gì nâng, không còn việc khác: train thật ra bãi quái vừa sức, lên cấp thì quay lại đánh trùm.
        Rig r("",true,true,std::make_shared<FarmQuestData>());Log log;auto& world=r.receiver.world;auto& role=world.character.role;r.receiver.context.active=true;
        r.schema=*s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},{"sprite_stop_move","int int int long int int",{}},{"cs_spr_use_goods","int *int",{}},
            {"c2_g_use_skill","int int int int int",{}},{"g2_c_use_skill_result","int int int",{}},{"skill_result","int int int int int",{}}});
        r.brain->set_behavior_config(behavior(R"({"activity_train":true,"army_craft":false,"food_buy":false,"potion":false,"loot":false})"));
        r.at(59,1000,1000);
        role.fields.emplace_back(26,s::Value{s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(254)}},{3,{I(0)}}}}}});
        const auto message=[&](int command,const char* layout,s::Object fields){
            auto body=s::encode_message(r.schema,layout,fields);check(bool(body),layout);const s::Frame frame{command,*body};
            const auto ev=world.receive(frame,r.schema,true,I(r.now));r.with([&](c::GameIo& io){r.brain->observe(frame,ev,io);return 0;});};
        std::map<int,int> hits,kills;std::size_t seen=0;I next=100;bool boss_here=true;
        const auto mob=[&](I id,int code,int x,int y,I hp){world.population.monsters[id]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{id}},{6,{I(x)}},{7,{I(y)}},{9,{hp}},{11,{I(code)}},{12,{I(2)}}});};
        const auto beat=[&](int n){for(int i=0;i<n;++i){
            auto& all=world.population.monsters;const auto x=role.number(13);const bool field=role.number(12)==59;
            // Server chỉ gửi quái trong tầm nhìn: trùm ở 1300, quái thường ở 2600.
            if(!field||std::abs(x-1300)>780)all.erase(7);else if(boss_here&&!all.contains(7))mob(7,418,1300,1000,1000);
            const bool farm=std::any_of(all.begin(),all.end(),[](const auto& e){return e.second->number(11)==2025;});
            if(!field||std::abs(x-2600)>780)std::erase_if(all,[](const auto& e){return e.second->number(11)==2025;});
            else if(!farm){++next;mob(next,2025,2600,1000,1000);}
            (void)r.tick();
            for(;seen<r.frames.size();++seen){
                if(r.frames[seen].command!=45009)continue;
                const auto row=s::decode_message(r.schema,"c2_g_use_skill",r.frames[seen].body,{1});check(bool(row),"gói đánh");
                const I target=ktmcore::state::Entity(*row).number(3);const auto it=all.find(target);if(it==all.end())continue;
                const int code=int(it->second->number(11));++hits[code];
                const I hp=it->second->number(9)-200;it->second->set(9,hp);
                message(45009,"g2_c_use_skill_result",{{1,{I(19)}}});
                message(45014,"skill_result",{{1,{I(17)}},{2,{target}},{3,{I(4)}},{4,{I(200)}},{5,{hp}}});
                if(hp<=0){++kills[code];all.erase(target);if(code==418)boss_here=false;}
            }
        }};
        const auto say=[&](const std::string& what){return what+" | "+r.brain->activity()+" | "+r.brain->status().reason+" | trùm "+std::to_string(hits[418])+" quái "+std::to_string(hits[2025])+"\n"+log.text.str();};
        const auto see=[&]{r.with([&](c::GameIo& io){r.brain->observe({166,{}},{},io);return 0;});};
        see();for(int i=0;i<60&&hits[418]<2;++i)beat(1);
        check(hits[418]>=2&&r.brain->activity()=="main_quest",say("đang đánh trùm"));
        role.set(16,I(0));see();beat(3);role.set(16,I(100));see();if(const auto it=world.population.monsters.find(7);it!=world.population.monsters.end())it->second->set(9,I(1000));
        const auto fought=hits[418];
        for(int i=0;i<600&&kills[2025]<5;++i)beat(1);
        check(log.count("main-power=SHELVE")==1&&r.brain->activity()=="train"&&log.count("train=SPOT map=59 monster=2025")==1,say("để lại trùm, đi farm quái vừa sức"));
        check(kills[2025]>=5&&hits[418]==fought&&log.count("main-power=RETRY")==0,say("đang farm, chưa mạnh lên: không đánh lại trùm"));
        check(r.brain->status().reason.find("chờ đủ sức đánh")!=std::string::npos,say("nói rõ đang chờ đủ sức"));
        role.set(5,I(26));for(int i=0;i<600&&!kills[418];++i)beat(1);
        check(log.count("main-power=RETRY")==1&&log.count("changed=level:25>26")>=1,say("lên cấp thì được đánh lại"));
        check(r.brain->activity()=="main_quest"&&kills[418]==1,say("tự quay lại nhiệm vụ và hạ trùm"));
    }
    {   // KiemTheMobile#316: cấp 55, nhiệm vụ kế tiếp đòi cấp 60. Thứ tự mặc định: chính tuyến, Nghĩa Quân, Hải Tặc; farm sau cùng. Đủ cấp thì tự về chính tuyến.
        Rig r("",true,false,std::make_shared<LevelData>());Log log;auto& role=r.receiver.world.character.role;role.set(5,I(55));
        role.fields.emplace_back(61,s::Value{s::List{s::Value{s::Object{{1,{I(0)}},{2,{I(398)}}}}}});
        r.brain->set_behavior_config(behavior(R"({"activity_army":true,"activity_pirate":true,"activity_train":true,"food_buy":false,"potion":false})"));
        const auto beat=[&](int n){for(int i=0;i<n;++i)(void)r.tick();};
        const auto say=[&](const std::string& what){return what+" | "+r.brain->activity()+" | "+r.brain->status().reason+"\n"+log.text.str();};
        beat(20);check(r.brain->activity()=="army"&&r.army.ticks>=15&&r.pirate.ticks==0&&r.train.ticks==0,say("chưa đủ cấp: làm Nghĩa Quân"));
        r.army.ready=false;beat(20);check(r.brain->activity()=="pirate"&&r.train.ticks==0,say("hết Nghĩa Quân: Hải Tặc"));
        r.pirate.ready=false;beat(20);check(r.brain->activity()=="train"&&r.train.ticks>=15,say("hết cả: farm"));
        r.train.ready=false;beat(20);check(r.brain->activity().empty()&&r.brain->status().reason=="next task conditions not met",say("không còn việc nào: vẫn nói vì sao chờ"));
        r.army.ready=r.pirate.ready=r.train.ready=true;beat(5);check(r.brain->activity()=="army",say("có việc lại thì làm"));
        const auto before=log.count("activity=");role.set(5,I(60));beat(3);
        check(r.brain->activity()=="main_quest"&&!r.army.active,say("đủ cấp: tự quay lại chính tuyến"));
        const auto army=r.army.ticks,sent=r.sent;beat(10);
        check(r.brain->activity()=="main_quest"&&log.count("activity=")==before+1&&r.army.ticks==army&&r.sent>=sent&&r.sent>0,say("ở lại chính tuyến, không đổi qua đổi lại"));
    }
    {   // KiemTheMobile#338: đang săn, hết thức ăn. Không tiền thì không đi mua, việc đang làm vẫn chạy; có tiền thì đi mua.
        Rig r("",true,false,std::make_shared<ShopData>());Log log;auto& role=r.receiver.world.character.role;role.set(41,I(0));role.set(7,I(0));
        r.brain->set_behavior_config(behavior(R"({"activity_army":true,"potion":false})"));
        const auto beat=[&](int n){for(int i=0;i<n;++i)(void)r.tick();};
        beat(200);
        check(r.army.ticks>=190&&r.sent==0&&log.count("main-supply=QUEUED")==0,"2 phút không tiền: Nghĩa Quân vẫn chạy "+std::to_string(r.army.ticks)+"/200 nhịp\n"+log.text.str());
        role.set(41,I(1000));for(int i=0;i<200&&!log.count("main-supply=QUEUED");++i)beat(1);
        check(log.count("main-supply=QUEUED task=254 item=128 npc=11")==1,"có tiền: đi mua thức ăn\n"+log.text.str());
        // Tới tiệm thì hết sạch tiền: Buyer bỏ lần mua sau reply_ms, việc kia được làm tiếp.
        r.schema=*s::build_schema({{"sprite_move_data","int int int int int text",{{6,{std::string{""}}}}},{"sprite_stop_move","int int int long int int",{}},{"cs_spr_use_goods","int *int",{}},
            {"gift","int int int",{}},{"c2_g_lua_npcdialog","int int int gift %text",{}}});
        r.receiver.context.active=true;auto& world=r.receiver.world;world.population.residents[901]=std::make_shared<ktmcore::state::Entity>(s::Object{{1,{I(901)}},{2,{I(11)}},{5,{I(1500)}},{6,{I(1000)}}});
        std::size_t seen=r.commands.size();const auto had=r.army.ticks;
        const auto see=[&](int command,const ktmcore::session::WorldEvent& ev){r.with([&](c::GameIo& io){r.brain->observe({command,{}},ev,io);return 0;});};
        for(int i=0;i<200;++i){
            beat(1);
            for(;seen<r.commands.size();++seen){
                if(r.commands[seen]==50004){
                    world.dialog.open({{5,901,{}},{{-31},{}},{},false,{}});
                    ktmcore::session::WorldEvent ev;ev.dialog_row=s::Object{{1,{I(5)}},{2,{I(901)}},{4,s::Value{s::Object{{-31,s::Value{std::string("Cửa hàng")}}}}}};see(50005,ev);
                }else if(r.commands[seen]==50006){
                    role.set(41,I(0));
                    world.shop.open({{2,{I(201)}},{3,s::Value{s::List{s::Value{s::Object{{1,{I(821)}},{2,{I(128)}}}}}}},{4,{I(0)}},{5,{I(0)}}});see(50032,{});
                }
            }
        }
        check(log.count("main-supply=GIVE-UP item=128 reason=insufficient money")==1&&!std::count(r.commands.begin(),r.commands.end(),128),"tới tiệm hết tiền: bỏ lần mua, ghi lý do, không gửi lệnh mua\n"+log.text.str());
        check(r.army.ticks>=had+100,"mua hụt: quay lại việc đang làm, "+std::to_string(r.army.ticks-had)+"/200 nhịp\n"+log.text.str());
    }
    {   // Trí nhớ qua lần khởi động lại (KiemTheMobile#363): mỗi hoạt động một phần; phần hỏng không kéo theo phần khác.
        using Parts=std::map<std::string,std::string>;
        Rig r;Log log;check(r.brain->memory().empty(),"không có gì để nhớ");
        r.army.memo="1 a";r.pirate.memo="1 b";check(r.brain->memory()==Parts{{"army","1 a"},{"pirate","1 b"}},"mỗi hoạt động một phần theo id");
        const auto recall=[&](const Parts& saved){r.with([&](c::GameIo& io){r.brain->recall(saved,io);return 0;});};
        r.army.readable=false;recall({{"army","hỏng"},{"pirate","1 b"},{"đã bỏ","1 c"}});
        check(r.army.recalled=="hỏng"&&r.pirate.recalled=="1 b","đưa đúng phần cho đúng hoạt động, phần lạ thì bỏ qua");
        check(log.count("brain-memory=IGNORED part=army")==1&&log.count("brain-memory=RECALLED part=pirate")==1,"ghi log từng phần\n"+log.text.str());
        r.army.readable=true;(void)r.tick();
        // Người lái: việc người làm không thành trí nhớ của bot. Trả lại thì bộ não nhận đúng bản lúc giao.
        r.brain->yield_control(true);r.pirate.memo="1 người";
        check(r.brain->memory()==Parts{{"army","1 a"},{"pirate","1 b"}},"đang giao cho người: giữ bản lúc giao");
        r.army.recalled.clear();r.pirate.recalled.clear();
        r.brain->yield_control(false);r.with([&](c::GameIo& io){r.brain->control_returned(io);return 0;});
        check(r.army.recalled=="1 a"&&r.pirate.recalled=="1 b","nhận lại bản lúc giao");
        check(r.brain->memory()==Parts{{"army","1 a"},{"pirate","1 b"}},"chưa chơi nhịp nào: worker ghi lúc này vẫn là bản lúc giao");
        (void)r.tick();check(r.brain->memory()==Parts{{"army","1 a"},{"pirate","1 người"}},"chơi tiếp thì nhớ như thường");
        // Xin rồi thôi: không mất gì.
        r.brain->yield_control(true);r.pirate.memo="1 d";r.brain->yield_control(false);(void)r.tick();
        check(r.brain->memory().at("pirate")=="1 d","thôi nhường: nhớ như thường");
        // Người xin lái trước lúc worker đọc xong trí nhớ (kho bận): không được coi là chưa nhớ gì, nếu không worker xóa bản đã lưu.
        Rig e;e.brain->yield_control(true);const Parts saved{{"pirate","1 cũ"}};
        e.with([&](c::GameIo& io){e.brain->recall(saved,io);return 0;});check(e.brain->memory()==saved,"đang nhường: giữ bản vừa đọc");
        e.pirate.recalled.clear();e.brain->yield_control(false);e.with([&](c::GameIo& io){e.brain->control_returned(io);return 0;});
        check(e.pirate.recalled=="1 cũ","trả lại: nhận đúng bản vừa đọc");
        // Con quái nhớ từ lần chạy trước có count 0: vẫn là đang phải dừng.
        r.army.need=boss(0);r.army.ready=false;(void)r.tick();(void)r.tick();
        check(r.outfit.signals.power_wanted&&r.army.power.maxed,"count 0 vẫn là đang phải dừng");
        r.army.need=boss(1);(void)r.tick();check(r.outfit.signals.power_need==1,"thua mới trong phiên này: số lần tăng");
    }
    std::cout<<"gameplay-too-strong=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-too-strong=FAIL "<<e.what()<<"\n";return 1;}}
