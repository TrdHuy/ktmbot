// Tiêu chí xong của contract dùng vật phẩm tại chỗ cho module quest (AGENTS.md mục "Dùng vật phẩm tại chỗ"): nhiệm vụ
// TaskType 4 đi tới chỗ dùng rồi dùng vật phẩm trong túi, như ca chạy thật chính tuyến 236 "Tâm Pháp Mật Tịch 3/9"
// (SystemTasks.xml:140: TargetMapCode 63, PropsName 1702, TargetNum 1, TargetPos -1|-1, nhận và trả ở Đường Phi 493 đặt ở
// (6399, 5149) map 63; Trang Sách 1702 dùng TrangSach.lua, :OnUse xóa thẳng, không hội thoại -> consume selections rỗng).
// Mã nhiệm vụ, NPC, vật phẩm chỉ là dữ liệu test đọc qua QuestDef và services(), không phải danh sách duyệt tay.
// Chạy ở mọi lần build (PR cài đặt đã bỏ cờ KTMBOT_USE_ITEM_CRITERIA).
#include "../contract/quest.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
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
    int faction()const override{return 3;}
    c::TickResult tick(c::GameIo&)override{return c::TickResult::idle;}
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {};}
};
// Map 63 (hupanzhulin_1) cỡ thật 10000 x 8000, ô 20; map 6 nối sang 63 qua một cổng.
static c::MapInfo& big_map(Data& d,int id){
    auto& m=d.add_map(id);m.width=10000;m.height=8000;m.cols=m.rows=512;m.walkable.assign(512*512,1);m.allow_use_item=true;return m;
}
static std::shared_ptr<Data> data(bool service=true,std::optional<c::Point> pos={},int target_map=63){
    auto d=std::make_shared<Data>();big_map(*d,63);big_map(*d,6);
    d->npc_spots.push_back({63,493,{6399,5149}});
    d->gate_list.push_back({6,7,{300,100},60,63,{1000,1000}});
    c::QuestDef q;q.id=236;q.kind=0;q.min_level=30;q.max_level=150;q.prev=235;q.next=237;
    q.accept_npc=q.finish_npc=493;q.accept_map=q.finish_map=63;
    q.target=c::QuestTarget::use_item;q.target_map=target_map;q.target_id=493;q.target_count=1;q.target_items={{1702,1}};
    q.target_pos=pos;q.reward.items={{2532,1}};
    d->quests[236]=q;d->chain={236};
    c::ItemDef page;page.id=1702;page.script=200075;d->item_list[1702]=page;
    if(service){c::NpcService u;u.kind=c::NpcServiceKind::consume;u.script=200075;u.item=1702;d->service_list={u};}
    return d;
}
struct Rig {
    MockMover mover;MockHunter hunter;MockBuyer buyer;MockBuilder builder;MockClicks clicks;World w;
    std::unique_ptr<g::Activity> quest;
    explicit Rig(std::shared_ptr<Data> d){
        quest=g::quest::make_main_quest(std::move(d),{mover,hunter,buyer,builder,clicks});
        quest->set_behavior_config(cfg());
    }
    // Bot cấp 34, phái 3, đang làm 236 (db 33) với tiến độ progress, túi có một Trang Sách (db 7001).
    void place(int map,int x,int y,I progress=0){
        w.bind(map,x,y,s::List{s::Value{s::Object{{1,{I(33)}},{2,{I(236)}},{3,{progress}}}}},34,3);
        auto schema=s::build_schema({{"cs_spr_use_goods","int *int",{}}});check(bool(schema),"schema thử");w.schema=*schema;
        check(w.receiver.world.goods.storage.replace(0,{s::Object{{1,{I(7001)}},{2,{I(1702)}},{3,{I(-1)}},{4,{I(0)}},
            {7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}}}),"túi có Trang Sách");
    }
    void ticks(int n){for(int i=0;i<n;++i)w.tick(*quest);}
};

int main(){try{
    check(g::quest::supported(c::QuestTarget::use_item),"TaskType 4 có handler");
    {   // Ở xa trên map 63: Mover đi tới chỗ đặt Đường Phi (client hiện (319, 257)), chưa dùng vật phẩm.
        Rig r(data());r.place(63,5000,4000);r.ticks(1);
        check(r.mover.goals.size()==1&&r.mover.goals[0].map==63&&r.mover.goals[0].at.x==6399&&r.mover.goals[0].at.y==5149&&
              r.mover.goals[0].why=="task=236 npc=493","ở xa: Mover đi tới Đường Phi");
        check(r.w.sent.empty(),"chưa tới nơi thì không dùng vật phẩm");
    }
    {   // Ở map khác: Mover đi sang map 63.
        Rig r(data());r.place(6,100,100);r.ticks(1);
        check(r.mover.goals.size()==1&&r.mover.goals[0].map==63&&r.mover.goals[0].why=="task=236 npc=493","map khác: đi sang map 63");
        check(r.w.sent.empty(),"đang đi thì không dùng");
    }
    {   // Tới nơi: gửi đúng một 160, không chờ hội thoại; server báo tiến độ 1 và túi mất dòng thì xác nhận, về trả.
        Rig r(data());r.place(63,6399,5149);r.ticks(4);
        check(r.w.sent==std::vector<int>{160},"tới nơi: dùng Trang Sách (gửi 160 một lần)");
        check(r.quest->status().busy,"đang chờ server xác nhận");
        r.ticks(3);
        check(r.w.sent==std::vector<int>{160},"không có hội thoại vật phẩm: không gửi lựa chọn, không dùng lại");
        check(r.w.receiver.world.goods.storage.replace(0,{}),"server xóa Trang Sách khỏi túi");
        ktmcore::session::WorldEvent ev;ev.task=std::vector<std::int32_t>{33,236,1,0,0};
        r.w.observe(*r.quest,139,ev);
        r.ticks(1);
        check(!r.quest->status().busy,"server báo tiến độ 1/1 và túi mất dòng: xác nhận");
        auto f=r.quest->focus();check(f&&f->task==236&&f->progress==1&&f->ready,"focus: đủ tiến độ");
        r.ticks(3);
        check(r.w.sent==std::vector<int>{160},"đủ tiến độ thì không dùng nữa");
        check(r.quest->status().reason.find("code=493")!=std::string::npos,"về Đường Phi 493 trả nhiệm vụ");
    }
    {   // Không có dịch vụ consume: chặn như cũ.
        Rig r(data(false));r.place(63,6399,5149);r.ticks(2);
        check(r.w.sent.empty()&&r.quest->status().reason=="no consume service for item 1702","không có dịch vụ thì chặn");
    }
    {   // Có TargetPos: đi tới đúng điểm đó trên target_map thay vì NPC, tới nơi thì dùng.
        Rig r(data(true,c::Point{6000,5000}));r.place(63,5000,4000);r.ticks(1);
        check(r.mover.goals.size()==1&&r.mover.goals[0].map==63&&r.mover.goals[0].at.x==6000&&r.mover.goals[0].at.y==5000&&
              r.mover.goals[0].why=="task=236 use=6000,5000","có TargetPos: đi tới điểm đó");
        Rig at(data(true,c::Point{6000,5000}));at.place(63,6000,5000);at.ticks(4);
        check(at.w.sent==std::vector<int>{160},"tới TargetPos thì dùng");
    }
    {   // TargetPos không có map: chặn rõ, không đoán.
        Rig r(data(true,c::Point{6000,5000},0));r.place(63,5000,4000);r.ticks(1);
        check(r.mover.goals.empty()&&r.w.sent.empty()&&r.quest->status().reason=="use position needs a map","TargetPos thiếu map: chặn");
    }
    std::cout<<"module-gameplay-quest-use-item=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}}
