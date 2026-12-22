#pragma once
// Phần điều phối của một bot trong worker: lease, ngân sách, gọi main_quest/party/QA, chọn hoạt động.
// Kết nối game (đăng nhập, phase, backoff, nhịp tim, vào vùng sau cổng) nằm trong module session,
// dùng qua contracts::GameConnection và ConnectionHooks.
#include "qa_move.hpp"
#include "main_quest.hpp"
#include "party_session.hpp"
#include "../contracts/activity.hpp"
#include "../gameplay/activities/priority.hpp"
#include "../observability/trace.hpp"
#include "../contract/connection.hpp"
#include <ktmcore/session/batch.hpp>
#include <chrono>
#include <memory>
#include <functional>
#include <stdexcept>
#include <iostream>
#include <optional>
#include <span>
#include <utility>
#include <vector>
#include <string>

namespace ktmbot::worker {
namespace k=ktmcore::session;
namespace ser=ktmcore::serialization;
inline std::uint64_t clock_ms(){
    return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
inline std::int64_t clock_wall_ms(){
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
struct Settings {
    std::string bot_id,user,password,host="127.0.0.1";
    int sdk=23870,gs=23011;
    int reconnect_budget=3,retry_backoff_ms=5500,connect_timeout_ms=15000;
    int force_drop_seconds=0;
    int world_server_id=1;
    std::int64_t expected_role=0;
    std::size_t max_queued_bytes=1048576;
    std::string world_id;
    std::uint64_t lease_epoch=0;
    std::shared_ptr<const ser::Schema> gameplay_catalog;
    std::shared_ptr<const QaMove> qa_move;
    std::shared_ptr<const QuestResources> main_quest;
    std::function<bool()> main_policy;
    // Enabled activities, highest rank first; absent = main quest only.
    std::function<std::vector<std::string>()> activities;
    std::function<ktmbot::contracts::Behavior()> behavior; // live per-bot behavior, re-read each decision
    std::optional<PartyConfig> party;
    std::function<bool()> party_policy;
    std::function<bool()> qa_lease_valid;
    // Worker còn giữ lease (store.holds). Bot có gameplay dùng qa_lease_valid thay thế.
    std::function<bool()> holds_lease;
    QaStartIntent qa_start_intent;
    QaFinishIntent qa_finish_intent;
};
// Ghi trace của kết nối vào đúng file trace của bot.
class TraceBridge final : public contracts::BotTracer {
    observability::BotTrace* trace_;
public:
    explicit TraceBridge(observability::BotTrace* trace):trace_(trace){}
    [[nodiscard]] bool enabled()const override{return trace_&&trace_->enabled();}
    void enable(bool on)override{if(trace_)trace_->enable(on);}
    void add(std::string_view kind,std::string_view text)override{if(trace_)trace_->add(kind,text);}
    void fault(std::string_view reason)override{if(trace_)trace_->fault(reason);}
    void flush()override{if(trace_)trace_->flush();}
};
class AsyncBot {
    struct Snapshot {std::int64_t role=0,level=0,map=0,x=0,y=0;};
    enum class Lane { none, qa, main, party };
    Settings cfg_;
    TraceBridge tracer_;
    std::unique_ptr<contracts::GameConnection> conn_;
    contracts::GameConnection::OnFrame on_frame_;
    Lane lane_=Lane::none;
    contracts::SessionIdentity lane_identity_;
    bool planned_=false,forced_drop_=false;
    std::uint64_t online_since_=0,online_generation_=0;
    enum class QaMoveStage { idle, queued, reload, passed, failed };
    QaMoveStage qa_move_stage_=QaMoveStage::idle;
    std::uint64_t qa_move_deadline_=0,qa_move_generation_=0;
    std::int64_t qa_move_x_=0,qa_move_y_=0;
    std::string qa_move_reason_;
    std::optional<contracts::ProtocolRequest> qa_move_intent_;
    bool qa_move_indeterminate_=false;
    QaQuest qa_quest_;
    MainQuest main_quest_;
    PartySession party_;
    std::string activity_;bool activity_known_=false;std::uint64_t next_activity_=0;
    enum class QaPortalStage { idle, waiting, reload, passed, failed };
    QaPortalStage qa_portal_stage_=QaPortalStage::idle;
    std::optional<contracts::ProtocolRequest> qa_portal_intent_;
    bool qa_portal_reply_=false,qa_portal_entered_=false,qa_portal_receipt_withheld_=false;
    std::uint64_t qa_portal_deadline_=0;

    static std::uint64_t monotonic_ms(){return clock_ms();}
    bool lease_valid()const{return cfg_.qa_lease_valid&&cfg_.qa_lease_valid();}
    bool main_allowed()const{return cfg_.main_policy&&cfg_.main_policy();}
    // Nạp lại hoặc đóng do chính worker yêu cầu: không phải mất kết nối, không đóng ý định đang chờ.
    template<class Action> void planned(Action&& action){
        struct Reset{bool& flag;~Reset(){flag=false;}} reset{planned_};
        planned_=true;action();
    }
    Snapshot snapshot(){
        const auto& r=conn_->receiver().world.character.role;
        return {r.number(1),r.number(5),r.number(12),r.number(13),r.number(14)};
    }
    // Như WorldProjection::view(identity): chỉ thấy trạng thái khi cùng quyền với phiên hiện tại.
    [[nodiscard]] contracts::CoreStateView view_for(const contracts::SessionIdentity& identity)const{
        auto view=conn_->view();
        if(!view.server_state||!contracts::same_authority(view.session,identity))return {view.session,nullptr,0,true};
        return view;
    }
    // Wait time and verdict of every journaled action, for every gameplay lane.
    void trace_intents(){
        if(auto start=std::move(cfg_.qa_start_intent))
            cfg_.qa_start_intent=[start=std::move(start)](const contracts::ProtocolRequest& request,const std::string& before){
                const bool ok=start(request,before);const auto now=monotonic_ms();
                observability::trace("intent","start=",request.intent_id," op=",request.capability_id," admitted=",ok,
                    " allowed-ms=",request.deadline_monotonic_ms>now?request.deadline_monotonic_ms-now:0," before=",before);
                return ok;
            };
        if(auto finish=std::move(cfg_.qa_finish_intent))
            cfg_.qa_finish_intent=[finish=std::move(finish)](const contracts::ProtocolOutcome& outcome,
                    const contracts::SessionIdentity& identity,const std::string& receipt,bool reconciled){
                const bool ok=finish(outcome,identity,receipt,reconciled);const auto now=monotonic_ms();
                const auto deadline=outcome.request.deadline_monotonic_ms;
                static constexpr const char* phases[]={"not-sent","pending","confirmed","rejected","timed-out","indeterminate"};
                observability::trace("intent","finish=",outcome.request.intent_id," phase=",phases[std::size_t(outcome.phase)%6]," saved=",ok,
                    " left-ms=",deadline>now?std::int64_t(deadline-now):-std::int64_t(now-deadline)," result=",receipt);
                return ok;
            };
    }
    void fail_qa_move(const std::string& reason){
        qa_move_stage_=QaMoveStage::failed;qa_move_reason_=reason;
        std::cout<<"b1-move=FAIL bot="<<cfg_.bot_id<<" reason="<<reason<<"\n"<<std::flush;
    }
    // A single controlled action through the real planner, core encoder and
    // worker queue. Verify the destination only from a fresh server role
    // snapshot; the local client does not predict or write any coordinates.
    void tick_qa_move(std::uint64_t now){
        if(!cfg_.qa_move||qa_move_stage_==QaMoveStage::passed||qa_move_stage_==QaMoveStage::failed)return;
        if(!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||!cfg_.qa_start_intent||!cfg_.qa_finish_intent){
            fail_qa_move("lease, desired state or journal unavailable");return;
        }
        const auto view=gameplay_view();
        if(!view.fresh_for(view.session)||!online()){fail_qa_move("missing current typed session");return;}
        const auto snap=snapshot();
        if(qa_move_stage_==QaMoveStage::reload||qa_move_stage_==QaMoveStage::queued){
            if(view.session.connection_generation>qa_move_generation_){
                const auto& goal=cfg_.qa_move->target;
                const auto distance=(ktmcore::gameplay::Position{float(snap.x),float(snap.y)}-goal).length();
                if(snap.map==cfg_.qa_move->map&&(snap.x!=qa_move_x_||snap.y!=qa_move_y_)&&
                   distance<=cfg_.qa_move->limits.arrival_tolerance){
                    const std::string receipt="reloaded map="+std::to_string(snap.map)+
                        ";x="+std::to_string(snap.x)+";y="+std::to_string(snap.y);
                    if(!qa_move_intent_||!qa_move_indeterminate_||!cfg_.qa_finish_intent(
                        {*qa_move_intent_,contracts::RequestPhase::confirmed,true,true},view.session,receipt,true)){
                        fail_qa_move("durable movement reconciliation rejected");return;
                    }
                    qa_move_intent_.reset();
                    qa_move_stage_=QaMoveStage::passed;
                    std::cout<<"b1-move=PASS bot="<<cfg_.bot_id<<" role="<<snap.role<<" level="<<snap.level
                        <<" map="<<snap.map<<" before="<<qa_move_x_<<","<<qa_move_y_
                        <<" after="<<snap.x<<","<<snap.y<<" target="<<int(goal.x)<<","<<int(goal.y)
                        <<" generation="<<view.session.connection_generation
                        <<" evidence=server-role-reload resource_sha="<<cfg_.qa_move->resource_sha<<"\n"<<std::flush;
                }else fail_qa_move("fresh server position did not reach target");
                return;
            }
            if(qa_move_stage_==QaMoveStage::queued&&now>=qa_move_deadline_){
                qa_move_stage_=QaMoveStage::reload;
                conn_->suspend("qa-move-authoritative-reload");
            }
            return;
        }
        if(now-online_since_<1000)return; // QA fixture settling time, not gameplay policy
        if(snap.level!=1||snap.map!=cfg_.qa_move->map){fail_qa_move("fresh level-1 map required");return;}
        ktmbot::contracts::WorkerBudget budget{view.session,1,conn_->queued_bytes(),cfg_.max_queued_bytes,
             1,true,true,true}; // explicit single-operation QA policy
        const auto terrain=gameplay::movement::terrain(cfg_.qa_move->grid,cfg_.qa_move->search_limit);
        auto plan=gameplay::movement::plan_move(view,budget,terrain,cfg_.qa_move->target,
             cfg_.qa_move->limits,*cfg_.gameplay_catalog,now,now+cfg_.qa_move->settle_ms,"qa-move-1");
        if(!plan.command){fail_qa_move(plan.result.reason);return;}
        const std::string before="map="+std::to_string(snap.map)+";x="+std::to_string(snap.x)+
            ";y="+std::to_string(snap.y)+";target-x="+std::to_string(int(cfg_.qa_move->target.x))+
            ";target-y="+std::to_string(int(cfg_.qa_move->target.y));
        if(!cfg_.qa_lease_valid()||!cfg_.qa_start_intent(plan.command->request,before)){
            fail_qa_move("authority or journal rejected route");return;
        }
        qa_move_intent_=plan.command->request;
        if(!cfg_.qa_lease_valid()||!conn_->transmit(plan.command->packet)){
            fail_qa_move("queue or authority rejected route; no replay");return;
        }
        qa_move_x_=snap.x;qa_move_y_=snap.y;qa_move_generation_=view.session.connection_generation;
        qa_move_deadline_=now+cfg_.qa_move->settle_ms;qa_move_stage_=QaMoveStage::queued;
        std::cout<<"b1-move=QUEUED bot="<<cfg_.bot_id<<" role="<<snap.role<<" map="<<snap.map
                 <<" from="<<snap.x<<","<<snap.y<<" to="<<int(cfg_.qa_move->target.x)<<","<<int(cfg_.qa_move->target.y)
                 <<" command="<<plan.command->packet.command<<"\n"<<std::flush;
    }
    void fail_qa_portal(const char* reason){
        qa_portal_stage_=QaPortalStage::failed;
        std::cout<<"b1-portal=FAIL bot="<<cfg_.bot_id<<" reason="<<reason<<"\n"<<std::flush;
    }
    void observe_qa_portal(const k::WorldEvent& event,const contracts::SessionIdentity& identity){
        if(qa_portal_stage_!=QaPortalStage::waiting||!qa_portal_intent_||
           !contracts::same_authority(qa_portal_intent_->session,identity)||!event.map_reply)return;
        if(event.map_reply->rejection||event.map_reply->error||event.map_reply->malformed){
            const auto reject=event.map_reply->rejection;
            if(reject&&reject->first==1&&reject->second==cfg_.qa_move->portal->destination&&
               cfg_.qa_finish_intent&&cfg_.qa_finish_intent(
                    {*qa_portal_intent_,contracts::RequestPhase::rejected,true,true},identity,
                    "server rejected gate attempt 1 for requested destination",false))
                qa_portal_intent_.reset();
            fail_qa_portal("server rejected portal; no replay");return;
        }
        if(!event.map_reply->transfer)return;
        const auto& role=conn_->receiver().world.character.role;
        const auto& gate=*cfg_.qa_move->portal;
        if(role.number(12)!=gate.destination||role.number(13)!=gate.exit.x||role.number(14)!=gate.exit.y){
            fail_qa_portal("server returned an unexpected destination; no replay");return;
        }
        if(cfg_.qa_move->drop_portal_receipt){
            // The capability does not consume this receipt. The Core decoder
            // still forces a resync; the next tick closes the old socket.
            if(!std::exchange(qa_portal_receipt_withheld_,true))
                std::cout<<"b1-portal-receipt=WITHHELD role="<<identity.role_id<<" map="<<gate.destination
                         <<" generation="<<identity.connection_generation<<"\n"<<std::flush;
            return;
        }
        qa_portal_reply_=true;
    }
    void tick_qa_portal(std::uint64_t now){
        if(!cfg_.qa_move||!cfg_.qa_move->portal||!qa_move_passed()||
           qa_portal_stage_==QaPortalStage::passed||qa_portal_stage_==QaPortalStage::failed)return;
        if(!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||!cfg_.qa_start_intent||!cfg_.qa_finish_intent){
            fail_qa_portal("authority or journal unavailable");return;
        }
        const auto view=gameplay_view();
        if(!view.fresh_for(view.session)||!online()){
            fail_qa_portal("missing current typed session");return;
        }
        const auto& gate=*cfg_.qa_move->portal;
        const auto snap=snapshot();
        if(qa_portal_stage_==QaPortalStage::reload){
            if(!qa_portal_intent_||!gameplay::movement::reconciled_portal_entry(
                    *qa_portal_intent_,view,cfg_.qa_move->map,gate)){
                fail_qa_portal("fresh destination snapshot does not prove transfer; no replay");return;
            }
            const std::string receipt="reloaded map="+std::to_string(snap.map)+
                ";x="+std::to_string(snap.x)+";y="+std::to_string(snap.y);
            if(!cfg_.qa_finish_intent({*qa_portal_intent_,contracts::RequestPhase::confirmed,true,true},
                                       view.session,receipt,true)){
                fail_qa_portal("durable portal reconciliation rejected");return;
            }
            if(!qa_portal_reply_||!qa_portal_entered_)
                std::cout<<"b1-portal-reconcile=PASS role="<<snap.role<<" map="<<snap.map
                         <<" previous="<<qa_portal_intent_->session.connection_generation
                         <<" current="<<view.session.connection_generation<<" replay=0\n"<<std::flush;
            qa_portal_intent_.reset();qa_portal_stage_=QaPortalStage::passed;
            std::cout<<"b1-portal=PASS bot="<<cfg_.bot_id<<" role="<<snap.role<<" from="<<cfg_.qa_move->map
                     <<" to="<<snap.map<<" entry="<<snap.x<<","<<snap.y
                     <<" generation="<<view.session.connection_generation<<" resource_sha="
                     <<cfg_.qa_move->resource_sha<<"\n"<<std::flush;
            return;
        }
        if(qa_portal_stage_==QaPortalStage::waiting){
            if(now>=qa_portal_deadline_){conn_->suspend("qa-portal-receipt-timeout; no replay");}
            return;
        }
        const contracts::WorkerBudget budget{view.session,1,conn_->queued_bytes(),cfg_.max_queued_bytes,1,true,true,true};
        qa_portal_deadline_=now+cfg_.qa_move->settle_ms;
        auto plan=gameplay::movement::plan_portal(view,budget,gate,cfg_.qa_move->map,
                     *cfg_.gameplay_catalog,1,now,qa_portal_deadline_,"qa-portal-1");
        if(!plan.command){fail_qa_portal("source route did not reach the verified gate");return;}
        const std::string before="map="+std::to_string(snap.map)+";x="+std::to_string(snap.x)+
            ";y="+std::to_string(snap.y)+";gate="+std::to_string(gate.id)+";destination="+std::to_string(gate.destination);
        if(!cfg_.qa_lease_valid()||!cfg_.qa_start_intent(plan.command->request,before)){
            fail_qa_portal("portal journal admission rejected");return;
        }
        qa_portal_intent_=plan.command->request;
        qa_portal_stage_=QaPortalStage::waiting;
        if(!cfg_.qa_lease_valid()||!conn_->transmit(plan.command->packet)){
            fail_qa_portal("portal queue or authority rejected; no replay");return;
        }
        std::cout<<"b1-portal=QUEUED bot="<<cfg_.bot_id<<" role="<<snap.role<<" from="<<snap.map<<" to="
                 <<gate.destination<<" command="<<plan.command->packet.command<<"\n"<<std::flush;
    }
    bool role_loaded(const contracts::SessionIdentity& identity){
        lane_=Lane::none;lane_identity_=identity;
        if(!cfg_.gameplay_catalog)return true;
        if(cfg_.qa_move&&(cfg_.qa_move->quest||cfg_.qa_move->portal)){
            if(cfg_.qa_move->quest)qa_quest_.bind(conn_->receiver().world,identity);
            lane_=Lane::qa;
        }else if(cfg_.main_quest){
            main_quest_.bind(conn_->receiver().world,identity,*cfg_.main_quest);
            if(main_quest_.movement_pending()&&
               (!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||!cfg_.main_policy||!cfg_.main_policy()||
                !main_quest_.fresh_role_loaded(view_for(identity),monotonic_ms(),cfg_.qa_finish_intent)))
                throw std::runtime_error("fresh104 movement reconciliation rejected; no replay");
            lane_=Lane::main;
        }else if(cfg_.party){
            party_.bind(*cfg_.party);
            lane_=Lane::party;
        }
        return true;
    }
    void observe(const ser::Frame& frame,const k::WorldEvent& event){
        const auto now=monotonic_ms();
        switch(lane_){
        case Lane::qa:
            if(cfg_.qa_move->quest)
                qa_quest_.observe(*cfg_.qa_move->quest,frame.command,event,conn_->receiver().world,lane_identity_,now);
            if(cfg_.qa_move->portal)observe_qa_portal(event,lane_identity_);
            break;
        case Lane::main:
            main_quest_.observe(frame.command,event,conn_->receiver().world,lane_identity_,now,frame.body);
            break;
        case Lane::party:
            party_.observe(*cfg_.party,frame,conn_->receiver().world,*cfg_.gameplay_catalog);
            break;
        case Lane::none:break;
        }
    }
    // Server đưa nhân vật sang map khác: chỉ vào vùng khi gameplay đang chờ đúng lần chuyển này.
    bool approve_region(const contracts::SessionIdentity& current,int destination_map){
        auto main_entry=cfg_.main_quest?main_quest_.region_entry():std::nullopt;
        const bool qa_entry=qa_portal_stage_==QaPortalStage::waiting&&qa_portal_reply_&&qa_portal_intent_;
        const auto* identity=qa_entry?&qa_portal_intent_->session:(main_entry?&main_entry->first:nullptr);
        const std::int64_t destination=qa_entry?std::int64_t(cfg_.qa_move->portal->destination):(main_entry?main_entry->second:0);
        return identity&&cfg_.qa_lease_valid&&cfg_.qa_lease_valid()&&
               (!main_entry||(cfg_.main_policy&&cfg_.main_policy()))&&
               contracts::same_authority(*identity,current)&&destination==destination_map;
    }
    void region_entered(const contracts::SessionIdentity& current){
        const auto now=monotonic_ms();
        const auto map=conn_->receiver().world.character.role.number(12);
        if(cfg_.main_quest&&!qa_portal_intent_){
            auto entry=main_quest_.region_entry();
            if(!entry||!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||!cfg_.main_policy||!cfg_.main_policy()||
               !main_quest_.region_entered(view_for(entry->first),cfg_.qa_finish_intent,now)){
                conn_->suspend("main quest portal region lost authority");return;
            }
            std::cout<<"main-portal-region=PASS role="<<current.role_id<<" map="<<map<<" generation="<<current.connection_generation<<"\n"<<std::flush;
            planned([&]{conn_->reload("main-portal-reload");});return;
        }
        if(!qa_portal_intent_||!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||
           !view_for(qa_portal_intent_->session).fresh_for(qa_portal_intent_->session)){
            conn_->suspend("portal region sync lost authority");return;
        }
        qa_portal_entered_=true;
        std::cout<<"b1-portal-region=PASS role="<<current.role_id<<" map="<<map
                 <<" generation="<<current.connection_generation<<" same-socket=1\n"<<std::flush;
        // A separate login in this QA lane proves persistence, rather
        // than treating the entry handshake as a saved role snapshot.
        conn_->suspend("qa-portal-authoritative-reload");
    }
    // Gọi trước khi kết nối hủy socket. Mất kết nối thì đóng mọi ý định đang chờ; nạp lại theo kế hoạch thì không.
    void disconnected(const contracts::SessionIdentity& old,const std::string&){
        if(!planned_){
            if(cfg_.qa_move&&cfg_.qa_move->quest)qa_quest_.interrupted(cfg_.qa_finish_intent);
            if(cfg_.main_quest)main_quest_.interrupted(cfg_.qa_finish_intent);
            if(cfg_.party)party_.interrupted(cfg_.qa_finish_intent);
            if(qa_move_intent_&&!qa_move_indeterminate_&&cfg_.qa_finish_intent){
                const auto& original=*qa_move_intent_;
                qa_move_indeterminate_=cfg_.qa_finish_intent(
                    {original,contracts::RequestPhase::indeterminate,false,false},original.session,
                    "movement has no self completion receipt; reconcile after reload, no replay",false);
                if(!qa_move_indeterminate_)fail_qa_move("could not save unresolved movement intent");
            }
            if(qa_portal_stage_==QaPortalStage::waiting&&qa_portal_intent_){
                const auto& original=*qa_portal_intent_;
                if(!cfg_.qa_finish_intent||!cfg_.qa_finish_intent(
                    {original,contracts::RequestPhase::indeterminate,false,false},original.session,
                    "portal requires authoritative fresh role load; no replay",false)){
                    fail_qa_portal("could not save unresolved portal intent");
                }else{
                    qa_portal_stage_=QaPortalStage::reload;
                    std::cout<<"b1-portal-intent=INDETERMINATE generation="
                             <<original.session.connection_generation<<"\n"<<std::flush;
                }
            }
        }
        // The old socket is closing. A queue flush or a requested
        // reconnect alone cannot authorize movement reconciliation.
        if(old.connection_generation>0&&cfg_.main_quest)
            (void)main_quest_.movement_disconnected(old,monotonic_ms(),cfg_.qa_finish_intent);
    }
    // Phần gameplay của một nhịp, chỉ khi kết nối đang online (đã qua resync map và nhịp tim trong session).
    void play(std::uint64_t now){
        if(const auto id=conn_->identity();id.connection_generation!=online_generation_){
            online_generation_=id.connection_generation;online_since_=now;
        }
        tick_qa_move(now);
        if(!online())return;
        tick_qa_portal(now);
        if(!online())return;
        if(cfg_.qa_move&&cfg_.qa_move->quest&&qa_move_passed()){
            if(qa_quest_.take_drop_request()){conn_->suspend("qa-quest-withheld-receipt");return;}
            const auto view=gameplay_view();
            if(qa_quest_.tick(*cfg_.qa_move->quest,view,conn_->receiver(),*cfg_.gameplay_catalog,now,
                cfg_.qa_lease_valid&&cfg_.qa_lease_valid(),cfg_.qa_start_intent,cfg_.qa_finish_intent,
                [&](int cmd,std::span<const std::uint8_t> body){
                    return cfg_.qa_lease_valid()&&conn_->transmit({cmd,ser::Bytes{body.begin(),body.end()}});
                })){
                conn_->suspend("qa-quest-authoritative-reload");return;
            }
        }
        if(cfg_.main_quest&&!main_quest_.done()&&!main_quest_.failed()){
            // Position/vision is a normal core pulse, not a guessed route
            // update. Only send when movement is not awaiting server proof.
            if(main_quest_.scene_pulse_allowed()&&(!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||
               !conn_->tick_scene(clock_ms(),std::uint64_t(clock_wall_ms())))){
                conn_->suspend("mainline scene pulse failed or lost ownership");return;}
            const auto view=gameplay_view();
            const bool owns=cfg_.qa_lease_valid&&cfg_.qa_lease_valid();
            const bool allowed=cfg_.main_policy&&cfg_.main_policy();
            const contracts::WorkerBudget budget{view.session,1,conn_->queued_bytes(),cfg_.max_queued_bytes,1,owns,true,allowed};
            if(cfg_.behavior)main_quest_.set_behavior(cfg_.behavior());
            if(cfg_.activities&&now>=next_activity_){
                next_activity_=now+1000;
                const auto chosen=gameplay::activities::choose_activity(cfg_.activities(),activity_,!main_quest_.busy(),
                    [](const std::string& id){return id=="main_quest";});
                if(chosen!=activity_||!activity_known_){
                    std::cout<<"activity="<<(chosen.empty()?"none":chosen)<<"\n"<<std::flush;
                    activity_=chosen;activity_known_=true;
                }
                main_quest_.set_active(activity_=="main_quest");
            }
            if(main_quest_.tick(*cfg_.main_quest,view,budget,conn_->receiver(),*cfg_.gameplay_catalog,now,
                cfg_.qa_start_intent,cfg_.qa_finish_intent,[&](int cmd,std::span<const std::uint8_t> body){
                    return cfg_.qa_lease_valid()&&cfg_.main_policy()&&conn_->transmit({cmd,ser::Bytes{body.begin(),body.end()}});
                })){
                // Planned snapshot reload does not spend the unexpected
                // network-failure budget; the ordinary bounded backoff stays.
                planned([&]{conn_->reload("main-quest-reload");});
                return;
            }
        }
        if(cfg_.party&&!party_.done()&&!party_.failed()){
            if(!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||
               !conn_->tick_scene(clock_ms(),std::uint64_t(clock_wall_ms()))){conn_->suspend("party scene pulse failed or lost ownership");return;}
            const auto view=gameplay_view();
            const bool owns=cfg_.qa_lease_valid&&cfg_.qa_lease_valid();
            const bool allowed=cfg_.party_policy&&cfg_.party_policy();
            const contracts::WorkerBudget budget{view.session,1,conn_->queued_bytes(),cfg_.max_queued_bytes,1,owns,true,allowed};
            party_.tick(*cfg_.party,view,budget,*cfg_.gameplay_catalog,now,
                cfg_.qa_start_intent,cfg_.qa_finish_intent,[&](int cmd,std::span<const std::uint8_t> body){
                    return cfg_.qa_lease_valid()&&cfg_.party_policy()&&conn_->transmit({cmd,ser::Bytes{body.begin(),body.end()}});
                });
        }
        if(cfg_.force_drop_seconds>0&&!forced_drop_ && now-online_since_>=static_cast<std::uint64_t>(cfg_.force_drop_seconds)*1000){
            forced_drop_=true;conn_->suspend("qa-forced-drop");return;
        }
    }
public:
    AsyncBot(contracts::ConnectionPool& pool,Settings config,std::function<bool(std::int64_t)> role_callback={},
             observability::BotTrace* trace=nullptr):cfg_(std::move(config)),tracer_(trace){
        trace_intents();
        contracts::ConnectionConfig c;
        c.bot_id=cfg_.bot_id;c.world_id=cfg_.world_id;c.user=cfg_.user;c.password=cfg_.password;c.host=cfg_.host;
        c.sdk_port=cfg_.sdk;c.game_port=cfg_.gs;c.world_server_id=cfg_.world_server_id;c.expected_role=cfg_.expected_role;
        c.reconnect_budget=cfg_.reconnect_budget;c.retry_backoff_ms=cfg_.retry_backoff_ms;c.connect_timeout_ms=cfg_.connect_timeout_ms;
        c.max_queued_bytes=cfg_.max_queued_bytes;c.lease_epoch=cfg_.lease_epoch;
        c.owns_lease=cfg_.qa_lease_valid?cfg_.qa_lease_valid:cfg_.holds_lease;
        c.assign_role=std::move(role_callback);
        c.gameplay=bool(cfg_.party)||bool(cfg_.main_quest)||bool(cfg_.qa_move);
        c.observe_gameplay=bool(cfg_.gameplay_catalog);c.catalog=cfg_.gameplay_catalog;
        c.tracer=trace?&tracer_:nullptr;
        conn_=pool.open(c);
        contracts::ConnectionHooks hooks;
        hooks.on_role_loaded=[this](const contracts::SessionIdentity& id){return role_loaded(id);};
        hooks.approve_region_entry=[this](const contracts::SessionIdentity& id,int map){return approve_region(id,map);};
        hooks.on_region_entered=[this](const contracts::SessionIdentity& id){region_entered(id);};
        hooks.on_disconnect=[this](const contracts::SessionIdentity& old,const std::string& reason){disconnected(old,reason);};
        conn_->set_hooks(std::move(hooks));
        on_frame_=[this](const ser::Frame& frame,const k::WorldEvent& event){observe(frame,event);};
    }
    AsyncBot(const AsyncBot&)=delete;AsyncBot& operator=(const AsyncBot&)=delete;
    [[nodiscard]] const std::string& id()const{return cfg_.bot_id;}
    [[nodiscard]] bool online()const{return conn_->phase()==contracts::ConnectionPhase::online;}
    [[nodiscard]] bool qa_move_passed()const{return qa_move_stage_==QaMoveStage::passed;}
    [[nodiscard]] bool qa_move_failed()const{return qa_move_stage_==QaMoveStage::failed||qa_quest_.failed()||qa_portal_stage_==QaPortalStage::failed;}
    [[nodiscard]] bool quarantined()const{return conn_->phase()==contracts::ConnectionPhase::failed;}
    [[nodiscard]] bool recovering()const{return conn_->phase()==contracts::ConnectionPhase::backoff;}
    [[nodiscard]] std::int64_t role()const{return conn_->identity().role_id;}
    [[nodiscard]] std::uint64_t heartbeats_sent()const{return conn_->metrics().hb_sent;}
    [[nodiscard]] std::uint64_t heartbeats_ack()const{return conn_->metrics().hb_ack;}
    [[nodiscard]] std::uint64_t frames()const{return conn_->metrics().frames;}
    [[nodiscard]] int recoveries()const{return int(conn_->metrics().reconnects);}
    // Borrow for this event-loop turn only. The caller must still verify
    // live lease and effective policy. This path never enables gameplay sends.
    [[nodiscard]] ktmbot::contracts::CoreStateView gameplay_view()const{
        if(!online())return {conn_->identity(),nullptr,0,true};
        return conn_->view();
    }
    void close(){planned([&]{conn_->close();});}
    bool main_quest_failed()const{return main_quest_.failed();}
    bool party_failed()const{return party_.failed();}
    void suspend(std::string error){conn_->suspend(std::move(error));}
    // Một nhịp của bot: I/O và đăng nhập trong session, rồi gameplay nếu đang online.
    void turn(){
        conn_->poll(monotonic_ms(),on_frame_);
        if(online())play(monotonic_ms());
    }
};
} // namespace ktmbot::worker
