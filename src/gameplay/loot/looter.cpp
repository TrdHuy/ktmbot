// make_looter: nhặt đồ rơi của mình quanh bot. Chép nhánh nhặt đồ của src/worker/main_quest.hpp
// (loot_.tick, tiếp cận đồ rơi, chờ túi được ghi lại sau đăng nhập).
// B4: nhặt mọi vật phẩm có ItemDef trong GameData (trang bị theo genre, số chồng theo Stack), không còn file luật
// ghim SHA ràng buộc map x vật phẩm. Không có GameData thì nghỉ. Đi tới đồ rơi qua Mover.
#include "contract/loot.hpp"
#include "session.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>

namespace ktmbot::gameplay::loot {
namespace {
using contracts::BehaviorConfig;
// Giới hạn nhặt đọc từ config hành vi ở mỗi quyết định (khóa loot_*, schema config/behavior.schema.json; khoảng đã
// được kiểm khi nạp config). items: danh mục học dần từ gói rơi, không phải config.
LootPolicy current_policy(const BehaviorConfig& config,const std::map<int,LootRule>& items){
    LootPolicy out;
    // Bộ lọc của core: Huyền Tinh từ cấp 1, trang bị mọi số sao, vật phẩm khác.
    out.selection.enabled=true;out.selection.radius=int(config.integer("loot_radius"));out.selection.crystals=true;
    out.selection.minimum_level=1;out.selection.equipment=true;out.selection.minimum_stars=-1;out.selection.other=true;
    out.reply_ms=std::uint64_t(config.integer("loot_reply_ms"));out.request_gap_ms=std::uint64_t(config.integer("loot_gap_ms"));
    out.max_requests=unsigned(config.integer("loot_max_requests"));out.any_map=true;out.items=items;
    return out;
}
class GroundLooter final : public Looter {
    Mover& mover_;
    std::shared_ptr<const contracts::GameData> data_;
    std::shared_ptr<const BehaviorConfig> config_;
    std::map<int,LootRule> items_;   // món rơi của mình mà GameData biết, học dần
    LootSession session_;
    std::uint64_t sequence_=0,next_=0;
    unsigned approaches_=0;
    static constexpr std::uint64_t bag_rewrite_guard_ms=7000,bag_rewrite_overdue_ms=12000;
    std::uint64_t bag_bound_at_=0;
    bool bag_rewritten_=false;
    contracts::SessionIdentity bound_,rewritten_in_;   // rewritten_in_: phiên của gói 237 cuối, có thể tới trước nhịp đầu (bộ não phát lại)
    bool moving_=false,pending_drop_=false,failed_=false;
    std::set<std::int64_t> seen_drops_;   // mã các món đã rơi cho mình; server gửi lại gói 147 khi món vào lại tầm nhìn
    std::map<int,int> dropped_;           // mã vật phẩm -> số món (Looter::dropped)
    std::int64_t approach_drop_=0;   // đồ rơi Mover đang đi tới
    std::string reason_,last_block_;
    // Nhặt theo chỉ định (KiemTheMobile#466): món đang nhặt, và lần cuối thấy có tiến triển.
    std::int64_t taking_=0;
    std::uint64_t taking_at_=0;
    bool cancelled_=false;                     // stop_take giữa đường: chờ Mover dừng hẳn
    mutable std::set<std::int64_t> offered_;   // các món ours vừa trả, để take biết món nào còn
    mutable bool bag_full_=false;
    contracts::SessionIdentity listed_;        // phiên đã nạp danh mục vật phẩm cho core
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
        if(r==TickResult::failed){fail("movement: "+mover_.status().reason);return TickResult::failed;}
        if(mover_.status().busy)return TickResult::working;
        moving_=false;
        if(std::exchange(cancelled_,false)){approach_drop_=0;return TickResult::idle;}
        if(taking_)taking_at_=io.now_ms;
        if(!mover_.arrived()&&!mover_.status().reason.empty()){
            // Mover không tới được đồ rơi (vd. "no collision-valid route"): bỏ món đó để bộ não làm việc khác, không
            // chọn lại mãi (ca chạy thật: nhiệm vụ 139 đứng yên vì Looter đòi đi tới một món không có đường).
            if(approach_drop_){
                std::cout<<"main-loot=SKIP auto="<<approach_drop_<<" reason="<<mover_.status().reason<<"\n"<<std::flush;
                session_.skip(approach_drop_);approach_drop_=0;pending_drop_=false;taking_=0;
                return TickResult::idle;
            }
            block(mover_.status().reason);
        }
        approach_drop_=0;
        return TickResult::working;
    }
    // Core chỉ giữ gói rơi của vật phẩm có trong danh mục (Population::receive 147): nạp mọi ItemDef, một lần mỗi phiên.
    void list_items(const GameIo& io){
        if(!data_||!io.view.fresh_for(io.view.session)||contracts::same_authority(listed_,io.view.session))return;
        listed_=io.view.session;
        for(const auto& item:data_->items())io.receiver.world.items.insert(item.id);
    }
    // Một nhịp nhặt món đã chỉ định. Chỉ gọi khi không đang đi, không đang chờ server.
    TickResult tick_take(GameIo& io,LootPolicy policy){
        const auto now=io.now_ms;
        const auto drop_it=[&](const char* why){
            std::cout<<"main-loot=DROPPED auto="<<taking_<<" reason="<<why<<"\n"<<std::flush;
            taking_=0;pending_drop_=false;reason_=why;return TickResult::idle;
        };
        if(!io.view.server_state)return drop_it("no-world");
        const auto& packs=io.view.server_state->population.packs;
        if(!packs.live.contains(taking_)&&std::none_of(packs.pending.begin(),packs.pending.end(),
            [&](const auto& row){return row&&row->number(2)==taking_;}))return drop_it("gone");
        if(!taking_at_)taking_at_=now;
        if(now>=taking_at_+policy.reply_ms){session_.skip(taking_);return drop_it("no-progress");}
        if(now<next_)return TickResult::working;
        next_=now+std::uint64_t(config_->integer("decision_ms"));
        policy.selection.radius=6000;   // người gọi đã xét khoảng cách
        const contracts::StartIntent start=[&](const contracts::ProtocolRequest& request,const std::string& before){
            return io.start(request,"task=0;started-ms="+std::to_string(now)+";deadline-ms="+std::to_string(request.deadline_monotonic_ms)+
                ";reply-ms="+std::to_string(policy.reply_ms)+";"+before);
        };
        const auto action=session_.tick(policy,io.view,io.budget,io.receiver,io.schema,now,sequence_,start,loot_finish(io.finish,now),io.send,
                                        bag_settled(now),LootSession::Only{taking_,io.view.server_state->team.id()});
        if(session_.failed()){fail(session_.reason());return TickResult::failed;}
        if(action.approach){
            const auto& role=io.view.server_state->character.role;
            if(!mover_.go({int(role.number(12)),{int(action.approach->x),int(action.approach->y)},0,"task=0 purpose=loot-take"})){
                session_.skip(taking_);return drop_it("no-route");
            }
            moving_=true;approach_drop_=action.drop;
            return drive_mover(io);
        }
        return TickResult::working;
    }
public:
    GroundLooter(Mover& mover,std::shared_ptr<const contracts::GameData> data):mover_(mover),data_(std::move(data)){}
    void set_behavior_config(std::shared_ptr<const BehaviorConfig> config)override{config_=std::move(config);}
    // Thêm vào danh mục các món đang rơi của mình mà GameData biết (KD_ISEQUIP: genre 1-4; Stack).
    void learn_drops(const ktmcore::session::World& world,const contracts::SessionIdentity& session,std::int64_t team=-1){
        // Gói rơi mới nằm ở pending tới khi phiên nhặt cho core tiến một nhịp, nên xét cả hai.
        auto learn=[&](const auto& row){
            auto p=row?observed_pack(*row,session,team):std::nullopt;
            if(!p||items_.contains(int(p->item))||items_.size()>=4096)return;
            const auto* def=data_->item(int(p->item));
            if(!def)return;
            LootRule rule{def->id,def->genre>=1&&def->genre<=4,std::max(def->stack,1),data_->source_sha()};
            if(rule.valid())items_.emplace(rule.item,std::move(rule));
        };
        for(const auto& [id,row]:world.population.packs.live)learn(row);
        for(const auto& row:world.population.packs.pending)learn(row);
    }
    // new_goods_pack_data: 1 chủ, 2 mã món rơi, 5 vật phẩm.
    void count_drop(const ktmcore::serialization::Frame& frame,const contracts::SessionIdentity& session){
        const auto row=ktmcore::serialization::decode_fields(frame.body);if(!row)return;
        const ktmcore::state::Entity pack(*row);const auto item=pack.number(5);
        if(session.role_id<=0||pack.number(1)!=session.role_id||item<=0||item>INT32_MAX||!seen_drops_.insert(pack.number(2)).second)return;
        ++dropped_[int(item)];
    }
    [[nodiscard]] int dropped(int item)const override{const auto it=dropped_.find(item);return it==dropped_.end()?0:it->second;}
    [[nodiscard]] bool has_pending_drop()const override{return pending_drop_||session_.active()||moving_||taking_;}
    [[nodiscard]] std::vector<GroundDrop> ours(const GameIo& io)const override{
        offered_.clear();bag_full_=true;
        if(!data_||!io.view.fresh_for(io.view.session))return {};
        const auto& world=*io.view.server_state;const auto& role=world.character.role;
        std::int64_t used=0;
        for(const auto& row:world.goods.storage.rows(0))if(loot_detail::number(row,3).value_or(-1)<0)++used;
        bag_full_=used>=role.number(25);
        std::map<std::int64_t,GroundDrop> found;
        const auto see=[&](const auto& row){
            const auto p=row?observed_pack(*row,io.view.session,world.team.id()):std::nullopt;
            if(p&&data_->item(int(p->item))&&!session_.skipped(p->auto_id))found[p->auto_id]={p->auto_id,int(p->item),{int(p->x),int(p->y)}};
        };
        for(const auto& [id,row]:world.population.packs.live)see(row);
        for(const auto& row:world.population.packs.pending)see(row);
        std::vector<GroundDrop> out;
        for(const auto& [id,drop]:found){out.push_back(drop);offered_.insert(id);}
        const auto away=[&](const GroundDrop& d){return std::hypot(double(d.at.x)-double(role.number(13)),double(d.at.y)-double(role.number(14)));};
        std::stable_sort(out.begin(),out.end(),[&](const auto& a,const auto& b){return away(a)<away(b);});
        return out;
    }
    bool take(std::int64_t id)override{
        if(failed_||session_.failed()||!data_||taking_||moving_||session_.active()||bag_full_||!offered_.contains(id))return false;
        taking_=id;taking_at_=0;next_=0;pending_drop_=false;
        return true;
    }
    void stop_take()override{
        if(!taking_)return;
        if(!session_.active())taking_=0;
        pending_drop_=false;
        if(moving_&&!cancelled_){cancelled_=true;mover_.cancel();}
    }
    TickResult tick(GameIo& io)override{
        if(failed_||session_.failed())return TickResult::failed;
        if(!config_){fail("chưa nhận config hành vi (set_behavior_config)");return TickResult::failed;}
        if(!data_)return TickResult::idle;   // không có dữ liệu server: không biết món nào là trang bị, số chồng: nghỉ
        const auto& view=io.view;const auto now=io.now_ms;
        if(view.fresh_for(view.session)&&!contracts::same_authority(bound_,view.session)){
            bound_=view.session;bag_bound_at_=now?now:1;bag_rewritten_=contracts::same_authority(rewritten_in_,view.session);
        }
        list_items(io);
        if(view.server_state&&!session_.active())learn_drops(*view.server_state,view.session,taking_?view.server_state->team.id():-1);
        const auto policy=current_policy(*config_,items_);
        if(moving_)return drive_mover(io);
        // Nhặt dở luôn giữ chỗ, kể cả khi cổng lên lịch đóng: hạn ban đầu vẫn phải được xét.
        if(session_.active()){
            (void)session_.tick(policy,view,io.budget,io.receiver,io.schema,now,sequence_,io.start,loot_finish(io.finish,now),io.send,false);
            if(session_.failed()){fail(session_.reason());return TickResult::failed;}
            if(!session_.active())taking_=0;
            return TickResult::working;
        }
        if(taking_)return tick_take(io,policy);
        // Khóa loot tắt: xong việc dở (đang đi, chờ server xác nhận) ở trên, không bắt đầu lần nhặt mới.
        if(!config_->flag("loot")){pending_drop_=false;return TickResult::idle;}
        if(now<next_)return pending_drop_?TickResult::working:TickResult::idle;
        next_=now+std::uint64_t(config_->integer("decision_ms"));
        if(items_.empty()){pending_drop_=false;return TickResult::idle;}   // chưa thấy món rơi nào GameData biết
        const contracts::StartIntent start_loot=[&](const contracts::ProtocolRequest& request,const std::string& before){
            return io.start(request,"task=0;started-ms="+std::to_string(now)+
                ";deadline-ms="+std::to_string(request.deadline_monotonic_ms)+
                ";reply-ms="+std::to_string(policy.reply_ms)+";"+before);
        };
        const auto action=session_.tick(policy,view,io.budget,io.receiver,io.schema,now,sequence_,start_loot,loot_finish(io.finish,now),io.send,bag_settled(now));
        if(session_.failed()){fail(session_.reason());return TickResult::failed;}
        pending_drop_=action.handled;
        if(action.approach){
            const auto& role=view.server_state->character.role;
            if(approaches_>=policy.max_requests){fail("loot approach budget or collision metadata unavailable");return TickResult::failed;}
            if(!mover_.go({int(role.number(12)),{int(action.approach->x),int(action.approach->y)},0,"task=0 purpose=loot-approach"})){
                block("loot approach unavailable");pending_drop_=false;return TickResult::idle;
            }
            ++approaches_;moving_=true;approach_drop_=action.drop;
            return drive_mover(io);
        }
        return action.handled?TickResult::working:TickResult::idle;
    }
    void observe(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,const GameIo& io)override{
        list_items(io);
        if(frame.command==147)count_drop(frame,io.view.session);
        if(frame.command==237&&ev.goods.reload){bag_rewritten_=true;rewritten_in_=io.view.session;}
        if(io.view.server_state)session_.observe(frame.command,ev,*io.view.server_state,io.view.session,io.now_ms,frame.body);
    }
    void interrupted(const contracts::FinishIntent& finish)override{bound_={};taking_=0;cancelled_=false;offered_.clear();session_.interrupted(finish);}
    [[nodiscard]] CapabilityStatus status()const override{
        return {session_.active()||moving_,failed_||session_.failed()?(reason_.empty()?session_.reason():reason_):reason_};
    }
};
} // namespace

std::unique_ptr<Looter> make_looter(Ports ports){
    return std::make_unique<GroundLooter>(ports.mover,std::move(ports.data));
}
} // namespace ktmbot::gameplay::loot
