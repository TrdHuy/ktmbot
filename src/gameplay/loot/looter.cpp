// make_looter: nhặt đồ rơi của mình quanh bot. Chép nhánh nhặt đồ của src/worker/main_quest.hpp
// (loot_.tick, tiếp cận đồ rơi, chờ túi được ghi lại sau đăng nhập).
// B4: nhặt mọi vật phẩm có ItemDef trong GameData (trang bị theo genre, số chồng theo Stack), không còn file luật
// ghim SHA ràng buộc map x vật phẩm. Không có GameData thì nghỉ. Đi tới đồ rơi qua Mover.
#include "contract/loot.hpp"
#include "policy_values.hpp"
#include "session.hpp"
#include <algorithm>
#include <iostream>

namespace ktmbot::gameplay::loot {
namespace {
// Giới hạn nhặt (B4, PolicyValues; thiếu thì mặc định, có mà sai thì failed).
std::optional<LootPolicy> base_policy(const PolicyValues& p,std::uint64_t reply_ms,std::string& error){
    auto get=[&](const char* key,std::uint64_t fallback,std::uint64_t lo,std::uint64_t hi)->std::optional<std::uint64_t>{
        if(!p.contains(key))return fallback;
        auto v=policy::unsigned_value(p,key);
        if(!v||*v<lo||*v>hi){error=std::string("invalid policy value ")+key;return {};}
        return v;
    };
    const auto radius=get("loot_radius",1200,1,6000),reply=get("loot_reply_ms",std::clamp<std::uint64_t>(reply_ms,1000,60000),1000,60000),
        gap=get("loot_gap_ms",500,500,60000),max=get("loot_max_requests",1024,1,1024);
    if(!radius||!reply||!gap||!max)return {};
    LootPolicy out;
    // Bộ lọc của core: Huyền Tinh từ cấp 1, trang bị mọi số sao, vật phẩm khác.
    out.selection.enabled=true;out.selection.radius=int(*radius);out.selection.crystals=true;out.selection.minimum_level=1;
    out.selection.equipment=true;out.selection.minimum_stars=-1;out.selection.other=true;
    out.reply_ms=*reply;out.request_gap_ms=*gap;out.max_requests=unsigned(*max);out.any_map=true;
    return out;
}
class GroundLooter final : public Looter {
    Mover& mover_;
    std::shared_ptr<const contracts::GameData> data_;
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
    std::int64_t approach_drop_=0;   // đồ rơi Mover đang đi tới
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
            constexpr std::string_view prefix="server loot ";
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
        if(!mover_.arrived()&&!mover_.status().reason.empty()){
            // Mover không tới được đồ rơi (vd. "no collision-valid route"): bỏ món đó để bộ não làm việc khác, không
            // chọn lại mãi (ca chạy thật: nhiệm vụ 139 đứng yên vì Looter đòi đi tới một món không có đường).
            if(approach_drop_){
                std::cout<<"main-loot=SKIP auto="<<approach_drop_<<" reason="<<mover_.status().reason<<"\n"<<std::flush;
                session_.skip(approach_drop_);approach_drop_=0;pending_drop_=false;
                return TickResult::idle;
            }
            block(mover_.status().reason);
        }
        approach_drop_=0;
        return TickResult::working;
    }
public:
    GroundLooter(const PolicyValues& values,Mover& mover,std::shared_ptr<const contracts::GameData> data)
        :mover_(mover),data_(std::move(data)){
        std::string error;
        auto v=policy::bounded_quest_policy(values,error);
        if(!v){fail(error);return;}
        limits_=*v;
        if(!data_)return;   // không có dữ liệu server: không biết món nào là trang bị, số chồng: nghỉ
        policy_=base_policy(values,limits_.reply_ms,error);
        if(!policy_)fail(error);
    }
    // Thêm vào danh mục các món đang rơi của mình mà GameData biết (KD_ISEQUIP: genre 1-4; Stack).
    void learn_drops(const ktmcore::session::World& world,const contracts::SessionIdentity& session){
        // Gói rơi mới nằm ở pending tới khi phiên nhặt cho core tiến một nhịp, nên xét cả hai.
        auto learn=[&](const auto& row){
            auto p=row?observed_pack(*row,session):std::nullopt;
            if(!p||policy_->items.contains(int(p->item))||policy_->items.size()>=4096)return;
            const auto* def=data_->item(int(p->item));
            if(!def)return;
            LootRule rule{def->id,def->genre>=1&&def->genre<=4,std::max(def->stack,1),data_->source_sha()};
            if(rule.valid())policy_->items.emplace(rule.item,std::move(rule));
        };
        for(const auto& [id,row]:world.population.packs.live)learn(row);
        for(const auto& row:world.population.packs.pending)learn(row);
    }
    [[nodiscard]] bool has_pending_drop()const override{return pending_drop_||session_.active()||moving_;}
    TickResult tick(GameIo& io)override{
        if(failed_||session_.failed())return TickResult::failed;
        if(!policy_)return TickResult::idle;
        const auto& view=io.view;const auto now=io.now_ms;
        if(view.fresh_for(view.session)&&!contracts::same_authority(bound_,view.session)){
            bound_=view.session;bag_bound_at_=now?now:1;bag_rewritten_=false;
            // Core chỉ giữ gói rơi của vật phẩm có trong danh mục (Population::receive 147): nạp mọi ItemDef.
            for(const auto& item:data_->items())io.receiver.world.items.insert(item.id);
        }
        if(view.server_state&&!session_.active())learn_drops(*view.server_state,view.session);
        if(moving_)return drive_mover(io);
        // Nhặt dở luôn giữ chỗ, kể cả khi cổng lên lịch đóng: hạn ban đầu vẫn phải được xét.
        if(session_.active()){
            (void)session_.tick(*policy_,view,io.budget,io.receiver,io.schema,now,sequence_,io.start,loot_finish(io.finish,now),io.send,false);
            if(session_.failed()){fail(session_.reason());return TickResult::failed;}
            return TickResult::working;
        }
        if(now<next_)return pending_drop_?TickResult::working:TickResult::idle;
        next_=now+limits_.decision_ms;
        if(policy_->items.empty()){pending_drop_=false;return TickResult::idle;}   // chưa thấy món rơi nào GameData biết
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
            if(approaches_>=policy_->max_requests){fail("loot approach budget or collision metadata unavailable");return TickResult::failed;}
            if(!mover_.go({int(role.number(12)),{int(action.approach->x),int(action.approach->y)},0,"task=0 purpose=loot-approach"})){
                block("loot approach unavailable");pending_drop_=false;return TickResult::idle;
            }
            ++approaches_;moving_=true;approach_drop_=action.drop;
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
    return std::make_unique<GroundLooter>(policy,ports.mover,std::move(ports.data));
}
} // namespace ktmbot::gameplay::loot
