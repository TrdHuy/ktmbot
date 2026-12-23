#pragma once
#include "../session/protocol/async_network.hpp"
#include "../session/protocol/async_sdk.hpp"
#include "../session/protocol/dispatcher.hpp"
#include "../session/protocol/gameplay_catalog.hpp"
#include "qa_move.hpp"
#include "main_quest.hpp"
#include "../gameplay/social/party_session.hpp"
#include "../../libs/gametypes/src/contract/activity.hpp"
#include "../gameplay/activities/contract/activities.hpp"
#include "../session/state/world_projection.hpp"
#include "../observability/trace.hpp"
#include "../session/protocol/session_monitor.hpp"
#include "../session/protocol/wire_helpers.hpp"  // Pure wire adapters; never import blocking login harness
#include "contract/worker.hpp"
#include <ktmcore/session/world_login.hpp>
#include <ktmcore/session/roles.hpp>
#include <ktmcore/session/batch.hpp>
#include <chrono>
#include <memory>
#include <functional>
#include <stdexcept>
#include <iostream>
#include <utility>
#include <vector>
#include <string>

namespace ktmbot::worker {
using ktmbot::protocol::bytes;
using ktmbot::protocol::fields;
using ktmbot::protocol::num;
using ktmbot::protocol::str;
using ktmbot::protocol::inflate;
using ktmbot::protocol::ms;
using ktmbot::protocol::wall_ms;
using ktmbot::protocol::dotnet_ticks;
namespace proto=ktmbot::protocol;
namespace k=ktmcore::session;
namespace ser=ktmcore::serialization;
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
    QaStartIntent qa_start_intent;
    QaFinishIntent qa_finish_intent;
};
struct Metrics {
    std::uint64_t frames=0,hb_sent=0,hb_ack=0,auth_attempts=0,reconnects=0,online_ms=0;
    std::uint64_t last_ack_ms=0;
    std::string state="offline",error;
};
class AsyncBot {
    enum class Phase {offline,waiting_auth,token,waiting_game,login,roles,create_role,role_data,clock,play,online,region_play,region_sync,backoff,failed};
    Settings cfg_;
    Phase phase_=Phase::offline;
    std::unique_ptr<proto::AsyncPeer> peer_;
    std::unique_ptr<k::WorldLogin> login_;
    std::unique_ptr<k::Receiver> receiver_;
    std::unique_ptr<WorldProjection> projection_;
    std::unique_ptr<SessionMonitor> monitor_;
    std::vector<ser::Frame> buffered_;
    proto::Dispatcher dispatcher_{512,4*1024*1024};
    proto::RequestTracker request_tracker_;
    bool creation_indeterminate_=false;
    std::optional<ser::Frame> pending_;
    std::string uid_,account_;
    std::int64_t role_=0,level_=0;
    std::uint64_t auth_generation_=0,world_revision_=0,deadline_=0,next_action_=0,start_online_=0;
    std::uint64_t previous_hb_sent_=0,previous_hb_ack_=0,previous_frames_=0;
    int recoveries_=0;
    bool forced_drop_=false,auth_inflight_=false,requested_stop_=false;
    std::function<bool(std::int64_t)> role_callback_;
    Metrics metrics_;
    std::uint64_t next_state_trace_=0;std::string last_state_trace_;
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
    static constexpr std::uint64_t region_load_ms=1000;
    std::uint64_t region_enter_at_=0;
    // Kênh xem (#228): chỉ nhận bản sao khung, không bao giờ gửi gì lên server hay đổi trạng thái bot.
    std::unique_ptr<ktmbot::worker::FrameSink> viewer_;

    static std::uint64_t monotonic_ms(){return static_cast<std::uint64_t>(ms());}
    static std::string text_frame(const ser::Frame& f){return std::string(f.body.begin(),f.body.end());}
    // Command number and size only: login frames carry credentials.
    bool transmit(const ser::Frame& f){
        const bool sent=peer_->send(f);
        observability::trace("send","cmd=",f.command," bytes=",f.body.size()," queued=",peer_->queued_bytes()," ok=",sent);
        if(sent&&viewer_)viewer_->frame(ktmbot::worker::FrameDirection::bot_to_server,f.command,f.body);
        return sent;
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
    void trace_state(std::uint64_t now){
        if(!projection_||now<next_state_trace_)return;
        next_state_trace_=now+1000;const auto s=projection_->snapshot();
        std::ostringstream text;text<<"map="<<s.map<<" x="<<s.x<<" y="<<s.y<<" hp="<<s.hp<<" mp="<<s.mp<<" level="<<s.level
            <<" xp="<<s.experience<<" items="<<s.inventory_items<<" resync="<<s.map_resync_required;
        if(text.view()==last_state_trace_)return;
        last_state_trace_=text.str();observability::trace("state",last_state_trace_);
    }
    void phase(Phase p,const char* label){
        observability::trace("phase",label," generation=",auth_generation_);phase_=p;metrics_.state=label;deadline_=monotonic_ms()+cfg_.connect_timeout_ms;}
    void emit(const ser::Frame& f){
        if(!peer_ || !transmit(f))throw std::runtime_error("bounded outbound queue exceeded");
        // Legacy protocol has no request IDs; a single in-flight command and
        // authorization epoch give the strongest correlation available.
        request_tracker_.expect(f.command,auth_generation_,monotonic_ms(),
                                static_cast<std::uint64_t>(cfg_.connect_timeout_ms),f.command==102);
    }
    void queue(int command,std::string msg){emit({command,bytes(msg)});}
    void open_peer(Phase p,const char* state){
        peer_=std::make_unique<proto::AsyncPeer>(cfg_.host,cfg_.gs,cfg_.max_queued_bytes);
        phase(p,state);
        if(pending_) {emit(*pending_);pending_.reset();}
    }
    void accumulate(const char* viewer_reason="bot mất kết nối"){
        if(viewer_)viewer_->disconnected(viewer_reason);
        const bool closed_main_socket=bool(peer_)&&bool(cfg_.main_quest);
        const contracts::SessionIdentity old{cfg_.bot_id,cfg_.world_id,role_,cfg_.lease_epoch,auth_generation_};
        if(monitor_){previous_hb_sent_+=monitor_->heartbeats_sent();previous_hb_ack_+=monitor_->heartbeats_received();previous_frames_+=monitor_->frames_observed();}
        region_enter_at_=0;
        monitor_.reset();projection_.reset();receiver_.reset();peer_.reset();login_.reset();pending_.reset();buffered_.clear();dispatcher_.clear();
        request_tracker_=proto::RequestTracker{};
        // The old socket is now destroyed. A queue flush or a requested
        // reconnect alone cannot authorize movement reconciliation.
        if(closed_main_socket)(void)main_quest_.movement_disconnected(old,monotonic_ms(),cfg_.qa_finish_intent);
    }
    void handle_frame(const ser::Frame& f){
        observability::trace("recv","cmd=",f.command," bytes=",f.body.size());
        if(f.command==32767)throw std::runtime_error("GameServer rejected packet");
        if(phase_!=Phase::online && request_tracker_.status()==proto::RequestTracker::Status::waiting)
            (void)request_tracker_.observe(f.command,auth_generation_);
        if(phase_==Phase::region_play&&f.command==106){
            auto main_entry=cfg_.main_quest?main_quest_.region_entry():std::nullopt;
            const auto* identity=qa_portal_intent_?&qa_portal_intent_->session:(main_entry?&main_entry->first:nullptr);
            if(!identity||!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||!projection_||
               (main_entry&&(!cfg_.main_policy||!cfg_.main_policy()))||
               !projection_->acknowledge_region_play(*identity,text_frame(f)))
                throw std::runtime_error("portal destination PLAY denied");
            // A real client loads the map before it announces itself. Announcing at once
            // can precede the server's own placement of the role, and then the entry
            // sync (sent to players found on the map grid) never reaches this role.
            region_enter_at_=monotonic_ms()+region_load_ms;
            return;
        }
        if(phase_==Phase::online||phase_==Phase::region_play||phase_==Phase::region_sync){
            if(!monitor_)throw std::runtime_error("online monitor missing");
            monitor_->observe(f,ms(),wall_ms());
            if(phase_==Phase::region_sync&&(f.command==45019||f.command==45025))
                std::cout<<"b1-region-speed-observed cmd="<<f.command<<" generation="<<auth_generation_
                         <<" resync="<<projection_->snapshot().map_resync_required<<"\n"<<std::flush;
            if(f.command==23)metrics_.last_ack_ms=monotonic_ms();
            return;
        }
        switch(phase_){
        case Phase::token:
            if(f.command==20){
                auto next=login_->receive(*receiver_,world_revision_,20,text_frame(f),ms());
                if(!next.packet || next.packet->command!=100)throw std::runtime_error("token exchange rejected");
                pending_=std::move(next.packet);
                phase(Phase::waiting_game,"switching-socket");
                next_action_=monotonic_ms()+150;
                // Close only *after* returning from the peer receive callback.
            }else capture(f);
            break;
        case Phase::login:
            if(f.command==100){
                auto next=login_->receive(*receiver_,world_revision_,100,text_frame(f),ms());
                if(!next.packet||next.packet->command!=101)throw std::runtime_error("GameServer login rejected");
                emit(*next.packet);phase(Phase::roles,"roster");
            }else capture(f);
            break;
        case Phase::roles:
            if(f.command==101){
                auto listing=text_frame(f);
                std::string role_name="P"+cfg_.user.substr(2);
                if(listing.rfind("0:",0)==0){
                    if(role_>0)throw std::runtime_error("persisted role missing from server");
                    if(creation_indeterminate_)
                        throw std::runtime_error("role-create ACK lost; roster empty, manual reconciliation required");
                    emit({102,bytes(k::create_role(uid_+":"+account_,0,role_name,cfg_.world_server_id,6))});
                    phase(Phase::create_role,"create-role");
                }else{
                    auto roster=k::Roster::parse(listing);
                    if(roster.rows().empty())throw std::runtime_error("invalid GameServer roster");
                    auto id=roster.rows().front().id;
                    if(role_>0&&role_!=id)throw std::runtime_error("role changed across reconnect");
                    role_=id;
                    creation_indeterminate_=false;
                    queue(104,uid_+":"+std::to_string(role_)+":LinuxFixture66:LinuxHarness");
                    phase(Phase::role_data,"load-role");
                }
            }else capture(f);
            break;
        case Phase::create_role:
            if(f.command==102){
                auto answer=text_frame(f);
                if(answer.rfind("1:",0)!=0)throw std::runtime_error("GameServer denied role creation");
                auto colon=answer.find(':'),dollar=answer.find('$',colon+1);
                if(colon==std::string::npos||dollar==std::string::npos)throw std::runtime_error("role ID missing");
                role_=std::stoll(answer.substr(colon+1,dollar-colon-1));
                creation_indeterminate_=false;
                queue(104,uid_+":"+std::to_string(role_)+":LinuxFixture66:LinuxHarness");
                phase(Phase::role_data,"load-role");
            }else capture(f);
            break;
        case Phase::role_data:
            if(f.command==104){
                auto body=inflate(f.body);
                auto row=cfg_.gameplay_catalog?ser::decode_message(*cfg_.gameplay_catalog,"role_data",body,{1,2,5,12,13,14}):fields(body);
                if(!row || num(*row,1)!=role_)throw std::runtime_error("GameServer role data mismatch");
                auto name=str(*row,2);auto level=num(*row,5);auto map=num(*row,12);auto x=num(*row,13);auto y=num(*row,14);
                if(!name||!level||!map||!x||!y||*name!="P"+cfg_.user.substr(2))throw std::runtime_error("invalid role data");
                if(*level<1 || (level_==0&&cfg_.expected_role==0&&*level!=1))throw std::runtime_error("new role not level 1");
                if(cfg_.expected_role>0&&cfg_.expected_role!=role_)throw std::runtime_error("persisted role ID mismatch");
                if(role_callback_ && !role_callback_(role_))throw std::runtime_error("BotStore rejected role assignment");
                if(cfg_.gameplay_catalog){
                    receiver_->inflate=proto::inflate_bounded;
                    projection_=std::make_unique<WorldProjection>(std::move(*row),*receiver_,cfg_.gameplay_catalog,
                        ktmbot::contracts::SessionIdentity{cfg_.bot_id,cfg_.world_id,role_,cfg_.lease_epoch,auth_generation_},monotonic_ms());
                    if(cfg_.qa_move&&(cfg_.qa_move->quest||cfg_.qa_move->portal)){
                        const contracts::SessionIdentity identity{cfg_.bot_id,cfg_.world_id,role_,cfg_.lease_epoch,auth_generation_};
                        if(cfg_.qa_move->quest)qa_quest_.bind(receiver_->world,identity);
                        projection_->set_observer([this,identity](const auto& frame,const auto& event,std::uint64_t now){
                            if(cfg_.qa_move->quest)
                                qa_quest_.observe(*cfg_.qa_move->quest,frame.command,event,receiver_->world,identity,now);
                            if(cfg_.qa_move->portal)observe_qa_portal(event,identity);
                        });
                    }else if(cfg_.main_quest){
                        const contracts::SessionIdentity identity{cfg_.bot_id,cfg_.world_id,role_,cfg_.lease_epoch,auth_generation_};
                        main_quest_.bind(receiver_->world,identity,*cfg_.main_quest);
                        if(main_quest_.movement_pending()&&
                           (!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||!cfg_.main_policy||!cfg_.main_policy()||
                            !main_quest_.fresh_role_loaded(projection_->view(identity),monotonic_ms(),cfg_.qa_finish_intent)))
                            throw std::runtime_error("fresh104 movement reconciliation rejected; no replay");
                        projection_->set_observer([this,identity](const auto& frame,const auto& event,std::uint64_t now){
                            main_quest_.observe(frame.command,event,receiver_->world,identity,now,frame.body);
                        });
                    }else if(cfg_.party){
                        party_.bind(*cfg_.party);
                        projection_->set_observer([this](const auto& frame,const auto&,std::uint64_t){
                            party_.observe(*cfg_.party,frame,receiver_->world,*cfg_.gameplay_catalog);
                        });
                    }
                }else projection_=std::make_unique<WorldProjection>(std::move(*row));
                level_=*level;
                queue(105,std::to_string(role_)+":"+std::to_string(dotnet_ticks()));
                phase(Phase::clock,"time-sync");
            }else capture(f);
            break;
        case Phase::clock:
            if(f.command==105){
                if(text_frame(f).rfind(std::to_string(role_),0)!=0)throw std::runtime_error("sync role mismatch");
                queue(106,std::to_string(role_));phase(Phase::play,"play");
            }else capture(f);
            break;
        case Phase::play:
            if(f.command==106){
                if(text_frame(f)!=std::to_string(role_))throw std::runtime_error("PLAY denied");
                auto snap=projection_->snapshot();
                monitor_=std::make_unique<SessionMonitor>(*receiver_,role_,snap.map,snap.x,snap.y,ms(),projection_.get());
                phase_=Phase::online;metrics_.state="online";deadline_=0;start_online_=monotonic_ms();
                for(const auto& held:buffered_)monitor_->observe(held,ms(),wall_ms());buffered_.clear();
                // PLAY alone is not the normal client region-entry flow.
                // Active gameplay needs 124 to clear WaitingForChangeMap and
                // trigger OnEnterMap, including after a verified position reload.
                if(cfg_.party||cfg_.main_quest||cfg_.qa_move){
                    if(!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||
                       !peer_||!transmit({124,{}}))
                        throw std::runtime_error("initial gameplay enter-map could not be queued");
                    std::cout<<"gameplay-initial-enter=QUEUED role="<<role_<<" generation="<<auth_generation_<<"\n"<<std::flush;
                }
                metrics_.last_ack_ms=monotonic_ms();
                if(cfg_.gameplay_catalog){
                    const auto view=gameplay_view();
                    if(!view.fresh_for(view.session))throw std::runtime_error("online projection lacks current authority");
                    std::cout<<"gameplay-observation-ready=PASS bot="<<cfg_.bot_id<<" role="<<role_
                             <<" epoch="<<cfg_.lease_epoch<<" generation="<<auth_generation_<<" mode=read-only\n";
                }
                std::cout<<"async-bot-online=PASS bot="<<cfg_.bot_id<<" role="<<role_<<" level="<<snap.level<<" map="<<snap.map<<"\n";
            }else capture(f);
            break;
        default:capture(f);break;
        }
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
        if(!view.fresh_for(view.session)||!peer_||!peer_->ready()){fail_qa_move("missing current typed session");return;}
        const auto snap=projection_->snapshot();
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
                suspend("qa-move-authoritative-reload");
            }
            return;
        }
        if(now-start_online_<1000)return; // QA fixture settling time, not gameplay policy
        if(snap.level!=1||snap.map!=cfg_.qa_move->map){fail_qa_move("fresh level-1 map required");return;}
        ktmbot::contracts::WorkerBudget budget{view.session,1,peer_->queued_bytes(),cfg_.max_queued_bytes,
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
        if(!cfg_.qa_lease_valid()||!transmit(plan.command->packet)){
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
        const auto& role=receiver_->world.character.role;
        const auto& gate=*cfg_.qa_move->portal;
        if(role.number(12)!=gate.destination||role.number(13)!=gate.exit.x||role.number(14)!=gate.exit.y){
            fail_qa_portal("server returned an unexpected destination; no replay");return;
        }
        if(cfg_.qa_move->drop_portal_receipt){
            // The capability does not consume this receipt. The Core decoder
            // still forces a resync; the next tick closes the old socket.
            if(!std::exchange(qa_portal_receipt_withheld_,true))
                std::cout<<"b1-portal-receipt=WITHHELD role="<<role_<<" map="<<gate.destination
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
        if(!view.fresh_for(view.session)||!peer_||!peer_->ready()){
            fail_qa_portal("missing current typed session");return;
        }
        const auto& gate=*cfg_.qa_move->portal;
        const auto snap=projection_->snapshot();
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
            if(now>=qa_portal_deadline_){suspend("qa-portal-receipt-timeout; no replay");}
            return;
        }
        const contracts::WorkerBudget budget{view.session,1,peer_->queued_bytes(),cfg_.max_queued_bytes,1,true,true,true};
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
        if(!cfg_.qa_lease_valid()||!transmit(plan.command->packet)){
            fail_qa_portal("portal queue or authority rejected; no replay");return;
        }
        std::cout<<"b1-portal=QUEUED bot="<<cfg_.bot_id<<" role="<<snap.role<<" from="<<snap.map<<" to="
                 <<gate.destination<<" command="<<plan.command->packet.command<<"\n"<<std::flush;
    }
    void capture(const ser::Frame& f){
        if(buffered_.size()>=512)throw std::runtime_error("bounded incoming queue full");
        buffered_.push_back(f);
    }
public:
    explicit AsyncBot(Settings config,std::function<bool(std::int64_t)> role_callback={}):cfg_(std::move(config)),
        role_(cfg_.expected_role),role_callback_(std::move(role_callback)){trace_intents();}
    [[nodiscard]] const std::string& id()const{return cfg_.bot_id;}
    // Nhận mọi khung server gửi (sau khi xử lý) và khung bot gửi đi; feed tự lọc theo contract.
    void attach_viewer(std::unique_ptr<ktmbot::worker::FrameSink> feed){viewer_=std::move(feed);}
    [[nodiscard]] bool online()const{return phase_==Phase::online;}
    [[nodiscard]] bool qa_move_passed()const{return qa_move_stage_==QaMoveStage::passed;}
    [[nodiscard]] bool qa_move_failed()const{return qa_move_stage_==QaMoveStage::failed||qa_quest_.failed()||qa_portal_stage_==QaPortalStage::failed;}
    [[nodiscard]] bool pending_auth()const{return auth_inflight_;}
    [[nodiscard]] bool quarantined()const{return phase_==Phase::failed;}
    [[nodiscard]] bool recovering()const{return phase_==Phase::backoff;}

    [[nodiscard]] int fd()const{return peer_?peer_->fd():-1;}
    [[nodiscard]] short events()const{return peer_?peer_->events():0;}
    [[nodiscard]] const Metrics& metrics()const{return metrics_;}
    [[nodiscard]] std::int64_t role()const{return role_;}
    [[nodiscard]] std::uint64_t heartbeats_sent()const{return previous_hb_sent_+(monitor_?monitor_->heartbeats_sent():0);}
    [[nodiscard]] std::uint64_t heartbeats_ack()const{return previous_hb_ack_+(monitor_?monitor_->heartbeats_received():0);}
    [[nodiscard]] std::uint64_t frames()const{return previous_frames_+(monitor_?monitor_->frames_observed():0);}
    [[nodiscard]] int recoveries()const{return recoveries_;}
    // Borrow for this event-loop turn only. The caller must still verify
    // live lease and effective policy. This path never enables gameplay sends.
    [[nodiscard]] ktmbot::contracts::CoreStateView gameplay_view()const{
        ktmbot::contracts::SessionIdentity identity{cfg_.bot_id,cfg_.world_id,role_,cfg_.lease_epoch,auth_generation_};
        if(!online()||!projection_)return {identity,nullptr,0,true};
        return projection_->view(identity);
    }
    [[nodiscard]] WorldProjection::Snapshot snapshot()const{return projection_?projection_->snapshot():WorldProjection::Snapshot{};}
    void close(){accumulate("bot dừng");phase_=Phase::offline;metrics_.state="offline";requested_stop_=true;}
    bool request_auth(proto::AsyncSdk& sdk){
        if(requested_stop_||auth_inflight_||peer_||
           (phase_!=Phase::offline&&phase_!=Phase::backoff))return false;
        if(phase_==Phase::backoff&&monotonic_ms()<next_action_)return false;
        if(phase_==Phase::failed)return false;
        auto attempt=++auth_generation_;
        if(!sdk.start(cfg_.bot_id,cfg_.host,cfg_.sdk,cfg_.user,cfg_.password,role_==0&&attempt==1,attempt)){
            --auth_generation_;return false;
        }
        auth_inflight_=true;metrics_.auth_attempts++;
        phase(Phase::waiting_auth,"authenticating");return true;
    }
    void on_auth(proto::AuthResult& result){
        if(result.attempt!=auth_generation_||requested_stop_)return; // ignore stale response after generation change
        auth_inflight_=false;
        if(!result.identity){suspend(result.error);return;}
        uid_=result.identity->uid;account_=result.identity->user;
        receiver_=std::make_unique<k::Receiver>();login_=std::make_unique<k::WorldLogin>();
        pending_=login_->authorize(*result.identity,cfg_.world_server_id,20140624,"LinuxFixture66");
        if(!pending_||pending_->command!=20)throw std::runtime_error("ktmcore WorldLogin token command missing");
        world_revision_=login_->revision();
        open_peer(Phase::token,"token-exchange");
    }
    void on_network(short revents){
        if(!peer_)return;
        auto* current=peer_.get();
        try{
            current->ready_events(revents,[&](const ser::Frame& f){dispatcher_.push(f);});
            dispatcher_.drain([&](const ser::Frame& f){
                handle_frame(f);
                if(viewer_)viewer_->frame(ktmbot::worker::FrameDirection::server_to_bot,f.command,f.body);
            });
        }catch(const std::exception& e){suspend(e.what());return;}
        if(phase_==Phase::waiting_game)peer_.reset();
    }
    bool main_quest_failed()const{return main_quest_.failed();}
    bool party_failed()const{return party_.failed();}
    void suspend(std::string error){
        if(requested_stop_)return;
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
        if(phase_==Phase::online||phase_==Phase::region_play||phase_==Phase::region_sync){
            metrics_.online_ms+=monotonic_ms()-start_online_;
        }
        if(cfg_.qa_move||cfg_.main_quest)std::cout<<"gameplay-session-reload reason="<<error<<" generation="<<auth_generation_<<"\n"<<std::flush;
        metrics_.error=std::move(error);
        if(request_tracker_.status()==proto::RequestTracker::Status::waiting &&
           request_tracker_.command()==102)creation_indeterminate_=true;
        // Stopping a bot while it enters the game also lands here; that is not a fault.
        const bool stopping=cfg_.qa_lease_valid&&!cfg_.qa_lease_valid();
        if(!stopping)observability::trace_fault(metrics_.error);
        else observability::trace("phase","interrupted by stop: ",metrics_.error);
        // Người xem cần biết bot bị dừng chủ động, không phải mất kết nối.
        request_tracker_.disconnect();accumulate(stopping?"bot dừng":"bot mất kết nối");auth_inflight_=false;
        if(recoveries_>=cfg_.reconnect_budget){phase(Phase::failed,"quarantined");std::cout<<"async-bot-quarantined="<<cfg_.bot_id<<"\n";return;}
        ++recoveries_;next_action_=monotonic_ms()+cfg_.retry_backoff_ms;
        phase(Phase::backoff,"recovering");
        std::cout<<"async-bot-retry="<<cfg_.bot_id<<" attempt="<<recoveries_<<"\n";
    }
    void tick(){
        if(requested_stop_)return;
        const auto now=monotonic_ms();
        if(phase_==Phase::waiting_game && now>=next_action_ && !peer_){
            open_peer(Phase::login,"login");return;
        }
        if(phase_==Phase::region_play&&region_enter_at_&&now>=region_enter_at_){
            region_enter_at_=0;
            if(!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||!peer_||!transmit({124,{}})){suspend("portal region enter not sent");return;}
            phase(Phase::region_sync,"portal-region-sync");
            std::cout<<"b1-portal-region=ENTER_QUEUED role="<<role_<<" generation="
                     <<auth_generation_<<"\n"<<std::flush;
        }
        if(phase_==Phase::region_sync&&projection_&&!projection_->snapshot().map_resync_required){
            if(cfg_.main_quest&&!qa_portal_intent_){
                auto entry=main_quest_.region_entry();
                if(!entry||!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||!cfg_.main_policy||!cfg_.main_policy()||
                   !main_quest_.region_entered(projection_->view(entry->first),cfg_.qa_finish_intent,now)){
                    suspend("main quest portal region lost authority");return;
                }
                std::cout<<"main-portal-region=PASS role="<<role_<<" map="<<projection_->snapshot().map<<" generation="<<auth_generation_<<"\n"<<std::flush;
                metrics_.online_ms+=now-start_online_;accumulate("bot vào lại phiên");auth_inflight_=false;next_action_=now+cfg_.retry_backoff_ms;
                phase(Phase::backoff,"main-portal-reload");return;
            }
            if(!qa_portal_intent_||!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||
               !projection_->view(qa_portal_intent_->session).fresh_for(qa_portal_intent_->session)){
                suspend("portal region sync lost authority");return;
            }
            qa_portal_entered_=true;
            std::cout<<"b1-portal-region=PASS role="<<role_<<" map="<<projection_->snapshot().map
                     <<" generation="<<auth_generation_<<" same-socket=1\n"<<std::flush;
            // A separate login in this QA lane proves persistence, rather
            // than treating the entry handshake as a saved role snapshot.
            suspend("qa-portal-authoritative-reload");return;
        }
        if(phase_==Phase::online){
            trace_state(now);
            if(projection_ && projection_->snapshot().map_resync_required){
                auto main_entry=cfg_.main_quest?main_quest_.region_entry():std::nullopt;
                const bool qa_entry=qa_portal_stage_==QaPortalStage::waiting&&qa_portal_reply_&&qa_portal_intent_;
                const auto* identity=qa_entry?&qa_portal_intent_->session:(main_entry?&main_entry->first:nullptr);
                const auto destination=qa_entry?cfg_.qa_move->portal->destination:(main_entry?main_entry->second:0);
                if(identity&&cfg_.qa_lease_valid&&cfg_.qa_lease_valid()&&
                   (!main_entry||(cfg_.main_policy&&cfg_.main_policy()))&&
                   projection_->begin_region_entry(*identity,destination)){
                    try {
                        queue(106,std::to_string(role_));
                        phase(Phase::region_play,"portal-region-play");
                        std::cout<<"b1-portal-region=PLAY_QUEUED role="<<role_<<" generation="
                                 <<auth_generation_<<"\n"<<std::flush;
                    }catch(const std::exception&){
                        suspend("portal region PLAY could not be queued; no portal replay");
                    }
                }else suspend("server-map-transition-resync");
                return;
            }
            tick_qa_move(now);
            if(phase_!=Phase::online)return;
            tick_qa_portal(now);
            if(phase_!=Phase::online)return;
            if(cfg_.qa_move&&cfg_.qa_move->quest&&qa_move_passed()){
                if(qa_quest_.take_drop_request()){suspend("qa-quest-withheld-receipt");return;}
                const auto view=gameplay_view();
                if(qa_quest_.tick(*cfg_.qa_move->quest,view,*receiver_,*cfg_.gameplay_catalog,now,
                    cfg_.qa_lease_valid&&cfg_.qa_lease_valid(),cfg_.qa_start_intent,cfg_.qa_finish_intent,
                    [&](int cmd,std::span<const std::uint8_t> body){
                        return cfg_.qa_lease_valid()&&peer_&&transmit({cmd,ser::Bytes{body.begin(),body.end()}});
                    })){
                    suspend("qa-quest-authoritative-reload");return;
                }
            }
            if(cfg_.main_quest&&!main_quest_.done()&&!main_quest_.failed()){
                // Position/vision is a normal core pulse, not a guessed route
                // update. Only send when movement is not awaiting server proof.
                if(main_quest_.scene_pulse_allowed()&&(!monitor_||!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||
                   !monitor_->tick_scene(ms(),wall_ms(),[&](int cmd,std::span<const std::uint8_t> body){
                       return peer_&&transmit({cmd,ser::Bytes{body.begin(),body.end()}});
                   }))){suspend("mainline scene pulse failed or lost ownership");return;}
                const auto view=gameplay_view();
                const bool owns=cfg_.qa_lease_valid&&cfg_.qa_lease_valid();
                const bool allowed=cfg_.main_policy&&cfg_.main_policy();
                const contracts::WorkerBudget budget{view.session,1,peer_->queued_bytes(),cfg_.max_queued_bytes,1,owns,true,allowed};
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
                if(main_quest_.tick(*cfg_.main_quest,view,budget,*receiver_,*cfg_.gameplay_catalog,now,
                    cfg_.qa_start_intent,cfg_.qa_finish_intent,[&](int cmd,std::span<const std::uint8_t> body){
                        return cfg_.qa_lease_valid()&&cfg_.main_policy()&&peer_&&transmit({cmd,ser::Bytes{body.begin(),body.end()}});
                    })){
                    // Planned snapshot reload does not spend the unexpected
                    // network-failure budget; the ordinary bounded backoff stays.
                    metrics_.online_ms+=now-start_online_;
                    accumulate("bot vào lại phiên");auth_inflight_=false;next_action_=now+cfg_.retry_backoff_ms;
                    phase(Phase::backoff,"main-quest-reload");
                    return;
                }
            }
            if(cfg_.party&&!party_.done()&&!party_.failed()){
                if(!monitor_||!cfg_.qa_lease_valid||!cfg_.qa_lease_valid()||
                   !monitor_->tick_scene(ms(),wall_ms(),[&](int cmd,std::span<const std::uint8_t> body){
                       return peer_&&transmit({cmd,ser::Bytes{body.begin(),body.end()}});
                   })){suspend("party scene pulse failed or lost ownership");return;}
                const auto view=gameplay_view();
                const bool owns=cfg_.qa_lease_valid&&cfg_.qa_lease_valid();
                const bool allowed=cfg_.party_policy&&cfg_.party_policy();
                const contracts::WorkerBudget budget{view.session,1,peer_->queued_bytes(),cfg_.max_queued_bytes,1,owns,true,allowed};
                party_.tick(*cfg_.party,view,budget,*cfg_.gameplay_catalog,now,
                    cfg_.qa_start_intent,cfg_.qa_finish_intent,[&](int cmd,std::span<const std::uint8_t> body){
                        return cfg_.qa_lease_valid()&&cfg_.party_policy()&&peer_&&transmit({cmd,ser::Bytes{body.begin(),body.end()}});
                    });
            }
            if(cfg_.force_drop_seconds>0&&!forced_drop_ && now-start_online_>=static_cast<std::uint64_t>(cfg_.force_drop_seconds)*1000){
                forced_drop_=true;suspend("qa-forced-drop");return;
            }
            if(monitor_ && peer_){
                if(!monitor_->tick(ms(),wall_ms(),[&](int command,std::span<const std::uint8_t> body){
                    return transmit({command,ser::Bytes{body.begin(),body.end()}});
                })) {suspend("heartbeat queue full");return;}
                if(heartbeats_sent()>heartbeats_ack()+2 && metrics_.last_ack_ms>0 && now-metrics_.last_ack_ms>60000){suspend("missing heartbeat ACK");return;}
            }
        }else if(phase_!=Phase::waiting_game && phase_!=Phase::backoff && phase_!=Phase::offline && phase_!=Phase::failed &&
                 deadline_!=0&&now>deadline_){suspend("login phase timeout");}
    }
};
} // namespace ktmbot::worker
