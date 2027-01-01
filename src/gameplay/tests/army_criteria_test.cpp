// Tiêu chí xong của contract B5 cho bộ não (AGENTS.md mục "Contract B5"): dựng Nghĩa Quân qua
// brain_detail::Children::army, chọn giữa chính tuyến và Nghĩa Quân theo activity_order, activity_<id> và ready(), bật tắt
// bằng set_active, chuyển config, gói server, mất kết nối. Tắt mặc định sau cờ KTMBOT_B5_CRITERIA; PR cài đặt bộ não bỏ
// điều kiện. Nghĩa Quân, Outfitter, Crafter là bản giả. Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include "../quest/contract/quest.hpp"
#include <ktmcore/session/batch.hpp>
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

struct Data final : c::GameData {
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
struct Counts { unsigned ticks=0,observed=0,configs=0,interrupted=0; bool wants=false;
                 std::shared_ptr<const c::BehaviorConfig> config; };
struct MockOutfitter final : g::Outfitter {
    Counts& n;explicit MockOutfitter(Counts& c):n(c){}
    bool wants_turn(const c::GameIo&)const override{return n.wants;}
    void set_signals(const g::OutfitSignals&)override{}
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
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> cfg)override{++n.configs;n.config=std::move(cfg);}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {false,"crafter giả"};}
};
struct ArmyCounts { unsigned ticks=0,observed=0,configs=0,interrupted=0,on=0,off=0; bool ready=true,busy=false,active=false; };
struct MockArmy final : g::Activity {
    ArmyCounts& n;std::string id_="army";explicit MockArmy(ArmyCounts& c):n(c){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return n.ready;}
    void set_active(bool a)override{n.active=a;++(a?n.on:n.off);}
    std::optional<g::ActivityFocus> focus()const override{return g::ActivityFocus{7000,c::QuestTarget::kill_monster,0,false,77};}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{++n.configs;}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {n.busy,"nghĩa quân giả"};}
};
struct Rig {
    Counts outfit,craft;ArmyCounts army;bool army_ports=false;
    ktmcore::session::Receiver receiver;s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000;
    std::unique_ptr<c::Brain> brain;
    Rig(){
        g::BrainConfig config;
        g::brain_detail::Children children;
        children.outfitter=[this](std::shared_ptr<const c::GameData>,g::Mover&,g::Buyer&,g::ClickClock*)
            ->std::unique_ptr<g::Outfitter>{return std::make_unique<MockOutfitter>(outfit);};
        children.crafter=[this](std::shared_ptr<const c::GameData>,g::Buyer&,g::ClickClock*)
            ->std::unique_ptr<g::Crafter>{return std::make_unique<MockCrafter>(craft);};
        children.army=[this](std::shared_ptr<const c::GameData> d,g::quest::Ports p)->std::unique_ptr<g::Activity>{
            army_ports=bool(d)&&p.crafter!=nullptr;return std::make_unique<MockArmy>(army);};
        brain=g::brain_detail::make_brain(config,std::make_shared<Data>(),children);
        receiver.world.bind({{1,{I(17)}},{4,{I(3)}},{5,{I(25)}},{12,{I(6)}},{13,{I(100)}},{14,{I(100)}},{16,{I(100)}},
            {17,{I(100)}},{18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{51,{I(1)}}});
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[](const c::ProtocolRequest&,const std::string&){return true;};
        const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
        const c::Send send=[](int,std::span<const std::uint8_t>){return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(){now+=600;return with([&](c::GameIo& io){return brain->tick(io);});}
};
int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: army_criteria_test <repo>/config\n";return 2;}
    g_config=argv[1];
    {   // Danh sách hoạt động: activity_army bật thì có army; thứ tự theo activity_order.
        check(g::brain_detail::ranked_activities(*behavior(R"({"activity_army": true})"))==std::vector<std::string>({"main_quest","army"}),
              "mặc định chính tuyến trước Nghĩa Quân");
        check(g::brain_detail::ranked_activities(*behavior(R"({"activity_army": true, "activity_order": ["army", "main_quest"]})"))==
              std::vector<std::string>({"army","main_quest"}),"army đứng đầu activity_order");
        check(g::brain_detail::ranked_activities(*behavior())==std::vector<std::string>{"main_quest"},"mặc định Nghĩa Quân tắt");
    }
    {   // Dựng Nghĩa Quân với GameData và Ports có Crafter; nhận config, gói server, mất kết nối như mọi con.
        Rig r;
        check(r.army_ports&&r.brain->status().reason.find("FAIL")==std::string::npos,"dựng Nghĩa Quân qua Children::army");
        r.brain->set_behavior_config(behavior(R"({"activity_army": true, "activity_order": ["army", "main_quest"], "activity_check_ms": 1000})"));
        check(r.army.configs==1,"Nghĩa Quân nhận config hành vi");
        (void)r.tick();
        check(r.brain->activity()=="army"&&r.army.active&&r.army.ticks>=1,"army đứng đầu và sẵn sàng: chọn, bật, tick");
        r.with([&](c::GameIo& io){r.brain->observe({139,{}},{},io);return 0;});
        check(r.army.observed==1,"Nghĩa Quân nhận gói server");
        r.brain->interrupted([](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;});
        check(r.army.interrupted==1,"mất kết nối thì báo Nghĩa Quân");
    }
    {   // Không sẵn sàng thì chọn chính tuyến; đang bận thì giữ Nghĩa Quân.
        Rig r;r.army.ready=false;
        r.brain->set_behavior_config(behavior(R"({"activity_army": true, "activity_order": ["army", "main_quest"], "activity_check_ms": 1000})"));
        (void)r.tick();
        check(r.brain->activity()=="main_quest"&&!r.army.active,"Nghĩa Quân chưa sẵn sàng: chạy chính tuyến, tắt Nghĩa Quân");
        const auto ticks=r.army.ticks;(void)r.tick();
        check(r.army.ticks==ticks,"Nghĩa Quân không bận và không được chọn thì không tick");
        r.army.ready=true;r.now+=1000;(void)r.tick();
        check(r.brain->activity()=="army"&&r.army.active,"sẵn sàng lại thì chọn Nghĩa Quân");
        r.army.busy=true;r.army.ready=false;r.now+=1000;(void)r.tick();
        check(r.brain->activity()=="army","đang bận thì giữ Nghĩa Quân dù chưa sẵn sàng");
    }
    {   // activity_army tắt: không chọn, không bật Nghĩa Quân.
        Rig r;r.brain->set_behavior_config(behavior());(void)r.tick();
        check(r.brain->activity()=="main_quest"&&!r.army.active&&r.army.ticks==0,"tắt thì không chạy Nghĩa Quân");
    }
    std::cout<<"gameplay-army=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-army=FAIL "<<e.what()<<"\n";return 1;}}
