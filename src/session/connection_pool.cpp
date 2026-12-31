// Cài đặt contracts::GameConnection và contracts::ConnectionPool (architecture §8).
// Phần kết nối tách từ src/worker/async_bot.hpp: đăng nhập SDK/game, phase, nhịp tim, đổi map trong phiên, transmit.
// Contract "luôn ở trong game": đăng nhập đúng một lần; phiên kết thúc (end) thì pha ended mãi, không bao giờ tự
// đăng nhập lại. Socket game không close() ngay mà đóng bằng FIN qua Pool (socket_close.hpp), để hook on_ended chạy
// trước khi hủy socket không làm dữ liệu chưa đọc biến thành TCP reset.
#include "contract/session.hpp"
#include "socket_close.hpp"
#include "async_network.hpp"
#include "async_sdk.hpp"
#include "control_relay.hpp"
#include "dispatcher.hpp"
#include "gameplay_catalog.hpp"
#include "session_monitor.hpp"
#include "wire_helpers.hpp"
#include "world_projection.hpp"
#include <ktmcore/session/world_login.hpp>
#include <ktmcore/session/roles.hpp>
#include <ktmcore/session/batch.hpp>
#include <poll.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace ktmbot::session {
namespace {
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
using contracts::ConnectionPhase;

class Pool;

class Connection final : public contracts::GameConnection {
    friend class Pool;
    enum class Phase {offline,waiting_auth,token,waiting_game,login,roles,create_role,role_data,clock,play,online,region_play,region_sync,ended};
    Pool& pool_;
    contracts::ConnectionConfig cfg_;
    std::shared_ptr<const ser::Schema> catalog_;
    contracts::ConnectionHooks hooks_;
    Phase phase_=Phase::offline;
    std::unique_ptr<proto::AsyncPeer> peer_;
    std::unique_ptr<k::WorldLogin> login_;
    std::unique_ptr<k::Receiver> receiver_;
    std::unique_ptr<WorldProjection> projection_;
    std::unique_ptr<SessionMonitor> monitor_;
    ControlRelay control_;                        // gói của người điều khiển bot và những gì họ để dở
    std::vector<ser::Frame> buffered_;
    proto::Dispatcher dispatcher_{512,4*1024*1024};
    std::size_t unqueued_=0;                      // gói của lượt đọc này chưa vào dispatcher_
    proto::RequestTracker request_tracker_;
    bool creation_indeterminate_=false;
    std::optional<ser::Frame> pending_;
    std::string uid_,account_;
    std::int64_t role_=0,level_=0;
    std::uint64_t auth_generation_=0,world_revision_=0,deadline_=0,next_action_=0,start_online_=0;
    std::uint64_t previous_hb_sent_=0,previous_hb_ack_=0,previous_frames_=0;
    bool auth_inflight_=false,requested_stop_=false,was_online_=false;
    std::optional<contracts::SessionEnd> ended_;
    mutable contracts::ConnectionMetrics metrics_;
    std::uint64_t next_state_trace_=0;std::string last_state_trace_;
    std::uint64_t region_enter_at_=0,region_retry_at_=0;
    std::uint64_t polled_at_=0,stalled_ms_=0;     // lần poll trước; khoảng cách tới lần poll này
    bool deadline_forgiven_=false;                // đã bù hạn chờ của bước này cho lúc worker đứng
    // Do Pool::wait() ghi lại, poll() xử lý.
    short revents_=0;
    std::vector<proto::AuthResult> auth_results_;
    const OnFrame* on_frame_=nullptr;

    // Không truyền catalog mà bật quan sát gameplay thì dùng catalog mặc định của session (như daemon cũ).
    static std::shared_ptr<const ser::Schema> default_catalog(const contracts::ConnectionConfig& c){
        if(!c.observe_gameplay)return nullptr;
        return c.catalog?c.catalog:proto::gameplay_reference_catalog();
    }
    static std::uint64_t monotonic_ms(){return static_cast<std::uint64_t>(ms());}
    static std::string text_frame(const ser::Frame& f){return std::string(f.body.begin(),f.body.end());}
    template<class... Parts> void trace(std::string_view kind,const Parts&... parts){
        if(!cfg_.tracer)return;
        std::ostringstream text;(text<<...<<parts);cfg_.tracer->add(kind,text.view());
    }
    void trace_fault(std::string_view reason){if(cfg_.tracer)cfg_.tracer->fault(reason);}
    bool lease_ok()const{return cfg_.owns_lease&&cfg_.owns_lease();}
    // owns_lease trả false: người vận hành tắt bot hay worker khác đã nhận (#261).
    contracts::SessionEndCause stop_cause()const{return cfg_.stop_cause?cfg_.stop_cause():contracts::SessionEndCause::operator_stop;}
    static bool stopping(contracts::SessionEndCause c){
        return c==contracts::SessionEndCause::operator_stop||c==contracts::SessionEndCause::lease_lost;
    }
    contracts::SessionIdentity full_identity()const{
        return {cfg_.bot_id,cfg_.world_id,role_,cfg_.lease_epoch,auth_generation_};
    }
    // Command number and size only: login frames carry credentials.
    bool send_frame(const ser::Frame& f){
        const bool sent=peer_->send(f);
        trace("send","cmd=",f.command," bytes=",f.body.size()," queued=",peer_->queued_bytes()," ok=",sent);
        // Như kênh xem của đường cũ: báo khi gói đã vào hàng đợi gửi; body là bản rõ, XOR chỉ có khi mã hóa khung.
        if(sent&&catalog_&&(f.command==123||f.command==413))control_.sent(f,*catalog_,monotonic_ms());
        // Thanh kỹ năng: server không trả lời 45002, nên World nhớ nội dung vừa gửi, của bot lẫn của người điều khiển (KiemTheMobile#336).
        if(sent&&f.command==45002&&receiver_){
            auto& role=receiver_->world.character.role.fields;
            std::erase_if(role,[](const auto& field){return field.first==30;});
            role.emplace_back(30,ser::Value{std::string(f.body.begin(),f.body.end())});
        }
        if(sent&&hooks_.on_sent)hooks_.on_sent(f.command,std::span<const std::uint8_t>(f.body.data(),f.body.size()));
        return sent;
    }
    void trace_state(std::uint64_t now){
        if(!projection_||now<next_state_trace_)return;
        next_state_trace_=now+1000;const auto s=projection_->snapshot();
        std::ostringstream text;text<<"map="<<s.map<<" x="<<s.x<<" y="<<s.y<<" hp="<<s.hp<<" mp="<<s.mp<<" level="<<s.level
            <<" xp="<<s.experience<<" items="<<s.inventory_items<<" resync="<<s.map_resync_required;
        if(text.view()==last_state_trace_)return;
        last_state_trace_=text.str();trace("state",last_state_trace_);
    }
    void phase(Phase p,const char* label){
        trace("phase",label," generation=",auth_generation_);phase_=p;metrics_.state=label;deadline_=monotonic_ms()+cfg_.connect_timeout_ms;deadline_forgiven_=false;}
    void emit(const ser::Frame& f){
        if(!peer_ || !send_frame(f))throw std::runtime_error("bounded outbound queue exceeded");
        // Legacy protocol has no request IDs; a single in-flight command and
        // authorization epoch give the strongest correlation available.
        request_tracker_.expect(f.command,auth_generation_,monotonic_ms(),
                                static_cast<std::uint64_t>(cfg_.connect_timeout_ms),f.command==102);
    }
    void queue(int command,std::string msg){emit({command,bytes(msg)});}
    void open_peer(Phase p,const char* state){
        peer_=std::make_unique<proto::AsyncPeer>(cfg_.host,cfg_.game_port,cfg_.max_queued_bytes);
        phase(p,state);
        if(pending_) {emit(*pending_);pending_.reset();}
    }
    // Báo worker trước khi hủy socket. Thế hệ kết nối = 0 khi chưa có socket game nào (đăng nhập SDK hỏng),
    // để worker không coi đó là một lần đóng socket.
    void notify_ended(const contracts::SessionEnd& end){
        if(!hooks_.on_ended)return;
        auto old=full_identity();
        if(!peer_)old.connection_generation=0;
        hooks_.on_ended(old,end);
    }
    // Lỗi ném ra trong lúc chạy: phân loại ai gây ra theo nơi và lúc xảy ra (contract SessionEndCause).
    contracts::SessionEnd classify(std::string what)const{
        using C=contracts::SessionEndCause;
        const bool online=phase_==Phase::online||phase_==Phase::region_play||phase_==Phase::region_sync;
        C cause=online?C::bot_fault:C::login_rejected;
        std::int64_t code=0;
        // Hàng đợi của bot đầy là lỗi trong bot, kể cả lúc đăng nhập; kèm thời gian worker đứng (#278).
        if(what.find("inbound queue limit exceeded")!=std::string::npos)
            return {C::bot_fault,what+" stalled-ms="+std::to_string(stalled_ms_),0};
        if(what.rfind("tcp server EOF",0)==0||what.rfind("tcp peer closed",0)==0)cause=C::server_closed;
        else if(what.rfind("tcp ",0)==0||what.rfind("SDK HTTP error",0)==0)cause=C::network;
        else if(what.find("rejected packet")!=std::string::npos||what.find("rejected a command")!=std::string::npos){
            cause=C::server_closed;code=32767;
        }
        else if(what.rfind("SDK ",0)==0)cause=C::login_rejected;
        // Worker hoặc BotStore không nhận role vừa tải: lỗi trong bot, không phải server từ chối.
        else if(what.find("rejected by worker")!=std::string::npos||what.find("BotStore rejected")!=std::string::npos)
            cause=C::bot_fault;
        return {cause,std::move(what),code};
    }
    void fail(std::string what){end(classify(std::move(what)));}
    // Trả socket cho Pool đóng bằng FIN (không close() thẳng: dễ thành TCP reset).
    void release_peer();
    void accumulate(){
        if(monitor_){previous_hb_sent_+=monitor_->heartbeats_sent();previous_hb_ack_+=monitor_->heartbeats_received();previous_frames_+=monitor_->frames_observed();}
        region_enter_at_=region_retry_at_=0;revents_=0;
        monitor_.reset();projection_.reset();receiver_.reset();release_peer();login_.reset();pending_.reset();buffered_.clear();discard_inbound();
        request_tracker_=proto::RequestTracker{};control_={};
    }
    void deliver(const ser::Frame& frame,const k::WorldEvent& event){
        if(on_frame_&&*on_frame_)(*on_frame_)(frame,event);
    }
    void handle_frame(const ser::Frame& f){
        trace("recv","cmd=",f.command," bytes=",f.body.size());
        if(f.command==32767)throw std::runtime_error("GameServer rejected packet");
        if(phase_!=Phase::online && request_tracker_.status()==proto::RequestTracker::Status::waiting)
            (void)request_tracker_.observe(f.command,auth_generation_);
        if(phase_==Phase::region_play&&f.command==106){
            const auto identity=full_identity();
            if(!projection_||!projection_->acknowledge_region_play(identity,text_frame(f)))
                throw std::runtime_error("map change PLAY reply does not match role");
            // A real client loads the map before it announces itself. Announcing at once
            // can precede the server's own placement of the role, and then the entry
            // sync (sent to players found on the map grid) never reaches this role.
            region_enter_at_=monotonic_ms()+std::uint64_t(cfg_.region_enter_delay_ms);
            return;
        }
        if(phase_==Phase::online||phase_==Phase::region_play||phase_==Phase::region_sync){
            if(!monitor_)throw std::runtime_error("online monitor missing");
            monitor_->observe(f,ms(),wall_ms());
            if(phase_==Phase::region_sync&&(f.command==45019||f.command==45025))
                std::cout<<"b1-region-speed-observed cmd="<<f.command<<" generation="<<auth_generation_
                         <<" resync="<<projection_->snapshot().map_resync_required<<"\n"<<std::flush;
            // Nhịp tim không đổi World nên không qua observer của projection; vẫn chuyển như mọi gói (SCClientHeart::Ticks là giờ máy chủ).
            if(f.command==23){metrics_.last_ack_ms=monotonic_ms();deliver(f,k::WorldEvent{});}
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
                auto row=catalog_?ser::decode_message(*catalog_,"role_data",body,{1,2,5,12,13,14}):fields(body);
                if(!row || num(*row,1)!=role_)throw std::runtime_error("GameServer role data mismatch");
                auto name=str(*row,2);auto level=num(*row,5);auto map=num(*row,12);auto x=num(*row,13);auto y=num(*row,14);
                if(!name||!level||!map||!x||!y||*name!="P"+cfg_.user.substr(2))throw std::runtime_error("invalid role data");
                if(*level<1 || (level_==0&&cfg_.expected_role==0&&*level!=1))throw std::runtime_error("new role not level 1");
                if(cfg_.expected_role>0&&cfg_.expected_role!=role_)throw std::runtime_error("persisted role ID mismatch");
                if(cfg_.assign_role && !cfg_.assign_role(role_))throw std::runtime_error("BotStore rejected role assignment");
                if(catalog_){
                    receiver_->inflate=proto::inflate_bounded;
                    projection_=std::make_unique<WorldProjection>(std::move(*row),*receiver_,catalog_,full_identity(),monotonic_ms());
                    projection_->set_observer([this](const auto& frame,const auto& event,std::uint64_t){
                        control_.received(frame,event,role_);deliver(frame,event);});
                    // Gameplay gắn và đối chiếu với lần tải role mới; lỗi ném ra giữ nguyên lý do.
                    if(hooks_.on_role_loaded&&!hooks_.on_role_loaded(full_identity()))
                        throw std::runtime_error("role load rejected by worker");
                }else projection_=std::make_unique<WorldProjection>(std::move(*row));
                level_=*level;
                // poll() gọi on_frame cho từng gói (contract connection.hpp). Gói 104 lúc bắt tay cũng vậy, với
                // WorldEvent rỗng: bên nhận khung (kênh xem) bắt đầu phiên từ chính gói này, thiếu nó thì hub
                // báo "bot không online". Các gói đăng nhập khác (20, 100–103, 105, 106) vẫn không chuyển.
                deliver(f,k::WorldEvent{});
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
                // trigger OnEnterMap.
                if(cfg_.gameplay){
                    if(!lease_ok()||!peer_||!send_frame({124,{}}))
                        throw std::runtime_error("initial gameplay enter-map could not be queued");
                    std::cout<<"gameplay-initial-enter=QUEUED role="<<role_<<" generation="<<auth_generation_<<"\n"<<std::flush;
                }
                metrics_.last_ack_ms=monotonic_ms();
                if(catalog_){
                    const auto view=this->view();
                    if(!view.fresh_for(view.session))throw std::runtime_error("online projection lacks current authority");
                    std::cout<<"gameplay-observation-ready=PASS bot="<<cfg_.bot_id<<" role="<<role_
                             <<" epoch="<<cfg_.lease_epoch<<" generation="<<auth_generation_<<" mode=read-only\n";
                }
                std::cout<<"async-bot-online=PASS bot="<<cfg_.bot_id<<" role="<<role_<<" level="<<snap.level<<" map="<<snap.map<<"\n";
                was_online_=true;
                if(hooks_.on_online)hooks_.on_online(full_identity());
            }else capture(f);
            break;
        default:capture(f);break;
        }
    }
    static constexpr std::size_t max_login_frames=512;
    void capture(const ser::Frame& f){
        if(buffered_.size()>=max_login_frames)
            throw std::runtime_error("login inbound queue limit exceeded (no silent drop): waiting="+std::to_string(buffered_.size())+
                " limit-frames="+std::to_string(max_login_frames));
        buffered_.push_back(f);
    }
    // Đăng nhập đúng một lần: chỉ từ pha offline ban đầu, không bao giờ từ ended.
    bool request_auth(){
        if(requested_stop_||ended_||auth_inflight_||peer_||phase_!=Phase::offline||metrics_.auth_attempts>0)return false;
        auto attempt=++auth_generation_;
        if(!sdk().start(cfg_.bot_id,cfg_.host,cfg_.sdk_port,cfg_.user,cfg_.password,role_==0&&attempt==1,attempt)){
            --auth_generation_;return false;
        }
        auth_inflight_=true;metrics_.auth_attempts++;
        phase(Phase::waiting_auth,"authenticating");return true;
    }
    void on_auth(proto::AuthResult& result){
        if(result.attempt!=auth_generation_||requested_stop_)return; // ignore stale response after generation change
        auth_inflight_=false;
        if(!result.identity){fail(result.error.empty()?"SDK login rejected":result.error);return;}
        uid_=result.identity->uid;account_=result.identity->user;
        receiver_=std::make_unique<k::Receiver>();login_=std::make_unique<k::WorldLogin>();
        pending_=login_->authorize(*result.identity,cfg_.world_server_id,20140624,"LinuxFixture66");
        if(!pending_||pending_->command!=20)throw std::runtime_error("ktmcore WorldLogin token command missing");
        world_revision_=login_->revision();
        open_peer(Phase::token,"token-exchange");
    }
    // Đọc một lượt, xử lý hết rồi mới đọc lượt kế: worker đứng lâu thì gói dồn được xử lý lần lượt, không làm đầy
    // hàng đợi (KiemTheMobile#278). Tối đa max_reads lượt mỗi poll, phần còn lại nằm trong socket tới poll kế.
    void on_network(short revents){
        if(!peer_)return;
        auto* const current=peer_.get();
        const auto alive=[&]{return !ended_&&peer_.get()==current;};
        const auto handled=dispatcher_.delivered();
        try{
            for(int reads=0;reads<proto::AsyncPeer::max_reads&&alive()&&phase_!=Phase::waiting_game;++reads,revents=POLLIN){
                const auto frames=current->read_once(revents);
                if(!frames)break;
                unqueued_=frames->size();
                for(const auto& f:*frames){
                    if(dispatcher_.full(f)){drain();if(!alive())break;}
                    dispatcher_.push(f);--unqueued_;
                }
                if(alive())drain();
            }
        }catch(const std::exception& e){fail(e.what());return;}
        if(!alive())return;
        report_backlog(dispatcher_.delivered()-handled);
        if(phase_==Phase::waiting_game)release_peer();
    }
    void drain(){dispatcher_.drain([&](const ser::Frame& f){handle_frame(f);});}
    // Phiên kết thúc khi còn gói đã đọc mà chưa xử lý: không bỏ gói mà không ghi log.
    void discard_inbound(){
        if(const auto left=dispatcher_.size()+std::exchange(unqueued_,0))
            std::cout<<"inbound-dropped="<<cfg_.bot_id<<" frames="<<left<<" reason=session-ended stalled-ms="<<stalled_ms_<<"\n"<<std::flush;
        dispatcher_.clear();
    }
    // Lượt dồn quá một hàng đợi (trước #278 thì bot rớt): ghi lại để đối chiếu.
    void report_backlog(std::uint64_t frames){
        if(frames<=dispatcher_.max_frames())return;
        std::cout<<"inbound-backlog="<<cfg_.bot_id<<" frames="<<frames<<" stalled-ms="<<stalled_ms_
                 <<" queue-limit="<<dispatcher_.max_frames()<<"\n"<<std::flush;
    }
    // Hạn chờ một bước rơi vào lúc worker không chạy: bot chưa có dịp đọc câu trả lời, nên cho lại đúng phần còn dư lúc worker
    // bắt đầu đứng, một lần cho mỗi bước.
    void forgive_stall(std::uint64_t before,std::uint64_t now){
        if(!deadline_||deadline_forgiven_||before>=deadline_||now<=deadline_)return;
        deadline_=now+(deadline_-before);deadline_forgiven_=true;
    }
    void tick(){
        if(requested_stop_||ended_)return;
        const auto now=monotonic_ms();
        if(phase_==Phase::waiting_game && now>=next_action_ && !peer_){
            open_peer(Phase::login,"login");return;
        }
        if(phase_==Phase::region_play&&region_enter_at_&&now>=region_enter_at_){
            region_enter_at_=0;
            if(!lease_ok()){end({stop_cause(),"bot dừng khi đổi map",0});return;}
            if(!peer_||!send_frame({124,{}})){end({contracts::SessionEndCause::bot_fault,"không gửi được 124 khi đổi map",0});return;}
            phase(Phase::region_sync,"portal-region-sync");
            region_retry_at_=now+std::uint64_t(cfg_.connect_timeout_ms)/3;
            std::cout<<"b1-portal-region=ENTER_QUEUED role="<<role_<<" generation="
                     <<auth_generation_<<"\n"<<std::flush;
        }
        if(phase_==Phase::region_sync&&projection_&&!projection_->snapshot().map_resync_required){
            // Server đã đặt role lên lưới map mới: về online trên cùng socket, cùng thế hệ, rồi báo worker.
            phase_=Phase::online;metrics_.state="online";deadline_=0;
            const auto snap=projection_->snapshot();
            trace("phase","map-entered map=",snap.map," x=",snap.x," y=",snap.y," generation=",auth_generation_);
            if(hooks_.on_region_entered)hooks_.on_region_entered(full_identity());
            return;
        }
        // Server chỉ gửi gói đồng bộ cho người đã đứng trên lưới map. 124 tới trước lúc đó thì gói mất hẳn và chờ mãi không có:
        // gửi lại 124 mỗi phần ba hạn, hạn của bước giữ nguyên (KiemTheMobile#455).
        if(phase_==Phase::region_sync&&region_retry_at_&&now>=region_retry_at_&&now<=deadline_){
            region_retry_at_=now+std::uint64_t(cfg_.connect_timeout_ms)/3;
            if(!lease_ok()){end({stop_cause(),"bot dừng khi đổi map",0});return;}
            if(!peer_||!send_frame({124,{}})){end({contracts::SessionEndCause::bot_fault,"không gửi được 124 khi đổi map",0});return;}
            std::cout<<"b1-portal-region=ENTER_RETRY role="<<role_<<" generation="<<auth_generation_<<"\n"<<std::flush;
        }
        if(phase_==Phase::online){
            trace_state(now);
            if(projection_ && projection_->snapshot().map_resync_required){
                const auto identity=full_identity();
                const auto destination=projection_->snapshot().map;
                // Như client (PlayZone_Network.cs:599-614, 4180-4223): server đã đổi map bằng 123 thì luôn làm theo
                // trên cùng socket (106 rồi 124), không hỏi gameplay. Không có 123 hợp lệ mà World đòi đồng bộ map
                // thì trạng thái map của bot đã hỏng: kết thúc phiên (bot_fault), không đăng nhập lại.
                if(!projection_->begin_region_entry(identity,destination)){
                    end({contracts::SessionEndCause::bot_fault,"trạng thái map cần đồng bộ mà không có gói đổi map 123",0});
                    return;
                }
                try {
                    queue(106,std::to_string(role_));
                }catch(const std::exception&){
                    end({contracts::SessionEndCause::bot_fault,"không gửi được 106 khi đổi map",0});
                    return;
                }
                phase(Phase::region_play,"portal-region-play");
                std::cout<<"b1-portal-region=PLAY_QUEUED role="<<role_<<" generation="
                         <<auth_generation_<<"\n"<<std::flush;
                if(hooks_.on_map_change)hooks_.on_map_change(identity,int(destination));
                return;
            }
            if(monitor_ && peer_){
                if(!monitor_->tick(ms(),wall_ms(),[&](int command,std::span<const std::uint8_t> body){
                    return send_frame({command,ser::Bytes{body.begin(),body.end()}});
                })) {end({contracts::SessionEndCause::bot_fault,"hàng đợi nhịp tim đầy",0});return;}
                if(heartbeats_sent()>heartbeats_ack()+2 && metrics_.last_ack_ms>0 && now-metrics_.last_ack_ms>60000){
                    end({contracts::SessionEndCause::network,"server không trả nhịp tim quá 60 s",0});return;
                }
                if(lease_ok())control_.sweep(role_,[&](const ser::Frame& f){return send_frame(f);});
            }
        }else if(phase_!=Phase::waiting_game && phase_!=Phase::offline && phase_!=Phase::ended &&
                 deadline_!=0&&now>deadline_){end({contracts::SessionEndCause::network,std::string("quá hạn bước ")+metrics_.state,0});}
    }
    std::uint64_t heartbeats_sent()const{return previous_hb_sent_+(monitor_?monitor_->heartbeats_sent():0);}
    std::uint64_t heartbeats_ack()const{return previous_hb_ack_+(monitor_?monitor_->heartbeats_received():0);}
    std::uint64_t frames()const{return previous_frames_+(monitor_?monitor_->frames_observed():0);}
    proto::AsyncSdk& sdk();
    int fd()const{return peer_?peer_->fd():-1;}
    short events()const{return peer_?peer_->events():0;}

public:
    Connection(Pool& pool,const contracts::ConnectionConfig& config);
    ~Connection() override;
    Connection(const Connection&)=delete;Connection& operator=(const Connection&)=delete;

    void set_hooks(contracts::ConnectionHooks hooks) override {hooks_=std::move(hooks);}
    [[nodiscard]] contracts::CoreStateView view() const override {
        const auto identity=full_identity();
        if(!projection_)return {identity,nullptr,0,true};
        return projection_->view(identity);
    }
    void poll(std::uint64_t,const OnFrame& on_frame) override {
        if(requested_stop_||ended_){revents_=0;auth_results_.clear();return;}
        const auto entered=monotonic_ms();
        const auto before=std::exchange(polled_at_,entered);
        stalled_ms_=before?entered-before:0;
        if(before)forgive_stall(before,entered);
        on_frame_=&on_frame;
        struct Release{const OnFrame*& slot;~Release(){slot=nullptr;}} release{on_frame_};
        // Gói từ server chỉ được xử lý khi worker còn giữ lease (như trước: store.holds).
        if(const short ready=std::exchange(revents_,0);ready&&(!cfg_.owns_lease||cfg_.owns_lease()))on_network(ready);
        for(auto& result:std::exchange(auth_results_,{})){
            if(cfg_.owns_lease&&!cfg_.owns_lease()){
                // Chưa có socket: người vận hành đã tắt bot trong lúc đăng nhập SDK.
                end({stop_cause(),"bot dừng khi đang đăng nhập",0});return;
            }
            try{on_auth(result);}catch(const std::exception& e){fail(e.what());}
        }
        if(!auth_inflight_)request_auth();
        try{tick();}catch(const std::exception& e){fail(e.what());}
    }
    [[nodiscard]] ConnectionPhase phase() const override {
        switch(phase_){
        case Phase::offline:return ConnectionPhase::offline;
        case Phase::online:return ConnectionPhase::online;
        case Phase::ended:return ConnectionPhase::ended;
        default:return ConnectionPhase::connecting;
        }
    }
    [[nodiscard]] const contracts::ConnectionMetrics& metrics() const override {
        metrics_.frames=frames();metrics_.hb_sent=heartbeats_sent();metrics_.hb_ack=heartbeats_ack();
        return metrics_;
    }
    // role_id luôn là role đã biết; chỉ đủ hợp lệ (có thế hệ kết nối) khi online.
    [[nodiscard]] contracts::SessionIdentity identity() const override {
        auto id=full_identity();
        if(phase_!=Phase::online)id.connection_generation=0;
        return id;
    }
    bool transmit(const ser::Frame& frame) override {return peer_&&send_frame(frame);}
    [[nodiscard]] std::size_t queued_bytes() const override {return peer_?peer_->queued_bytes():0;}
    bool tick_scene(std::uint64_t now_ms,std::uint64_t wall) override {
        return monitor_&&monitor_->tick_scene(std::int64_t(now_ms),std::int64_t(wall),[&](int cmd,std::span<const std::uint8_t> body){
            return peer_&&send_frame({cmd,ser::Bytes{body.begin(),body.end()}});
        });
    }
    [[nodiscard]] contracts::ControlCode relay(std::span<const std::uint8_t> packet) override {
        return control_.relay(packet,phase_==Phase::online&&peer_&&!projection_->snapshot().map_resync_required,role_,
            receiver_?&receiver_->world:nullptr,catalog_?monitor_.get():nullptr,schema(),[&](const ser::Frame& f){return send_frame(f);});
    }
    [[nodiscard]] bool transfer_waiting() const override {return control_.transfer_waiting();}
    [[nodiscard]] bool settle_control(std::uint64_t now_ms,std::uint64_t reply_ms) override {
        if(ended_)return true;
        return control_.settle(now_ms,reply_ms,dotnet_ticks()/10000,
            phase_==Phase::online&&peer_&&!projection_->snapshot().map_resync_required,role_,
            receiver_?&receiver_->world:nullptr,schema(),[&](const ser::Frame& f){return send_frame(f);});
    }
    // Kết thúc phiên đúng một lần: báo on_ended, hủy socket, pha ended. Không hẹn đăng nhập lại.
    void end(contracts::SessionEnd end) override {
        if(ended_)return;
        const bool owned=!cfg_.owns_lease||cfg_.owns_lease();
        // Mất lease (người vận hành tắt, worker khác nhận bot) trong lúc lỗi: lỗi đó không phải nguyên nhân.
        if(!owned&&!stopping(end.cause))
            end={stop_cause(),"bot dừng: "+end.reason,end.server_code};
        if(phase_==Phase::online||phase_==Phase::region_play||phase_==Phase::region_sync)
            metrics_.online_ms+=monotonic_ms()-start_online_;
        if(request_tracker_.status()==proto::RequestTracker::Status::waiting &&
           request_tracker_.command()==102)creation_indeterminate_=true;
        metrics_.error=end.reason;
        if(stopping(end.cause))trace("phase","interrupted by stop: ",end.reason);
        else trace_fault(end.reason);
        std::cout<<"session-ended="<<cfg_.bot_id<<" cause="<<contracts::session_end_cause_name(end.cause)
                 <<" code="<<end.server_code<<" online="<<was_online_<<" generation="<<auth_generation_
                 <<" reason=\""<<end.reason<<"\"\n"<<std::flush;
        ended_=end;
        notify_ended(end);
        request_tracker_.disconnect();accumulate();auth_inflight_=false;
        phase_=Phase::ended;metrics_.state="ended";deadline_=0;
    }
    [[nodiscard]] std::optional<contracts::SessionEnd> ended() const override {return ended_;}
    void close() override {
        end({contracts::SessionEndCause::operator_stop,"bot dừng",0});
        requested_stop_=true;
    }
    [[nodiscard]] k::Receiver& receiver() override {
        if(!receiver_)throw std::logic_error("no live game session");
        return *receiver_;
    }
    [[nodiscard]] const ser::Schema& schema() const override {
        static const ser::Schema empty;
        return catalog_?*catalog_:empty;
    }
};

class Pool final : public contracts::ConnectionPool {
    friend class Connection;
    // Socket đang đóng: đã gửi FIN, còn đọc bỏ dữ liệu tới khi server đóng hoặc hết hạn.
    struct Closing {std::unique_ptr<proto::AsyncPeer> peer;std::uint64_t deadline;};
    static constexpr std::uint64_t close_linger_ms=2000;
    proto::AsyncSdk sdk_;
    std::vector<Connection*> open_;
    std::vector<Closing> closing_;
    void retire(std::unique_ptr<proto::AsyncPeer> peer){
        if(!peer)return;
        if(begin_graceful_close(peer->fd()))
            closing_.push_back({std::move(peer),static_cast<std::uint64_t>(proto::ms())+close_linger_ms});
        // Không còn gì phải chờ: peer hủy ở đây, close() lúc hàng đợi nhận đã trống.
    }
    void reap(const std::vector<pollfd>& fds,std::size_t first){
        const auto now=static_cast<std::uint64_t>(proto::ms());
        for(std::size_t i=closing_.size();i-->0;){
            const auto& item=closing_[i];
            const short ready=first+i<fds.size()?fds[first+i].revents:0;
            bool done=ready&&drain_socket(item.peer->fd());
            // Hết hạn mà server chưa đóng: đọc bỏ lần cuối rồi close().
            if(!done&&now>=item.deadline){(void)drain_socket(item.peer->fd());done=true;}
            if(done)closing_.erase(closing_.begin()+std::ptrdiff_t(i));
        }
    }
public:
    explicit Pool(std::size_t max_auth):sdk_(max_auth){}
    ~Pool() override {for(auto& item:closing_)(void)drain_socket(item.peer->fd());}
    [[nodiscard]] std::unique_ptr<contracts::GameConnection> open(const contracts::ConnectionConfig& config) override {
        return std::make_unique<Connection>(*this,config);
    }
    [[nodiscard]] std::size_t pending_auth() const override {return sdk_.pending();}
    // Chờ mọi socket trong một lần ::poll và lấy kết quả SDK; sự kiện được ghi vào từng kết nối.
    // Worker gọi poll() của từng kết nối ngay sau đó, trong phạm vi log của bot.
    void wait(int timeout_ms) override {
        std::vector<pollfd> fds;std::vector<Connection*> owners;
        for(auto* c:open_)if(c->fd()>=0){fds.push_back({c->fd(),c->events(),0});owners.push_back(c);}
        const std::size_t first_closing=fds.size();
        for(const auto& item:closing_)fds.push_back({item.peer->fd(),POLLIN,0});
        if(!fds.empty()){
            int rc=::poll(fds.data(),fds.size(),timeout_ms);
            if(rc<0&&errno!=EINTR)throw std::runtime_error("socket poll failed");
            if(rc<0)for(auto& p:fds)p.revents=0;
            for(std::size_t i=0;i<owners.size();++i)if(fds[i].revents)owners[i]->revents_|=fds[i].revents;
        }else std::this_thread::sleep_for(std::chrono::milliseconds(timeout_ms));
        reap(fds,first_closing);
        sdk_.poll();
        for(auto& completion:sdk_.completed()){
            auto it=std::find_if(open_.begin(),open_.end(),[&](const Connection* c){return c->cfg_.bot_id==completion.bot;});
            if(it!=open_.end())(*it)->auth_results_.push_back(std::move(completion));
        }
    }
};

Connection::Connection(Pool& pool,const contracts::ConnectionConfig& config)
    :pool_(pool),cfg_(config),catalog_(default_catalog(config)),role_(config.expected_role){
    pool_.open_.push_back(this);
}
Connection::~Connection(){
    release_peer();
    std::erase(pool_.open_,this);
}
proto::AsyncSdk& Connection::sdk(){return pool_.sdk_;}
void Connection::release_peer(){pool_.retire(std::move(peer_));}
} // namespace

std::unique_ptr<contracts::ConnectionPool> make_connection_pool(std::size_t max_auth){
    return std::make_unique<Pool>(max_auth);
}
} // namespace ktmbot::session
