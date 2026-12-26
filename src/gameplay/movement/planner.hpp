#pragma once

#include "../../../libs/gametypes/src/contract/budget.hpp"
#include "../../../libs/gametypes/src/contract/capability.hpp"
#include <ktmcore/gameplay/motion.hpp>
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/world.hpp>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace ktmbot::gameplay::movement {

struct Terrain {
    // The host obtains both from the real map/collision resource. No map data => no move.
    ktmcore::gameplay::Navigation navigation;
    std::function<bool(ktmcore::gameplay::Position, ktmcore::gameplay::Position)> segment_clear;
};

struct MoveLimits {
    std::size_t max_waypoints = 0;
    float origin_tolerance = 0;
    float arrival_tolerance = 0;
    [[nodiscard]] bool valid() const noexcept {
        return max_waypoints >= 2 && std::isfinite(origin_tolerance) && origin_tolerance > 0 &&
               std::isfinite(arrival_tolerance) && arrival_tolerance > 0;
    }
};

struct MoveCommand {
    contracts::ProtocolRequest request;
    ktmcore::serialization::Frame packet;
    ktmcore::gameplay::Position destination;
    std::int64_t source_map = 0;
    double route_distance = 0;
    std::vector<ktmcore::gameplay::Position> path;   // các điểm của đường đã kiểm va chạm, từ vị trí hiện tại
};

// Use a conservative walk-speed estimate (server converts run speed to
// pixels/sec by *15 and can halve it at low stamina). This only schedules
// the next authoritative position check; it does not predict arrival.
// Refuse unbounded routes instead of treating a too-short timeout as proof.
inline std::optional<std::uint64_t> route_wait_ms(double distance,std::int64_t run_speed,
                                                  std::uint64_t max_wait_ms) {
    if(!std::isfinite(distance)||distance<=0||run_speed<=0||max_wait_ms<2000)return {};
    const double duration=std::ceil(distance*1000.0/(double(run_speed)*7.5)*1.25+2000.0);
    if(!std::isfinite(duration)||duration>double(max_wait_ms))return {};
    return static_cast<std::uint64_t>(duration);
}

// Quãng đường xa nhất còn đi kịp trong max_wait_ms (nghịch đảo của route_wait_ms).
inline double route_reach(std::int64_t run_speed,std::uint64_t max_wait_ms){
    if(run_speed<=0||max_wait_ms<=2000)return 0;
    return (double(max_wait_ms)-2000.0)/1.25*(double(run_speed)*7.5)/1000.0;
}

// Điểm dừng chặng trên đường đã kiểm va chạm: đi được tối đa reach, lùi 10% cho an toàn.
// Trả nullopt nếu không có điểm nào cách đủ xa vị trí đầu.
inline std::optional<ktmcore::gameplay::Position> route_leg(const std::vector<ktmcore::gameplay::Position>& path,double reach){
    if(path.size()<2||!(reach>0))return std::nullopt;
    double left=reach*0.9;
    for(std::size_t i=1;i<path.size();++i){
        const auto step=path[i]-path[i-1];const double len=step.length();
        if(len>=left){
            if(left<=0)return path[i-1];
            const float t=float(left/len);
            return ktmcore::gameplay::Position{path[i-1].x+step.x*t,path[i-1].y+step.y*t};
        }
        left-=len;
    }
    return std::nullopt;
}

struct MovePlan {
    contracts::CapabilityResult result;
    std::optional<MoveCommand> command;
};

// No local position prediction or unvalidated straight-line fallbacks. The
// Navigation journey comes from ktmcore, using host-provided map collision data.
[[nodiscard]] inline MovePlan plan_move(const contracts::CoreStateView& observed,
                                        const contracts::WorkerBudget& budget,
                                        const Terrain& terrain,
                                        ktmcore::gameplay::Position destination,
                                        const MoveLimits& limits,
                                        const ktmcore::serialization::Schema& schema,
                                        std::uint64_t now_ms,
                                        std::uint64_t deadline_ms,
                                        std::string intent_id) {
    MovePlan plan;
    auto& result = plan.result;
    if (!budget.can_dispatch(observed)) { result.reason = "worker/state gate rejected move"; return plan; }
    if (!limits.valid() || !terrain.navigation.journey || !terrain.navigation.walkable ||
        !terrain.segment_clear) { result.reason = "collision/map metadata unavailable"; return plan; }
    if (deadline_ms <= now_ms || intent_id.empty()) { result.reason = "invalid deadline/intent"; return plan; }
    auto& role = observed.server_state->character.role;
    const auto map = role.number(12);
    if (map <= 0 || role.number(16) <= 0) { result.reason = "not alive on an active map"; return plan; }
    using ktmcore::gameplay::Position;
    using ktmcore::gameplay::Motion;
    const Position origin{float(role.number(13)), float(role.number(14))};
    auto finite = [](Position p) { return std::isfinite(p.x) && std::isfinite(p.y) &&
                                          p.truncate().has_value(); };
    if (!finite(origin) || !finite(destination)) { result.reason = "invalid coordinates"; return plan; }
    if ((origin-destination).length() <= limits.arrival_tolerance) {
        result.reason = "destination already reached in observed snapshot";
        result.phase = contracts::CapabilityPhase::ready;
        return plan;
    }
    if (!terrain.navigation.walkable(origin) || !terrain.navigation.walkable(destination)) {
        result.reason = "origin/goal obstructed";
        return plan;
    }
    auto journey = terrain.navigation.journey(origin,destination,origin);
    if (!journey.path || journey.path->size() < 2 || journey.path->size() > limits.max_waypoints ||
        !finite(journey.origin) || !finite(journey.target) ||
        (journey.origin-origin).length() > limits.origin_tolerance ||
        (journey.target-destination).length() > limits.arrival_tolerance) {
        result.reason = "no collision-valid route";
        return plan;
    }
    auto& route = *journey.path;
    if ((route.front()-origin).length() > limits.origin_tolerance ||
        (route.back()-destination).length() > limits.arrival_tolerance) {
        result.reason = "route endpoints disagree with server";
        return plan;
    }
    for (std::size_t i=0; i<route.size(); ++i) {
        if (!finite(route[i]) || !terrain.navigation.walkable(route[i]) ||
            (i && !terrain.segment_clear(route[i-1],route[i]))) {
            result.reason = "route intersects obstacle or invalid terrain";
            return plan;
        }
    }
    double distance=0;
    for(std::size_t i=1;i<route.size();++i)distance+=(route[i]-route[i-1]).length();
    if(!std::isfinite(distance)||distance<=0){result.reason="invalid route distance";return plan;}
    Motion motion;
    auto packet = motion.start(journey);
    if (!packet) { result.reason = "ktmcore could not encode route"; return plan; }
    const ktmcore::session::Outgoing outgoing{schema, observed.session.role_id, true};
    auto frame = outgoing.move(packet->origin.x,packet->origin.y,packet->target.x,
                               packet->target.y,packet->path);
    if (!frame) { result.reason = "ktmcore move schema unavailable"; return plan; }
    // The GameServer persists position. Queue from a durable intent, not a retry-safe read.
    contracts::ProtocolRequest request{observed.session,"b1.move",std::move(intent_id),
                                       deadline_ms,true};
    if (!request.valid()) { result.reason = "invalid movement authority"; return plan; }
    plan.command = MoveCommand{std::move(request),std::move(*frame),destination,map,distance,
                               std::vector<Position>(route.begin(),route.end())};
    result.phase = contracts::CapabilityPhase::ready;
    result.reason = "route planned; awaiting worker dispatch";
    return plan;
}
} // namespace ktmbot::gameplay::movement
