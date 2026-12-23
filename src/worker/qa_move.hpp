#pragma once
#include "../gameplay/movement/grid.hpp"
#include "../gameplay/movement/portal.hpp"
#include "../../libs/gametypes/src/contract/budget.hpp"
#include "../../libs/gametypes/src/contract/protocol.hpp"
#include "qa_quest.hpp"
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
    std::optional<QaQuestConfig> quest;
    std::optional<ktmcore::gameplay::Portal> portal;
    bool drop_portal_receipt=false;
    static std::shared_ptr<const QaMove> load(const std::filesystem::path& dir,bool drop_turn_in_receipt=false,
                                               bool drop_portal_receipt=false){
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
        if(std::filesystem::exists(dir/"quest.txt")){
            std::ifstream in(dir/"quest.txt");QaQuestConfig q;
            if(!(in>>q.task>>q.npc>>q.experience>>q.next_task>>q.click_gap>>q.deadline>>q.task_sha)||
               (in>>extra)||q.task<=0||q.npc<=0||q.experience<=0||q.next_task<=0||q.next_task==q.task||q.click_gap<500||q.click_gap>10000||
               q.deadline<1000||q.deadline>60000||q.task_sha.size()!=64||
               q.task_sha.find_first_not_of("0123456789abcdef")!=std::string::npos)
                throw std::invalid_argument("invalid QA quest data");
            q.drop_turn_in_receipt=drop_turn_in_receipt;
            result->quest=std::move(q);
        }
        if(std::filesystem::exists(dir/"portal.txt")){
            using ktmcore::gameplay::Portal;
            std::ifstream in(dir/"portal.txt");Portal gate;
            int gx=0,gy=0;
            if(result->quest||!(in>>gate.id>>gate.destination>>gate.exit.x>>gate.exit.y>>gate.radius>>gx>>gy)||
               (in>>extra)||gate.id<0||gate.destination<=0||gate.destination==result->map||
               gate.exit.x<0||gate.exit.y<0||gx<0||gy<0||!std::isfinite(gate.radius)||
               gate.radius<=result->limits.arrival_tolerance)
                throw std::invalid_argument("invalid isolated QA portal data");
            gate.position={float(gx),float(gy)};
            if((gate.position-result->target).length()+result->limits.arrival_tolerance>=gate.radius)
                throw std::invalid_argument("QA arrival tolerance may leave configured gate radius");
            result->portal=std::move(gate);
        }
        if(drop_turn_in_receipt&&!result->quest)throw std::invalid_argument("fault test needs QA quest data");
        if(drop_portal_receipt&&!result->portal)throw std::invalid_argument("portal fault test needs QA portal data");
        result->drop_portal_receipt=drop_portal_receipt;
        return result;
    }
};
}
