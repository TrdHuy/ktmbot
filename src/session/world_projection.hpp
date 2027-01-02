#pragma once

#include <ktmcore/session/batch.hpp>
#include <ktmcore/session/lifecycle.hpp>
#include "../../libs/gametypes/src/contract/state.hpp"
#include <functional>
#include <iostream>
#include <optional>
#include <span>
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/serialization/framing.hpp>
#include <cstdint>
#include <stdexcept>
#include <memory>
#include <string_view>

// Only project authoritative fields understood by ktmcore::session::World;
// unrecognized events remain observable but do not become fictitious game state.
class WorldProjection {
public:
    struct Snapshot {
        std::int64_t role=0,level=0,map=0,x=0,y=0,hp=0,mp=0,experience=0;
        std::uint64_t processed=0,unknown=0,level_events=0,vital_events=0;
        std::uint64_t quest_events=0,inventory_events=0,team_events=0,map_events=0;
        std::int64_t team_id=-1;
        std::size_t inventory_items=0;
        bool map_resync_required=false;
    };

    explicit WorldProjection(ktmcore::serialization::Object initial)
        :owned_world_(std::make_unique<ktmcore::session::World>()),world_(owned_world_.get()) {
        ktmcore::session::install_world_layouts(schema_);
        schema_.insert_or_assign("sprite_life_change_data",ktmcore::serialization::Layout{
            {"int","int","int","int","int","int","int"},{}});
        schema_.insert_or_assign("g2_c_skill_cooldown",ktmcore::serialization::Layout{
            {"int","int","int","int","int"},{}});
        schema_.try_emplace("task_data",ktmcore::serialization::Layout{
            {"int","int","int","int","int","long","int","int"},{}});
        schema_.try_emplace("scmap_change",ktmcore::serialization::Layout{
            {"int","int","int","int","int","int","int","uint"},{}});
        schema_.try_emplace("npctask_state",ktmcore::serialization::Layout{{"int","int"},{}});
        schema_.try_emplace("goods_data",ktmcore::serialization::Layout{{"int","int"},{}});
        bind(std::move(initial));
    }

    using Observer=std::function<void(const ktmcore::serialization::Frame&,
                                      const ktmcore::session::WorldEvent&,std::uint64_t)>;
    // Gameplay mode borrows the session's existing core Receiver, rather than
    // cloning a World for each feature. Catalog is immutable and worker-shared.
    WorldProjection(ktmcore::serialization::Object initial,ktmcore::session::Receiver& receiver,
                    std::shared_ptr<const ktmcore::serialization::Schema> catalog,
                    ktmbot::contracts::SessionIdentity authority,std::uint64_t observed_at)
        :world_(&receiver.world),receiver_(&receiver),full_schema_(std::move(catalog)),
         authority_(std::move(authority)),observed_at_(observed_at) {
        if(!full_schema_||!observed_at_||!authority_.valid())throw std::invalid_argument("missing gameplay catalog, authority or observation clock");
        bind(std::move(initial));
        if(authority_.role_id!=role_)throw std::invalid_argument("projection authority role mismatch");
    }
    void set_observer(Observer observer){observer_=std::move(observer);}
    [[nodiscard]] ktmbot::contracts::CoreStateView view(const ktmbot::contracts::SessionIdentity& identity)const{
        const bool valid=full_schema_ && ktmbot::contracts::same_authority(authority_,identity);
        return {authority_,valid?world_:nullptr,valid?observed_at_:0,!valid||map_resync_required_,valid&&dojo_?&*dojo_:nullptr};
    }
    // Prepare the normal client region handshake without exposing stale
    // scene state. Coordinates come only from the accepted Core transfer.
    [[nodiscard]] bool begin_region_entry(const ktmbot::contracts::SessionIdentity& identity,
                                          std::int64_t destination) {
        if(!region_transfer_||!map_resync_required_||!receiver_||!receiver_->context.transfer||
           receiver_->route.pending||!ktmbot::contracts::same_authority(authority_,identity)||
           destination<=0||world_->character.role.number(12)!=destination)return false;
        region_transfer_=false;
        entering_region_=destination;
        receiver_->context.transfer=false;
        receiver_->context.active=false;
        return true;
    }
    [[nodiscard]] bool acknowledge_region_play(const ktmbot::contracts::SessionIdentity& identity,
                                                std::string_view reply) {
        if(!entering_region_||region_played_||!receiver_||receiver_->route.pending||
           !ktmbot::contracts::same_authority(authority_,identity)||
           !ktmcore::session::begin_play(reply,static_cast<int>(role_),receiver_->context.transfer,
                                        receiver_->route.pending).announce)return false;
        receiver_->context.active=true;
        region_played_=true;
        return true;
    }
    void observe(const ktmcore::serialization::Frame& frame,std::int64_t wall_ms,
                 std::uint64_t monotonic_ms=0) {
        if (frame.command==23 || frame.command==32767) return;
        if(receiver_&&frame.command==50155){
            // Thiên Võ Đường (KiemTheMobile#517): core không biết gói này, và bỏ mọi gói tới giữa 123 và 106. Trạng thái giữ ở đây, đọc qua view.
            ++processed_;
            if(!read_dojo(frame))return;
            if(monotonic_ms>observed_at_)observed_at_=monotonic_ms;
            ktmcore::session::WorldEvent delegated;delegated.handled=false;
            if(observer_)observer_(frame,delegated,monotonic_ms);
            return;
        }
        if(receiver_){
            // ktmcore owns command-specific decompression and typed dispatch.
            // The callback is borrowed/synchronous, never a retained event queue.
            const auto before_level=world_->character.role.number(5),before_hp=world_->character.role.number(16);
            bool delivered=false;
            const auto result=receiver_->batch(std::span<const ktmcore::serialization::Frame>(&frame,1),
                -1,role_,{static_cast<std::int64_t>(monotonic_ms),wall_ms,wall_ms},*full_schema_,
                [&](const auto& decoded,const auto* event){
                    delivered=true;
                    ++processed_;
                    if(!event){
                        ++unknown_;
                        // Core has no state for the pickup echo and delegates it to the
                        // host. Without it a live ground pickup can never be confirmed.
                        // Trả lời đơn xin vào gia tộc (50083) cũng vậy, bot chờ nó để đóng đơn (KiemTheMobile#487).
                        if((decoded.command==150||decoded.command==50083)&&observer_){
                            ktmcore::session::WorldEvent delegated;delegated.handled=false;
                            observer_(decoded,delegated,monotonic_ms);
                        }
                        return;
                    }
                    if(monotonic_ms>observed_at_)observed_at_=monotonic_ms;
                    displace(*event);
                    walk(*event);
                    locate(decoded);
                    count(decoded,*event,before_level,before_hp);
                    // The pinned GameServer's 124 handler emits the owning
                    // role's move-speed sync after OnEnterMap. Core does not
                    // surface a self-speed Motion, so validate the typed row.
                    if(entering_region_&&region_played_&&decoded.command==45019&&
                       world_->character.role.number(12)==entering_region_){
                        using namespace ktmcore::serialization;
                        auto fields=decode_message(*full_schema_,"g2_c_move_speed_changed",decoded.body,{1,2});
                        if(fields){
                            const ktmcore::state::Entity row(std::move(*fields));
                            if(row.number(1)==role_&&row.number(2)>0&&receiver_->context.active&&
                               !receiver_->context.transfer&&!receiver_->route.pending){
                                entering_region_=0;region_played_=false;map_resync_required_=false;
                            }
                        }
                    }
                    if(observer_)observer_(decoded,*event,monotonic_ms);
                });
            if(result.inflate_errors||result.blocked_switch||result.stopped){
                map_resync_required_=true;
                if(result.inflate_errors)throw std::runtime_error("gameplay frame decompression failed");
            }
            if(!delivered)++processed_; // control frame consumed by ktmcore, not gameplay evidence
            return;
        }
        // Preserve A-stage minimal schema behavior for the legacy smoke tools.
        const bool quest=frame.command==125 || frame.command==139 || frame.command==153 ||
                         frame.command==154 || frame.command==156 || frame.command==50005 ||
                         frame.command==50030 || frame.command==50033;
        const bool items=frame.command==130 || frame.command==131 || frame.command==174 ||
                         frame.command==206 || frame.command==237 || frame.command==244 ||
                         frame.command==428 || frame.command==163 || frame.command==762 || frame.command==764;
        const bool team=frame.command>=50016 && frame.command<=50027;
        const bool map=frame.command==123 || frame.command==161 || frame.command==162;
        const bool supported=quest||items||team||map||frame.command==141||frame.command==166||
                             frame.command==183||frame.command==45000||frame.command==45011;
        if(!supported){++unknown_;++processed_;return;}
        const auto before_level=world_->character.role.number(5),before_hp=world_->character.role.number(16);
        auto event=world_->receive(frame,schema_,true,wall_ms);
        ++processed_;
        if(!event.handled)++unknown_;
        count(frame,event,before_level,before_hp);
    }
    [[nodiscard]] Snapshot snapshot() const {
        auto& r=world_->character.role;
        return {r.number(1),r.number(5),r.number(12),r.number(13),r.number(14),
                r.number(16),r.number(18),r.number(9),processed_,unknown_,level_events_,vital_events_,
                quest_events_,inventory_events_,team_events_,map_events_,world_->team.id(),
                world_->goods.storage.rows(0).size(),map_resync_required_};
    }
private:
    std::unique_ptr<ktmcore::session::World> owned_world_;
    ktmcore::session::World* world_=nullptr;
    ktmcore::session::Receiver* receiver_=nullptr;
    std::shared_ptr<const ktmcore::serialization::Schema> full_schema_;
    Observer observer_;
    ktmbot::contracts::SessionIdentity authority_;
    std::uint64_t observed_at_=0;
    ktmcore::serialization::Schema schema_;
    std::int64_t role_=0;
    std::uint64_t processed_=0,unknown_=0,level_events_=0,vital_events_=0;
    std::uint64_t quest_events_=0,inventory_events_=0,team_events_=0,map_events_=0;
    bool map_resync_required_=false,region_transfer_=false,region_played_=false;
    std::int64_t entering_region_=0;
    std::optional<ktmbot::contracts::DojoState> dojo_;
    bool read_dojo(const ktmcore::serialization::Frame& frame){
        auto fields=ktmcore::serialization::decode_message(*full_schema_,"dojo_state",frame.body,{});
        if(!fields){std::cerr<<"dojo=WARN 50155 không giải mã được\n";return false;}
        const ktmcore::state::Entity row(std::move(*fields));
        const auto n=[&](int tag){return int(row.number(tag));};
        const int next=n(11);const bool known=next>=0&&next<=int(ktmbot::contracts::DojoNext::join);
        if(!known)std::cerr<<"dojo=WARN 50155 next="<<next<<" lạ, coi như không có\n";
        dojo_={n(1),n(2),n(3),row.text(4),row.text(5),n(6),n(7),n(8),n(9),n(10),
               ktmbot::contracts::DojoNext(known?next:0),n(14),row.text(15)};
        return true;
    }
    // Xông tới (45016) và khinh công (45020): server báo điểm đến, ktmcore chỉ ghi vị trí cho 45020 (KiemTheMobile#279). Ghi ngay
    // điểm đến và hướng cho đúng đối tượng của gói, để tầm đánh, gốc đường đi và gói 112 dùng vị trí server.
    void displace(const ktmcore::session::WorldEvent& ev){
        if(!ev.posture||!ev.posture->flight||map_resync_required_)return;
        const auto& to=*ev.posture;
        if(to.monster){
            const auto mob=world_->population.monsters.find(to.id);
            if(mob==world_->population.monsters.end()||!mob->second)return;
            mob->second->set(6,to.x);mob->second->set(7,to.y);
            if(to.direction>=0&&to.direction<=7)mob->second->set(8,to.direction);
        }else if(auto actor=world_->character.actor(to.id);actor&&!actor->fields.empty()){
            actor->set(13,to.x);actor->set(14,to.y);
            if(to.direction>=0&&to.direction<=7)actor->set(15,to.direction);
        }
    }
    // Người khác đi (107) và dừng (413): ktmcore chỉ ghi vị trí cho quái, người thì giữ mãi chỗ lúc mới thấy (KiemTheMobile#395). Ghi điểm đến.
    void walk(const ktmcore::session::WorldEvent& ev){
        if(!ev.motion||ev.motion->monster||ev.motion->leader||!(ev.motion->path||ev.motion->stop)||map_resync_required_)return;
        const auto& row=ev.motion->data;const int at=ev.motion->path?4:2;
        if(auto who=world_->character.actor(row.number(1));who&&!who->fields.empty()&&row.number(at)>0&&row.number(at+1)>0){
            who->set(13,row.number(at));who->set(14,row.number(at+1));
        }
    }
    // Server trả chỗ đứng của một con quái (211). ktmcore chỉ ghi cho quái đã qua hàng đợi dựng hình của client, bot không có hàng
    // đợi đó nên gói bị bỏ (KiemTheMobile#496).
    void locate(const ktmcore::serialization::Frame& frame){
        if(frame.command!=211||map_resync_required_)return;
        auto fields=ktmcore::serialization::decode_message(*full_schema_,"load_already_data",frame.body,{1,2,3});
        if(!fields)return;
        const ktmcore::state::Entity row(std::move(*fields));
        const auto mob=world_->population.monsters.find(row.number(1));
        if(mob==world_->population.monsters.end()||!mob->second||row.number(2)<=0||row.number(3)<=0)return;
        mob->second->set(6,row.number(2));mob->second->set(7,row.number(3));mob->second->set(8,row.number(4));
    }
    void bind(ktmcore::serialization::Object initial){
        world_->bind(std::move(initial));
        if(world_->character.role.number(1)<=0||world_->character.role.number(5)<=0)
            throw std::invalid_argument("invalid server role state");
        role_=world_->character.role.number(1);
    }
    void count(const ktmcore::serialization::Frame& frame,const ktmcore::session::WorldEvent& ev,
               std::int64_t before_level,std::int64_t before_hp){
        const auto cmd=frame.command;
        const bool quest=cmd==125||cmd==139||cmd==153||cmd==154||cmd==156||cmd==50005||cmd==50030||cmd==50033;
        const bool items=cmd==130||cmd==131||cmd==174||cmd==206||cmd==237||cmd==244||cmd==428||cmd==163||cmd==762||cmd==764;
        const bool team=cmd>=50016&&cmd<=50027;
        const bool map=cmd==123||cmd==161||cmd==162;
        if(quest&&(ev.task.has_value()||ev.dialog_row.has_value()||cmd==153||cmd==154||cmd==50033))++quest_events_;
        if(items&&ev.handled)++inventory_events_;
        if(team&&ev.handled)++team_events_;
        if(map&&ev.handled)++map_events_;
        if(ev.map_reply&&ev.map_reply->transfer){
            map_resync_required_=true;region_transfer_=true;region_played_=false;entering_region_=0;
        }
        if(world_->character.role.number(5)!=before_level)++level_events_;
        if(world_->character.role.number(16)!=before_hp)++vital_events_;
        if(world_->character.role.number(1)!=role_)throw std::runtime_error("server event changed owned role identity");
    }
};
