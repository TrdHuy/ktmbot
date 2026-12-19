#pragma once
#include "../gameplay/movement/grid.hpp"
#include "../contracts/worker.hpp"
#include "../contracts/protocol.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
namespace ktmbot::worker {
// Explicit, one-shot QA route input. This does NOT implement a goal engine.
// A normal bot never receives this setting. The target and mask come from the
// source-parity QA environment; no synthetic teleport or position mutation.
struct QaMove {
    int map=0,search_limit=0;
    std::uint64_t settle_ms=0;
    ktmcore::gameplay::Position target{};
    gameplay::movement::MoveLimits limits;
    std::shared_ptr<const gameplay::movement::Grid> grid;
    std::string resource_sha;
    static std::shared_ptr<const QaMove> load(const std::filesystem::path& dir){
        auto result=std::make_shared<QaMove>();
        std::ifstream input(dir/"move.txt");
        int width=0,height=0,x=0,y=0;
        if(!(input>>result->map>>width>>height>>x>>y>>result->settle_ms>>result->search_limit
            >>result->limits.max_waypoints>>result->limits.origin_tolerance>>result->limits.arrival_tolerance
            >>result->resource_sha))throw std::invalid_argument("missing QA movement data");
        std::string extra;
        if(input>>extra)throw std::invalid_argument("unexpected QA movement data");
        if(result->map<=0||x<0||y<0||result->settle_ms<1000||result->settle_ms>60000||
            result->search_limit<1||result->search_limit>200000||!result->limits.valid()||
            result->limits.max_waypoints>128||result->resource_sha.size()!=64||
            result->resource_sha.find_first_not_of("0123456789abcdef")!=std::string::npos)
            throw std::invalid_argument("invalid QA movement limits");
        result->target={float(x),float(y)};
        result->grid=gameplay::movement::Grid::load(width,height,dir/"Obs.txt");
        if(!result->grid->walkable(result->target))throw std::invalid_argument("QA target is blocked");
        return result;
    }
};
}
