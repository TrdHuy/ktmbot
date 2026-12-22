#pragma once
#include "catalog.hpp"
#include <algorithm>
#include <span>
#include <sstream>

namespace ktmbot::gameplay::quest {
// SystemTasks TargetMapCode/SourceMapCode/DestMapCode: a positive value is one
// map, a negative value is a <MapGroup> of KT_AutoPath/AutoPath.xml (-1 starter
// villages, -4 and -6 the two rings of fields around them), and 0 names no map.
// GameServer does not restrict kills or drops by this field, so it only guides
// where to look; an unknown group admits nothing instead of every map.
class MapGroups {
    std::map<int,std::set<int>> groups_;
public:
    // One group per line: "<negative id> <map> <map> ...".
    static std::optional<MapGroups> parse(std::string_view text){
        MapGroups out;std::istringstream lines{std::string(text)};std::string line;
        while(std::getline(lines,line)){
            std::istringstream row(line);int group=0,map=0;
            if(!(row>>group)||group>=0||out.groups_.contains(group)||out.groups_.size()>=64)return {};
            auto& maps=out.groups_[group];
            while(row>>map)if(map<=0||!maps.insert(map).second||maps.size()>256)return {};
            if(!row.eof()||maps.empty())return {};
        }
        if(out.groups_.empty())return {};
        return out;
    }
    [[nodiscard]] bool admits(int code,int map)const{
        if(map<=0)return false;
        if(code>=0)return code==0||code==map;
        const auto it=groups_.find(code);
        return it!=groups_.end()&&it->second.contains(map);
    }
};
// A reviewed (map, monster) hunt the bot could fight in.
struct HuntPlace {int map=0,monster=0,min_level=0;};
// Every map where this quest can be hunted at this level, for a kill (1) or
// drop (2) objective. The caller decides which one is reachable.
[[nodiscard]] inline std::vector<int> hunt_maps(const Task& task,const MapGroups& groups,
                                                std::span<const HuntPlace> places,int level){
    std::vector<int> out;
    if((task.target_type!=1&&task.target_type!=2)||task.target_npc<=0||task.target_num<=0)return out;
    for(const auto& p:places)
        if(p.monster==task.target_npc&&level>=p.min_level&&groups.admits(task.target_map,p.map)&&
           std::find(out.begin(),out.end(),p.map)==out.end())out.push_back(p.map);
    return out;
}
}
