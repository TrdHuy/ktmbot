#pragma once
// Chép từ src/worker/potion_session.hpp (đường cũ đã xóa ở PR ghép).
#include "potions.hpp"
#include "server_passed.hpp"
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include <ktmcore/session/pulse.hpp>
#include <functional>
#include <iostream>

namespace ktmbot::gameplay::survival {
using QaStartIntent=contracts::StartIntent;
using QaFinishIntent=contracts::FinishIntent;
// Parent owns the single action slot and the global item-click gate shared with
// food. This adapter never sends while another parent capability is pending.
class PotionSession {
    PotionPlanner planner_;
    std::optional<PotionUse> pending_;
    std::uint32_t uses_=0;
    std::array<std::uint64_t,2> next_{};   // máu, nội lực: hai buff khác nhau chạy song song trên server, không chờ nhau
    // Theo từng loại bình (máu, nội lực): lệnh muộn của loại này không cấm uống loại kia.
    struct Lane {
        unsigned misses=0;               // số lần uống liên tiếp server không làm
        // Lệnh đã đóng vì hết hạn mà server có thể còn làm muộn: chưa uống bình cùng loại nào nữa tới khi biết chắc.
        std::optional<PotionUse> late;
        std::uint64_t rest=0;
        ServerPassed server;
        BagQuery::Need need;             // đang cần túi mới để kết luận
    };
    std::array<Lane,2> lanes_{};
    bool failed_=false;
    std::string reason_;
    void fail(std::string reason,const QaFinishIntent& finish){
        if(failed_)return;failed_=true;reason_=std::move(reason);
        if(pending_){pending_->interrupted();
            if(finish)(void)finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},
                pending_->request.session,reason_+"; no replay",false);}
        std::cout<<"combat-potion=FAIL reason="<<reason_<<"\n"<<std::flush;
    }
public:
    struct Tick {bool handled=false,admitted=false,confirmed=false;};
    // Có túi server gửi sau khi đã đi qua lệnh chưa; chưa thì hỏi (Reflexes::bag_known).
    using Bag=std::function<bool(BagQuery::Need&)>;
    // Thay bản cũ trong cùng phiên: lệnh còn chờ, số trả lời đã đếm, thời gian nghỉ, tác dụng còn tới bao giờ.
    void inherit(const PotionSession& old){
        next_=old.next_;lanes_=old.lanes_;
        if(old.pending_)lanes_[old.pending_->rule.resource].late=old.pending_;
        for(auto& lane:lanes_)lane.need.reset();
    }
private:
    void to_late(){auto& lane=lanes_[pending_->rule.resource];lane.late=std::move(pending_);lane.need.reset();}
    // Đóng ý định theo túi đồ server sau khi trạng thái đổi giữa chừng hoặc server im lặng tới hết hạn (KiemTheMobile#283): bình
    // mất một thì confirmed, tới hạn mà vẫn còn nguyên thì rejected (server đã không dùng) và uống lại. Tới hạn mà chưa rõ thì
    // đóng chưa rõ, bộ não đối chiếu (judge_live). Không dừng bot. Chưa thấy bình bị trừ thì lệnh
    // chuyển sang late_: chỉ uống lại khi server chắc chắn đã đi qua nó (ServerPassed), nên không tốn hai bình.
    Tick reconcile(const contracts::CoreStateView& view,std::uint64_t now,std::uint64_t reply_ms,const QaFinishIntent& finish){
        auto& lane=lanes_[pending_->rule.resource];
        const std::string why=pending_->resyncing()?pending_->resync_reason():"no server reply before deadline";
        if(!finish||!view.fresh_for(pending_->request.session))return {true};
        const auto verdict=pending_->consumed(*view.server_state);
        const bool expired=now>=pending_->request.deadline_monotonic_ms;
        if(!expired&&(!verdict||!*verdict))return {true};
        // Lần đầu uống lại ngay khi tới lượt; vẫn không được thì mỗi lần nghỉ thêm một hạn chờ.
        if(verdict&&*verdict)lane.misses=0;else lane.rest=lane.misses++*reply_ms;
        if(!verdict){
            if(!finish({pending_->request,contracts::RequestPhase::indeterminate,false,false},view.session,
                why+"; server bag unresolved at deadline; no replay",false)){fail("potion journal receipt rejected",finish);return {true};}
            std::cout<<"combat-potion=UNRESOLVED role="<<view.session.role_id<<" reason="<<why<<"\n"<<std::flush;
            to_late();pending_.reset();reason_.clear();return {true};
        }
        const auto phase=*verdict?contracts::RequestPhase::confirmed:contracts::RequestPhase::rejected;
        const auto receipt=std::string(*verdict?"server;":"")+"potion-reconciled=bag;why="+why+";"+
            pending_->before_fields()+";count-after="+std::to_string(*verdict?pending_->before.count-1:pending_->before.count)+
            ";consumed="+(*verdict?"1":"0");
        if(!finish({pending_->request,phase,true,true},view.session,receipt,false)){
            fail("potion journal receipt rejected",finish);return {true};}
        std::cout<<"combat-potion=RECONCILED role="<<view.session.role_id<<" consumed="<<*verdict
                 <<" reason="<<why<<"\n"<<std::flush;
        if(*verdict)next_[pending_->rule.resource]=now+pending_->rule.duration_ms+pending_->rule.item_click_ms;
        else to_late();
        pending_.reset();reason_.clear();
        return {true,false,*verdict};
    }
    // Còn chờ lệnh muộn của loại bình này. Bình bị trừ: coi như vừa uống, chờ hết buff của nó. Server đã đi qua mà túi còn nguyên: hỏi cả
    // túi rồi mới kết luận. Túi mới còn đúng bình đó, đúng số lượng: server đã bỏ lệnh, được uống lại, từ lần thứ hai thì nghỉ thêm.
    bool late(int resource,const contracts::CoreStateView& view,std::uint64_t now,const Bag& bag){
        auto& lane=lanes_[resource];auto& use=lane.late;
        if(!use)return false;
        if(!contracts::same_authority(use->request.session,view.session)){use.reset();return false;}
        if(!view.fresh_for(view.session)||view.server_state->transition.waiting())return true;
        bool used=use->consumed(*view.server_state).value_or(false);
        if(!used){
            if(!lane.server.passed()||(bag&&!bag(lane.need)))return true;
            used=!use->intact(*view.server_state);
        }
        if(used){next_[resource]=now+use->rule.duration_ms+use->rule.item_click_ms;lane.misses=0;}
        else next_[resource]=std::max(next_[resource],now+lane.rest);
        std::cout<<"combat-potion=LATE role="<<view.session.role_id<<" item="<<use->rule.item<<" consumed="<<used<<"\n"<<std::flush;
        use.reset();return false;
    }
public:
    // Mỗi nhịp và mỗi nhịp tim, kể cả lúc không uống: đếm trả lời của server sau lệnh gần nhất.
    void server_tick(const ktmcore::session::Receiver& receiver){for(auto& lane:lanes_)lane.server.tick(receiver);}
    void server_heart(){for(auto& lane:lanes_)lane.server.heart();}
    // Trạng thái đổi vì một lệnh khác của chính bot: đối chiếu bình đang chờ theo túi.
    void resync(std::string why){if(!failed_&&pending_)pending_->resync(std::move(why));}
    bool active()const{return pending_.has_value();}
    bool failed()const{return failed_;}
    std::uint32_t uses()const{return uses_;}
    std::uint64_t next_allowed_at(int resource=0)const{return next_[resource];}
    const std::string& reason()const{return reason_;}
    void observe(int command,const ktmcore::session::WorldEvent& event,const ktmcore::session::World& world,
                 const contracts::SessionIdentity& identity,std::uint64_t now,std::span<const std::uint8_t> payload){
        if(!failed_&&pending_)pending_->observe(command,event,world,identity,now,payload);
    }
    void interrupted(const QaFinishIntent& finish){if(pending_)fail("connection lost with pending potion",finish);}
    Tick tick(const PotionPolicy& policy,const contracts::CoreStateView& view,
              const contracts::WorkerBudget& budget,const ktmcore::serialization::Schema& schema,
              std::uint64_t now,std::uint64_t& sequence,const QaStartIntent& start,
              const QaFinishIntent& finish,const ktmcore::session::Send& send,
              const ktmcore::session::Receiver& receiver,const Bag& bag={}){
        if(failed_)return {true};
        if(pending_){
            if(!contracts::same_authority(pending_->request.session,view.session)){
                fail("potion authority changed",finish);return {true};}
            if(pending_->resyncing()||now>=pending_->request.deadline_monotonic_ms)return reconcile(view,now,policy.reply_ms,finish);
            if(pending_->ambiguous()){fail(pending_->reason(),finish);return {true};}
            if(!budget.can_dispatch(view)||!finish)return {true};
            if(pending_->confirmed(view,now)){
                const auto gap=pending_->rule.duration_ms+pending_->rule.item_click_ms;
                if(now>UINT64_MAX-gap){fail("potion reuse clock overflow",finish);return {true};}
                if(!finish({pending_->request,contracts::RequestPhase::confirmed,true,true},view.session,
                    "server"+pending_->receipt_fields(),false)){
                    fail("potion journal receipt rejected",finish);return {true};}
                // Hidden live potion buffs have no45015. A complete source duration
                // after an observed receipt safely spaces uses without pretending
                // to remove a buff present in an authoritative role snapshot.
                next_[pending_->rule.resource]=now+gap;lanes_[pending_->rule.resource].misses=0;pending_.reset();reason_.clear();
                std::cout<<"combat-potion=CONFIRMED role="<<view.session.role_id<<"\n"<<std::flush;
                return {true,false,true};
            }
            if(pending_->ambiguous())fail(pending_->reason(),finish);
            return {true};
        }
        std::array<bool,2> due{};
        for(int resource=0;resource<2;++resource)due[resource]=!late(resource,view,now,bag)&&now>=next_[resource];
        if(!due[0]&&!due[1])return {};
        if(!start||!finish||!send||!policy.valid()){reason_="potion callbacks or policy unavailable";return {true};}
        if(sequence==UINT64_MAX){reason_="potion intent sequence exhausted";return {true};}
        auto id="potion-"+std::to_string(view.session.lease_epoch)+"-"+std::to_string(view.session.connection_generation)+"-"+std::to_string(sequence+1);
        auto decision=planner_.plan(policy,view,budget,schema,now,std::move(id),due);
        reason_=decision.reason;
        if(!decision.use)return {decision.blocked};
        if(uses_>=policy.max_uses){reason_="configured potion budget exhausted";return {true};}
        if(!start(decision.use->request,decision.use->before_fields())){
            fail("potion journal admission rejected",finish);return {true};}
        pending_=std::move(*decision.use);++sequence;++uses_;lanes_[pending_->rule.resource].server.arm(receiver);
        if(!pending_->admit(view,budget,now)||!send(pending_->packet.command,pending_->packet.body)){
            fail("potion send or baseline admission failed",finish);return {true,true};}
        std::cout<<"combat-potion=QUEUED role="<<view.session.role_id<<" item="<<pending_->rule.item
                 <<" db="<<pending_->before.db<<"\n"<<std::flush;
        return {true,true};
    }
};
} // namespace ktmbot::gameplay::survival
