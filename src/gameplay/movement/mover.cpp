// make_mover: đi tới một điểm, qua cổng nếu khác map. Chép logic di chuyển của src/worker/main_quest.hpp
// (begin_movement, tick_movement, nhánh Kind::move/Kind::portal) và GridSet/gates_from của QuestResources.
// Lưới và cổng dựng từ GameData (architecture §7), không có danh sách duyệt tay.
#include "contract/movement.hpp"
#include "journey.hpp"
#include "journey_policy.hpp"
#include "map_route.hpp"
#include "policy_values.hpp"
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
    };
    struct Journey {
        std::uint64_t window_ms=0,retry_at=0;
        int map=0;
        geo::Position target{};
        bool await_reload=false;
    };
    std::shared_ptr<const contracts::GameData> data_;
    Grids grids_;
    MoveLimits limits_;
    std::uint64_t decision_ms_=0,move_wait_ms_=0,reply_ms_=0;
    int search_limit_=0;
    std::optional<MovementPolicy> journey_policy_;
    std::vector<MapGate> gates_;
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

    float tolerance()const{return goal_&&goal_->tolerance>0?float(goal_->tolerance):limits_.arrival_tolerance;}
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
    static std::optional<std::uint64_t> move_deadline(std::uint64_t now,std::uint64_t wait,std::uint64_t reload){
        if(!now||!wait||!reload||now>UINT64_MAX-wait||now+wait>UINT64_MAX-reload)return {};
        return now+wait+reload;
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
        journey_.reset();context_.reset();pending_.reset();reason_.clear();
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
            if(journey_->needs_replan())context_->retry_at=now+journey_policy_->retry_delay_ms;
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
        const auto deadline=move_deadline(now,context_->window_ms,journey_policy_->reload_timeout_ms);
        if(!deadline){fail("movement replan deadline overflow");return TickResult::failed;}
        auto plan=plan_move(view,io.budget,terrain(grids_.at(context_->map),search_limit_),context_->target,
                            limits_,io.schema,now,*deadline,intent(io,"move-repath"));
        const auto wait=plan.command?route_wait_ms(plan.command->route_distance,
            view.server_state->character.role.number(50),move_wait_ms_):std::nullopt;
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
                proof=map==p.map&&(here-p.target).length()<=limits_.arrival_tolerance;
                if(!proof){fail("fresh role position did not reach goal; no replay");return TickResult::failed;}
            }else if(now>=p.request.deadline_monotonic_ms&&!p.reloading){
                if(!unresolved(io.finish)){fail("movement journal update rejected");return TickResult::failed;}
                p.reloading=true;return TickResult::reload;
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
        if(p.kind==Kind::move)evidence+=";x="+std::to_string(role.number(13))+";y="+std::to_string(role.number(14));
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
    void note_route(const MapRoute& route,const std::set<int>& avoid){
        if(avoid.empty())return;
        std::string path,skip;
        for(auto m:route.path)path+=(path.empty()?"":">")+std::to_string(m);
        for(auto m:avoid)skip+=(skip.empty()?"":",")+std::to_string(m);
        const auto line=std::string(route.unsafe?"main-route=UNSAFE ":"main-route=DETOUR ")+head()+" path="+path+" avoid="+skip+
            (route.unsafe?" reason=no route avoids maps where the role died; using fewest gates":"");
        if(line!=last_route_){std::cout<<line<<"\n"<<std::flush;last_route_=line;}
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
        if(journey_){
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
            else reached=map==p.map&&(geo::Position{float(role.number(13)),float(role.number(14))}-p.target).length()<=limits_.arrival_tolerance;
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
            const std::vector<geo::MapId> goals{goal_->map};
            const int level=int(role.number(5));
            const auto avoid=avoided(level);
            const auto route=choose_map_route(gates_,map,level,goals,here,avoid);
            travel=route.gate;
            if(!travel){reason_="target not reachable through verified level-eligible gates";goal_.reset();return TickResult::idle;}
            note_route(route,avoid);
            target=travel->approach;
        }
        Pending p;p.map=map;p.target=target;
        if((here-target).length()>limits_.arrival_tolerance){
            auto plan=plan_move(view,io.budget,terrain(grids_.at(map),search_limit_),target,limits_,
                                io.schema,now,now+move_wait_ms_,intent(io,"move"));
            if(!plan.command){reason_=plan.result.reason;goal_.reset();return TickResult::idle;}
            auto wait=route_wait_ms(plan.command->route_distance,role.number(50),move_wait_ms_);
            if(!wait&&role.number(50)>0){
                // Đường dài hơn một lần đi được phép: đi tới điểm xa nhất còn kịp trên chính đường đó,
                // nhịp sau lập đường tiếp từ chỗ mới (goal_ vẫn giữ).
                const auto leg=route_leg(plan.command->path,route_reach(role.number(50),move_wait_ms_));
                const auto& grid=grids_.at(map);
                if(leg&&(*leg-here).length()>limits_.arrival_tolerance){
                    auto part=plan_move(view,io.budget,terrain(grid,search_limit_),*leg,limits_,
                                        io.schema,now,now+move_wait_ms_,intent(io,"move"));
                    if(part.command){
                        wait=route_wait_ms(part.command->route_distance,role.number(50),move_wait_ms_);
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
            if(journey_policy_){
                if(!limits_.valid()||limits_.arrival_tolerance>double(UINT32_MAX)||
                   std::floor(limits_.arrival_tolerance)!=limits_.arrival_tolerance){
                    fail("movement recovery policy or journey slot unavailable");return TickResult::failed;
                }
                const auto deadline=move_deadline(now,*wait,journey_policy_->reload_timeout_ms);
                if(!deadline){fail("movement route and reload deadline budget unavailable");return TickResult::failed;}
                auto command=std::move(*plan.command);command.request.deadline_monotonic_ms=*deadline;
                journey_.emplace();context_=Journey{*wait,0,map,target,false};
                const MovementRecoveryPolicy policy{*wait,journey_policy_->reload_timeout_ms,
                    journey_policy_->retry_delay_ms,journey_policy_->max_repaths,std::uint32_t(limits_.arrival_tolerance)};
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
        if(!travel){arrived_=true;goal_.reset();return TickResult::done;}
        const auto attempt=std::uint32_t(sequence_%UINT32_MAX)+1;
        auto plan=plan_portal(view,io.budget,travel->gate,map,io.schema,attempt,now,now+reply_ms_,intent(io,"portal"));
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
    GridMover(const PolicyValues& values,std::shared_ptr<const contracts::GameData> data):data_(data),grids_(data){
        std::string error;
        const auto v=policy::bounded_quest_policy(values,error);
        if(!v){reason_=error;failed_=true;return;}
        decision_ms_=v->decision_ms;move_wait_ms_=v->move_wait_ms;reply_ms_=v->reply_ms;search_limit_=v->search_limit;
        limits_.max_waypoints=v->max_waypoints;limits_.origin_tolerance=v->origin_tolerance;limits_.arrival_tolerance=v->arrival_tolerance;
        if(!data){reason_="main quest requires loaded game data";failed_=true;return;}
        if(auto it=values.find("movement-recovery");it!=values.end()){
            journey_policy_=MovementPolicy::parse(it->second);
            if(!journey_policy_||limits_.arrival_tolerance>double(UINT32_MAX)||
               std::floor(limits_.arrival_tolerance)!=limits_.arrival_tolerance){
                reason_="invalid bounded movement recovery policy or integral arrival tolerance";failed_=true;return;
            }
        }
        gates_=grids_.gates(limits_.arrival_tolerance);
    }
    bool go(const MoveGoal& goal)override{
        const bool same=goal_&&goal_->map==goal.map&&goal_->at.x==goal.at.x&&goal_->at.y==goal.at.y&&goal_->tolerance==goal.tolerance;
        if(same&&!failed_){goal_->why=goal.why;return true;}
        if(failed_||status().busy||journey_)return false;
        if(goal.map<=0||!grids_.contains(goal.map))return false;
        if(map_>0&&goal.map!=map_&&level_>0){
            const std::vector<geo::MapId> goals{goal.map};
            if(!next_map_gate(gates_,map_,level_,goals,{}))return false;
        }
        goal_=goal;arrived_=false;reason_.clear();
        return true;
    }
    void cancel()override{if(!status().busy){goal_.reset();arrived_=false;}}
    [[nodiscard]] bool arrived()const override{return arrived_;}
    TickResult tick(GameIo& io)override{
        if(failed_)return TickResult::failed;
        last_now_=io.now_ms;
        if(io.view.fresh_for(io.view.session)){
            map_=int(io.view.server_state->character.role.number(12));level_=int(io.view.server_state->character.role.number(5));
        }
        if((journey_||pending_||goal_)&&role_dead(io.view))return on_death(io);
        if(journey_)return tick_journey(io);
        if(pending_)return tick_pending(io);
        if(!goal_)return TickResult::idle;
        if(!io.budget.can_dispatch(io.view)||!io.start||!io.finish){reason_="authority/policy unavailable";return TickResult::idle;}
        return plan_leg(io);
    }
    void observe(const ktmcore::serialization::Frame&,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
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
        if(failed_||!pending_||pending_->kind!=Kind::portal||!pending_->gate||pending_->reloading||
           pending_->portal_invalid||!pending_->portal_reply)return {};
        return contracts::RegionEntry{pending_->request.session,pending_->gate->gate.destination};
    }
    bool region_entered(const GameIo& io)override{
        if(!region_entry()||!io.view.fresh_for(pending_->request.session)||
           io.view.server_state->character.role.number(12)!=pending_->gate->gate.destination)return false;
        pending_->portal_entered=true;
        if(!unresolved(io.finish))return false;
        pending_->reloading=true;return true;
    }
    void interrupted(const contracts::FinishIntent& finish)override{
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
        return {bool(pending_)||(journey_&&journey_->active()),reason_};
    }
};
} // namespace

std::unique_ptr<Mover> make_mover(const PolicyValues& policy,std::shared_ptr<const ktmbot::contracts::GameData> data){
    return std::make_unique<GridMover>(policy,std::move(data));
}
} // namespace ktmbot::gameplay::movement
