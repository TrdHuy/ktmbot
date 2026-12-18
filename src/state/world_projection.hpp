#pragma once

#include <ktmcore/session/world.hpp>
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

    explicit WorldProjection(ktmcore::serialization::Object initial) {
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
        world_.bind(std::move(initial));
        if(world_.character.role.number(1)<=0 || world_.character.role.number(5)<=0)
            throw std::invalid_argument("invalid server role state");
        role_=world_.character.role.number(1);
    }

    void observe(const ktmcore::serialization::Frame& frame,std::int64_t now_ms) {
        if (frame.command==23 || frame.command==32767) return;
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
        auto before_level=world_.character.role.number(5);
        const auto before_hp=world_.character.role.number(16);
        auto ev=world_.receive(frame,schema_,true,now_ms);
        ++processed_;
        if(!ev.handled) ++unknown_;
        if(quest && (ev.task.has_value() || ev.dialog_row.has_value() ||
           frame.command==153 || frame.command==154 || frame.command==50033))++quest_events_;
        if(items && ev.handled)++inventory_events_;
        if(team && ev.handled)++team_events_;
        if(map && ev.handled)++map_events_;
        if(ev.map_reply && ev.map_reply->transfer)map_resync_required_=true;
        if (world_.character.role.number(5)!=before_level) ++level_events_;
        if (world_.character.role.number(16)!=before_hp) ++vital_events_;
        if (world_.character.role.number(1)!=role_)
            throw std::runtime_error("server event changed owned role identity");
    }
    [[nodiscard]] Snapshot snapshot() const {
        auto& r=world_.character.role;
        return {r.number(1),r.number(5),r.number(12),r.number(13),r.number(14),
                r.number(16),r.number(18),r.number(9),processed_,unknown_,level_events_,vital_events_,
                quest_events_,inventory_events_,team_events_,map_events_,world_.team.id(),
                world_.goods.storage.rows(0).size(),map_resync_required_};
    }
private:
    ktmcore::session::World world_;
    ktmcore::serialization::Schema schema_;
    std::int64_t role_=0;
    std::uint64_t processed_=0,unknown_=0,level_events_=0,vital_events_=0;
    std::uint64_t quest_events_=0,inventory_events_=0,team_events_=0,map_events_=0;
    bool map_resync_required_=false;
};
