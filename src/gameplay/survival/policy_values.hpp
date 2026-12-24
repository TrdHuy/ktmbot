#pragma once
// Đọc chính sách giới hạn lối chơi từ PolicyValues. Cùng khóa, cùng khoảng hợp lệ với policy.txt của
// đường cũ (QuestResources::load): decision_ms move_wait_ms reply_ms search_limit max_waypoints
// origin_tolerance arrival_tolerance [max_completed]. Mỗi module giữ bản riêng (không include anh em).
#include "../../../libs/gametypes/src/contract/ports.hpp"
#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace ktmbot::gameplay::survival::policy {
struct Bounded {
    std::uint64_t decision_ms=0,move_wait_ms=0,reply_ms=0;
    int search_limit=0;
    std::size_t max_waypoints=0;
    float origin_tolerance=0,arrival_tolerance=0;
    unsigned max_completed=0;
};
inline std::optional<std::uint64_t> unsigned_value(const PolicyValues& p,const char* key){
    auto it=p.find(key);if(it==p.end()||it->second.empty())return {};
    std::uint64_t v=0;const auto& s=it->second;
    auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),v);
    if(ec!=std::errc{}||end!=s.data()+s.size())return {};
    return v;
}
inline std::optional<float> float_value(const PolicyValues& p,const char* key){
    auto it=p.find(key);if(it==p.end()||it->second.empty())return {};
    try{std::size_t used=0;const float v=std::stof(it->second,&used);if(used!=it->second.size()||!std::isfinite(v))return {};return v;}
    catch(const std::exception&){return {};}
}
inline std::optional<Bounded> bounded_quest_policy(const PolicyValues& p,std::string& error){
    Bounded b;
    const auto decision=unsigned_value(p,"decision_ms"),wait=unsigned_value(p,"move_wait_ms"),reply=unsigned_value(p,"reply_ms"),
        search=unsigned_value(p,"search_limit"),waypoints=unsigned_value(p,"max_waypoints");
    const auto origin=float_value(p,"origin_tolerance"),arrival=float_value(p,"arrival_tolerance");
    std::optional<std::uint64_t> completed=std::uint64_t(0);
    if(p.contains("max_completed"))completed=unsigned_value(p,"max_completed");
    if(!decision||!wait||!reply||!search||!waypoints||!origin||!arrival||!completed){error="invalid bounded quest policy";return {};}
    b.decision_ms=*decision;b.move_wait_ms=*wait;b.reply_ms=*reply;b.search_limit=int(std::min<std::uint64_t>(*search,INT32_MAX));
    b.max_waypoints=*waypoints;b.origin_tolerance=*origin;b.arrival_tolerance=*arrival;b.max_completed=unsigned(std::min<std::uint64_t>(*completed,UINT32_MAX));
    const bool limits=b.max_waypoints>=2&&b.origin_tolerance>0&&b.arrival_tolerance>0;
    if(b.decision_ms<500||b.decision_ms>60000||b.move_wait_ms<1000||b.move_wait_ms>120000||b.reply_ms<1000||b.reply_ms>60000||
       b.search_limit<=0||b.search_limit>200000||!limits||b.max_waypoints>128||b.max_completed>1000){
        error="invalid bounded quest policy";return {};
    }
    return b;
}
// Khóa tùy chọn có mặc định (B4): thiếu thì fallback; có mà sai hoặc ngoài [lo, hi] thì ghi error và trả nullopt.
inline std::optional<std::uint64_t> optional_value(const PolicyValues& p,const char* key,std::uint64_t fallback,
                                                   std::uint64_t lo,std::uint64_t hi,std::string& error){
    if(!p.contains(key))return fallback;
    auto v=unsigned_value(p,key);
    if(!v||*v<lo||*v>hi){error=std::string("invalid policy value ")+key;return {};}
    return v;
}
inline const std::string* text(const PolicyValues& p,const char* key){
    auto it=p.find(key);return it==p.end()?nullptr:&it->second;
}
} // namespace ktmbot::gameplay::survival::policy
