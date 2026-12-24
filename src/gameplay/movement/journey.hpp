#pragma once
// Chép từ src/worker/movement_session.hpp (đường cũ đã xóa ở PR ghép); khác: kiểu nhật ký lấy từ game_io.hpp.
#include "planner.hpp"
#include "probe.hpp"
#include "recovery.hpp"
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include <ktmcore/session/pulse.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace ktmbot::gameplay::movement {
using QaStartIntent=contracts::StartIntent;
using QaFinishIntent=contracts::FinishIntent;

// Explicit host policy; a default-constructed policy cannot enable movement.
// position_check_ms is a conservative route budget, not predicted arrival.
// probe_reply_ms > 0: hết position_check_ms thì hỏi vị trí server cùng phiên (probe.hpp) và chờ 161 tối đa chừng ấy;
// 0 thì đi thẳng đường dừng rồi đăng nhập lại như trước.
struct MovementRecoveryPolicy {
    std::uint64_t position_check_ms=0,reload_timeout_ms=0,retry_delay_ms=0;
    std::uint32_t max_repaths=0,arrival_tolerance=0;
    std::uint64_t probe_reply_ms=0;
    bool valid()const {
        return position_check_ms && reload_timeout_ms && retry_delay_ms &&
               max_repaths && arrival_tolerance;
    }
};

// One journey, bounded distinct movement legs, and one cancellation substep
// per admitted leg. This class never owns a socket or mutates world state.
//
// Pinned GameServer c0f5a92 excludes the owner from S413. C413 queue drain is
// therefore only a local flush. Ordinary disconnect removes the old route
// under its role lock; a successful new104 creates a new standing KPlayer.
// Only that lifecycle plus fresh same-map position can reconcile the old
// movement's current postcondition. It does not prove receipt of C413 or that
// the old route never transiently passed through its destination.
class MovementSession {
    using Command=MoveCommand;
    using Position=ktmcore::gameplay::Position;
    using Identity=contracts::SessionIdentity;
    using View=contracts::CoreStateView;
    using Budget=contracts::WorkerBudget;
    using Schema=ktmcore::serialization::Schema;
    enum class Phase {idle,moving,probing,stop_queued,reload_requested,await_snapshot,retry_wait,
                      arrived,cancelled,exhausted,failed};
    struct Snapshot {
        std::int64_t role=0,map=0,x=0,y=0,direction=0,hp=0,max_hp=0;
    };
    MovementRecoveryPolicy policy_;
    std::optional<Command> pending_;
    std::optional<StuckRecovery> watch_;
    std::optional<Snapshot> reloaded_;
    Identity goal_authority_,reload_authority_;
    Position destination_{};
    std::int64_t map_=0;
    std::uint64_t last_now_=0,reload_deadline_=0,closed_at_=0,retry_at_=0;
    std::uint32_t repaths_=0;
    std::set<std::string> intent_ids_;
    PositionProbe probe_;
    Phase phase_=Phase::idle;
    bool cancel_requested_=false,stop_taken_=false,locally_flushed_=false,indeterminate_=false;
    std::string reason_,receipt_;

    static std::optional<std::int64_t> number(const ktmcore::serialization::Object& row,
                                             std::uint32_t tag) {
        std::optional<std::int64_t> out;
        for(const auto& [key,value]:row)if(key==tag){
            const auto* n=std::get_if<std::int64_t>(&value.data);
            if(!n||out)return {};out=*n;
        }
        return out;
    }
    static std::optional<Snapshot> snapshot(const View& view) {
        if(!view.fresh_for(view.session)||view.server_state->transition.waiting())return {};
        const auto& row=view.server_state->character.role.fields;
        constexpr std::array<std::uint32_t,7> tags{1,12,13,14,15,16,17};
        std::array<std::int64_t,7> values{};
        for(std::size_t i=0;i<tags.size();++i){
            auto n=number(row,tags[i]);
            if(!n||*n<0||*n>INT32_MAX)return {};values[i]=*n;
        }
        Snapshot s{values[0],values[1],values[2],values[3],values[4],values[5],values[6]};
        if(s.role!=view.session.role_id||s.map<=0||s.direction>7||s.hp<=0||s.max_hp<s.hp)return {};
        return s;
    }
    static bool same_owner(const Identity& a,const Identity& b) {
        return a.valid()&&b.valid()&&a.bot_id==b.bot_id&&a.world_id==b.world_id&&
               a.role_id==b.role_id&&a.lease_epoch==b.lease_epoch;
    }
    static std::optional<std::uint64_t> add(std::uint64_t a,std::uint64_t b) {
        if(a>std::numeric_limits<std::uint64_t>::max()-b)return {};return a+b;
    }
    static std::string hex(std::string_view text) {
        constexpr char digits[]="0123456789abcdef";std::string out;
        for(unsigned char c:text){out+=digits[c>>4];out+=digits[c&15];}return out;
    }
    static std::string authority(const Identity& id) {
        return ";bot-hex="+hex(id.bot_id)+";world-hex="+hex(id.world_id)+";role="+
            std::to_string(id.role_id)+";lease="+std::to_string(id.lease_epoch)+
            ";generation="+std::to_string(id.connection_generation);
    }
    bool unresolved(const QaFinishIntent& finish,const std::string& why) {
        if(indeterminate_)return true;
        if(!pending_||!finish)return false;
        const auto& request=pending_->request;
        indeterminate_=finish({request,contracts::RequestPhase::indeterminate,false,false},
                              request.session,why,false);
        return indeterminate_;
    }
    void fail(std::string why,const QaFinishIntent& finish) {
        if(phase_==Phase::failed)return;
        if(pending_)(void)unresolved(finish,why+"; no replay");
        reason_=std::move(why);phase_=Phase::failed;
    }
    bool clock(std::uint64_t now,const QaFinishIntent& finish) {
        if(!now||now<last_now_){fail("movement clock regressed",finish);return false;}
        last_now_=now;
        if(pending_&&(now>=pending_->request.deadline_monotonic_ms||
                      (reload_deadline_&&now>=reload_deadline_))){
            fail("movement reconciliation deadline elapsed",finish);return false;
        }
        return true;
    }
    bool packet_matches(const Command& command,const Snapshot& own,const Schema& schema)const {
        if(command.packet.command!=107||!std::isfinite(command.route_distance)||command.route_distance<=0)
            return false;
        const auto target=command.destination.truncate();
        if(!target||target->x<0||target->y<0)return false;
        const auto fields=ktmcore::serialization::decode_message(schema,"sprite_move_data",command.packet.body,{1});
        if(!fields)return false;
        const std::array<std::int64_t,5> expected{own.role,own.x,own.y,target->x,target->y};
        for(std::size_t i=0;i<expected.size();++i)if(number(*fields,i+1)!=expected[i])return false;
        const ktmcore::state::Entity decoded(*fields);
        const auto path=ktmcore::gameplay::Motion::decode_nodes(decoded.text(6),false);
        return path.size()>=2&&path.front().truncate()==ktmcore::gameplay::Point{int(own.x),int(own.y)}&&
               path.back().truncate()==target;
    }
    bool leg(Command command,const View& view,const Budget& budget,const Schema& schema,
             std::uint64_t now,const QaStartIntent& start,const QaFinishIntent& finish,
             const ktmcore::session::Send& send,bool retry) {
        auto own=snapshot(view);
        auto check_at=add(now,policy_.position_check_ms);
        auto probed=check_at?add(*check_at,policy_.probe_reply_ms):std::nullopt;
        auto through=probed?add(*probed,policy_.reload_timeout_ms):std::nullopt;
        if(!policy_.valid()||!now||now<last_now_||!own||view.observed_at_monotonic_ms>now||
           !budget.can_dispatch(view)||!start||!finish||!send||!through||
           !command.request.valid()||!command.request.has_side_effect||
           command.request.capability_id!="b1.move"||command.request.deadline_monotonic_ms<*through||
           !contracts::same_authority(command.request.session,view.session)||command.source_map!=own->map||
           intent_ids_.contains(command.request.intent_id)||!packet_matches(command,*own,schema)){
            reason_="movement command, origin, policy, deadline or admission unavailable";return false;
        }
        if(retry&&(!reloaded_||!contracts::same_authority(view.session,reload_authority_)||
           own->map!=map_||own->x!=reloaded_->x||own->y!=reloaded_->y||command.destination!=destination_)){
            reason_="replan requires the exact fresh104 origin, authority and original goal";return false;
        }
        const auto target=*command.destination.truncate();
        const auto attempt=retry?repaths_+1:0;
        const auto before="map="+std::to_string(own->map)+";x="+std::to_string(own->x)+
            ";y="+std::to_string(own->y)+";target-x="+std::to_string(target.x)+
            ";target-y="+std::to_string(target.y)+";repath="+std::to_string(attempt)+
            ";position-check-ms="+std::to_string(policy_.position_check_ms)+
            ";reload-timeout-ms="+std::to_string(policy_.reload_timeout_ms)+authority(view.session);
        if(!start(command.request,before)){reason_="movement journal admission rejected";return false;}
        // Durable admission precedes the only send. All later failures retain
        // this original request and cannot silently clear its journal slot.
        if(!retry){goal_authority_=view.session;map_=own->map;destination_=command.destination;}
        repaths_=attempt;last_now_=now;intent_ids_.insert(command.request.intent_id);
        pending_=std::move(command);phase_=Phase::moving;
        stop_taken_=locally_flushed_=indeterminate_=cancel_requested_=false;
        reload_deadline_=closed_at_=retry_at_=0;receipt_.clear();reason_.clear();probe_.reset();
        watch_.emplace(StuckPolicy{policy_.position_check_ms,policy_.retry_delay_ms,
                                                     policy_.max_repaths,policy_.arrival_tolerance});
        watch_->begin(pending_->request,{own->x,own->y},{target.x,target.y},now);
        if(!send(pending_->packet.command,pending_->packet.body)){
            fail("movement send failed; delivery unknown",finish);return false;
        }
        return true;
    }
public:
    struct Tick {bool handled=false,reload=false;};
    bool active()const{return pending_.has_value();}
    bool done()const{return phase_==Phase::arrived||phase_==Phase::cancelled;}
    bool arrived()const{return phase_==Phase::arrived;}
    bool cancelled()const{return phase_==Phase::cancelled;}
    bool needs_replan()const{return phase_==Phase::retry_wait;}
    bool failed()const{return phase_==Phase::failed||phase_==Phase::exhausted;}
    bool exhausted()const{return phase_==Phase::exhausted;}
    std::uint32_t repaths()const{return repaths_;}
    const std::string& reason()const{return reason_;}
    const std::string& receipt()const{return receipt_;}
    const contracts::ProtocolRequest* request()const{return pending_?&pending_->request:nullptr;}

    bool begin(Command command,MovementRecoveryPolicy policy,const View& view,const Budget& budget,
               const Schema& schema,std::uint64_t now,const QaStartIntent& start,const QaFinishIntent& finish,
               const ktmcore::session::Send& send) {
        if(phase_!=Phase::idle)return false;
        policy_=policy;return leg(std::move(command),view,budget,schema,now,start,finish,send,false);
    }
    bool request_cancel(const View& view,std::uint64_t now) {
        if(!pending_||(phase_!=Phase::moving&&phase_!=Phase::probing&&phase_!=Phase::stop_queued)||cancel_requested_||
           !now||now<last_now_||now>=pending_->request.deadline_monotonic_ms||
           !contracts::same_authority(view.session,pending_->request.session))return false;
        const auto own=snapshot(view);
        if(!own||own->map!=map_||view.observed_at_monotonic_ms>now)return false;
        cancel_requested_=true;last_now_=now;return true;
    }
    Tick tick(const View& view,const Budget& budget,const Schema& schema,std::int64_t server_ms,
              std::uint64_t now,const QaFinishIntent& finish,const ktmcore::session::Send& send) {
        if(phase_==Phase::idle||done())return {};
        if(failed())return {true,false};
        if(!clock(now,finish))return {true,false};
        if(phase_==Phase::retry_wait)return {true,false};
        if(!pending_){fail("movement lost its original intent",finish);return {true,false};}
        const auto& original=pending_->request.session;
        if(phase_==Phase::await_snapshot){
            if(!same_owner(original,view.session)||view.session.connection_generation<original.connection_generation)
                fail("movement reload authority changed",finish);
            return {true,false}; // Explicit reloaded() is the only fresh104 boundary.
        }
        if(!contracts::same_authority(original,view.session)){
            fail("movement authority changed before authorized reload",finish);return {true,false};
        }
        const auto own=snapshot(view);
        if(!own||own->map!=map_||view.observed_at_monotonic_ms>now){
            fail("movement role/map/health snapshot invalid",finish);return {true,false};
        }
        if(phase_==Phase::reload_requested)return {true,false}; // Reload request is consumed once.
        if(phase_==Phase::stop_queued){
            if(!budget.can_dispatch(view))return {true,false};
            if(budget.queued_bytes==0){
                locally_flushed_=true;phase_=Phase::reload_requested;return {true,true};
            }
            return {true,false};
        }
        if(phase_==Phase::probing){
            if(const auto& r=probe_.answer()){
                // 161 của server đã ghi vào snapshot (ktmcore Character::relocate); hai nguồn phải khớp.
                if(r->x!=own->x||r->y!=own->y){fail("server position answer disagrees with role snapshot",finish);return {true,false};}
                const auto dx=static_cast<long double>(own->x)-destination_.x;
                const auto dy=static_cast<long double>(own->y)-destination_.y;
                const auto tolerance=static_cast<long double>(policy_.arrival_tolerance);
                if(dx*dx+dy*dy<=tolerance*tolerance){
                    receipt_="server-position-arrival; same-socket 161 answered C107 probe origin=-1,-1;map="+
                        std::to_string(own->map)+";x="+std::to_string(own->x)+";y="+std::to_string(own->y)+
                        ";repath="+std::to_string(repaths_)+authority(view.session);
                    if(!finish||!finish({pending_->request,contracts::RequestPhase::confirmed,true,true},view.session,receipt_,false)){
                        fail("movement same-socket position journal rejected",finish);return {true,false};
                    }
                    pending_.reset();watch_.reset();phase_=Phase::arrived;
                    reason_="server position answer reached original destination";
                    return {true,false};
                }
                // Chưa tới đích: server đã dừng đường (KT_TCPHandler_Moving.cs:79); gỡ kẹt như cũ (dừng, đăng nhập lại).
            }else if(!probe_.expired(now)&&!cancel_requested_)return {true,false};
            phase_=Phase::moving;
        }else{
            // Own role coordinates normally remain the initial snapshot during
            // movement. Passing false prevents the watchdog from inventing progress.
            const auto phase=watch_->observe(view.session,{own->x,own->y},false,now);
            if(!cancel_requested_&&phase==TravelPhase::moving)return {true,false};
            if(!cancel_requested_&&policy_.probe_reply_ms&&!probe_.was_sent()){
                if(!budget.can_dispatch(view)||!send)return {true,false};
                const auto deadline=add(now,policy_.probe_reply_ms);
                auto probe=position_probe(schema,view.session.role_id,own->x,own->y);
                if(!deadline||!probe){fail("core position probe unavailable",finish);return {true,false};}
                probe_.sent(*deadline);phase_=Phase::probing;
                if(!send(probe->command,probe->body))fail("movement position probe send failed; delivery unknown",finish);
                return {true,false};
            }
        }
        if(!budget.can_dispatch(view)||!send||server_ms<=0)return {true,false};
        const auto limit=add(now,policy_.reload_timeout_ms);
        if(!limit){fail("movement reload deadline overflow",finish);return {true,false};}
        auto stop=ktmcore::session::Outgoing{schema,view.session.role_id,true}.stop(own->x,own->y,own->direction,server_ms);
        if(!stop){fail("core stop schema unavailable",finish);return {true,false};}
        if(!unresolved(finish,"movement awaiting disconnect+fresh104; C413 delivery/ACK UNKNOWN; no replay")){
            fail("movement indeterminate journal update rejected",finish);return {true,false};
        }
        if(stop_taken_){fail("movement stop substep already consumed",finish);return {true,false};}
        stop_taken_=true;reload_deadline_=std::min(*limit,pending_->request.deadline_monotonic_ms);
        phase_=Phase::stop_queued;
        if(!send(stop->command,stop->body))fail("movement stop send failed; delivery unknown",finish);
        return {true,false};
    }
    // Mỗi 161 server gửi (WorldEvent::relocation). Chỉ câu trả lời cho gói hỏi của chặng này, cùng phiên, mới được dùng.
    void relocated(const View& view,const ktmcore::state::Relocation& r) {
        if(phase_!=Phase::probing||!pending_||!contracts::same_authority(view.session,pending_->request.session))return;
        (void)probe_.observe(r,view.session.role_id);
    }
    // Called for the actual closing of the old socket after tick requested
    // reload. A stray disconnect is not permission to recover a new action.
    bool disconnected(const Identity& authority,std::uint64_t now,const QaFinishIntent& finish) {
        if(failed()||!pending_)return false;
        if(!clock(now,finish))return false;
        if(phase_!=Phase::reload_requested||!stop_taken_||!locally_flushed_||
           !contracts::same_authority(authority,pending_->request.session)||!indeterminate_){
            fail("unexpected movement disconnect; original route unresolved",finish);return false;
        }
        closed_at_=now;phase_=Phase::await_snapshot;return true;
    }
    // Host must call only for the actual new104 role load after the above
    // socket-close boundary, not for a later arbitrary fresh World view.
    bool reloaded(const View& view,std::uint64_t now,const QaFinishIntent& finish) {
        if(failed()||phase_!=Phase::await_snapshot||!pending_)return false;
        if(!clock(now,finish))return false;
        const auto own=snapshot(view);const auto& original=pending_->request.session;
        if(!own||!same_owner(goal_authority_,view.session)||!same_owner(original,view.session)||
           view.session.connection_generation<=original.connection_generation||own->map!=map_||
           view.observed_at_monotonic_ms<=closed_at_||view.observed_at_monotonic_ms>now){
            fail("fresh104 does not prove same-owner/map movement reconciliation",finish);return false;
        }
        const auto dx=static_cast<long double>(own->x)-destination_.x;
        const auto dy=static_cast<long double>(own->y)-destination_.y;
        const auto tolerance=static_cast<long double>(policy_.arrival_tolerance);
        const bool at_goal=dx*dx+dy*dy<=tolerance*tolerance;
        const auto next=add(now,policy_.retry_delay_ms);
        const std::string verdict=at_goal?"reconciled-route-arrival":
            (cancel_requested_?"reconciled-route-cancel":"reconciled-route-nonarrival");
        receipt_=verdict+"; disconnect+fresh104 quiesced position; C413 delivery/ACK UNKNOWN;map="+
            std::to_string(own->map)+";x="+std::to_string(own->x)+";y="+std::to_string(own->y)+
            ";repath="+std::to_string(repaths_)+";old-generation="+
            std::to_string(original.connection_generation)+authority(view.session);
        const auto outcome=at_goal?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected;
        if(!finish||!finish({pending_->request,outcome,true,true},view.session,receipt_,true)){
            fail("movement fresh104 journal reconciliation rejected",finish);return false;
        }
        // The original intent is now terminal. Only a NEW bounded leg may be
        // admitted, using this exact new snapshot as its route origin.
        pending_.reset();watch_.reset();reloaded_=*own;reload_authority_=view.session;
        if(at_goal){phase_=Phase::arrived;reason_="fresh104 reached original destination";}
        else if(cancel_requested_){phase_=Phase::cancelled;reason_="route cancelled and reconciled after disconnect";}
        else if(repaths_>=policy_.max_repaths||!next){phase_=Phase::exhausted;reason_="bounded movement recovery exhausted";}
        else{phase_=Phase::retry_wait;retry_at_=*next;reason_="fresh104 nonarrival; bounded new route may be planned";}
        return true;
    }
    // Role chết giữa hành trình (snapshot server: thẻ 16 <= 0). Server bỏ đường đi của role chết và không nhận gói
    // di chuyển của nó, nên chặng đang chờ đóng bằng chính snapshot đó: confirmed nếu đã ở đích, còn lại rejected.
    // Cùng phiên: đóng thường. Đã đóng socket chờ fresh104 (await_snapshot): chỉ nhận phiên mới hơn cùng chủ, đóng
    // dạng đối chiếu. Không còn chặng nào đang chờ thì chỉ kết thúc hành trình.
    bool died(const View& view,std::uint64_t now,const QaFinishIntent& finish) {
        if(failed())return false;
        if(!pending_){phase_=Phase::cancelled;reason_="role died; no movement leg in flight";return true;}
        if(!now||now<last_now_){fail("movement clock regressed",finish);return false;}
        last_now_=now;
        const auto& original=pending_->request.session;
        const bool newer=same_owner(original,view.session)&&
            view.session.connection_generation>original.connection_generation;
        const bool reconciled=phase_==Phase::await_snapshot;
        if(reconciled?(!newer||view.observed_at_monotonic_ms<=closed_at_):!contracts::same_authority(original,view.session)){
            fail("movement death authority changed",finish);return false;
        }
        if(!view.fresh_for(view.session)){fail("movement death snapshot unavailable",finish);return false;}
        const auto& row=view.server_state->character.role.fields;
        const auto role=number(row,1),map=number(row,12),x=number(row,13),y=number(row,14),hp=number(row,16);
        if(!role||*role!=view.session.role_id||!map||!x||!y||!hp||*hp>0){
            fail("movement death snapshot invalid",finish);return false;
        }
        const auto dx=static_cast<long double>(*x)-destination_.x;
        const auto dy=static_cast<long double>(*y)-destination_.y;
        const auto tolerance=static_cast<long double>(policy_.arrival_tolerance);
        const bool at_goal=*map==map_&&dx*dx+dy*dy<=tolerance*tolerance;
        receipt_=std::string(at_goal?"role-dead-at-route-destination":"role-dead-during-route")+
            "; server drops route and movement of dead role;map="+std::to_string(*map)+";x="+std::to_string(*x)+
            ";y="+std::to_string(*y)+";hp="+std::to_string(*hp)+";repath="+std::to_string(repaths_)+
            ";old-generation="+std::to_string(original.connection_generation)+authority(view.session);
        const auto outcome=at_goal?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected;
        if(!finish||!finish({pending_->request,outcome,true,true},view.session,receipt_,reconciled)){
            fail("movement death journal reconciliation rejected",finish);return false;
        }
        pending_.reset();watch_.reset();phase_=Phase::cancelled;reason_="role died during movement";
        return true;
    }
    bool replan(Command command,const View& view,const Budget& budget,const Schema& schema,
                std::uint64_t now,const QaStartIntent& start,const QaFinishIntent& finish,
                const ktmcore::session::Send& send) {
        if(phase_!=Phase::retry_wait||pending_||now<retry_at_||repaths_>=policy_.max_repaths)return false;
        return leg(std::move(command),view,budget,schema,now,start,finish,send,true);
    }
};
} // namespace ktmbot::gameplay::movement
