// Tiêu chí xong của contract hái vật cho module quest (AGENTS.md mục "Nhiệm vụ thu thập"): nhiệm vụ TaskType 7 giao
// Gatherer, như ca chạy thật chính tuyến 199 "Địa Căn Thảo 2/2" (SystemTasks.xml:103: TargetNPC 1552, TargetMapCode 55,
// PropsName 2504, TargetNum 5, nhận và trả ở NPC 18 map 55).
// Mã nhiệm vụ, NPC, điểm chỉ là dữ liệu test đọc qua QuestDef, không phải danh sách duyệt tay.
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
using namespace t;
namespace g=ktmbot::gameplay;

static std::shared_ptr<const c::BehaviorConfig> cfg(){
    return fixture::behavior(R"({"decision_ms":500,"move_wait_ms":10000,"reply_ms":3000,"search_limit":2000,)"
        R"("max_waypoints":64,"origin_tolerance":20,"arrival_tolerance":10,"npc_probe_attempts":0})");
}
struct MockHunter final : g::Hunter {
    bool hunt(const g::HuntGoal&)override{return true;}
    void stop()override{}
    std::uint64_t fight_ms(std::uint64_t)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockBuyer final : g::Buyer {
    bool buy(const g::PurchaseGoal&)override{return true;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
struct MockBuilder final : g::Builder {
    bool points_pending(const c::GameIo&)const override{return false;}
    bool join_faction(const g::FactionGoal&)override{return false;}
    int faction()const override{return 0;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
// Gatherer giả: ghi mục tiêu, số nhịp được tick, số lần stop; kết quả tick do test đặt.
struct MockGatherer final : g::Gatherer {
    std::vector<g::GatherGoal> goals;unsigned ticks=0,stops=0;bool accept=true;
    c::TickResult result=c::TickResult::working;std::string reason;
    bool gather(const g::GatherGoal& goal)override{if(!accept)return false;goals.push_back(goal);return true;}
    void stop()override{++stops;}
    int count_in_bag(int)const override{return 0;}
    c::TickResult tick(c::GameIo&)override{++ticks;return result;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {result==c::TickResult::working,reason};}
};
static std::shared_ptr<Data> data(std::vector<c::ItemCount> items={{2504,5}}){
    auto d=std::make_shared<Data>();d->add_map(55);
    d->npc_spots.push_back({55,18,{150,100}});
    c::QuestDef q;q.id=199;q.kind=0;q.min_level=20;q.max_level=150;q.accept_npc=q.finish_npc=18;q.accept_map=q.finish_map=55;
    q.target=c::QuestTarget::collect;q.target_map=55;q.target_id=1552;q.target_count=5;q.target_items=std::move(items);
    q.reward.exp=120000;q.reward.bound_silver=200;
    d->quests[199]=q;d->chain={199};return d;
}
struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;MockGatherer gatherer;World w;
    std::unique_ptr<g::Activity> quest;
    explicit Rig(std::shared_ptr<Data> d,bool with_gatherer=true){
        quest=g::quest::make_main_quest(std::move(d),{mover,hunter,buyer,builder,clicks,nullptr,with_gatherer?&gatherer:nullptr});
        quest->set_behavior_config(cfg());
    }
};
static s::List active(I progress){return s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(199)}},{3,{progress}}}}};}

int main(){try{
    check(g::quest::supported(c::QuestTarget::collect),"TaskType 7 có handler");
    {   // Đang làm 199: giao Gatherer đúng map, điểm, vật phẩm, số lượng một lần; quest không gửi gói, không đi.
        Rig r(data());r.w.bind(55,400,400,active(0),25);
        r.w.tick(*r.quest);
        check(r.gatherer.goals.size()==1&&r.gatherer.goals[0].map==55&&r.gatherer.goals[0].code==1552&&
              r.gatherer.goals[0].item==2504&&r.gatherer.goals[0].count==5&&r.gatherer.goals[0].why=="nhiệm vụ 199",
              "Gatherer nhận đúng mục tiêu của nhiệm vụ 199");
        for(int i=0;i<4;++i)r.w.tick(*r.quest);
        check(r.gatherer.goals.size()==1&&r.gatherer.ticks>=4&&r.quest->status().busy,"đang hái: quest tick Gatherer, không giao lại");
        check(r.w.sent.empty()&&r.mover.goals.empty(),"quest không tự gửi gói, không gọi Mover");
        auto f=r.quest->focus();
        check(f&&f->task==199&&f->target==c::QuestTarget::collect&&f->progress==0&&!f->ready,"focus: đang thu thập");
        r.gatherer.result=c::TickResult::done;r.w.tick(*r.quest);r.w.tick(*r.quest);
        check(r.mover.goals.empty()&&r.w.sent.empty(),"Gatherer xong mà server chưa báo tiến độ: chờ");
        ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,199,5,0,0};
        r.w.observe(*r.quest,139,ev);
        r.w.tick(*r.quest);
        check(r.gatherer.stops>=1,"đủ tiến độ thì dừng Gatherer");
        check(r.mover.goals.size()==1&&r.mover.goals[0].map==55&&r.mover.goals[0].at.x==150&&
              r.mover.goals[0].why=="task=199 npc=18","đủ tiến độ thì về NPC 18 trả");
    }
    {   // Gatherer báo idle (rảnh) mà tiến độ chưa đủ: giao lại ở quyết định sau.
        Rig r(data());r.w.bind(55,400,400,active(2),25);r.w.tick(*r.quest);
        r.gatherer.result=c::TickResult::idle;for(int i=0;i<4;++i)r.w.tick(*r.quest);
        check(r.gatherer.goals.size()>=2&&r.gatherer.goals.back().count==5,"Gatherer rảnh, chưa đủ: giao lại");
    }
    {   // Gatherer failed: quest dừng với lý do của Gatherer.
        Rig r(data());r.w.bind(55,400,400,active(0),25);r.w.tick(*r.quest);
        r.gatherer.result=c::TickResult::failed;r.gatherer.reason="hái hỏng 10 lần liên tiếp";
        check(r.w.tick(*r.quest)==c::TickResult::failed&&r.quest->status().reason.find("gather: hái hỏng")!=std::string::npos,
              "Gatherer failed: quest failed kèm lý do");
    }
    {   // Thiếu Gatherer, Gatherer từ chối, nhiều vật phẩm mục tiêu: chặn rõ, không gửi gói.
        Rig none(data(),false);none.w.bind(55,400,400,active(0),25);none.w.tick(*none.quest);
        check(none.quest->status().reason=="chưa có Gatherer"&&none.w.sent.empty(),"không có Gatherer thì chặn");
        Rig refused(data());refused.gatherer.accept=false;refused.gatherer.reason="túi đầy, không nhận thêm vật phẩm 2504";
        refused.w.bind(55,400,400,active(0),25);refused.w.tick(*refused.quest);
        check(refused.quest->status().reason=="gather refused: túi đầy, không nhận thêm vật phẩm 2504","Gatherer từ chối: chặn kèm lý do");
        Rig two(data({{2504,5},{2505,5}}));two.w.bind(55,400,400,active(0),25);two.w.tick(*two.quest);
        check(two.gatherer.goals.empty()&&two.quest->status().reason=="collect task needs exactly one target item","nhiều vật phẩm: chặn");
    }
    {   // Tắt hoạt động khi đang hái: dừng Gatherer.
        Rig r(data());r.w.bind(55,400,400,active(0),25);r.w.tick(*r.quest);
        r.quest->set_active(false);r.w.tick(*r.quest);r.w.tick(*r.quest);
        check(r.gatherer.stops>=1,"tắt hoạt động: dừng Gatherer");
    }
    {   // Chưa nhận: đi tới NPC nhận như mọi nhiệm vụ (TaskType 7 không còn bị chặn "not yet dispatched").
        Rig r(data());r.w.bind(55,400,400,{},25);r.w.tick(*r.quest);
        check(r.mover.goals.size()==1&&r.mover.goals[0].why=="task=199 npc=18"&&r.gatherer.goals.empty(),"chưa nhận: đi tới NPC 18");
    }
    std::cout<<"gameplay-quest-gather=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-quest-gather=FAIL "<<e.what()<<"\n";return 1;}}
