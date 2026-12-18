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
    };

    explicit WorldProjection(ktmcore::serialization::Object initial) {
        ktmcore::session::install_world_layouts(schema_);
        schema_.insert_or_assign("sprite_life_change_data",ktmcore::serialization::Layout{
            {"int","int","int","int","int","int","int"},{}});
        schema_.insert_or_assign("g2_c_skill_cooldown",ktmcore::serialization::Layout{
            {"int","int","int","int","int"},{}});
        world_.bind(std::move(initial));
        if(world_.character.role.number(1)<=0 || world_.character.role.number(5)<=0)
            throw std::invalid_argument("invalid server role state");
        role_=world_.character.role.number(1);
    }

    void observe(const ktmcore::serialization::Frame& frame,std::int64_t now_ms) {
        if (frame.command==23 || frame.command==32767) return;
        // The minimal QA schema intentionally covers only these four effects.
        // Other packets are observed by SessionMonitor but not yet interpreted
        // as authoritative game state. Do not fabricate from unknown layouts.
        if (frame.command!=141 && frame.command!=166 &&
            frame.command!=161 && frame.command!=183) {
            ++unknown_;
            ++processed_;
            return;
        }
        auto before_level=world_.character.role.number(5);
        const auto before_hp=world_.character.role.number(16);
        auto ev=world_.receive(frame,schema_,true,now_ms);
        ++processed_;
        if (!ev.handled) ++unknown_;
        if (world_.character.role.number(5)!=before_level) ++level_events_;
        if (world_.character.role.number(16)!=before_hp) ++vital_events_;
        if (world_.character.role.number(1)!=role_)
            throw std::runtime_error("server event changed owned role identity");
    }
    [[nodiscard]] Snapshot snapshot() const {
        auto& r=world_.character.role;
        return {r.number(1),r.number(5),r.number(12),r.number(13),r.number(14),
                r.number(16),r.number(18),r.number(9),processed_,unknown_,level_events_,vital_events_};
    }
private:
    ktmcore::session::World world_;
    ktmcore::serialization::Schema schema_;
    std::int64_t role_=0;
    std::uint64_t processed_=0,unknown_=0,level_events_=0,vital_events_=0;
};
