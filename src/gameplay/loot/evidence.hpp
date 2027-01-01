#pragma once
#include "planner.hpp"
#include <stdexcept>

namespace ktmbot::gameplay::loot {
// One source-observed pack, one ordinary request, one positive inventory
// instance change. The server's 150 reply echoes the supplied GoodsID; it is
// not itself proof that inventory changed or that this role took the pack.
class PickupEvidence {
    std::optional<LootCommand> command_;
    LootRule rule_;
    loot_detail::Inventory before_;
    // Các dòng túi server đã trao cho gói này, dòng cuối là last_. Gói nhiều cái có thể nằm ở vài dòng: server lấp đầy chồng cũ (131) rồi mới
    // thêm chồng mới (130) (ItemManager.CreateItem).
    loot_detail::Inventory added_;
    std::int64_t last_=0,gained_=0;
    std::int64_t map_=0,total_before_=0,db_before_=0;
    std::uint64_t started_=0;
    bool ack_=false,removed_=false,invalid_=false,cleaned_=false,gone_=false,refused_=false;
    std::string reason_;
    contracts::RequestPhase phase_=contracts::RequestPhase::not_sent;
    void invalid(std::string reason){
        invalid_=true;reason_=std::move(reason);phase_=contracts::RequestPhase::indeterminate;
    }
    bool current(const contracts::SessionIdentity& source)const {
        return command_&&contracts::same_authority(source,command_->request.session);
    }
    bool context(const ktmcore::session::World& world)const {
        using loot_detail::number;
        return command_&&number(world.character.role.fields,1)==command_->request.session.role_id&&
            number(world.character.role.fields,12)==map_;
    }
    bool exact_inventory(const ktmcore::session::World& world)const {
        if(added_.empty())return false;
        auto rows=loot_detail::inventory(world);if(!rows)return false;
        auto expected=before_;for(const auto& [db,row]:added_)expected.insert_or_assign(db,row);
        if(rows->size()!=expected.size())return false;
        for(const auto& [db,row]:expected){
            auto it=rows->find(db);
            if(it==rows->end()||!loot_detail::same_instance(row,it->second)||row.count!=it->second.count)return false;
        }
        return true;
    }
    // Cả túi (237): sắp xếp lại nên mọi vị trí đổi, và số món là số thật của server. Survival hỏi 237 lúc có thể sắp nhặt (KiemTheMobile#283).
    void refresh_bag(const ktmcore::session::World& world){
        auto rows=loot_detail::inventory(world);if(!rows)return;
        for(const auto& [db,row]:added_){
            const auto it=rows->find(db);
            if(it==rows->end()||it->second.id!=row.id||it->second.count!=row.count)return;
        }
        for(auto& [db,row]:added_)row=rows->at(db);
        before_=std::move(*rows);
    }
    // Lấy dòng mới của các món khác món đang nhặt, để exact_inventory không coi thay đổi của chúng là sai.
    void refresh_others(const ktmcore::session::World& world){
        const auto rows=loot_detail::inventory(world);if(!rows)return;
        for(auto& [db,row]:before_)
            if(const auto it=rows->find(db);it!=rows->end()&&it->second.id==row.id&&row.id!=command_->pack.item)row=it->second;
    }
public:
    void begin(const LootCommand& command,const LootRule& rule,
               const ktmcore::session::World& world,std::uint64_t now,std::int64_t team=-1){
        if(command_)throw std::logic_error("previous pickup requires explicit reconciliation");
        auto rows=loot_detail::inventory(world);
        const auto& request=command.request;
        auto live=world.population.packs.live.find(command.auto_id);
        auto actual=live!=world.population.packs.live.end()&&live->second?
            observed_pack(*live->second,request.session,team):std::nullopt;
        if(!request.valid()||request.capability_id!="b1.loot.take"||!request.has_side_effect||
           !now||now>=request.deadline_monotonic_ms||!rule.valid()||rule.item!=command.goods_id||
           command.auto_id!=command.pack.auto_id||command.goods_id!=command.pack.item||
           command.action.kind!=ktmcore::session::PlayAction::Kind::take||
           command.action.db!=command.auto_id||command.action.id!=command.goods_id||
           !rows||!actual||*actual!=command.pack||world.character.role.number(12)<=0||
           world.character.role.number(1)!=request.session.role_id||world.character.role.number(16)<=0)
            throw std::invalid_argument("invalid source-grounded pickup intent");
        command_=command;rule_=rule;before_=std::move(*rows);started_=now;
        map_=world.character.role.number(12);
        for(const auto& [db,row]:before_)if(row.id==rule.item&&row.site==0&&row.slot==-1)total_before_+=row.count;
        phase_=contracts::RequestPhase::pending;
    }
    const contracts::ProtocolRequest& request()const{return command_->request;}
    bool ambiguous()const{return invalid_||phase_==contracts::RequestPhase::indeterminate;}
    const std::string& reason()const{return reason_;}
    bool receipts_complete()const{return ack_&&removed_&&gained_==command_->pack.count;}
    std::int64_t auto_id()const{return command_->auto_id;}
    bool gone()const{return gone_;}   // món rơi đã mất trước khi tới lượt mình
    bool silent()const{return !ack_&&!removed_&&!refused_&&added_.empty();}   // server chưa nói gì về lần nhặt này
    bool expired(std::uint64_t now)const{return command_&&now>=request().deadline_monotonic_ms;}
    void interrupted(){if(command_&&phase_==contracts::RequestPhase::pending)invalid("pickup interrupted; no replay");}
    void observe(int command,const ktmcore::session::WorldEvent& event,
                 const ktmcore::session::World& world,const contracts::SessionIdentity& source,
                 std::uint64_t now,std::span<const std::uint8_t> payload){
        using loot_detail::number;
        if(!current(source)||invalid_||gone_||phase_!=contracts::RequestPhase::pending)return;
        if(now<started_)return;
        if(now>=request().deadline_monotonic_ms)return;   // quá hạn: phiên nhặt đóng ở nhịp kế tiếp (session.hpp)
        if(!context(world)){invalid("pickup map or role changed");return;}
        const auto& pack=command_->pack;
        const std::string text(payload.begin(),payload.end());
        if(command==150){
            const auto own=std::to_string(source.role_id)+":";
            if(text.starts_with(own)){
                if(ack_||text!=own+std::to_string(pack.item)){invalid("conflicting pickup echo");return;}
                ack_=true;
            }
        }
        if(command==148){
            const auto selected=std::to_string(pack.auto_id)+":";
            if(removed_&&!cleaned_&&text==selected+"-1"){
                // After the recipient-specific removal, the server also clears the
                // pack from the map. That notice is not a foreign pickup/expiry.
                cleaned_=true;
            }else if(text.starts_with(selected)){
                if(removed_){invalid("selected drop was removed twice");return;}
                if(text!=selected+std::to_string(source.role_id)){
                    // Server trao món (130, 131) rồi mới xóa gói cho người nhặt (GoodsPackManager.ProcessGetThing). Gói bị xóa cho người khác hoặc
                    // hết giờ (-1) mà mình chưa được trao gì thì lần nhặt này không được: không phải mâu thuẫn.
                    if(ack_||!added_.empty()){invalid("selected drop expired or was removed for another recipient");return;}
                    gone_=true;return;
                }
                removed_=true;
            }
        }
        if(command==147){
            auto fields=ktmcore::serialization::decode_fields(payload);
            if(fields&&number(*fields,2)==pack.auto_id){invalid("selected drop was announced again");return;}
        }
        // Túi được cập nhật ngoài lần nhặt (KiemTheMobile#359): 428, 163 sửa một món khác (vd. độ bền món đang mặc khi bị đánh), 237 gửi lại cả
        // túi, hoặc server từ chối vì túi đầy. Không gói nào mâu thuẫn với món đang nhặt: chờ biên nhận tiếp, quá hạn thì đối chiếu theo túi (#283).
        if(event.goods.reload){if(command==237)refresh_bag(world);else refresh_others(world);}
        refused_=refused_||event.goods.refusal!=ktmcore::protocol::StorageRefusal::none;
        if(event.goods.reload||event.goods.refusal!=ktmcore::protocol::StorageRefusal::none)return;
        if(event.goods.event){
            const auto& change=*event.goods.event;
            auto after=loot_detail::item(change.row);
            if((command!=130&&command!=131)||!after||added_.contains(after->db)||after->id!=pack.item||
               after->slot!=-1||after->site!=0||after->forge!=pack.forge||
               after->count>rule_.max_stack){
                invalid("conflicting pickup inventory change");return;
            }
            auto old=before_.find(after->db);
            const auto had=old==before_.end()?0:old->second.count,got=after->count-had;
            if(got<=0||got>pack.count-gained_||change.amount!=got){invalid("conflicting pickup inventory change");return;}
            if(command==130){
                if(old!=before_.end()){invalid("pickup add is not a new exact instance");return;}
            }else{
                if(old==before_.end()||!loot_detail::same_instance(old->second,*after)||
                   old->second.count>=rule_.max_stack){
                    invalid("pickup stack does not match its prior instance");return;
                }
            }
            added_[after->db]=*after;last_=after->db;db_before_=had;gained_+=got;
            if(!exact_inventory(world)){invalid("pickup changed additional inventory state");return;}
        }else if(command==130){
            // Core rejects a duplicate add. It must not silently become a
            // second, uncorrelated positive receipt in this pending action.
            auto row=ktmcore::serialization::decode_fields(payload);
            if(row&&number(*row,1)==source.role_id&&number(*row,3)==pack.item)
                invalid("own pickup add rejected by core inventory projection");
        }else if(command==131){
            auto row=ktmcore::serialization::decode_direct(payload,8);
            if(row){auto old=before_.find((*row)[2]);
                if((old!=before_.end()&&old->second.id==pack.item)||added_.contains((*row)[2]))
                    invalid("pickup update rejected by core inventory projection");
            }
        }
    }
    bool verify(const contracts::CoreStateView& view,std::uint64_t now){
        if(!command_||invalid_)return false;
        if(now<started_||now>=request().deadline_monotonic_ms){invalid("pickup verification deadline elapsed");return false;}
        if(!view.fresh_for(request().session)||!context(*view.server_state)){
            invalid("pickup authority or map changed before verification");return false;
        }
        if(!receipts_complete())return false;
        const auto& world=*view.server_state;
        if(world.population.packs.live.contains(command_->auto_id)||
           std::any_of(world.population.packs.pending.begin(),world.population.packs.pending.end(),
             [&](const auto& row){return row&&row->number(2)==command_->auto_id;})||!exact_inventory(world)){
            invalid("pickup final pack or inventory state is inconsistent");return false;
        }
        // Keep observing until the host commits the durable receipt and
        // destroys this proof; a duplicate arriving before that is ambiguous.
        return true;
    }
    std::string before_fields()const{
        const auto& p=command_->pack;
        return "map="+std::to_string(map_)+";auto="+std::to_string(p.auto_id)+";item="+std::to_string(p.item)+
            ";count="+std::to_string(p.count)+";drop-owner="+std::to_string(p.owner)+";drop-x="+std::to_string(p.x)+";drop-y="+
            std::to_string(p.y)+";drop-created="+std::to_string(p.created_ms)+";drop-stars="+std::to_string(p.stars)+
            ";drop-forge="+std::to_string(p.forge)+";item-count-before="+std::to_string(total_before_)+
            ";loot-source="+rule_.source_sha;
    }
    std::string receipt_fields()const{
        if(added_.empty())return {};
        const auto& id=request().session;const auto& row=added_.at(last_);
        return before_fields()+";item-count-after="+std::to_string(total_before_+gained_)+";db="+std::to_string(row.db)+
            ";db-count-before="+std::to_string(db_before_)+";db-count-after="+std::to_string(row.count)+
            ";binding="+std::to_string(row.binding)+";bag-index="+std::to_string(row.index)+
            ";slot="+std::to_string(row.slot)+";forge="+std::to_string(row.forge)+";site="+std::to_string(row.site)+
            ";own-drop-removed=1;own-pickup=1;inventory-positive=1;bot-hex="+loot_detail::hex(id.bot_id)+
            ";world-hex="+loot_detail::hex(id.world_id)+";role="+std::to_string(id.role_id)+
            ";lease="+std::to_string(id.lease_epoch)+";generation="+std::to_string(id.connection_generation);
    }
};
} // namespace ktmbot::gameplay::loot
