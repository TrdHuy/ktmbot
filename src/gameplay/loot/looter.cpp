// make_looter: nhặt đồ rơi đã duyệt quanh bot. Chép nhánh nhặt đồ của src/worker/main_quest.hpp
// (loot_.tick, tiếp cận đồ rơi, chờ túi được ghi lại sau đăng nhập) và phần đọc ground-loot.txt.
// Đi tới đồ rơi qua Mover.
#include "contract/loot.hpp"
#include "policy_values.hpp"
#include "session.hpp"
#include <iostream>

namespace ktmbot::gameplay::loot {
namespace {
class GroundLooter final : public Looter {
    Mover& mover_;
    policy::Bounded limits_;
    std::optional<LootPolicy> policy_;
    LootSession session_;
    std::uint64_t sequence_=0,next_=0;
    unsigned approaches_=0;
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000;
    std::uint64_t bag_bound_at_=0;
    bool bag_rewritten_=false;
    contracts::SessionIdentity bound_;
    bool moving_=false,pending_drop_=false,failed_=false;
    std::string reason_,last_block_;
    bool bag_settled(std::uint64_t now)const{
        return bag_rewritten_||!bag_bound_at_||now<bag_bound_at_||now-bag_bound_at_<bag_rewrite_guard_ms||
            now-bag_bound_at_>=bag_rewrite_overdue_ms;
    }
    void block(std::string why){
        if(why!=last_block_){std::cout<<"main-quest=BLOCKED reason="<<why<<"\n"<<std::flush;last_block_=why;}
        reason_=std::move(why);
    }
    void fail(const std::string& why){failed_=true;reason_=why;std::cout<<"main-quest=FAIL reason="<<why<<"\n"<<std::flush;}
    static contracts::FinishIntent loot_finish(const contracts::FinishIntent& finish,std::uint64_t now){
        return [finish,now](const contracts::ProtocolOutcome& outcome,const contracts::SessionIdentity& authority,
                           const std::string& receipt,bool reconciled){
            constexpr std::string_view prefix="server ground-loot ";
            if(!finish)return false;
            if(outcome.phase==contracts::RequestPhase::confirmed){
                if(!receipt.starts_with(prefix))return false;
                return finish(outcome,authority,std::string(prefix)+"confirmed-ms="+std::to_string(now)+";"+
                    receipt.substr(prefix.size()),reconciled);
            }
            return finish(outcome,authority,receipt,reconciled);
        };
    }
    TickResult drive_mover(GameIo& io){
        const auto r=mover_.tick(io);
        if(r==TickResult::reload)return r;
        if(r==TickResult::failed){fail("movement: "+mover_.status().reason);return TickResult::failed;}
        if(mover_.status().busy)return TickResult::working;
        moving_=false;
        if(!mover_.arrived()&&!mover_.status().reason.empty())block(mover_.status().reason);
        return TickResult::working;
    }
public:
    GroundLooter(const PolicyValues& values,Mover& mover):mover_(mover){
        std::string error;
        auto v=policy::bounded_quest_policy(values,error);
        if(!v){fail(error);return;}
        limits_=*v;
        if(const auto* text=policy::text(values,"ground-loot")){
            policy_=LootPolicy::parse(*text);
            if(!policy_)fail("invalid reviewed ground-loot policy");
        }
    }
    [[nodiscard]] bool has_pending_drop()const override{return pending_drop_||session_.active()||moving_;}
    TickResult tick(GameIo& io)override{
        if(failed_||session_.failed())return TickResult::failed;
        if(!policy_)return TickResult::idle;
        const auto& view=io.view;const auto now=io.now_ms;
        if(view.fresh_for(view.session)&&!contracts::same_authority(bound_,view.session)){
            bound_=view.session;bag_bound_at_=now?now:1;bag_rewritten_=false;
            for(const auto& [key,rule]:policy_->items)io.receiver.world.items.insert(rule.item);
        }
        if(moving_)return drive_mover(io);
        // Nhặt dở luôn giữ chỗ, kể cả khi cổng lên lịch đóng: hạn ban đầu vẫn phải được xét.
        if(session_.active()){
            (void)session_.tick(*policy_,view,io.budget,io.receiver,io.schema,now,sequence_,io.start,loot_finish(io.finish,now),io.send,false);
            if(session_.failed()){fail(session_.reason());return TickResult::failed;}
            return TickResult::working;
        }
        if(now<next_)return pending_drop_?TickResult::working:TickResult::idle;
        next_=now+limits_.decision_ms;
        const contracts::StartIntent start_loot=[&](const contracts::ProtocolRequest& request,const std::string& before){
            return io.start(request,"task=0;started-ms="+std::to_string(now)+
                ";deadline-ms="+std::to_string(request.deadline_monotonic_ms)+
                ";reply-ms="+std::to_string(policy_->reply_ms)+";"+before);
        };
        const auto action=session_.tick(*policy_,view,io.budget,io.receiver,io.schema,now,sequence_,start_loot,loot_finish(io.finish,now),io.send,bag_settled(now));
        if(session_.failed()){fail(session_.reason());return TickResult::failed;}
        pending_drop_=action.handled;
        if(action.approach){
            const auto& role=view.server_state->character.role;
            if(approaches_>=policy_->max_requests){fail("ground-loot approach budget or collision metadata unavailable");return TickResult::failed;}
            if(!mover_.go({int(role.number(12)),{int(action.approach->x),int(action.approach->y)},0,"task=0 purpose=ground-loot-approach"})){
                block("ground-loot approach unavailable");pending_drop_=false;return TickResult::idle;
            }
            ++approaches_;moving_=true;
            return drive_mover(io);
        }
        return action.handled?TickResult::working:TickResult::idle;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        if(frame.command==237&&ev.goods.reload){bag_rewritten_=true;}
        if(io.view.server_state)session_.observe(frame.command,ev,*io.view.server_state,io.view.session,io.now_ms,frame.body);
    }
    void interrupted(const contracts::FinishIntent& finish)override{bound_={};session_.interrupted(finish);}
    [[nodiscard]] CapabilityStatus status()const override{
        return {session_.active()||moving_,failed_||session_.failed()?(reason_.empty()?session_.reason():reason_):reason_};
    }
};
} // namespace

std::unique_ptr<Looter> make_looter(const PolicyValues& policy,Ports ports){
    return std::make_unique<GroundLooter>(policy,ports.mover);
}
} // namespace ktmbot::gameplay::loot
