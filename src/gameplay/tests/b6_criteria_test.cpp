// Tiêu chí xong của contract B6 cho bộ não (AGENTS.md mục "Contract B6"): dựng tổ đội thật, Follower, gia tộc/bang
// qua brain_detail::Children; theo đội trưởng thì dừng hoạt động và Outfitter; điểm vào map (MapEntry) theo
// movement::plan_route với route_* của config. Follower, tổ đội, gia tộc, Outfitter, Crafter là bản giả.
// Đối số 1: thư mục config/ của repo.
#include "../brain_impl.hpp"
#include <ktmcore/session/batch.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace c=ktmbot::contracts;
namespace g=ktmbot::gameplay;
namespace so=ktmbot::gameplay::social;
namespace s=ktmcore::serialization;
using I=std::int64_t;
static unsigned checks=0;
static void check(bool ok,const std::string& why){++checks;if(!ok)throw std::runtime_error(why);}

// Hai map 80x80 (ô 20, mọi ô đi được), cổng map 6 (60,60) bán kính 100 sang map 35 (cấp 5) tới (15,15).
struct Data final : c::GameData {
    std::string sha=std::string(64,'e');std::vector<c::Gate> gates_;std::map<int,c::MapInfo> maps;
    c::AttackSkill attack{1,200,0};
    Data(){
        for(int id:{6,35}){
            c::MapInfo m;m.id=id;m.level=id==35?5:1;m.width=80;m.height=80;m.cell=20;m.cols=4;m.rows=4;
            m.walkable.assign(16,1);m.type="village";m.team={true,true,true,true,true,true,true};
            maps[id]=m;
        }
        gates_.push_back({6,1,{60,60},100,35,{15,15}});
    }
    const std::string& source_sha()const override{return sha;}
    const c::MapInfo* map(int id)const override{auto it=maps.find(id);return it==maps.end()?nullptr:&it->second;}
    std::vector<c::NpcSpot> npcs(int)const override{return {};}
    const std::vector<c::Gate>& gates()const override{return gates_;}
    std::vector<c::MonsterSpawn> spawns(int)const override{return {};}
    const c::AttackSkill* basic_attack()const override{return &attack;}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int)const override{return nullptr;}
    std::vector<int> main_line()const override{return {};}
};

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

struct Counts { unsigned ticks=0,observed=0,configs=0,interrupted=0; bool wants=false; };
template<class Base> struct Mock : Base {
    Counts& n;explicit Mock(Counts& c):n(c){}
    void set_behavior_config(std::shared_ptr<const c::BehaviorConfig>)override{++n.configs;}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {false,""};}
};
struct MockOutfitter final : Mock<g::Outfitter> {
    using Mock::Mock;
    bool wants_turn(const c::GameIo&)const override{return n.wants;}
    void set_signals(const g::OutfitSignals&)override{}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::working;}
};
struct MockCrafter final : Mock<g::Crafter> {
    using Mock::Mock;
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
};
struct MockFollower final : Mock<so::Follower> {
    using Mock::Mock;
    bool following(const c::GameIo&)const override{return n.wants;}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::working;}
};

struct Rig {
    Counts outfit,craft,follow,party,clan;
    std::string rules_dir="<chưa dựng>";
    so::MapEntry entry;
    ktmcore::session::Receiver receiver;s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000;
    std::ostringstream log;
    std::unique_ptr<c::Brain> brain;
    Rig(){
        g::BrainConfig config;
        g::brain_detail::Children children;
        children.outfitter=[this](std::shared_ptr<const c::GameData>,g::Mover&,g::Buyer&,g::ClickClock*)
            ->std::unique_ptr<g::Outfitter>{return std::make_unique<MockOutfitter>(outfit);};
        children.crafter=[this](std::shared_ptr<const c::GameData>,g::Buyer&,g::ClickClock*)
            ->std::unique_ptr<g::Crafter>{return std::make_unique<MockCrafter>(craft);};
        // Nghĩa Quân (contract B5): bản thật như make_brain, activity_army mặc định tắt nên không chạy.
        children.army=[](std::shared_ptr<const c::GameData> d,g::quest::Ports p){return g::quest::make_army(std::move(d),p);};
        children.party=[this](std::shared_ptr<const c::GameData> d,so::Ports ports)->std::unique_ptr<g::Capability>{
            check(bool(d),"tổ đội nhận GameData");rules_dir=ports.rules_dir;return std::make_unique<Mock<g::Capability>>(party);};
        children.follower=[this](std::shared_ptr<const c::GameData> d,so::FollowPorts ports)->std::unique_ptr<so::Follower>{
            check(bool(d),"Follower nhận GameData");entry=ports.entry;return std::make_unique<MockFollower>(follow);};
        children.clan=[this](std::shared_ptr<const c::GameData> d)->std::unique_ptr<g::Capability>{
            check(bool(d),"gia tộc nhận GameData");return std::make_unique<Mock<g::Capability>>(clan);};
        brain=g::brain_detail::make_brain(config,std::make_shared<Data>(),children);
        receiver.world.bind({{1,{I(17)}},{5,{I(10)}},{12,{I(6)}},{13,{I(10)}},{14,{I(10)}},{16,{I(100)}},{17,{I(100)}},
            {18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{51,{I(1)}}});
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
    c::TickResult tick(){
        now+=1100;
        auto* old=std::cout.rdbuf(log.rdbuf());
        const auto r=with([&](c::GameIo& io){return brain->tick(io);});
        std::cout.rdbuf(old);
        return r;
    }
};

int main(int argc,char** argv){try{
    if(argc<2){std::cerr<<"usage: b6_criteria_test <repo>/config\n";return 2;}
    g_config=argv[1];
    Rig r;
    check(r.brain->status().reason.find("FAIL")==std::string::npos,"dựng được bộ não");
    check(r.rules_dir.empty(),"tổ đội dựng ở chế độ thật (rules_dir rỗng)");
    check(bool(r.entry),"Follower nhận cổng điểm vào map");
    r.brain->set_behavior_config(behavior());
    check(r.follow.configs==1&&r.party.configs==1&&r.clan.configs==1,"set_behavior_config tới Follower, tổ đội, gia tộc");

    // Không theo: chính tuyến như cũ, Follower không được tick; tổ đội, gia tộc được tick khi rảnh.
    for(int i=0;i<3;++i)check(r.tick()!=c::TickResult::failed,"không theo: không failed");
    check(r.follow.ticks==0,"following = false: không tick Follower");
    check(r.party.ticks>0&&r.clan.ticks>0,"tổ đội, gia tộc được tick khi không ai bận");
    check(r.brain->activity()!="follow_leader","không theo: hoạt động không phải follow_leader");

    // Theo đội trưởng: Follower được tick, Outfitter không, activity() = follow_leader.
    r.follow.wants=true;r.outfit.wants=true;
    const auto outfit_before=r.outfit.ticks;
    for(int i=0;i<3;++i)r.tick();
    check(r.follow.ticks>=3,"following = true: tick Follower mỗi nhịp");
    check(r.outfit.ticks==outfit_before,"đang theo: không tick Outfitter dù nó xin lượt");
    check(r.brain->activity()=="follow_leader","activity() là follow_leader");
    check(r.log.str().find("activity=follow_leader")!=std::string::npos,"log activity=follow_leader");

    // Thôi theo: quay về hoạt động của bot ngay ở nhịp đó.
    r.follow.wants=false;r.outfit.wants=false;
    const auto follow_before=r.follow.ticks;
    r.tick();
    check(r.follow.ticks==follow_before,"thôi theo: không tick Follower nữa");
    check(r.brain->activity()!="follow_leader","thôi theo: chọn lại hoạt động");

    // observe, interrupted tới cả ba con.
    const s::Frame frame{159,{}};
    ktmcore::session::WorldEvent ev;
    r.with([&](c::GameIo& io){r.brain->observe(frame,ev,io);return 0;});
    check(r.follow.observed>=1&&r.party.observed>=1&&r.clan.observed>=1,"observe tới Follower, tổ đội, gia tộc");
    r.brain->interrupted([](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;});
    check(r.follow.interrupted==1&&r.party.interrupted==1&&r.clan.interrupted==1,"interrupted tới Follower, tổ đội, gia tộc");

    // MapEntry theo plan_route: cổng 6 -> 35 tới (15,15); map 35 cấp 5 cao hơn bot cấp 1 thì không có đường.
    const auto at=r.entry(6,{10,10},35,10);
    check(at&&at->x==15&&at->y==15,"entry trả nơi đến của cổng sang map 35");
    check(!r.entry(6,{10,10},35,1),"map đích cấp cao hơn bot: nullopt");
    check(!r.entry(6,{10,10},99,10),"map không có trong GameData: nullopt");
    r.brain->set_behavior_config(behavior(R"({"route_travel":false})"));
    check(bool(r.entry(6,{10,10},35,10)),"entry đọc route_* của config hiện tại (chỉ cổng vẫn tới)");

    std::cout<<"gameplay-b6-criteria=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-b6-criteria=FAIL "<<e.what()<<"\n";return 1;}}
