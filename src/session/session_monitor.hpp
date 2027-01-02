#pragma once

#include <ktmcore/session/batch.hpp>
#include <ktmcore/session/pulse.hpp>
#include <ktmcore/serialization/framing.hpp>
#include "world_projection.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <stdexcept>

// Login PoC A2 vertical slice: an online session's non-blocking heartbeat
// schedule and observed packet accounting. It is not a gameplay planner.
class SessionMonitor {
public:
    SessionMonitor(ktmcore::session::Receiver& receiver, std::int64_t role,
                   std::int64_t map, std::int64_t x, std::int64_t y,
                   std::int64_t start_frame_ms, WorldProjection* projection=nullptr)
        : receiver_(receiver), report_{role,map,x,y,{},true,false}, projection_(projection) {
        if (role<=0 || receiver_.pulse.heart.token()<0)
            throw std::invalid_argument("a verified role and session token are required");
        receiver_.context.active=true;
        receiver_.pulse.timing.enter(start_frame_ms);
        // Nhịp tim đầu đi ngay: trả lời của nó mang giờ máy chủ, thiếu giờ thì bot bỏ trận đang diễn ra. Từ nhịp sau vẫn cách 60 giây.
        receiver_.pulse.timing.restart(23,start_frame_ms-10000);
    }

    bool tick(std::int64_t frame_ms, std::int64_t wall_ms,
              const ktmcore::session::Send& send) {
        return receiver_.pulse.heartbeat(report_,
            {frame_ms,wall_ms,wall_ms},
            [&](int command,std::span<const std::uint8_t> bytes) {
                if (!send || !send(command,bytes)) return false;
                if (command==23) ++heartbeats_sent_;
                return true;
            });
    }

    // Active gameplay needs the ordinary core position/visibility pulse (112)
    // in addition to the heartbeat. Use only observed peer IDs and coordinates.
    // Legacy read-only smoke callers keep their original heartbeat-only behavior.
    bool tick_scene(std::int64_t frame_ms,std::int64_t wall_ms,
                    const ktmcore::session::Send& send) {
        if(!receiver_.context.active||receiver_.context.transfer||report_.transfer)return true;
        report_.peers.clear();
        for(const auto& [id,actor]:receiver_.world.character.peers)
            if(id>0&&id!=report_.role&&actor&&actor->number(12)==report_.map)report_.peers.push_back(id);
        for(const auto& [id,actor]:receiver_.world.character.bots)
            if(id>0&&id!=report_.role&&actor&&actor->number(12)==report_.map&&
               !receiver_.world.character.peers.contains(id))report_.peers.push_back(id);
        return receiver_.pulse.position(report_,{frame_ms,wall_ms,wall_ms},false,send)
            ==ktmcore::session::ReportResult::ok;
    }

    // Người điều khiển bot vừa gửi gói đi: gói 112 thay thế và snapshot dùng vị trí này tới khi có gói server kế tiếp.
    void place(std::int64_t x,std::int64_t y){report_.x=x;report_.y=y;}

    void observe(const ktmcore::serialization::Frame& frame,
                 std::int64_t frame_ms, std::int64_t wall_ms) {
        if (frame.command==32767)
            throw std::runtime_error("GameServer rejected a command while online");
        ++frames_observed_;
        ++commands_[frame.command];
        if (projection_ != nullptr) {
            projection_->observe(frame,wall_ms,static_cast<std::uint64_t>(frame_ms));
            const auto snapshot=projection_->snapshot();
            report_.map=snapshot.map;report_.x=snapshot.x;report_.y=snapshot.y;
            report_.transfer=snapshot.map_resync_required;
        }
        if (frame.command==23) {
            receiver_.pulse.timing.received(23,frame_ms);
            receiver_.pulse.heart.sync(report_.role,frame.body,wall_ms);
            ++heartbeats_received_;
        } else if (frame.command==613) {
            receiver_.pulse.timing.received(613,frame_ms);
        }
        // The frame has been delivered to the observable event hook. Future
        // gameplay A2 work will project it into typed world state here.
    }

    [[nodiscard]] std::uint64_t frames_observed() const {return frames_observed_;}
    [[nodiscard]] std::uint64_t heartbeats_sent() const {return heartbeats_sent_;}
    [[nodiscard]] std::uint64_t heartbeats_received() const {return heartbeats_received_;}
    [[nodiscard]] const std::map<int,std::uint64_t>& commands() const {return commands_;}
private:
    ktmcore::session::Receiver& receiver_;
    ktmcore::session::Report report_;
    WorldProjection* projection_;
    std::uint64_t frames_observed_=0, heartbeats_sent_=0, heartbeats_received_=0;
    std::map<int,std::uint64_t> commands_;
};
