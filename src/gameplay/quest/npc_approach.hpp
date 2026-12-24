#pragma once
#include <ktmcore/gameplay/motion.hpp>
#include <cmath>
#include <optional>
#include <array>
#include <cstddef>

namespace ktmbot::gameplay::quest {
// Probe only bounded, collision-valid points near the static landmark when
// the server has not yet published an actor. Never synthesize the actor ID.
// Grid là bất kỳ kiểu nào có walkable(Position) (lưới của movement hoặc lưới riêng của quest).
template<class Grid>
std::optional<ktmcore::gameplay::Position> npc_probe(
    const Grid& grid,ktmcore::gameplay::Position landmark,
    ktmcore::gameplay::Position here,float radius,float arrival_tolerance,
    std::size_t& next,unsigned max_probes){
    using P=ktmcore::gameplay::Position;
    if(!std::isfinite(radius)||radius<=arrival_tolerance*2||radius>1000||
       max_probes==0||max_probes>8||!grid.walkable(here))return {};
    constexpr std::array<P,8> offsets={P{1,0},P{0,1},P{-1,0},P{0,-1},P{.7f,.7f},P{-.7f,.7f},P{-.7f,-.7f},P{.7f,-.7f}};
    while(next<max_probes){
        auto goal=landmark+offsets[next++]*radius;
        if((goal-here).length()>arrival_tolerance&&grid.walkable(goal))return goal;
    }
    return {};
}
}
