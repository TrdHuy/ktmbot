#pragma once
// Game activities the operator can switch on and rank per bot. Survival (food,
// potion, revive) is a reflex of the bot, never an activity, so it has no rank.
#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ktmbot::contracts {
struct Activity {
    std::string_view id;
    bool implemented;            // the worker can play it; others only hold a rank
};
// Default rank, highest first. The dashboard keeps the same list (a test compares them).
inline constexpr std::array activities{
    Activity{"main_quest",true},Activity{"army",false},Activity{"pirate",false},Activity{"firm",false},
    Activity{"bai_hu_tang",false},Activity{"military_camp",false},Activity{"xoyo",false},Activity{"song_jin",false},
    Activity{"you_long",false},Activity{"mi_jing",false},Activity{"emperor_tomb",false}};

// "a,b,c": known activities, each at most once.
inline bool parse_activity_order(const std::string& value,std::vector<std::string>& out){
    out.clear();std::string id;
    for(const char c:value+','){
        if(c!=','){id.push_back(c);continue;}
        if(std::none_of(activities.begin(),activities.end(),[&](const auto& a){return a.id==id;})||
           std::find(out.begin(),out.end(),id)!=out.end()){out.clear();return false;}
        out.push_back(std::move(id));id.clear();
    }
    return true;
}
// Effective rank: the operator's order first, activities it does not mention after it.
inline std::vector<std::string> activity_order(const std::map<std::string,std::string>& policy){
    std::vector<std::string> out;
    if(auto it=policy.find("activity_order");it!=policy.end())(void)parse_activity_order(it->second,out);
    for(const auto& a:activities)if(std::find(out.begin(),out.end(),a.id)==out.end())out.emplace_back(a.id);
    return out;
}
// The key of an activity is its switch; an absent value means off.
inline std::vector<std::string> enabled_activities(const std::map<std::string,std::string>& policy){
    std::vector<std::string> out;
    for(auto& id:activity_order(policy)){
        auto it=policy.find(id);
        const auto known=std::find_if(activities.begin(),activities.end(),[&](const auto& a){return a.id==id;});
        if(known->implemented&&it!=policy.end()&&it->second=="enabled")out.push_back(std::move(id));
    }
    return out;
}
} // namespace ktmbot::contracts
