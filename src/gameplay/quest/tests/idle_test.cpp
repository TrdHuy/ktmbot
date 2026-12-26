// Hoạt động không giữ chỗ khi chưa có việc (AGENTS.md "Nhường chỗ khi chưa có việc", "Nghĩa Quân"): chính tuyến chưa đủ cấp hoặc đứng
// chờ quá lâu thì ready = false; nhiệm vụ ngày bị Mover bỏ cuộc liền mấy lần thì tạm thôi.
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;

struct NoHunter final : g::Hunter {
    bool hunt(const g::HuntGoal&)override{return false;}
    void stop()override{}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct NoBuyer final : g::Buyer {
    bool buy(const g::PurchaseGoal&)override{return false;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct NoBuilder final : g::Builder {
    bool points_pending(const c::GameIo&)const override{return false;}
    bool join_faction(const g::FactionGoal&)override{return false;}
    int faction()const override{return 3;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
// Nhận mục tiêu rồi bỏ cuộc ngay với lý do, như Mover không có đường.
struct LostMover final : g::Mover {
    unsigned goals=0;bool there=false;
    bool go(const g::MoveGoal&)override{++goals;return true;}
    void cancel()override{}
    bool arrived()const override{return there;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo&)override{return there?c::TickResult::done:c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {false,there?"":"no collision-valid route"};}
};
// Chuỗi thật: 398 đã xong, 399 đòi cấp 60. 7000 là một nhiệm vụ Nghĩa Quân, NPC ở map khác.
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(8);
    d->npc_spots={{6,3583,{500,500}},{8,3573,{200,200}}};
    d->gate_list={{6,1,{300,100},60,8,{100,100}}};
    c::QuestDef q;q.id=398;q.kind=0;q.min_level=50;q.next=399;q.accept_npc=q.finish_npc=3583;q.accept_map=q.finish_map=6;q.target=c::QuestTarget::talk;
    d->quests[398]=q;q.id=399;q.prev=398;q.next=0;q.min_level=60;d->quests[399]=q;d->chain={398,399};
    return d;
}
struct Daily final : c::GameData {   // Data của harness không có quests_of_kind
    std::shared_ptr<Data> base=data();c::QuestDef army;
    Daily(){army.id=7000;army.kind=int(c::QuestKind::army);army.min_level=20;army.accept_npc=army.finish_npc=3573;army.target=c::QuestTarget::kill_monster;army.target_id=1;army.target_count=1;}
    const std::string& source_sha()const override{return base->sha;}
    const c::MapInfo* map(int id)const override{return base->map(id);}
    std::vector<c::NpcSpot> npcs(int npc)const override{return base->npcs(npc);}
    const std::vector<c::Gate>& gates()const override{return base->gates();}
    std::vector<c::MonsterSpawn> spawns(int m)const override{return base->spawns(m);}
    const c::AttackSkill* basic_attack()const override{return base->basic_attack();}
    std::vector<c::ShopOffer> offers(int)const override{return {};}
    const c::QuestDef* quest(int id)const override{return id==7000?&army:nullptr;}
    std::vector<int> main_line()const override{return {};}
    std::vector<int> quests_of_kind(int kind)const override{return kind==army.kind?std::vector<int>{7000}:std::vector<int>{};}
};
struct Rig {
    LostMover mover;NoHunter hunter;NoBuyer buyer;NoBuilder builder;MockClicks clicks;World w;std::unique_ptr<g::Activity> quest;
    explicit Rig(bool army=false,const std::string& config=R"({"decision_ms":500,"reply_ms":3000,"army_recheck_ms":60000})"){
        const g::quest::Ports ports{mover,hunter,buyer,builder,clicks,nullptr};
        quest=army?g::quest::make_army(std::make_shared<Daily>(),ports):g::quest::make_main_quest(data(),ports);
        quest->set_behavior_config(fixture::behavior(config));
        w.receiver.context.active=true;level(55);
    }
    // Vào game: cấp level, đã xong 398.
    void level(I n){
        w.receiver.world.bind({{1,{I(17)}},{4,{I(3)}},{5,{n}},{12,{I(6)}},{13,{I(100)}},{14,{I(100)}},{16,{I(100)}},{17,{I(100)}},
            {18,{I(100)}},{20,{I(100)}},{25,{I(60)}},{50,{I(10)}},{51,{I(1)}},{61,{s::List{s::Value{s::Object{{1,{I(0)}},{2,{I(398)}}}}}}}});
    }
    bool ready(){return w.with([&](c::GameIo& io){return quest->ready(io);});}
    void run(int n){for(int i=0;i<n;++i)check(w.tick(*quest)!=c::TickResult::failed,"không failed: "+quest->status().reason);}
};
int main(){try{
    {   // Chưa đủ cấp cho nhiệm vụ kế: không giữ chỗ, và không đổi ý qua lại; lên cấp thì có việc lại ngay.
        Rig r;r.run(1);
        for(int i=0;i<20;++i){check(!r.ready(),"cấp 55, nhiệm vụ 399 đòi 60: chưa có việc");r.run(1);}
        check(r.quest->status().reason=="next task conditions not met","lý do: "+r.quest->status().reason);
        r.quest->set_active(false);r.run(2);
        check(r.quest->status().reason=="next task conditions not met","bộ não không chọn việc nào: vẫn hiện lý do thật, không phải \"tắt\"");
        r.w.receiver.world.character.role.set(5,I(60));
        check(r.ready(),"lên cấp 60: có việc lại");
        r.quest->set_active(true);r.run(2);
        check(r.mover.goals>0,"đi nhận 399");
    }
    {   // Có nhiệm vụ mà đứng im quá reply_ms: tạm thôi, mỗi lần lâu hơn; lên cấp thì xét lại ngay.
        Rig r;r.w.receiver.world.character.role.set(5,I(60));
        r.run(2);check(r.ready(),"vừa thử: chưa bỏ");
        r.run(6);check(!r.ready(),"đứng im quá 3 giây vì không có đường: tạm thôi");
        r.quest->set_active(false);r.run(1);
        check(r.quest->status().reason=="no collision-valid route","lúc tạm thôi vẫn hiện lý do: "+r.quest->status().reason);
        r.w.now+=6000;check(r.ready(),"hết hạn thì xét lại");
        r.quest->set_active(true);r.run(8);r.w.now+=6000;
        check(!r.ready(),"lần hai nghỉ lâu hơn");
        r.w.receiver.world.character.role.set(5,I(61));
        check(r.ready(),"lên cấp: xét lại ngay");
    }
    {   // Mover bỏ cuộc liền mấy lần trên đường tới NPC: nhiệm vụ ngày tạm thôi, không đứng giao lại mãi.
        Rig r(true);
        check(r.ready(),"đủ cấp: sẵn sàng");
        r.run(20);
        check(!r.ready()&&r.mover.goals==3,"tạm thôi sau 3 lần, đã giao "+std::to_string(r.mover.goals));
        check(r.quest->status().reason.find("no collision-valid route")!=std::string::npos,"nêu lý do: "+r.quest->status().reason);
        r.w.now+=60000;check(r.ready(),"hết army_recheck_ms thì xét lại");
    }
    std::cout<<"gameplay-quest-idle=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-idle=FAIL "<<e.what()<<"\n";return 1;}}
