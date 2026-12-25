// Tiêu chí xong của contract hái vật cho module loot (AGENTS.md mục "Hái vật"): make_gatherer hái điểm thu thập như
// client tự làm nhiệm vụ thu thập (Client AutoQuest_CollectGrowPoint.cs:28-60, GScene_Actions.cs:28-148).
// Dữ liệu như chính tuyến 199 (điểm 1552 cho vật phẩm 2504 ở map 55), thu nhỏ vào map 640 x 640 của khung test. Server
// được giả bằng World của ktmcore nhận đúng gói server gửi: 50039 điểm mới, 50040 xóa điểm, 50042 thanh thu thập.
#include "../contract/loot.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <ktmcore/serialization/layouts.hpp>
#include <algorithm>
#include <cmath>
using namespace t;
namespace g=ktmbot::gameplay;

static std::shared_ptr<const c::BehaviorConfig> cfg(const std::string& extra=""){
    return fixture::behavior(R"({"decision_ms":500,"reply_ms":3000,"gather_reach":45,"gather_fail_limit":2)"+
        (extra.empty()?"":","+extra)+"}");
}
static std::shared_ptr<Data> data(){
    auto d=std::make_shared<Data>();d->add_map(6);d->add_map(55);
    c::ItemDef herb;herb.id=2504;herb.genre=20;herb.stack=100;d->item_list[2504]=herb;
    c::ItemDef other;other.id=999;other.genre=20;other.stack=1;d->item_list[999]=other;
    d->grow_list.push_back({55,1552,"Địa Căn Thảo",{100,100},5000,20000,300001,true});
    d->grow_list.push_back({55,1552,"Địa Căn Thảo",{500,500},5000,20000,300001,true});
    d->grow_list.push_back({55,1548,"Thổ Phục Linh",{300,300},5000,-100,300001,true});
    return d;
}
// Mover giả: tới đích ở nhịp tick kế tiếp (đặt vị trí role như Mover thật ghi vị trí dự tính).
struct WalkMover final : g::Mover {
    std::vector<g::MoveGoal> goals;std::optional<g::MoveGoal> pending;bool accept=true,at=false;
    bool go(const g::MoveGoal& goal)override{if(!accept)return false;goals.push_back(goal);pending=goal;at=false;return true;}
    void cancel()override{pending.reset();}
    bool walking()const override{return bool(pending);}
    bool arrived()const override{return at;}
    std::optional<c::RegionEntry> region_entry()const override{return {};}
    bool region_entered(const c::GameIo&)override{return false;}
    c::TickResult tick(c::GameIo& io)override{
        if(!pending)return c::TickResult::idle;
        auto& role=io.receiver.world.character.role;
        role.set(12,I(pending->map));role.set(13,I(pending->at.x));role.set(14,I(pending->at.y));
        pending.reset();at=true;return c::TickResult::done;
    }
    void observe(const s::Frame&,const ktmcore::session::WorldEvent&,const c::GameIo&)override{}
    void interrupted(const c::FinishIntent&)override{}
    c::CapabilityStatus status()const override{return {bool(pending),accept?"":"không có đường"};}
};
// Khung chạy: World của core, ghi lại gói gửi (kèm thân), ý định bắt đầu và kết quả đóng.
struct Rig {
    WalkMover mover;World w;std::shared_ptr<Data> d=data();
    std::vector<std::pair<int,std::string>> sent;
    std::vector<c::ProtocolRequest> starts;std::vector<c::ProtocolOutcome> outcomes;std::vector<std::string> receipts;
    std::unique_ptr<g::Gatherer> gatherer;
    explicit Rig(int map=55,int x=400,int y=100,bool configured=true,const std::string& extra=""){
        auto schema=s::build_schema({{"grow_point_object","int int text int int",{}},{"g2_c_progress_bar","int float float text",{}}});
        check(bool(schema),"schema thử");w.schema=*schema;
        w.bind(map,x,y);w.receiver.context.active=true;w.receiver.world.character.role.set(25,I(10));
        check(w.receiver.world.goods.storage.replace(0,{}),"túi rỗng");
        gatherer=g::loot::make_gatherer({mover,d});
        if(configured)gatherer->set_behavior_config(cfg(extra));
    }
    template<class F> auto with(F&& f){
        const c::CoreStateView view{w.id,&w.receiver.world,w.now,false};
        const c::WorkerBudget budget{w.id,1,0,4096,1,true,true,true};
        const c::StartIntent start=[&](const c::ProtocolRequest& r,const std::string&){starts.push_back(r);return true;};
        const c::FinishIntent finish=[&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string& receipt,bool){
            outcomes.push_back(o);receipts.push_back(receipt);return true;};
        const c::Send send=[&](int command,std::span<const std::uint8_t> body){
            sent.emplace_back(command,std::string(body.begin(),body.end()));return true;};
        c::GameIo io{view,budget,w.receiver,w.schema,w.now,start,finish,send};
        return f(io);
    }
    c::TickResult tick(std::uint64_t step=600){w.now+=step;return with([&](c::GameIo& io){return gatherer->tick(io);});}
    // Một gói server gửi: core cập nhật World rồi Gatherer quan sát, như worker làm.
    void server(int command,const s::Bytes& body){
        const s::Frame frame{command,body};
        const auto ev=w.receiver.world.receive(frame,w.schema,true,I(w.now));
        with([&](c::GameIo& io){gatherer->observe(frame,ev,io);return 0;});
    }
    void plant(I id,I code,I x,I y){
        auto raw=s::encode_message(w.schema,"grow_point_object",{{1,{id}},{2,{code}},{3,{std::string("Địa Căn Thảo")}},{4,{x}},{5,{y}}});
        check(bool(raw),"gói 50039");server(50039,*raw);
    }
    void picked(I id,I map){const auto text=std::to_string(id)+":"+std::to_string(map);server(50040,s::Bytes(text.begin(),text.end()));}
    void bar(I type){
        auto raw=s::encode_message(w.schema,"g2_c_progress_bar",{{1,{type}},{2,{5.0}},{3,{0.0}},{4,{std::string("Đang thu thập")}}});
        check(bool(raw),"gói 50042");server(50042,*raw);
    }
    void bag(std::vector<std::pair<I,I>> rows){   // (vật phẩm, số lượng)
        std::vector<s::Object> objs;I db=7001;
        for(auto [item,count]:rows)objs.push_back(s::Object{{1,{db++}},{2,{item}},{3,{I(-1)}},{4,{I(0)}},{7,{I(0)}},
            {9,{count}},{10,{I(1)}},{11,{I(0)}}});
        check(w.receiver.world.goods.storage.replace(0,objs),"ghi túi");
    }
    std::size_t clicks()const{return std::count_if(sent.begin(),sent.end(),[](const auto& p){return p.first==50041;});}
    bool tick_until_click(std::size_t n,int limit=8){for(int i=0;i<limit&&clicks()<n;++i)tick();return clicks()==n;}
};
static double dist(c::Point a,double x,double y){return std::hypot(a.x-x,a.y-y);}

int main(){try{
    {   // Nhận việc: thiếu dữ liệu, mục tiêu sai, không có điểm ở map được phép thì từ chối kèm lý do.
        WalkMover m;
        auto none=g::loot::make_gatherer({m});none->set_behavior_config(cfg());
        check(!none->gather({55,1552,2504,5,"nhiệm vụ 199"})&&!none->status().reason.empty(),"không có GameData: từ chối");
        Rig r;
        check(!r.gatherer->gather({55,0,2504,5,"x"})&&!r.gatherer->gather({55,1552,0,5,"x"})&&!r.gatherer->gather({55,1552,2504,0,"x"}),
              "code, item, count phải dương");
        check(!r.gatherer->gather({55,9999,2504,5,"x"})&&!r.gatherer->status().reason.empty(),"không có điểm 9999: từ chối");
        check(!r.gatherer->gather({6,1552,2504,5,"x"}),"map 6 không có điểm 1552: từ chối");
        check(r.gatherer->gather({0,1552,2504,5,"x"}),"map <= 0: map nào có điểm cũng được");
        check(r.gatherer->gather({0,1552,2504,5,"x"}),"cùng mục tiêu: làm tiếp");
        check(!r.gatherer->gather({55,1548,2504,5,"x"}),"đang làm mục tiêu khác: từ chối");
        r.gatherer->stop();
        check(r.gatherer->gather({55,1548,2504,5,"x"}),"stop rồi nhận mục tiêu mới");
        Rig x(55,400,100,false);check(x.gatherer->gather({55,1552,2504,5,"x"}),"nhận việc trước khi có config");
        check(x.tick()==c::TickResult::failed&&!x.gatherer->status().reason.empty()&&x.sent.empty(),
              "chưa nhận config hành vi: failed, không bấm");
    }
    {   // Luồng chính như nhiệm vụ 199: đi tới cách điểm gather_reach, bấm 50041 "ID", chờ thanh, túi tăng thì xác nhận.
        Rig r;r.plant(7,1552,100,100);r.plant(8,1552,500,500);r.plant(9,1548,420,100);
        check(r.gatherer->gather({55,1552,2504,2,"nhiệm vụ 199"}),"nhận việc");
        check(r.tick()==c::TickResult::working&&r.mover.goals.size()==1,"điểm gần nhất ngoài tầm: giao Mover");
        check(r.mover.goals[0].map==55&&dist(r.mover.goals[0].at,145,100)<=1.5,
              "đích như client: trên đoạn role -> điểm 7, cách điểm gather_reach (bỏ điểm 9 khác mã)");
        check(r.clicks()==0,"chưa tới tầm thì không bấm");
        check(r.tick_until_click(1),"tới tầm thì bấm đúng một lần");
        const auto it=std::find_if(r.sent.begin(),r.sent.end(),[](const auto& p){return p.first==50041;});
        check(it->second=="7","thân 50041 là ID điểm dạng số thập phân");
        check(r.starts.size()==1&&r.starts[0].capability_id=="loot.gather"&&r.starts[0].has_side_effect&&
              r.starts[0].deadline_monotonic_ms>r.w.now,"ghi ý định loot.gather trước khi gửi");
        check(std::all_of(r.sent.begin(),r.sent.end(),[](const auto& p){return p.first==50041;}),"chỉ gửi 50041");
        r.tick();r.tick();
        check(r.clicks()==1&&r.gatherer->status().busy&&r.mover.goals.size()==1,"đang chờ server: không gửi gì, không đi, busy");
        r.bar(1);r.tick();
        check(r.clicks()==1&&r.outcomes.empty(),"thanh đang chạy: chờ");
        r.bag({{2504,1}});r.bar(2);r.tick();
        check(r.outcomes.size()==1&&r.outcomes[0].phase==c::RequestPhase::confirmed&&r.outcomes[0].server_observed&&
              r.outcomes[0].postcondition_verified&&r.receipts[0].starts_with("server gather"),"túi tăng sau Type 2: confirmed");
        check(r.gatherer->count_in_bag(2504)==1&&!r.gatherer->status().busy,"đếm túi theo server");
        r.picked(7,55);
        check(r.tick_until_click(2,12),"điểm 7 đã bị hái: sang điểm 8 rồi bấm");
        check(r.mover.goals.size()==2&&dist(r.mover.goals[1].at,500,500)<=45.5&&dist(r.mover.goals[1].at,500,500)>=44,
              "đích tới điểm 8 cách điểm gather_reach");
        check(r.sent.back().second=="8","bấm điểm 8");
        r.bar(1);r.bag({{2504,2}});r.bar(2);
        c::TickResult last=c::TickResult::working;
        for(int i=0;i<4&&last!=c::TickResult::done;++i)last=r.tick();
        check(last==c::TickResult::done&&r.outcomes.size()==2&&r.outcomes[1].phase==c::RequestPhase::confirmed,"đủ 2 món: done");
        check(r.tick()!=c::TickResult::working&&r.clicks()==2,"xong thì không bấm nữa");
    }
    {   // Bị ngắt (Type 2 mà túi không tăng) hoặc server không chạy thanh: rejected, bấm lại; hỏng liên tiếp đủ
        // gather_fail_limit (2) thì failed.
        Rig r(55,140,100);r.plant(7,1552,100,100);
        check(r.gatherer->gather({55,1552,2504,5,"nhiệm vụ 199"}),"nhận việc");
        check(r.tick_until_click(1),"trong tầm: bấm ngay");
        r.bar(1);r.bar(2);r.tick();
        check(r.outcomes.empty(),"vừa dừng: chờ reply_ms xem túi có tăng không");
        r.tick(3100);
        check(r.outcomes.size()==1&&r.outcomes[0].phase==c::RequestPhase::rejected&&r.outcomes[0].server_observed&&
              r.outcomes[0].postcondition_verified,"Type 2 không tăng túi: rejected");
        check(r.tick_until_click(2),"bấm lại (chỉ còn điểm 7)");
        r.tick(3100);   // không có Type 1 trong reply_ms
        c::TickResult last=c::TickResult::working;
        for(int i=0;i<3&&last!=c::TickResult::failed;++i)last=r.tick();
        check(r.outcomes.size()==2&&r.outcomes[1].phase==c::RequestPhase::rejected,"không có Type 1 trong reply_ms: rejected");
        check(last==c::TickResult::failed&&r.gatherer->status().reason.find("2")!=std::string::npos&&r.clicks()==2,
              "hỏng 2 lần liên tiếp: failed, không bấm thêm");
        Rig ok(55,140,100,true,R"("gather_fail_limit":3)");ok.plant(7,1552,100,100);
        check(ok.gatherer->gather({55,1552,2504,5,"x"})&&ok.tick_until_click(1),"bấm");
        ok.tick(3100);ok.tick();
        check(ok.tick_until_click(2),"gather_fail_limit 3: hỏng một lần vẫn bấm lại");
    }
    {   // KiemTheMobile#283: thanh đã chạy mà mất gói báo dừng (Type 2). Túi không tăng: rejected, bấm lại; túi đã tăng: confirmed.
        Rig r(55,140,100);r.plant(7,1552,100,100);
        check(r.gatherer->gather({55,1552,2504,2,"nhiệm vụ 199"})&&r.tick_until_click(1),"bấm");
        r.bar(1);check(r.tick(600000)!=c::TickResult::failed,"quá hạn: không dừng");
        check(r.outcomes.size()==1&&r.outcomes[0].phase==c::RequestPhase::rejected,"túi không tăng: rejected");
        check(r.tick_until_click(2),"bấm lại");
        r.bar(1);r.bag({{2504,1}});r.tick(600000);
        check(r.outcomes.size()==2&&r.outcomes[1].phase==c::RequestPhase::confirmed&&r.gatherer->count_in_bag(2504)==1,"túi tăng: confirmed");
    }
    {   // Không thấy điểm nào: đi lần lượt tới chỗ đặt trong config (gần trước), ghé hết thì chờ mọc lại rồi vòng mới.
        Rig r;check(r.gatherer->gather({55,1552,2504,5,"nhiệm vụ 199"}),"nhận việc");
        for(int i=0;i<4&&r.mover.goals.size()<1;++i)r.tick();
        check(r.mover.goals.size()==1&&dist(r.mover.goals[0].at,100,100)<=45.5,"tới chỗ config gần nhất (100, 100)");
        for(int i=0;i<6&&r.mover.goals.size()<2;++i)r.tick();
        check(r.mover.goals.size()==2&&dist(r.mover.goals[1].at,500,500)<=45.5,"không thấy điểm: sang chỗ (500, 500)");
        for(int i=0;i<10;++i)r.tick();
        check(r.mover.goals.size()==2&&r.clicks()==0,"ghé hết: chờ respawn_ms, không đi lại ngay");
        r.tick(20000);for(int i=0;i<3;++i)r.tick();
        check(r.mover.goals.size()>=3&&(dist(r.mover.goals[2].at,500,500)<=45.5||dist(r.mover.goals[2].at,100,100)<=45.5),
              "hết respawn_ms: bắt đầu vòng mới, lại ghé chỗ config");
        r.plant(11,1552,520,480);
        check(r.tick_until_click(1,10)&&r.sent.back().second=="11","điểm mọc lại hiện ra: tới và bấm");
        Rig gone;check(gone.gatherer->gather({55,1548,2504,1,"x"}),"điểm 1548 không mọc lại");
        c::TickResult last=c::TickResult::working;
        for(int i=0;i<12&&last!=c::TickResult::failed;++i)last=gone.tick();
        check(last==c::TickResult::failed&&gone.clicks()==0,"mọi chỗ respawn_ms -100 mà không thấy: failed");
    }
    {   // Túi không nhận thêm vật phẩm: không bấm. Còn chồng 2504 chưa đầy thì bấm được dù hết ô.
        Rig r(55,140,100);r.w.receiver.world.character.role.set(25,I(1));r.bag({{999,1}});r.plant(7,1552,100,100);
        check(r.gatherer->gather({55,1552,2504,5,"x"}),"nhận việc");
        for(int i=0;i<4;++i)r.tick();
        check(r.clicks()==0&&r.gatherer->status().reason.find("túi đầy")!=std::string::npos,"túi đầy: không bấm, báo rõ");
        r.bag({{2504,1}});
        check(r.tick_until_click(1),"chồng 2504 chưa đầy: bấm");
    }
    {   // KiemTheMobile#284: đồ đang mặc không chiếm ô túi. 92 món trong túi, 10 món mặc, túi 100 ô: vẫn hái. 100 món trong túi: túi đầy.
        for(int carried:{92,99,100}){
            Rig r(55,140,100);r.w.receiver.world.character.role.set(25,I(100));r.plant(7,1552,100,100);
            std::vector<s::Object> rows;
            for(int i=0;i<carried+10;++i)rows.push_back(s::Object{{1,{I(7001+i)}},{2,{I(999)}},{3,{I(i<carried?-1:i-carried)}},{4,{I(0)}},
                {7,{I(0)}},{9,{I(1)}},{10,{I(1)}},{11,{I(0)}}});
            check(r.w.receiver.world.goods.storage.replace(0,rows),"ghi túi");
            check(r.gatherer->gather({55,1552,2504,5,"x"}),"nhận việc");
            for(int i=0;i<4&&r.clicks()==0;++i)r.tick();
            check(r.clicks()==(carried<100?1u:0u),"túi "+std::to_string(carried)+" món, mặc 10");
        }
    }
    {   // Bot ở map khác: đi sang map của điểm qua Mover.
        Rig r(6,100,100);check(r.gatherer->gather({55,1552,2504,5,"x"}),"nhận việc");
        r.tick();
        check(r.mover.goals.size()==1&&r.mover.goals[0].map==55&&r.clicks()==0,"giao Mover sang map 55");
        Rig no(6,100,100);no.mover.accept=false;check(no.gatherer->gather({55,1552,2504,5,"x"}),"nhận việc");
        check(no.tick()==c::TickResult::idle&&!no.gatherer->status().reason.empty(),"Mover từ chối: idle, báo lý do");
    }
    {   // stop() khi lần bấm đang chờ (nhiệm vụ thấy đủ số trước khi Gatherer kịp xác nhận, như chạy thật nhiệm vụ 199):
        // lần bấm vẫn đóng confirmed theo túi, receipt đúng vật phẩm, rồi idle.
        Rig r(55,140,100);r.plant(7,1552,100,100);r.bag({{2504,4}});
        check(r.gatherer->gather({55,1552,2504,5,"x"})&&r.tick_until_click(1),"bấm món thứ 5");
        r.bar(1);r.bar(2);r.bag({{2504,5}});
        r.gatherer->stop();
        check(r.tick()==c::TickResult::working&&r.outcomes.size()==1&&r.outcomes[0].phase==c::RequestPhase::confirmed&&
              r.receipts[0].find("item=2504;before=4;after=5")!=std::string::npos,"stop() rồi túi tăng: vẫn confirmed");
        check(r.tick()==c::TickResult::idle&&r.clicks()==1,"đóng xong: idle, không bấm thêm");
    }
    {   // Mất kết nối khi đang chờ thanh: đóng indeterminate, không gửi lại.
        Rig r(55,140,100);r.plant(7,1552,100,100);
        check(r.gatherer->gather({55,1552,2504,5,"x"})&&r.tick_until_click(1),"bấm");
        r.bar(1);
        std::vector<c::ProtocolOutcome> closed;
        r.gatherer->interrupted([&](const c::ProtocolOutcome& o,const c::SessionIdentity&,const std::string&,bool){closed.push_back(o);return true;});
        check(closed.size()==1&&closed[0].phase==c::RequestPhase::indeterminate,"interrupted: indeterminate");
        check(!r.gatherer->status().busy,"không còn chờ");
    }
    std::cout<<"gameplay-loot-gather=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-loot-gather=FAIL "<<e.what()<<"\n";return 1;}}
