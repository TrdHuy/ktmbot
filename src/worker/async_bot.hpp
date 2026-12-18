#pragma once
#include "../protocol/async_network.hpp"
#include "../protocol/async_sdk.hpp"
#include "../protocol/dispatcher.hpp"
#include "../protocol/gameplay_catalog.hpp"
#include "../state/world_projection.hpp"
#include "../protocol/session_monitor.hpp"
#include "../protocol/wire_helpers.hpp"  // Pure wire adapters; never import blocking login harness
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
};
struct Metrics {
    std::uint64_t frames=0,hb_sent=0,hb_ack=0,auth_attempts=0,reconnects=0,online_ms=0;
    std::uint64_t last_ack_ms=0;
    std::string state="offline",error;
};
class AsyncBot {
    enum class Phase {offline,waiting_auth,token,waiting_game,login,roles,create_role,role_data,clock,play,online,backoff,failed};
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
    static std::uint64_t monotonic_ms(){return static_cast<std::uint64_t>(ms());}
    static std::string text_frame(const ser::Frame& f){return std::string(f.body.begin(),f.body.end());}
    void phase(Phase p,const char* label){phase_=p;metrics_.state=label;deadline_=monotonic_ms()+cfg_.connect_timeout_ms;}
    void emit(const ser::Frame& f){
        if(!peer_ || !peer_->send(f))throw std::runtime_error("bounded outbound queue exceeded");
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
    void accumulate(){
        if(monitor_){previous_hb_sent_+=monitor_->heartbeats_sent();previous_hb_ack_+=monitor_->heartbeats_received();previous_frames_+=monitor_->frames_observed();}
        monitor_.reset();projection_.reset();receiver_.reset();peer_.reset();login_.reset();pending_.reset();buffered_.clear();dispatcher_.clear();
        request_tracker_=proto::RequestTracker{};
    }
    void handle_frame(const ser::Frame& f){
        if(f.command==32767)throw std::runtime_error("GameServer rejected packet");
        if(phase_!=Phase::online && request_tracker_.status()==proto::RequestTracker::Status::waiting)
            (void)request_tracker_.observe(f.command,auth_generation_);
        if(phase_==Phase::online){
            if(!monitor_)throw std::runtime_error("online monitor missing");
            monitor_->observe(f,ms(),wall_ms());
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
    void capture(const ser::Frame& f){
        if(buffered_.size()>=512)throw std::runtime_error("bounded incoming queue full");
        buffered_.push_back(f);
    }
public:
    explicit AsyncBot(Settings config,std::function<bool(std::int64_t)> role_callback={}):cfg_(std::move(config)),
        role_(cfg_.expected_role),role_callback_(std::move(role_callback)){}
    [[nodiscard]] const std::string& id()const{return cfg_.bot_id;}
    [[nodiscard]] bool online()const{return phase_==Phase::online;}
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
    void close(){accumulate();phase_=Phase::offline;metrics_.state="offline";requested_stop_=true;}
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
            dispatcher_.drain([&](const ser::Frame& f){handle_frame(f);});
        }catch(const std::exception& e){suspend(e.what());return;}
        if(phase_==Phase::waiting_game)peer_.reset();
    }
    void suspend(std::string error){
        if(requested_stop_)return;
        if(phase_==Phase::online){metrics_.online_ms+=monotonic_ms()-start_online_;}
        metrics_.error=std::move(error);
        if(request_tracker_.status()==proto::RequestTracker::Status::waiting &&
           request_tracker_.command()==102)creation_indeterminate_=true;
        request_tracker_.disconnect();accumulate();auth_inflight_=false;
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
        if(phase_==Phase::online){
            if(projection_ && projection_->snapshot().map_resync_required){
                suspend("server-map-transition-resync");return;
            }
            if(cfg_.force_drop_seconds>0&&!forced_drop_ && now-start_online_>=static_cast<std::uint64_t>(cfg_.force_drop_seconds)*1000){
                forced_drop_=true;suspend("qa-forced-drop");return;
            }
            if(monitor_ && peer_){
                if(!monitor_->tick(ms(),wall_ms(),[&](int command,std::span<const std::uint8_t> body){
                    return peer_->send({command,ser::Bytes{body.begin(),body.end()}});
                })) {suspend("heartbeat queue full");return;}
                if(heartbeats_sent()>heartbeats_ack()+2 && metrics_.last_ack_ms>0 && now-metrics_.last_ack_ms>60000){suspend("missing heartbeat ACK");return;}
            }
        }else if(phase_!=Phase::waiting_game && phase_!=Phase::backoff && phase_!=Phase::offline && phase_!=Phase::failed &&
                 deadline_!=0&&now>deadline_){suspend("login phase timeout");}
    }
};
} // namespace ktmbot::worker
