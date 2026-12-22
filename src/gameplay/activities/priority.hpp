#pragma once
// Chooses the one activity a bot works on now. Pure: the parent supplies what
// is ready and whether the running activity is between two confirmed actions.
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace ktmbot::gameplay::activities {
// ranked: enabled activities, highest rank first. ready: may start or continue
// now (server conditions and schedule), so a closed event simply drops out.
inline std::string choose_activity(const std::vector<std::string>& ranked,const std::string& current,bool safe_to_switch,
                                   const std::function<bool(const std::string&)>& ready){
    if(!current.empty()&&!safe_to_switch)return current;
    auto it=std::find_if(ranked.begin(),ranked.end(),ready);
    return it==ranked.end()?std::string{}:*it;
}
} // namespace ktmbot::gameplay::activities
