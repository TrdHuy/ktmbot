// Bộ não (contract config hành vi, config/README.md): không đọc policy.txt hay file ngưỡng; chưa có config hành vi thì
// không ra quyết định; set_behavior_config chuyển cho mọi con; danh sách hoạt động từ activity_order và
// activity_main_quest; nhịp chọn hoạt động từ activity_check_ms. Outfitter, Crafter là bản giả (cài thật ở economy).
// Đối số 1: thư mục config/ của repo (behavior.schema.json, behavior.default.json).
#include "../brain_impl.hpp"
#include "../quest/contract/quest.hpp"
#include <ktmcore/session/batch.hpp>
#include <ktmcore/serialization/layouts.hpp>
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
    // Chính tuyến: 1 (cấp 1) rồi 2 (cấp 60).
    std::map<int,c::QuestDef> quests;
    Data(){for(int id:{1,2}){auto& q=quests[id];q.id=id;q.min_level=id==1?1:60;q.prev=id-1;q.next=id==1?2:0;q.target=c::QuestTarget::talk;}}
    const c::QuestDef* quest(int id)const override{const auto it=quests.find(id);return it==quests.end()?nullptr:&it->second;}
    std::vector<int> main_line()const override{return {1,2};}
    std::vector<c::RevivePoint> revive_points()const override{return {{1,{50,50}}};}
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
                 std::shared_ptr<const c::BehaviorConfig> config; g::ClickClock* clicks=nullptr; int send=0;
                 unsigned signals=0; g::OutfitSignals last{true,1,9,true}; };
struct MockOutfitter final : g::Outfitter {
    Counts& n;explicit MockOutfitter(Counts& c):n(c){}
    bool wants_turn(const c::GameIo&)const override{return n.wants;}
    void set_signals(const g::OutfitSignals& s)override{++n.signals;n.last=s;}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig> cfg)override{++n.configs;n.config=std::move(cfg);}
    c::TickResult tick(c::GameIo& io)override{
        ++n.ticks;
        if(n.send){const std::uint8_t body[1]{};check(io.send(n.send,body),"gửi gói thử");n.send=0;}
        return c::TickResult::working;
    }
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
struct IdleArmy final : g::Activity {
    std::string id_="army";
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return true;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,"nghĩa quân giả"};}
};
// Tranh đoạt lãnh thổ giả: đang ở giữa trận.
struct MockWar final : g::Activity {
    bool& on;unsigned& ticks;std::string id_="guild_war";
    MockWar(bool& o,unsigned& t):on(o),ticks(t){}
    const std::string& id()const override{return id_;}
    bool ready(const c::GameIo&)const override{return on;}
    bool unfinished(const c::GameIo&)const override{return on;}
    void set_active(bool)override{}
    std::optional<g::ActivityFocus> focus()const override{return {};}
    c::TickResult tick(c::GameIo&)override{++ticks;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {on,"lãnh thổ giả"};}
};
struct Rig {
    bool war=false;unsigned war_ticks=0;std::vector<int> sent;
    Counts outfit,craft;
    ktmcore::session::Receiver receiver;s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000;
    std::unique_ptr<c::Brain> brain;
    // idle_army: Nghĩa Quân giả luôn sẵn sàng; first_done: đã xong nhiệm vụ 1.
    explicit Rig(bool idle_army=false,bool first_done=false){
        // Module con chỉ nhận GameData và cổng; mọi khóa hành vi tới qua set_behavior_config.
        g::BrainConfig config;
        g::brain_detail::Children children;
        children.outfitter=[this](std::shared_ptr<const c::GameData> d,g::Mover&,g::Buyer&,g::ClickClock* k)
            ->std::unique_ptr<g::Outfitter>{check(d&&k,"Outfitter nhận GameData và nhịp click chung");outfit.clicks=k;return std::make_unique<MockOutfitter>(outfit);};
        children.crafter=[this](std::shared_ptr<const c::GameData> d,g::Buyer&,g::ClickClock*)
            ->std::unique_ptr<g::Crafter>{check(bool(d),"Crafter nhận GameData");return std::make_unique<MockCrafter>(craft);};
        // B5: Nghĩa Quân thật (quest::make_army); activity_army tắt trong behavior() ở trên.
        children.army=[idle_army](std::shared_ptr<const c::GameData> d,g::quest::Ports p)->std::unique_ptr<g::Activity>{
            if(idle_army)return std::make_unique<IdleArmy>();
            return g::quest::make_army(std::move(d),p);};
        children.guild_war=[this](std::shared_ptr<const c::GameData>,g::activities::GuildWarPorts){return std::make_unique<MockWar>(war,war_ticks);};
        auto data=std::make_shared<Data>();
        auto& field=data->maps[6];field.id=6;field.type="fight";
        schema=*s::build_schema({{"c2_g_client_revive","int",{}}});
        brain=g::brain_detail::make_brain(config,data,children);
        receiver.world.bind({{1,{I(17)}},{5,{I(5)}},{12,{I(6)}},{13,{I(100)}},{14,{I(100)}},{16,{I(100)}},{17,{I(100)}},
            {18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{51,{I(1)}},
            {61,{first_done?s::List{s::Value{s::Object{{1,{I(0)}},{2,{I(1)}}}}}:s::List{}}}});
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{id,&receiver.world,now,false};
        const c::WorkerBudget budget{id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[](const c::ProtocolRequest&,const std::string&){return true;};
        const c::FinishIntent finish=[](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;};
        const c::Send send=[this](int command,std::span<const std::uint8_t>){sent.push_back(command);return true;};
        c::GameIo io{view,budget,receiver,schema,now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(){now+=600;return with([&](c::GameIo& io){return brain->tick(io);});}
};
int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: brain_test <repo>/config\n";return 2;}
    g_config=argv[1];
    {   // Hoạt động đang bật từ config: activity_order + công tắc activity_<id>, chỉ hoạt động code chơi được.
        check(g::brain_detail::ranked_activities(*behavior())==std::vector<std::string>{"main_quest"},"các hoạt động khác tắt: chỉ còn chính tuyến");
        // Mặc định của repo (không lớp ghi đè): mọi hoạt động code chơi được đều bật, đúng thứ tự activity_order.
        c::BehaviorSchema schema;std::string error;
        check(c::parse_behavior_schema(slurp(g_config/"behavior.schema.json"),schema,error),"nạp schema: "+error);
        const c::BehaviorLayer only[]={{"default","behavior.default.json",slurp(g_config/"behavior.default.json")}};
        const auto shipped=c::merge_behavior(schema,only);
        check(shipped.ok()&&g::brain_detail::ranked_activities(*shipped.config)==std::vector<std::string>(
                  {"main_quest","army","pirate","firm","bai_hu_tang","military_camp","xoyo","song_jin","you_long","mi_jing","faction_battle","lantern","emperor_tomb","family_fuben","guild_war"}),
              "mặc định bật mọi hoạt động, chính tuyến đứng đầu");
        check(g::brain_detail::ranked_activities(*behavior(R"({"activity_main_quest": false})")).empty(),
              "activity_main_quest = false thì không có hoạt động");
    }
    {   // Dựng đủ con, không failed; chưa có config thì không ra quyết định.
        Rig r;
        check(r.brain->status().reason.find("FAIL")==std::string::npos,"dựng được bộ não");
        r.outfit.wants=true;
        check(r.tick()==c::TickResult::idle&&r.outfit.ticks==0,"chưa có config hành vi thì không ra quyết định");
        r.outfit.wants=false;
        const auto cfg=behavior();
        r.brain->set_behavior_config(cfg);
        check(r.outfit.configs==1&&r.craft.configs==1&&r.outfit.config==cfg&&r.craft.config==cfg,
              "set_behavior_config chuyển đúng bản cho Outfitter và Crafter");
        check(r.tick()!=c::TickResult::failed,"có config thì không failed");
        check(r.outfit.ticks==0,"Outfitter không xin lượt thì không được tick");
        // Contract trang-bi-theo-cap: mỗi nhịp bộ não chuyển Survival::supplies_short, Hunter::fight_ms cho Outfitter (GameData
        // rỗng: không có thức ăn, bình nào để thiếu; Hunter chưa đánh).
        check(r.outfit.signals>=1&&!r.outfit.last.supplies_short&&r.outfit.last.fight_ms==0&&r.outfit.last.hunt_task==0&&!r.outfit.last.points_pending,"Outfitter nhận tín hiệu trước wants_turn");
        r.outfit.wants=true;
        check(r.tick()==c::TickResult::working&&r.outfit.ticks==1,"Outfitter xin lượt khi hoạt động rảnh thì được tick");
        const auto next=behavior(R"({"food_min": 3})");
        r.brain->set_behavior_config(next);
        check(r.outfit.configs==2&&r.outfit.config==next&&r.craft.config==next,"bản mới chuyển cho mọi con");
        r.with([&](c::GameIo& io){r.brain->observe({237,{}},{},io);return 0;});
        check(r.outfit.observed==1&&r.craft.observed==1,"Outfitter và Crafter nhận gói server");
        r.brain->interrupted([](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;});
        check(r.outfit.interrupted==1&&r.craft.interrupted==1,"mất kết nối thì báo cả Outfitter và Crafter");
    }
    {   // Nhịp chọn lại hoạt động theo activity_check_ms.
        Rig r;
        r.brain->set_behavior_config(behavior(R"({"activity_check_ms": 60000})"));
        (void)r.tick();
        const auto first=r.brain->activity();
        check(first=="main_quest","chính tuyến được chọn khi bật và sẵn sàng");
        r.now+=1000;(void)r.tick();
        check(r.brain->activity()==first,"chưa tới activity_check_ms thì giữ hoạt động");
        r.brain->set_behavior_config(behavior(R"({"activity_check_ms": 60000, "activity_main_quest": false})"));
        (void)r.tick();
        check(r.brain->activity().empty(),"config tắt activity_main_quest thì chọn lại ngay ở nhịp kế tiếp");
        r.brain->set_behavior_config(behavior(R"({"activity_check_ms": 60000})"));
        (void)r.tick();
        check(r.brain->activity()==first,"config bật lại thì chọn lại ngay ở nhịp kế tiếp");
    }
    for(const bool army:{true,false}){   // Ca 175 ngày 26/12/2026: chính tuyến chưa đủ cấp thì nhường Nghĩa Quân, lên cấp thì quay lại.
        Rig r(true,true);
        r.brain->set_behavior_config(behavior(std::string(R"({"activity_army": )")+(army?"true":"false")+"}"));
        for(int i=0;i<4;++i)(void)r.tick();
        for(int i=0;i<20;++i){
            (void)r.tick();
            check(r.brain->activity()==(army?"army":""),"chính tuyến chưa có việc thì không giữ chỗ: "+r.brain->activity());
        }
        if(!army)check(r.brain->status().reason=="next task conditions not met","không còn việc khác: vẫn hiện lý do: "+r.brain->status().reason);
        r.receiver.world.character.role.set(5,I(60));
        bool back=false;
        for(int i=0;i<4&&!back;++i){(void)r.tick();back=r.brain->activity()=="main_quest";}
        check(back,"lên cấp 60: chính tuyến có việc lại");
    }
    {   // Ca 175 ngày 24/12/2026 (ktt1995a11, ktt933feb1): trả lời hội thoại nhận nhiệm vụ 137 (50006) rồi 418 ms sau
        // ăn 128 (160); server dùng chung một mốc click (LastClickDialog) nên bỏ gói ăn, ý định ăn hết hạn, bot bị khóa.
        // Gói hội thoại do bất kỳ con nào gửi cũng phải giữ nhịp click chung như gói dùng vật phẩm.
        for(int command:{50006,50031,160}){
            Rig r;r.brain->set_behavior_config(behavior());
            r.outfit.wants=true;
            check(r.outfit.clicks&&r.outfit.clicks->ready(r.now+600),"chưa gửi gì thì click được");
            r.outfit.send=command;
            check(r.tick()==c::TickResult::working&&r.outfit.ticks==1,"Outfitter được lượt và gửi gói");
            check(!r.outfit.clicks->ready(r.now+418),"gói "+std::to_string(command)+" giữ nhịp click: 418 ms sau chưa được dùng vật phẩm");
            check(!r.outfit.clicks->ready(r.now+500)&&r.outfit.clicks->ready(r.now+600),"đủ item_click_ms cộng 100 ms sau gói "+std::to_string(command)+" thì click được");
            // KiemTheMobile#277: nhịp gửi có thể kéo dài, chỉ đầu nhịp kế tiếp mới chắc gói đã rời máy: tính lại từ đó.
            r.outfit.wants=false;(void)r.tick();
            check(!r.outfit.clicks->ready(r.now+599)&&r.outfit.clicks->ready(r.now+600),"đầu nhịp kế tiếp: tính lại mốc click của gói "+std::to_string(command));
            (void)r.tick();
            check(r.outfit.clicks->ready(r.now),"nhịp sau nữa không gửi gì thì không lùi mốc thêm");
        }
        {   Rig r;r.brain->set_behavior_config(behavior());
            r.outfit.wants=true;r.outfit.send=131;(void)r.tick();
            check(r.outfit.clicks->ready(r.now+1),"gói khác (131 mặc đồ) không giữ nhịp click");
        }
    }
    {   // Ca 175 ngày 24/12/2026 (ktta9a584c): nhặt đồ (150) rồi 784 ms sau mặc đồ (131); server cần 1000 ms giữa hai gói
        // túi đồ (LastPickUpDropItemTicks), bỏ gói mặc, ý định economy.equip hết hạn, bot bị khóa.
        for(int command:{150,131,129}){
            Rig r;r.brain->set_behavior_config(behavior());
            r.outfit.wants=true;r.outfit.send=command;
            check(r.tick()==c::TickResult::working&&r.outfit.ticks==1,"gửi gói túi đồ "+std::to_string(command));
            (void)r.tick();   // 600 ms sau
            check(r.outfit.ticks==1,"chưa đủ 1000 ms sau gói "+std::to_string(command)+" thì Outfitter chưa được lượt mặc đồ");
            (void)r.tick();   // 1200 ms sau; gói có thể rời máy muộn nhất ở 600 ms (đầu nhịp kế tiếp)
            check(r.outfit.ticks==1,"mới chắc 600 ms từ lúc gửi thật thì vẫn chờ");
            (void)r.tick();(void)r.tick();   // 2400 ms sau
            check(r.outfit.ticks==2,"đủ 1000 ms và phần dư thì Outfitter được lượt");
        }
    }
    {   // KiemTheMobile#398: giữa trận lãnh thổ thì giữ hoạt động, không cho đi sắm đồ; map là map thường nên ngã thì Sống sót bấm về thành.
        Rig r;r.brain->set_behavior_config(behavior());r.war=true;r.outfit.wants=true;
        for(int i=0;i<4;++i)(void)r.tick();
        check(r.brain->activity()=="guild_war"&&r.war_ticks>=3&&r.outfit.ticks==0,"giữ trận, không đi sắm đồ");
        const auto revived=[&]{return std::count(r.sent.begin(),r.sent.end(),50011);};
        check(revived()==0,"còn sống thì không bấm hồi sinh");
        for(int tag:{7,9,10,15,41,16})r.receiver.world.character.role.set(tag,0);
        r.with([&](c::GameIo& io){r.brain->observe({50010,{}},{},io);return 0;});
        for(int i=0;i<10;++i)(void)r.tick();
        check(revived()>=1,"ngã trong trận: Sống sót bấm về thành");
    }
    std::cout<<"gameplay-brain=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-brain=FAIL "<<e.what()<<"\n";return 1;}}
