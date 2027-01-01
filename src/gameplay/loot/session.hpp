#pragma once
// Chép từ src/worker/loot_session.hpp (đường cũ đã xóa ở PR ghép); khác: kiểu nhật ký lấy từ game_io.hpp.
#include "evidence.hpp"
#include "../../../libs/gametypes/src/contract/game_io.hpp"
#include <ktmcore/session/pulse.hpp>
#include <ktmcore/session/play_actions.hpp>
#include <iostream>
#include <set>

namespace ktmbot::gameplay::loot {
using QaStartIntent=contracts::StartIntent;
using QaFinishIntent=contracts::FinishIntent;
// The parent calls this only at an empty gameplay admission slot and forwards
// every decoded frame synchronously. Socket ownership and movement stay above
// this adapter; outgoing pickup encoding stays in core PlayAction::take.
class LootSession {
    using Proof=PickupEvidence;
    std::optional<Proof> pending_;
    std::optional<contracts::SessionIdentity> authority_;
    ktmcore::gameplay::Pickup picker_;
    std::int64_t frame_=0;
    std::uint64_t next_request_=0;
    unsigned attempts_=0,confirmed_=0;
    bool failed_=false;
    std::string reason_;
    // Đồ rơi Mover không tới được (ô không đi được, không có đường): bỏ, không chọn lại mãi.
    std::set<std::int64_t> skipped_;
    std::set<std::int64_t> again_;   // server im lặng một lần, được nhặt lại thêm đúng một lần
    void fail(std::string reason,const QaFinishIntent& finish){
        if(failed_)return;
        reason_=std::move(reason);failed_=true;
        if(pending_){
            pending_->interrupted();
            if(finish)(void)finish({pending_->request(),contracts::RequestPhase::indeterminate,false,false},
                pending_->request().session,reason_+"; no replay",false);
        }
        std::cout<<"main-loot=FAIL reason="<<reason_<<"\n"<<std::flush;
    }
public:
    struct Tick {bool handled=false;std::optional<ktmcore::gameplay::Position> approach;std::int64_t drop=0;};
    // Chỉ nhặt đúng món id (Looter::take). team: như observed_pack.
    struct Only {std::int64_t id=0,team=-1;};
    [[nodiscard]] bool skipped(std::int64_t auto_id)const{return skipped_.contains(auto_id);}
    void skip(std::int64_t auto_id){if(skipped_.size()>=4096)skipped_.clear();skipped_.insert(auto_id);}
    bool active()const{return pending_.has_value();}
    bool failed()const{return failed_;}
    unsigned confirmed()const{return confirmed_;}
    const std::string& reason()const{return reason_;}
    void observe(int command,const ktmcore::session::WorldEvent& event,const ktmcore::session::World& world,
                 const contracts::SessionIdentity& authority,std::uint64_t now,std::span<const std::uint8_t> payload){
        if(pending_&&!failed_)pending_->observe(command,event,world,authority,now,payload);
    }
    void interrupted(const QaFinishIntent& finish){
        if(pending_)fail("connection lost with pending pickup",finish);
    }
    Tick tick(const LootPolicy& policy,const contracts::CoreStateView& view,
              const contracts::WorkerBudget& budget,ktmcore::session::Receiver& receiver,
              const ktmcore::serialization::Schema& schema,std::uint64_t now,std::uint64_t& sequence,
              const QaStartIntent& start,const QaFinishIntent& finish,const ktmcore::session::Send& send,
              bool available,std::optional<Only> only={}){
        
        if(failed_)return {true,{}};
        if(pending_){
            if(!contracts::same_authority(pending_->request().session,view.session)){
                fail("pickup authority changed",finish);return {true,{}};
            }
            // Both receive time and host polling time are fences. No late
            // complete-looking receipt can outrun its configured deadline.
            // KiemTheMobile#283: phiên còn sống mà tới hạn chưa đủ biên nhận thì đóng chưa rõ, bộ não đối chiếu theo túi (judge_live).
            // Món còn nằm đó thì nhặt lại đúng một lần (KiemTheMobile#483: gửi sớm hơn server thấy bot tới nơi), vẫn im lặng thì bỏ qua; tới muộn thì chỉ có thêm món trong túi. Mâu thuẫn trước hạn vẫn dừng như cũ.
            if(!pending_->ambiguous()&&pending_->expired(now)){
                if(!finish)return {true,{}};
                if(!finish({pending_->request(),contracts::RequestPhase::indeterminate,false,false},view.session,
                           "pickup verification deadline elapsed; no replay",false)){
                    fail("pickup journal update rejected",finish);return {true,{}};
                }
                std::cout<<"main-loot=TIMEOUT auto="<<pending_->auto_id()<<"\n"<<std::flush;
                const auto id=pending_->auto_id();const bool silent=pending_->silent();
                if(again_.size()>=4096)again_.clear();
                if(!silent||!receiver.world.population.packs.live.contains(id)||!again_.insert(id).second)skip(id);
                pending_.reset();reason_.clear();return {true,{}};
            }
            // Món rơi hết giờ hoặc người khác nhặt trước khi server xét gói của mình: đóng là bị từ chối, bỏ món đó.
            if(!pending_->ambiguous()&&pending_->gone()){
                if(!finish)return {true,{}};
                if(!finish({pending_->request(),contracts::RequestPhase::rejected,true,true},view.session,
                           "server loot-gone auto="+std::to_string(pending_->auto_id()),false)){
                    fail("pickup journal update rejected",finish);return {true,{}};
                }
                std::cout<<"main-loot=GONE auto="<<pending_->auto_id()<<"\n"<<std::flush;
                skip(pending_->auto_id());pending_.reset();reason_.clear();return {true,{}};
            }
            const bool complete=pending_->verify(view,now);
            if(pending_->ambiguous()){fail(pending_->reason(),finish);return {true,{}};}
            if(!complete||!budget.can_dispatch(view)||!finish)return {true,{}};
            if(!finish({pending_->request(),contracts::RequestPhase::confirmed,true,true},view.session,
                       "server loot "+pending_->receipt_fields(),false)){
                fail("pickup journal confirmation rejected",finish);return {true,{}};
            }
            ++confirmed_;pending_.reset();reason_.clear();
            std::cout<<"main-loot=CONFIRMED role="<<view.session.role_id<<" generation="
                     <<view.session.connection_generation<<" count="<<confirmed_<<"\n"<<std::flush;
            return {true,{}};
        }
        if(!available||!budget.can_dispatch(view)||!start||!finish||!send)return {};
        if(!policy.valid()){fail("invalid loot policy",finish);return {true,{}};}
        if(view.server_state!=&receiver.world||!receiver.context.active||now==0||now>INT64_MAX||
           view.observed_at_monotonic_ms>now){fail("invalid loot observation context",finish);return {true,{}};}
        if(!authority_||!contracts::same_authority(*authority_,view.session)){
            authority_=view.session;picker_={};frame_=0;next_request_=0;
        }
        if(now<next_request_||attempts_>=policy.max_requests)return {};
        if(now>UINT64_MAX-policy.reply_ms||now>UINT64_MAX-policy.request_gap_ms||sequence==UINT64_MAX){
            fail("loot clock or sequence exhausted",finish);return {true,{}};
        }
        auto& world=receiver.world;
        auto bag=loot_detail::inventory(world);
        if(!bag){reason_="loot inventory snapshot incomplete";return {true,{}};}
        // Core chỉ đưa một gói khỏi hàng đợi ở mỗi khung chia hết cho năm. Nhịp nhặt thưa hơn khung hình nhiều, nên lấy hết hàng đợi: trùm rơi hàng
        // chục món của cả đội cùng lúc, lấy từng món thì hết giờ đứng nhặt mà món của mình chưa tới lượt.
        for(auto left=std::max<std::size_t>(world.population.packs.pending.size(),1);left;--left){
            if(frame_>INT64_MAX-5){fail("loot frame budget exhausted",finish);return {true,{}};}
            frame_+=5;world.population.packs.advance(frame_,std::int64_t(now),0);
        }
        std::vector<ktmcore::gameplay::Drop> drops;
        ktmcore::gameplay::BagCatalog catalog;
        for(const auto& [item,rule]:policy.items)catalog.emplace(item,ktmcore::gameplay::BagRecord{"","",rule.equipment});
        const auto map=loot_detail::number(world.character.role.fields,12);
        if(!map||*map<=0||*map>INT32_MAX)return {};
        for(const auto& [id,row]:world.population.packs.live){
            auto p=row?observed_pack(*row,view.session,only?only->team:-1):std::nullopt;
            if(only&&id!=only->id)continue;
            if(!p||p->auto_id!=id||!policy.allowed(int(*map),int(p->item))||skipped_.contains(id))continue;
            drops.push_back({p->auto_id,p->item,{float(p->x),float(p->y)},int(p->stars)});
        }
        std::vector<ktmcore::protocol::Item> inventory;
        inventory.reserve(bag->size());for(const auto& [db,row]:*bag)inventory.push_back(row);
        const auto intent="main-"+std::to_string(view.session.lease_epoch)+"-"+
            std::to_string(view.session.connection_generation)+"-"+std::to_string(sequence+1)+"-loot";
        auto plan=plan_pickup(view,budget,picker_,drops,catalog,inventory,policy.selection,true,true,
            now,now+policy.reply_ms,intent,only?only->team:-1);
        if(plan.approach)return {true,plan.approach,plan.approach_id};
        if(!plan.command){reason_=plan.result.reason;return {};}
        Proof proof;
        try{proof.begin(*plan.command,policy.items.at(int(plan.command->goods_id)),world,now,only?only->team:-1);}
        catch(const std::exception& error){fail(error.what(),finish);return {true,{}};}
        if(!start(proof.request(),proof.before_fields())){fail("pickup journal admission rejected",finish);return {true,{}};}
        ++sequence;++attempts_;next_request_=now+policy.request_gap_ms;pending_=std::move(proof);
        // Durable admission precedes exactly one core-generated C150. A failed
        // send is ambiguous; neither a later tick nor reconnect retries it.
        if(ktmcore::session::perform(receiver,schema,plan.command->action,send)!=ktmcore::session::ActionResult::sent){
            fail("pickup send failed",finish);return {true,{}};
        }
        std::cout<<"main-loot=QUEUED auto="<<plan.command->auto_id<<" item="<<plan.command->goods_id
                 <<" role="<<view.session.role_id<<" generation="<<view.session.connection_generation<<"\n"<<std::flush;
        return {true,{}};
    }
};
} // namespace ktmbot::gameplay::loot
