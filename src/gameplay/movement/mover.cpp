// make_mover: đi tới một điểm, qua cổng hoặc NPC dịch chuyển nếu khác map. Chép logic di chuyển của
// src/worker/main_quest.hpp (begin_movement, tick_movement, nhánh Kind::move/Kind::portal) và GridSet/gates_from của
// QuestResources. Đường giữa các map chọn bằng plan_route (đi đường an toàn, AGENTS.md). Lưới, cổng, NPC và cấp quái
// dựng từ GameData (architecture §7), không có danh sách duyệt tay.
#include "contract/movement.hpp"
#include "journey.hpp"
#include "journey_policy.hpp"
#include "map_route.hpp"
#include "probe.hpp"
#include "route.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <bit>
#include <chrono>
#include <iostream>
#include <limits>
#include <mutex>
#include <set>

namespace ktmbot::gameplay::movement {
namespace {
namespace geo=ktmcore::gameplay;

std::int64_t server_ms(){
    const auto epoch=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return (epoch*10000+621355968000000000LL)/10000;   // như protocol::dotnet_ticks()/10000
}

// Lưới va chạm dựng lười theo map từ GameData (chép GridSet của main_quest.hpp, bỏ phần lưới đặt tay).
class Grids {
    std::shared_ptr<const contracts::GameData> data_;
    mutable std::mutex lock_;
    mutable std::map<int,std::shared_ptr<const Grid>> cache_;
public:
    explicit Grids(std::shared_ptr<const contracts::GameData> data):data_(std::move(data)){}
    const contracts::MapInfo* info(int map)const{return collision::info(data_.get(),map);}
    bool contains(int map)const{return info(map)!=nullptr;}
    std::shared_ptr<const Grid> at(int map)const{
        const auto* m=info(map);
        if(!m)throw std::out_of_range("map lacks collision metadata");
        std::lock_guard g(lock_);
        auto& grid=cache_[map];
        if(!grid)grid=std::make_shared<const Grid>(m->width,m->height,m->walkable);
        return grid;
    }
    std::vector<MapGate> gates(float tolerance)const{return collision::gates(data_.get(),tolerance);}
};

// Role đã chết theo snapshot server mới (thẻ 16 = sinh lực có mặt và <= 0). Thiếu thẻ thì không coi là chết.
bool role_dead(const contracts::CoreStateView& view){
    if(!view.fresh_for(view.session))return false;
    for(const auto& [key,value]:view.server_state->character.role.fields)if(key==16){
        const auto* n=std::get_if<std::int64_t>(&value.data);
        return n&&*n<=0;
    }
    return false;
}

class GridMover final : public Mover {
    enum class Kind {move,portal};
    struct Pending {
        contracts::ProtocolRequest request;
        Kind kind=Kind::move;
        int map=0;
        geo::Position target{};
        std::optional<MapGate> gate;
        bool reloading=false,portal_reply=false,portal_entered=false,portal_invalid=false;
        PositionProbe probe;   // chặng đi: hỏi vị trí server cùng phiên khi hết thời gian dự trù (probe.hpp)
    };
    struct Journey {
        std::uint64_t window_ms=0,retry_at=0;
        int map=0;
        geo::Position target{};
        bool await_reload=false;
        MovementPolicy recovery{};   // khóa stuck_* lúc bắt đầu hành trình: đổi config không đổi hành trình đang đi
        std::uint64_t probe_ms=0;    // reply_ms lúc bắt đầu: chờ server trả vị trí cùng phiên
    };
    std::shared_ptr<const contracts::GameData> data_;
    Grids grids_;
    // Config hành vi (config/README.md): đọc ở mỗi quyết định, không chép ra biến có giá trị mặc định.
    std::shared_ptr<const contracts::BehaviorConfig> config_;
    std::vector<MapGate> gates_;   // cổng đã kiểm theo arrival_tolerance gates_tolerance_
    float gates_tolerance_=-1;
    std::optional<MoveGoal> goal_;
    bool arrived_=false;
    std::optional<Pending> pending_;
    std::optional<MovementSession> journey_;
    std::optional<Journey> context_;
    std::uint64_t sequence_=0,last_now_=0;
    int map_=0,level_=0;
    bool failed_=false;
    std::string reason_;
    // Map bot đã chết khi đi xuyên qua (không phải map đích) -> cấp lúc chết. Chặng sau tránh đi xuyên qua map đó khi
    // cấp chưa vượt cấp lúc chết, nếu còn đường khác (dữ liệu quan sát từ server, không phải danh sách tay).
    std::map<int,int> deaths_;
    std::string last_route_;
    std::uint64_t generation_=0;
    // Cạnh NPC vừa hỏng (main-travel=REJECTED): bỏ tới khi đổi cấp hoặc đăng nhập lại.
    std::set<TravelBan> banned_;
    int banned_level_=0;
    std::uint64_t banned_generation_=0;
    // Server không mở hội thoại khi NPC xa hơn 5400 (KT_TCPHandler_NPCAndItem.cs:88-99); bot đứng gần như build/economy.
    static constexpr float npc_reach=400;
    static constexpr const char* no_config="chưa nhận config hành vi (set_behavior_config)";
    // Hai lần trả lời hội thoại cách nhau dưới KTGlobal.DialogClickDelay = 500 ms thì server bỏ qua (KTGlobal.cs:300);
    // chừa 100 ms cho độ trễ mạng.
    static constexpr std::uint64_t dialog_gap_ms=600;
    // Hộp thoại NPC server vừa mở (50005). Lựa chọn trên dây là -AddSelection (Lua_NPCDialog.cs:52-59).
    struct Menu {
        std::int64_t conversation=-1,actor=-1;
        std::set<std::int64_t> choices;
        std::uint64_t serial=0;
        contracts::SessionIdentity session;
    };
    std::optional<Menu> menu_;
    std::uint64_t serial_=0;
    // Chặng NPC dịch chuyển đang làm: một ý định movement.travel từ lúc bấm NPC tới khi server xác nhận map mới.
    struct Travel {
        RouteLeg leg;
        contracts::ProtocolRequest request;
        std::int64_t actor=-1;
        std::size_t next=0;                     // số lựa chọn đã trả lời
        std::uint64_t answered=0,last_send=0,deadline=0;
        std::optional<ktmcore::serialization::Object> forced;   // gói 162 server gửi sau ChangeScene
        int forced_map=0;
        std::int64_t forced_x=-1,forced_y=-1;
        bool forced_sent=false,transfer=false,invalid=false,entered=false,reloading=false;
    };
    std::optional<Travel> travel_;
    std::optional<std::pair<TravelBan,std::uint64_t>> waiting_npc_;   // chặng NPC đang chờ thấy NPC: cạnh, từ lúc

    std::uint64_t move_wait_ms()const{return std::uint64_t(config_->integer("move_wait_ms"));}
    std::uint64_t reply_ms()const{return std::uint64_t(config_->integer("reply_ms"));}
    int search_limit()const{return int(config_->integer("search_limit"));}
    MoveLimits limits()const{
        MoveLimits l;l.max_waypoints=std::size_t(config_->integer("max_waypoints"));
        l.origin_tolerance=float(config_->number("origin_tolerance"));l.arrival_tolerance=float(config_->integer("arrival_tolerance"));
        return l;
    }
    // Hành trình tự gỡ kẹt (khóa stuck_*): nullopt khi stuck_recovery tắt (đi như trước, không tìm lại đường).
    std::optional<MovementPolicy> recovery()const{
        if(!config_->flag("stuck_recovery"))return {};
        return MovementPolicy{std::uint32_t(config_->integer("stuck_max_repaths")),
            std::uint64_t(config_->integer("stuck_reload_timeout_ms")),std::uint64_t(config_->integer("stuck_retry_ms"))};
    }
    // Đi đường an toàn: khóa route_*; cấp và map tránh điền lúc lập đường.
    RouteRules rules(int level)const{
        return RouteRules{.level=level,.danger_margin=int(config_->integer("route_danger_margin")),
                          .travel=config_->flag("route_travel"),.max_travel_price=config_->integer("route_travel_max_price"),
                          .avoid=avoided(level)};
    }
    const std::vector<MapGate>& gates(){
        const float t=limits().arrival_tolerance;
        if(t!=gates_tolerance_){gates_=grids_.gates(t);gates_tolerance_=t;}
        return gates_;
    }
    float tolerance()const{return goal_&&goal_->tolerance>0?float(goal_->tolerance):limits().arrival_tolerance;}
    // MoveGoal.why: "task=<id> <phần còn lại>" giữ dòng log cũ "main-step=QUEUED task=<id> kind=move <phần còn lại>".
    std::string head()const{
        const auto& why=goal_?goal_->why:std::string{};
        if(why.starts_with("task=")){const auto sp=why.find(' ');return why.substr(0,sp);}
        return "task=0";
    }
    std::string tail()const{
        const auto& why=goal_?goal_->why:std::string{};
        if(why.starts_with("task=")){const auto sp=why.find(' ');return sp==std::string::npos?"":why.substr(sp+1);}
        return why;
    }
    std::string label(const char* kind)const{
        auto t=tail();return head()+" kind="+kind+(t.empty()?"":" "+t);
    }
    std::string purpose()const{return goal_?goal_->why:std::string{};}
    void fail(std::string why){
        if(failed_)return;
        failed_=true;reason_=std::move(why);std::cout<<"main-quest=FAIL reason="<<reason_<<"\n"<<std::flush;
    }
    bool unresolved(const contracts::FinishIntent& finish,std::string reason="mainline lost receipt; no replay"){
        if(!pending_||!finish)return false;
        return finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},pending_->request.session,reason,false);
    }
    // Hạn của ý định đi: thời gian dự trù của đường, chờ server trả vị trí (probe.hpp, reply_ms), rồi chờ đăng nhập lại.
    static std::optional<std::uint64_t> move_deadline(std::uint64_t now,std::uint64_t wait,std::uint64_t probe,std::uint64_t reload){
        if(!now||!wait||!probe||!reload||now>UINT64_MAX-wait||now+wait>UINT64_MAX-probe||
           now+wait+probe>UINT64_MAX-reload)return {};
        return now+wait+probe+reload;
    }
    std::string intent(const GameIo& io,const char* op){
        return "main-"+std::to_string(io.view.session.lease_epoch)+"-"+
            std::to_string(io.view.session.connection_generation)+"-"+std::to_string(++sequence_)+"-"+op;
    }
    contracts::StartIntent journey_start(const contracts::StartIntent& start,std::uint64_t now)const{
        const auto why=purpose();
        return [start,now,why](const contracts::ProtocolRequest& request,const std::string& before){
            if(!start)return false;
            return start(request,"purpose="+why+";started-ms="+std::to_string(now)+
                ";deadline-ms="+std::to_string(request.deadline_monotonic_ms)+";"+before);
        };
    }
    contracts::FinishIntent journey_finish(const contracts::FinishIntent& finish,std::uint64_t now)const{
        const auto why=purpose();
        return [finish,now,why](const contracts::ProtocolOutcome& outcome,const contracts::SessionIdentity& authority,
                               const std::string& receipt,bool reconciled){
            if(!finish)return false;
            const auto evidence=reconciled?"server move purpose="+why+";confirmed-ms="+std::to_string(now)+";"+receipt:receipt;
            return finish(outcome,authority,evidence,reconciled);
        };
    }
    void leg_done(const GameIo& io){
        journey_.reset();context_.reset();pending_.reset();travel_.reset();reason_.clear();
        if(!goal_)return;
        const auto& role=io.view.server_state->character.role;
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        if(int(role.number(12))==goal_->map&&(here-geo::Position{float(goal_->at.x),float(goal_->at.y)}).length()<=tolerance()){
            arrived_=true;goal_.reset();
        }
    }
    TickResult tick_journey(GameIo& io){
        const auto& view=io.view;const auto now=io.now_ms;
        // Nhịp đầu tiên thấy thế hệ kết nối mới sau khi socket cũ đóng thay cho móc fresh104 của đường cũ.
        if(context_->await_reload&&view.fresh_for(view.session)&&journey_->request()&&
           view.session.connection_generation>journey_->request()->session.connection_generation){
            context_->await_reload=false;
            const auto request=*journey_->request();
            if(!journey_->reloaded(view,now,journey_finish(io.finish,now))){
                fail(journey_->reason().empty()?"fresh104 lacks authorized movement disconnect":journey_->reason());
                return TickResult::failed;
            }
            if(journey_->cancelled()||journey_->needs_replan())
                std::cout<<"main-step=RECONCILED "<<head()<<" kind=move result="
                    <<(journey_->cancelled()?"cancel":"nonarrival")<<" generation="<<view.session.connection_generation
                    <<" intent="<<request.intent_id<<"\n"<<std::flush;
            if(journey_->needs_replan())context_->retry_at=now+context_->recovery.retry_delay_ms;
            if(journey_->failed()){fail(journey_->reason());return TickResult::failed;}
        }
        if(context_->await_reload)return TickResult::working;
        const auto action=journey_->tick(view,io.budget,io.schema,server_ms(),now,journey_finish(io.finish,now),io.send);
        if(journey_->failed()){fail(journey_->reason());return TickResult::failed;}
        if(action.reload)return TickResult::reload;
        if(journey_->arrived()){
            std::cout<<"main-step=CONFIRMED "<<head()<<" kind=move generation="<<view.session.connection_generation<<"\n"<<std::flush;
            leg_done(io);return arrived_?TickResult::done:TickResult::idle;
        }
        if(journey_->cancelled()){leg_done(io);return TickResult::idle;}
        if(!journey_->needs_replan()||now<context_->retry_at||!io.budget.can_dispatch(view))return TickResult::working;
        if(!grids_.contains(context_->map)||sequence_==UINT64_MAX){fail("movement replan metadata or intent budget unavailable");return TickResult::failed;}
        const auto deadline=move_deadline(now,context_->window_ms,context_->probe_ms,context_->recovery.reload_timeout_ms);
        if(!deadline){fail("movement replan deadline overflow");return TickResult::failed;}
        auto plan=plan_move(view,io.budget,terrain(grids_.at(context_->map),search_limit()),context_->target,
                            limits(),io.schema,now,*deadline,intent(io,"move-repath"));
        const auto wait=plan.command?route_wait_ms(plan.command->route_distance,
            view.server_state->character.role.number(50),move_wait_ms()):std::nullopt;
        if(!plan.command||!wait||*wait>context_->window_ms){
            fail("fresh movement replan exceeds original conservative route window or collision policy");return TickResult::failed;
        }
        const auto request=plan.command->request;
        if(!journey_->replan(std::move(*plan.command),view,io.budget,io.schema,now,
                             journey_start(io.start,now),journey_finish(io.finish,now),io.send)){
            fail(journey_->reason());return TickResult::failed;
        }
        std::cout<<"main-step=QUEUED "<<head()<<" kind=move repath="<<journey_->repaths()
                 <<" intent="<<request.intent_id<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        return TickResult::working;
    }
    TickResult tick_pending(GameIo& io){
        auto& p=*pending_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& s=p.request.session;
        if(!(s.bot_id==view.session.bot_id&&s.world_id==view.session.world_id&&s.role_id==view.session.role_id&&
             s.lease_epoch==view.session.lease_epoch)){fail("pending task authority changed");return TickResult::failed;}
        if(!io.budget.can_dispatch(view))return TickResult::working;
        const bool newer=view.session.connection_generation>p.request.session.connection_generation;
        const auto& role=view.server_state->character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        bool proof=false;
        if(p.kind==Kind::move){
            if(p.reloading&&newer){
                proof=map==p.map&&(here-p.target).length()<=limits().arrival_tolerance;
                if(!proof){fail("fresh role position did not reach goal; no replay");return TickResult::failed;}
            }else if(now>=p.request.deadline_monotonic_ms&&!p.reloading){
                // Hết thời gian dự trù: hỏi vị trí server cùng phiên trước (probe.hpp); tới đích thì xác nhận luôn.
                if(!p.probe.was_sent()){
                    auto probe=position_probe(io.schema,view.session.role_id,role.number(13),role.number(14));
                    if(!probe||now>UINT64_MAX-reply_ms()){fail("core position probe unavailable");return TickResult::failed;}
                    p.probe.sent(now+reply_ms());
                    if(!io.send(probe->command,probe->body)){(void)unresolved(io.finish);fail("send failed; no replay");return TickResult::failed;}
                    return TickResult::working;
                }
                const auto& r=p.probe.answer();
                proof=r&&map==p.map&&r->x==role.number(13)&&r->y==role.number(14)&&
                      (here-p.target).length()<=limits().arrival_tolerance;
                if(!proof&&(r||p.probe.expired(now))){
                    if(!unresolved(io.finish)){fail("movement journal update rejected");return TickResult::failed;}
                    p.reloading=true;return TickResult::reload;
                }
            }
        }else{
            if(p.portal_invalid||!p.gate){(void)unresolved(io.finish);fail("invalid portal reply; no replay");return TickResult::failed;}
            if(p.reloading&&newer){
                proof=reconciled_portal_entry(p.request,view,p.map,p.gate->gate);
                if(!proof){fail("fresh role snapshot does not prove portal exit; no replay");return TickResult::failed;}
            }else if(now>=p.request.deadline_monotonic_ms&&!p.reloading){
                if(!unresolved(io.finish)){fail("portal journal update rejected");return TickResult::failed;}
                p.reloading=true;return TickResult::reload;
            }
        }
        if(!proof)return TickResult::working;
        const char* kind=p.kind==Kind::move?"move":"portal";
        std::string evidence=std::string("server ")+kind+" purpose="+purpose()+";map="+std::to_string(map)+
            ";xp="+std::to_string(role.number(9))+";level="+std::to_string(role.number(5));
        if(p.kind==Kind::move)evidence+=";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            (newer?"":";same-socket 161 answered C107 probe origin=-1,-1");
        else evidence+=";from="+std::to_string(p.map)+";gate="+std::to_string(p.gate->gate.id)+";x="+std::to_string(role.number(13))+
            ";y="+std::to_string(role.number(14))+";same-socket="+std::to_string(p.portal_entered);
        if(!io.finish({p.request,contracts::RequestPhase::confirmed,true,true},view.session,evidence,newer)){
            fail("journal receipt rejected");return TickResult::failed;
        }
        std::cout<<"main-step=CONFIRMED "<<head()<<" kind="<<kind<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        if(p.kind==Kind::portal)std::cout<<"main-portal=PASS "<<head()<<" from="<<p.map<<" to="<<map
            <<" entry="<<role.number(13)<<","<<role.number(14)<<" same-socket="<<p.portal_entered
            <<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        leg_done(io);
        return arrived_?TickResult::done:TickResult::idle;
    }
    std::set<int> avoided(int level)const{
        std::set<int> out;
        for(const auto& [map,at]:deaths_)if(level<=at)out.insert(map);
        return out;
    }
    // Lập đường từ map đang đứng: cổng đã kiểm (gates_) và NPC dịch chuyển, tránh map vừa chết và cạnh NPC vừa hỏng.
    RoutePlan route_for(int map,geo::Position here,int level,std::uint64_t generation,int goal){
        if(level!=banned_level_||generation!=banned_generation_){banned_.clear();banned_level_=level;banned_generation_=generation;}
        const auto rules=this->rules(level);
        const std::vector<int> goals{goal};
        return plan_route_on(*data_,gates(),map,{int(here.x),int(here.y)},goals,rules,banned_);
    }
    // main-route=PLAN maps=6>1>38 legs=npc,gate; còn phải qua map nguy hiểm thì UNSAFE và vẫn đi (owner chưa chốt từ chối).
    // Map vừa chết đang tránh (route_for) in thêm " avoid=50,..." để thấy đường vòng.
    void note_plan(const RoutePlan& route,int level){
        std::string maps,legs,unsafe,avoid;
        for(auto m:avoided(level))avoid+=(avoid.empty()?" avoid=":",")+std::to_string(m);
        int strongest=0;
        for(auto m:route.maps)maps+=(maps.empty()?"":">")+std::to_string(m);
        for(const auto& l:route.legs)legs+=std::string(legs.empty()?"":",")+(l.kind==LegKind::gate?"gate":"npc");
        for(auto m:route.unsafe_maps){
            unsafe+=(unsafe.empty()?"":",")+std::to_string(m);
            strongest=std::max(strongest,strongest_ordinary(*data_,m));
        }
        const auto line=unsafe.empty()?"main-route=PLAN maps="+maps+" legs="+legs+avoid+" "+head():
            "main-route=UNSAFE maps="+maps+" legs="+legs+" unsafe="+unsafe+" reason=strongest="+std::to_string(strongest)+avoid+" "+head();
        if(line!=last_route_){std::cout<<line<<"\n"<<std::flush;last_route_=line;}
    }
    std::string edge(const RouteLeg& leg)const{
        return "npc="+std::to_string(leg.npc)+" from="+std::to_string(leg.from_map)+" to="+std::to_string(leg.to_map);
    }
    void ban(const RouteLeg& leg){banned_.insert({leg.from_map,leg.npc,leg.to_map});}
    // Cạnh NPC hỏng khi chưa gửi gì (NPC không hiện): log, bỏ cạnh, nhịp sau lập lại đường.
    TickResult skip_edge(const RouteLeg& leg,const std::string& why){
        std::cout<<"main-travel=REJECTED "<<edge(leg)<<" reason="<<why<<" "<<head()<<"\n"<<std::flush;
        ban(leg);reason_.clear();return TickResult::working;
    }
    bool unresolved_travel(const contracts::FinishIntent& finish){
        if(!travel_||!finish)return false;
        return finish({travel_->request,contracts::RequestPhase::indeterminate,false,false},travel_->request.session,
                      "travel lost receipt; no replay",false);
    }
    std::string where(const contracts::CoreStateView& view)const{
        const auto& role=view.server_state->character.role;
        return ";map="+std::to_string(role.number(12))+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";level="+std::to_string(role.number(5));
    }
    // Server trả lời nhưng không đổi map (hộp thoại nhiệm vụ, thiếu lựa chọn, không có 162...): đóng rejected theo
    // snapshot, bỏ cạnh, giữ mục tiêu để nhịp sau lập đường khác. Không failed vì một cạnh NPC hỏng.
    TickResult reject_travel(GameIo& io,const std::string& why,bool reconciled=false){
        auto& t=*travel_;
        const auto receipt="server travel rejected purpose="+purpose()+";reason="+why+";npc="+std::to_string(t.leg.npc)+
            ";from="+std::to_string(t.leg.from_map)+";to="+std::to_string(t.leg.to_map)+";answered="+std::to_string(t.next)+where(io.view);
        if(!io.finish({t.request,contracts::RequestPhase::rejected,true,true},io.view.session,receipt,reconciled)){
            fail("travel journal update rejected");return TickResult::failed;
        }
        const auto leg=t.leg;travel_.reset();
        return skip_edge(leg,why);
    }
    // Đi tới NPC dịch chuyển rồi bấm (50004). Server chỉ kiểm khoảng cách ở bước bấm.
    TickResult npc_leg(GameIo& io,const RouteLeg& leg){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& world=*view.server_state;const auto& role=world.character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const geo::Position spot{float(leg.at.x),float(leg.at.y)};
        const TravelBan key{leg.from_map,leg.npc,leg.to_map};
        if((here-spot).length()>npc_reach){
            waiting_npc_.reset();
            const auto target=approach(map,spot);
            if(!target)return skip_edge(leg,"npc-unreachable");
            return start_move(io,map,here,*target);
        }
        std::int64_t actor=-1;float best=npc_reach;
        for(const auto& [id,npc]:world.population.residents)if(npc&&npc->number(2)==leg.npc){
            const geo::Position p{float(npc->number(5)),float(npc->number(6))};
            if(const auto d=(p-here).length();d<=best){best=d;actor=id;}
        }
        if(actor<0){
            if(!waiting_npc_||waiting_npc_->first!=key)waiting_npc_={key,now};
            if(now-waiting_npc_->second>=reply_ms()){waiting_npc_.reset();return skip_edge(leg,"npc-not-visible");}
            reason_="waiting for travel NPC "+std::to_string(leg.npc)+" to be visible";
            return TickResult::working;
        }
        waiting_npc_.reset();
        Travel t;t.leg=leg;t.actor=actor;
        t.request={view.session,"movement.travel",intent(io,"travel"),now+reply_ms()*(leg.selections.size()+3),true};
        if(!t.request.valid()){fail("invalid travel authority");return TickResult::failed;}
        std::string selections;
        for(int s:leg.selections)selections+=(selections.empty()?"":",")+std::to_string(s);
        const auto before=purpose()+where(view)+";npc="+std::to_string(leg.npc)+";actor="+std::to_string(actor)+
            ";selections="+selections+";to-map="+std::to_string(leg.to_map)+";arrive-x="+std::to_string(leg.arrive.x)+
            ";arrive-y="+std::to_string(leg.arrive.y)+";price="+std::to_string(leg.price)+";currency="+leg.currency;
        if(!io.start(t.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        t.answered=serial_;t.last_send=now;t.deadline=now+reply_ms();
        travel_=std::move(t);
        if(ktmcore::session::perform(io.receiver,io.schema,{ktmcore::session::PlayAction::Kind::talk,actor},io.send)!=
           ktmcore::session::ActionResult::sent){
            (void)unresolved_travel(io.finish);fail("send failed; no replay");return TickResult::failed;
        }
        std::cout<<"main-step=QUEUED "<<label("travel")<<" "<<edge(leg)<<"\n"<<std::flush;
        return TickResult::working;
    }
    // Điểm đứng để bấm NPC: chính vị trí NPC nếu đi được, không thì ô đi được gần nhất trong tầm bấm.
    std::optional<geo::Position> approach(int map,geo::Position spot)const{
        const auto* info=grids_.info(map);
        if(!info)return {};
        if(collision::walkable(*info,spot))return spot;
        std::optional<geo::Position> best;float distance=std::numeric_limits<float>::max();
        const int reach=int(npc_reach)-40;
        for(int dx=-reach;dx<=reach;dx+=20)for(int dy=-reach;dy<=reach;dy+=20){
            const geo::Position p{spot.x+float(dx),spot.y+float(dy)};
            const auto d=(p-spot).length();
            if(d<=float(reach)&&d<distance&&collision::walkable(*info,p)){best=p;distance=d;}
        }
        return best;
    }
    // Sau khi đăng nhập lại (đổi map xong hoặc mất kết nối giữa chặng): đối chiếu snapshot mới, không gửi lại gì.
    TickResult reconcile_travel(GameIo& io){
        auto& t=*travel_;const auto& view=io.view;
        const auto& role=view.server_state->character.role;
        const int map=int(role.number(12));
        if(t.forced&&map==t.forced_map&&(t.forced_x<0||t.forced_y<0||(role.number(13)==t.forced_x&&role.number(14)==t.forced_y))){
            const auto receipt="server travel purpose="+purpose()+";npc="+std::to_string(t.leg.npc)+";from="+
                std::to_string(t.leg.from_map)+";to="+std::to_string(map)+";entered="+std::to_string(t.entered)+where(view);
            if(!io.finish({t.request,contracts::RequestPhase::confirmed,true,true},view.session,receipt,true)){
                fail("travel journal receipt rejected");return TickResult::failed;
            }
            std::cout<<"main-step=CONFIRMED "<<head()<<" kind=travel generation="<<view.session.connection_generation<<"\n"<<std::flush;
            std::cout<<"main-travel=PASS npc="<<t.leg.npc<<" from="<<t.leg.from_map<<" to="<<map<<" entry="<<role.number(13)<<","
                     <<role.number(14)<<" "<<head()<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
            if(map!=t.leg.to_map){
                std::cout<<"main-travel=REJECTED "<<edge(t.leg)<<" reason=destination-differs actual="<<map<<" "<<head()<<"\n"<<std::flush;
                ban(t.leg);
            }
            leg_done(io);
            return arrived_?TickResult::done:TickResult::idle;
        }
        if(map==t.leg.from_map)return reject_travel(io,t.forced?"map-change-not-completed":"interrupted-before-map-change",true);
        fail("fresh role snapshot does not prove travel destination; no replay");
        return TickResult::failed;
    }
    // Chặng NPC: trả lời lần lượt selections (50006), rồi trả lời gói đổi map 162 của server bằng 123 như hồi sinh.
    TickResult tick_travel(GameIo& io){
        auto& t=*travel_;const auto& view=io.view;const auto now=io.now_ms;
        const auto& s=t.request.session;
        const bool same=contracts::same_authority(s,view.session);
        const bool newer=s.bot_id==view.session.bot_id&&s.world_id==view.session.world_id&&s.role_id==view.session.role_id&&
            s.lease_epoch==view.session.lease_epoch&&view.session.connection_generation>s.connection_generation;
        if(!same&&!newer){fail("travel authority changed");return TickResult::failed;}
        if(!view.fresh_for(view.session))return TickResult::working;
        if(newer){
            if(!t.reloading){fail("travel generation changed without reconciliation");return TickResult::failed;}
            return reconcile_travel(io);
        }
        if(t.reloading)return TickResult::working;
        if(t.invalid)return reject_travel(io,"map-change-rejected");
        const auto& world=*view.server_state;
        if(t.forced){
            if(!t.forced_sent){
                if(!world.transition.waiting()){fail("travel map change state lost before response");return TickResult::failed;}
                auto body=ktmcore::serialization::encode_message(io.schema,"scmap_change",*t.forced);
                if(!body){(void)unresolved_travel(io.finish);fail("ktmcore map change layout unavailable");return TickResult::failed;}
                if(!io.send(123,*body)){(void)unresolved_travel(io.finish);fail("send failed; no replay");return TickResult::failed;}
                t.forced_sent=true;t.deadline=now+reply_ms();
                std::cout<<"main-travel-map=QUEUED "<<edge(t.leg)<<" map="<<t.forced_map<<" "<<head()<<"\n"<<std::flush;
                return TickResult::working;
            }
            if(t.transfer||now<t.deadline)return TickResult::working;   // chờ worker vào map mới (region_entry)
            if(!unresolved_travel(io.finish)){fail("travel journal update rejected");return TickResult::failed;}
            t.reloading=true;return TickResult::reload;
        }
        if(t.next<t.leg.selections.size()){
            const bool fresh=menu_&&menu_->serial>t.answered&&menu_->actor==t.actor&&contracts::same_authority(menu_->session,view.session);
            if(!fresh)return now>=t.deadline?reject_travel(io,t.next==0?"no-dialog":"no-next-dialog"):TickResult::working;
            if(now<t.last_send+dialog_gap_ms)return TickResult::working;
            const auto choice=-std::int64_t(t.leg.selections[t.next]);
            // Hộp thoại không có lựa chọn của Lua: NPC đang mở hộp thoại nhiệm vụ (KT_TCPHandler_NPCAndItem.cs:139-142).
            if(!menu_->choices.contains(choice))return reject_travel(io,t.next==0?"dialog-not-lua":"selection-missing");
            auto packet=world.dialog_reply(io.schema,{menu_->conversation,menu_->actor,{}},choice,-1);
            if(!packet)return reject_travel(io,"core-rejected-selection");
            if(!io.send(packet->command,packet->body)){(void)unresolved_travel(io.finish);fail("send failed; no replay");return TickResult::failed;}
            t.answered=menu_->serial;t.last_send=now;t.deadline=now+reply_ms();++t.next;
            return TickResult::working;
        }
        return now>=t.deadline?reject_travel(io,"no-map-change"):TickResult::working;
    }
    // Role chết giữa lúc đi: server bỏ đường đi khi chết (KPlayer_Events: KTPlayerStoryBoardEx.Remove) và bỏ gói di
    // chuyển của role chết (KT_TCPHandler_Moving). Đóng ý định đang chờ bằng snapshot server (rejected, hoặc confirmed
    // nếu cổng đã đưa sang map đích), bỏ mục tiêu, trả idle để Survival nắm quyền hồi sinh. Không phải lỗi của bộ não.
    TickResult on_death(GameIo& io){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;
        const int map=int(role.number(12));
        const auto where=";map="+std::to_string(map)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";hp="+std::to_string(role.number(16))+";level="+std::to_string(role.number(5));
        if(travel_){
            auto& t=*travel_;
            const auto& s=t.request.session;
            const bool same=contracts::same_authority(s,view.session);
            const bool newer=s.bot_id==view.session.bot_id&&s.world_id==view.session.world_id&&s.role_id==view.session.role_id&&
                s.lease_epoch==view.session.lease_epoch&&view.session.connection_generation>s.connection_generation;
            if(!same&&!newer){fail("travel authority changed");return TickResult::failed;}
            const bool reached=t.forced&&map==t.forced_map;
            const auto evidence="server travel role-dead purpose="+purpose()+where+";npc="+std::to_string(t.leg.npc)+
                (reached?";reached=1":";reached=0;ChangeScene ignores dead role");
            if(!io.finish({t.request,reached?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected,true,true},
                          view.session,evidence,newer)){
                fail("movement death journal update rejected");return TickResult::failed;
            }
            travel_.reset();
        }else if(journey_){
            if(!journey_->died(view,now,journey_finish(io.finish,now))){
                fail(journey_->reason().empty()?"movement death reconciliation rejected":journey_->reason());return TickResult::failed;
            }
        }else if(pending_){
            auto& p=*pending_;
            const bool same=contracts::same_authority(p.request.session,view.session);
            const auto& s=p.request.session;
            const bool newer=s.bot_id==view.session.bot_id&&s.world_id==view.session.world_id&&s.role_id==view.session.role_id&&
                s.lease_epoch==view.session.lease_epoch&&view.session.connection_generation>s.connection_generation;
            if(!same&&!newer){fail("pending task authority changed");return TickResult::failed;}
            bool reached=false;
            if(p.kind==Kind::portal)reached=p.gate&&map==p.gate->gate.destination;
            else reached=map==p.map&&(geo::Position{float(role.number(13)),float(role.number(14))}-p.target).length()<=limits().arrival_tolerance;
            const char* kind=p.kind==Kind::move?"move":"portal";
            const auto evidence=std::string("server ")+kind+" role-dead purpose="+purpose()+where+
                (reached?";reached=1":";reached=0;server drops route and movement of dead role");
            if(!io.finish({p.request,reached?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected,true,true},
                          view.session,evidence,newer)){
                fail("movement death journal update rejected");return TickResult::failed;
            }
        }
        if(goal_&&map!=goal_->map&&map>0){
            auto& at=deaths_[map];at=std::max(at,int(role.number(5)));
        }
        const auto task=head();
        journey_.reset();context_.reset();pending_.reset();goal_.reset();arrived_=false;
        reason_="role died during movement; survival owns revival";
        std::cout<<"main-move=DEAD "<<task<<" "<<where.substr(1)<<" reason="<<reason_<<"\n"<<std::flush;
        return TickResult::idle;
    }
    // Đi trên lưới map hiện tại tới target (chép nhánh Kind::move của đường cũ).
    TickResult start_move(GameIo& io,int map,geo::Position here,geo::Position target){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;
        Pending p;p.map=map;p.target=target;
        auto plan=plan_move(view,io.budget,terrain(grids_.at(map),search_limit()),target,limits(),
                            io.schema,now,now+move_wait_ms(),intent(io,"move"));
        if(!plan.command){reason_=plan.result.reason;goal_.reset();return TickResult::idle;}
        auto wait=route_wait_ms(plan.command->route_distance,role.number(50),move_wait_ms());
        if(!wait&&role.number(50)>0){
            // Đường dài hơn một lần đi được phép: đi tới điểm xa nhất còn kịp trên chính đường đó,
            // nhịp sau lập đường tiếp từ chỗ mới (goal_ vẫn giữ).
            const auto leg=route_leg(plan.command->path,route_reach(role.number(50),move_wait_ms()));
            const auto& grid=grids_.at(map);
            if(leg&&(*leg-here).length()>limits().arrival_tolerance){
                auto part=plan_move(view,io.budget,terrain(grid,search_limit()),*leg,limits(),
                                    io.schema,now,now+move_wait_ms(),intent(io,"move"));
                if(part.command){
                    wait=route_wait_ms(part.command->route_distance,role.number(50),move_wait_ms());
                    if(wait){
                        std::cout<<"main-move-leg "<<head()<<" total="<<plan.command->route_distance
                                 <<" leg="<<part.command->route_distance<<"\n"<<std::flush;
                        target=*leg;plan=std::move(part);p.target=target;
                    }
                }
            }
        }
        if(!wait||now>UINT64_MAX-*wait){reason_="route duration exceeds bounded movement policy or speed unknown";goal_.reset();return TickResult::idle;}
        std::cout<<"main-move-budget "<<head()<<" distance="<<plan.command->route_distance
                 <<" speed="<<role.number(50)<<" wait-ms="<<*wait<<"\n"<<std::flush;
        p.kind=Kind::move;p.request=plan.command->request;p.request.deadline_monotonic_ms=now+*wait;
        if(const auto recovery=this->recovery()){
            if(!limits().valid()||limits().arrival_tolerance>double(UINT32_MAX)||
               std::floor(limits().arrival_tolerance)!=limits().arrival_tolerance){
                fail("movement recovery policy or journey slot unavailable");return TickResult::failed;
            }
            const auto deadline=move_deadline(now,*wait,reply_ms(),recovery->reload_timeout_ms);
            if(!deadline){fail("movement route and reload deadline budget unavailable");return TickResult::failed;}
            auto command=std::move(*plan.command);command.request.deadline_monotonic_ms=*deadline;
            journey_.emplace();context_=Journey{*wait,0,map,target,false,*recovery,reply_ms()};
            const MovementRecoveryPolicy policy{*wait,recovery->reload_timeout_ms,
                recovery->retry_delay_ms,recovery->max_repaths,std::uint32_t(limits().arrival_tolerance),reply_ms()};
            if(!journey_->begin(std::move(command),policy,view,io.budget,io.schema,now,
                                journey_start(io.start,now),journey_finish(io.finish,now),io.send)){
                fail(journey_->reason());return TickResult::failed;
            }
            std::cout<<"main-step=QUEUED "<<label("move")<<"\n"<<std::flush;
            return TickResult::working;
        }
        auto before=purpose()+";map="+std::to_string(map)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";target-x="+std::to_string(int(target.x))+";target-y="+std::to_string(int(target.y));
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        const auto packet=plan.command->packet;
        pending_=std::move(p);
        if(!io.send(packet.command,packet.body)){(void)unresolved(io.finish);fail("send failed; no replay");return TickResult::failed;}
        std::cout<<"main-step=QUEUED "<<label("move")<<"\n"<<std::flush;
        return TickResult::working;
    }
    TickResult plan_leg(GameIo& io){
        const auto& view=io.view;const auto now=io.now_ms;
        const auto& role=view.server_state->character.role;
        const int map=int(role.number(12));
        const geo::Position here{float(role.number(13)),float(role.number(14))};
        const geo::Position goal{float(goal_->at.x),float(goal_->at.y)};
        if(map==goal_->map&&(here-goal).length()<=tolerance()){arrived_=true;goal_.reset();reason_.clear();return TickResult::done;}
        if(!grids_.contains(map)){reason_="current map lacks verified collision metadata";goal_.reset();return TickResult::idle;}
        geo::Position target=goal;
        const MapGate* travel=nullptr;
        if(map!=goal_->map){
            const auto route=route_for(map,here,int(role.number(5)),view.session.connection_generation,goal_->map);
            if(route.legs.empty()){
                reason_="target not reachable through verified level-eligible gates or travel NPCs";goal_.reset();return TickResult::idle;
            }
            note_plan(route,int(role.number(5)));
            const auto& leg=route.legs.front();
            if(leg.kind==LegKind::npc_travel)return npc_leg(io,leg);
            for(const auto& g:gates())if(g.from==map&&g.gate.id==leg.gate&&g.gate.destination==leg.to_map){travel=&g;break;}
            if(!travel){reason_="planned gate missing from verified gate list";goal_.reset();return TickResult::idle;}
            target=travel->approach;
        }
        waiting_npc_.reset();
        if((here-target).length()>limits().arrival_tolerance)return start_move(io,map,here,target);
        if(!travel){arrived_=true;goal_.reset();return TickResult::done;}
        Pending p;p.map=map;p.target=target;
        const auto attempt=std::uint32_t(sequence_%UINT32_MAX)+1;
        auto plan=plan_portal(view,io.budget,travel->gate,map,io.schema,attempt,now,now+reply_ms(),intent(io,"portal"));
        if(!plan.command){reason_=plan.result.reason;goal_.reset();return TickResult::idle;}
        p.kind=Kind::portal;p.request=plan.command->request;p.gate=*travel;
        auto before=purpose()+";map="+std::to_string(map)+";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14))+
            ";target-x="+std::to_string(int(target.x))+";target-y="+std::to_string(int(target.y))+
            ";portal="+std::to_string(travel->gate.id)+";destination="+std::to_string(travel->gate.destination);
        if(!io.start(p.request,before)){fail("journal admission rejected (possibly prior unresolved intent)");return TickResult::failed;}
        const auto packet=std::move(plan.command->packet);
        pending_=std::move(p);
        if(!io.send(packet.command,packet.body)){(void)unresolved(io.finish);fail("send failed; no replay");return TickResult::failed;}
        std::cout<<"main-step=QUEUED "<<label("portal")<<"\n"<<std::flush;
        return TickResult::working;
    }
public:
    GridMover(std::shared_ptr<const contracts::GameData> data):data_(data),grids_(data){
        if(!data){reason_="main quest requires loaded game data";failed_=true;}
    }
    void set_behavior_config(std::shared_ptr<const contracts::BehaviorConfig> config)override{config_=std::move(config);}
    bool go(const MoveGoal& goal)override{
        if(!config_){reason_=no_config;return false;}
        const bool same=goal_&&goal_->map==goal.map&&goal_->at.x==goal.at.x&&goal_->at.y==goal.at.y&&goal_->tolerance==goal.tolerance;
        if(same&&!failed_){goal_->why=goal.why;return true;}
        if(failed_||status().busy||journey_)return false;
        if(goal.map<=0||!grids_.contains(goal.map))return false;
        if(map_>0&&goal.map!=map_&&level_>0&&route_for(map_,{},level_,generation_,goal.map).legs.empty())return false;
        goal_=goal;arrived_=false;reason_.clear();
        return true;
    }
    void cancel()override{if(!status().busy){goal_.reset();arrived_=false;}}
    [[nodiscard]] bool arrived()const override{return arrived_;}
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        if(!config_){fail(no_config);return TickResult::failed;}
        last_now_=io.now_ms;
        if(io.view.fresh_for(io.view.session)){
            map_=int(io.view.server_state->character.role.number(12));level_=int(io.view.server_state->character.role.number(5));
            generation_=io.view.session.connection_generation;
        }
        if((journey_||pending_||goal_||travel_)&&role_dead(io.view))return on_death(io);
        if(travel_)return tick_travel(io);
        if(journey_)return tick_journey(io);
        if(pending_)return tick_pending(io);
        if(!goal_)return TickResult::idle;
        if(!io.budget.can_dispatch(io.view)||!io.start||!io.finish){reason_="authority/policy unavailable";return TickResult::idle;}
        return plan_leg(io);
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        const int cmd=frame.command;
        if(cmd==161&&ev.relocation){
            // Câu trả lời của server cho gói hỏi vị trí (probe.hpp), cùng phiên với chặng đang chờ.
            if(journey_)journey_->relocated(io.view,*ev.relocation);
            if(pending_&&pending_->kind==Kind::move&&contracts::same_authority(pending_->request.session,io.view.session))
                (void)pending_->probe.observe(*ev.relocation,io.view.session.role_id);
        }
        if(cmd==50033)menu_.reset();
        if(cmd==50005&&ev.dialog_row){
            Menu m;m.serial=++serial_;m.session=io.view.session;
            for(const auto& [key,value]:*ev.dialog_row){
                const auto* n=std::get_if<std::int64_t>(&value.data);
                if(key==1&&n)m.conversation=*n;
                if(key==2&&n)m.actor=*n;
                if(key==4)if(const auto* o=std::get_if<ktmcore::serialization::Object>(&value.data))
                    for(const auto& [choice,label]:*o)m.choices.insert(choice);
            }
            menu_=std::move(m);
        }
        if(travel_&&!travel_->reloading&&io.view.server_state&&contracts::same_authority(travel_->request.session,io.view.session)){
            auto& t=*travel_;
            // ChangeScene của Lua: server gửi 162 (ClientManager.NotifyChangeMap) như khi hồi sinh về thành.
            if(cmd==162&&ev.forced&&!t.forced){
                std::optional<std::int64_t> to,x,y;
                for(const auto& [key,value]:*ev.forced)if(const auto* n=std::get_if<std::int64_t>(&value.data)){
                    if(key==3)to=*n;
                    if(key==4)x=*n;
                    if(key==5)y=*n;
                }
                if(!to||*to<=0||*to>INT32_MAX){t.invalid=true;return;}
                t.forced=*ev.forced;t.forced_map=int(*to);t.forced_x=x.value_or(-1);t.forced_y=y.value_or(-1);
            }
            if(cmd==123&&ev.map_reply&&t.forced_sent&&!t.transfer){
                if(ev.map_reply->error||ev.map_reply->rejection||ev.map_reply->malformed)t.invalid=true;
                else if(ev.map_reply->transfer){
                    t.transfer=io.view.server_state->character.role.number(12)==t.forced_map;
                    t.invalid=!t.transfer;
                }
            }
            return;
        }
        if(!pending_||pending_->kind!=Kind::portal||!pending_->gate||!ev.map_reply||
           !contracts::same_authority(pending_->request.session,io.view.session)||!io.view.server_state)return;
        const auto& gate=pending_->gate->gate;const auto& role=io.view.server_state->character.role;
        if(ev.map_reply->error||ev.map_reply->rejection||ev.map_reply->malformed)pending_->portal_invalid=true;
        if(ev.map_reply->transfer){
            pending_->portal_reply=role.number(12)==gate.destination&&role.number(13)==gate.exit.x&&role.number(14)==gate.exit.y;
            pending_->portal_invalid=!pending_->portal_reply;
        }
    }
    // Chép MainQuest::region_entry/region_entered: worker lo bắt tay 106/124, Mover giữ ý định cổng.
    [[nodiscard]] std::optional<contracts::RegionEntry> region_entry()const override{
        if(!failed_&&travel_&&travel_->transfer&&!travel_->invalid&&!travel_->reloading)
            return contracts::RegionEntry{travel_->request.session,travel_->forced_map};
        if(failed_||!pending_||pending_->kind!=Kind::portal||!pending_->gate||pending_->reloading||
           pending_->portal_invalid||!pending_->portal_reply)return {};
        return contracts::RegionEntry{pending_->request.session,pending_->gate->gate.destination};
    }
    bool region_entered(const GameIo& io)override{
        if(travel_){
            if(!region_entry()||!io.view.fresh_for(travel_->request.session)||
               io.view.server_state->character.role.number(12)!=travel_->forced_map)return false;
            travel_->entered=true;
            if(!unresolved_travel(io.finish))return false;
            travel_->reloading=true;return true;   // worker đăng nhập lại; nhịp sau đối chiếu map và tọa độ đến
        }
        if(!region_entry()||!io.view.fresh_for(pending_->request.session)||
           io.view.server_state->character.role.number(12)!=pending_->gate->gate.destination)return false;
        pending_->portal_entered=true;
        if(!unresolved(io.finish))return false;
        pending_->reloading=true;return true;
    }
    void interrupted(const contracts::FinishIntent& finish)override{
        if(travel_){
            if(travel_->reloading)return;
            if(unresolved_travel(finish))travel_->reloading=true;   // đăng nhập lại rồi đối chiếu map; không gửi lại
            else fail("connection lost with pending travel; manual reconciliation required");
            return;
        }
        if(journey_){
            if(!journey_->active()){
                if(journey_->needs_replan())fail("movement reconnect interrupted bounded replan decision");
                return;
            }
            const auto old=journey_->request()->session;
            if(!journey_->disconnected(old,last_now_,journey_finish(finish,last_now_))){fail(journey_->reason());return;}
            context_->await_reload=true;return;
        }
        if(pending_&&!pending_->reloading){
            if(pending_->kind==Kind::portal&&!pending_->portal_invalid&&unresolved(finish)){
                pending_->reloading=true;   // đăng nhập lại rồi đối chiếu cửa ra; không bao giờ gửi lại cổng
            }else{(void)unresolved(finish);fail("connection lost with pending action; manual reconciliation required");}
        }
    }
    [[nodiscard]] CapabilityStatus status()const override{
        return {bool(pending_)||bool(travel_)||(journey_&&journey_->active()),reason_};
    }
};
} // namespace

std::unique_ptr<Mover> make_mover(std::shared_ptr<const ktmbot::contracts::GameData> data){
    return std::make_unique<GridMover>(std::move(data));
}
} // namespace ktmbot::gameplay::movement
