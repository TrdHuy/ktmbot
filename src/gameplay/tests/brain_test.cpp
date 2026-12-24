// Bộ não (contract B4): resources_dir chỉ còn đọc policy.txt; file luật ghim SHA cũ bị bỏ qua; Outfitter, Crafter
// (bản giả, cài thật ở module economy) được dựng, nhận Behavior, nhận gói server và chỉ được lượt khi xin.
#include "../brain_impl.hpp"
#include <ktmcore/session/batch.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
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
struct Counts { unsigned ticks=0,observed=0,behaviors=0,interrupted=0; bool wants=false; c::Behavior last; };
struct MockOutfitter final : g::Outfitter {
    Counts& n;explicit MockOutfitter(Counts& c):n(c){}
    bool wants_turn(const c::GameIo&)const override{return n.wants;}
    void set_behavior(const c::Behavior& b)override{++n.behaviors;n.last=b;}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::working;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {false,"outfitter giả"};}
};
struct MockCrafter final : g::Crafter {
    Counts& n;explicit MockCrafter(Counts& c):n(c){}
    bool craft(const g::CraftGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{++n.ticks;return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{++n.observed;}
    void interrupted(const c::FinishIntent&)override{++n.interrupted;}
    c::CapabilityStatus status()const override{return {false,"crafter giả"};}
};
struct Rig {
    Counts outfit,craft;
    ktmcore::session::Receiver receiver;s::Schema schema;
    c::SessionIdentity id{"bot","qa",17,2,3};
    std::uint64_t now=1000;
    std::unique_ptr<c::Brain> brain;
    explicit Rig(const std::filesystem::path& dir,g::PolicyValues extra={}){
        g::BrainConfig config;config.policy=extra;config.policy["resources_dir"]=dir.string();
        g::brain_detail::Children children;
        children.outfitter=[this](const g::PolicyValues&,std::shared_ptr<const c::GameData> d,g::Mover&,g::Buyer&,g::ClickClock* k)
            ->std::unique_ptr<g::Outfitter>{check(d&&k,"Outfitter nhận GameData và nhịp click chung");return std::make_unique<MockOutfitter>(outfit);};
        children.crafter=[this](const g::PolicyValues&,std::shared_ptr<const c::GameData> d,g::Buyer&)
            ->std::unique_ptr<g::Crafter>{check(bool(d),"Crafter nhận GameData");return std::make_unique<MockCrafter>(craft);};
        auto data=std::make_shared<Data>();
        brain=g::brain_detail::make_brain(config,data,children);
        receiver.world.bind({{1,{I(17)}},{5,{I(5)}},{12,{I(6)}},{13,{I(100)}},{14,{I(100)}},{16,{I(100)}},{17,{I(100)}},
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
    c::TickResult tick(){now+=600;return with([&](c::GameIo& io){return brain->tick(io);});}
};
static std::filesystem::path folder(const std::string& name,bool stale){
    auto dir=std::filesystem::temp_directory_path()/("ktmbot-brain-b4-"+name);
    std::filesystem::remove_all(dir);std::filesystem::create_directories(dir);
    std::ofstream(dir/"policy.txt")<<"500 10000 3000 2000 64 20 10\n";
    if(stale){
        // File luật cũ còn sót, SHA sai: B4 bỏ qua, không còn dừng bộ não.
        for(const char* key:{"hunt-recovery","combat-potions","hunt-food","food-shop","quest-shop","item-use","ground-loot"}){
            std::ofstream(dir/(std::string(key)+".txt"))<<"sai\n";
            std::ofstream(dir/(std::string(key)+".sha256"))<<std::string(64,'0')<<"\n";
        }
    }
    return dir;
}
int main(){try{
    {   // Chỉ có policy.txt: dựng đủ con, không failed; Outfitter nhận Behavior.
        Rig r(folder("only-policy",false));
        check(r.brain->status().reason.find("FAIL")==std::string::npos,"dựng được bộ não");
        check(r.outfit.behaviors==1,"Outfitter nhận Behavior lúc dựng");
        check(r.tick()!=c::TickResult::failed,"chỉ có policy.txt thì không failed");
        check(r.outfit.ticks==0,"Outfitter không xin lượt thì không được tick");
        r.outfit.wants=true;
        check(r.tick()==c::TickResult::working&&r.outfit.ticks==1,"Outfitter xin lượt khi hoạt động rảnh thì được tick");
        c::Behavior b;b.sell=false;r.brain->set_behavior(b);
        check(r.outfit.behaviors==2&&!r.outfit.last.sell,"đổi Behavior thì chuyển cho Outfitter");
        r.with([&](c::GameIo& io){r.brain->observe({237,{}},{},io);return 0;});
        check(r.outfit.observed==1&&r.craft.observed==1,"Outfitter và Crafter nhận gói server");
        r.brain->interrupted([](const c::ProtocolOutcome&,const c::SessionIdentity&,const std::string&,bool){return true;});
        check(r.outfit.interrupted==1&&r.craft.interrupted==1,"mất kết nối thì báo cả Outfitter và Crafter");
    }
    {   // File luật cũ SHA sai còn trong thư mục: bỏ qua.
        Rig r(folder("stale-rules",true));
        check(r.tick()!=c::TickResult::failed,"file luật ghim SHA cũ bị bỏ qua");
    }
    {   // item_click_ms sai thì bộ não dừng với lý do rõ.
        Rig r(folder("bad-click",false),{{"item_click_ms","0"}});
        check(r.tick()==c::TickResult::failed&&r.brain->status().reason=="invalid policy value item_click_ms","item_click_ms ngoài khoảng");
    }
    std::cout<<"gameplay-brain=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-brain=FAIL "<<e.what()<<"\n";return 1;}}
