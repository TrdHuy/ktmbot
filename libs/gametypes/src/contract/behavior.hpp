#pragma once
// ĐƯỜNG CŨ, chỉ còn cho src/persistence và src/manager kiểm dòng settings cũ (Behavior::known/valid/hint) tới khi
// PR cài đặt Store (contract #78) bỏ nhánh đó; khi ấy xóa file này (config/README.md "Chuyển đổi" bước 8). Gameplay,
// worker và game_io.hpp không include file này nữa: hành vi đọc từ BehaviorConfig.
#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace ktmbot::contracts {
struct Behavior {
    bool food_buy=true;          // restock food at the reviewed tavern
    int food_min=2;              // restock when fewer usable portions remain
    int food_batch=5;            // portions bought per trip
    bool food_silver=false;      // bound silver first, then ordinary silver
    bool food_eat=true;          // keep the food regeneration buff active
    bool potion=true;            // drink reviewed potions in combat
    int potion_hp=0;             // HP percent threshold; 0 keeps the reviewed policy value
    bool revive=true;            // ordinary town revival after death
    int revive_per_hour=6;       // revivals allowed in any rolling hour
    // B4 (Outfitter, AGENTS của economy). Mặc định: bán đồ thừa và mặc đồ tốt hơn bật, cường hóa tắt vì tốn tiền.
    bool sell=true;              // bán trang bị kém hơn đồ đang mặc hoặc không bao giờ mặc được
    bool equip=true;             // mặc trang bị tốt hơn hợp phái, nhánh, giới tính, cấp
    bool enhance=false;          // mua Huyền Tinh và cường hóa trang bị đang mặc
    int enhance_max=4;           // không cường hóa quá cấp này (server còn chặn theo Level của mẫu)
    bool trade_silver=false;     // mua sắm, cường hóa: bạc khóa trước rồi bạc thường; false chỉ bạc khóa

    // Manager validation and the worker share these ranges.
    static bool valid(const std::string& key,const std::string& value){
        if(key=="food_buy"||key=="food_eat"||key=="potion"||key=="revive"||key=="sell"||key=="equip"||key=="enhance")
            return value=="enabled"||value=="disabled";
        if(key=="food_money"||key=="trade_money")return value=="bound"||value=="bound_then_silver";
        static const std::map<std::string,std::pair<int,int>> numeric{
            {"food_min",{0,50}},{"food_batch",{1,50}},{"potion_hp",{1,99}},{"revive_per_hour",{0,60}},
            {"enhance_max",{0,16}}};
        auto it=numeric.find(key);if(it==numeric.end())return false;
        if(value.empty()||value.size()>3||value.find_first_not_of("0123456789")!=std::string::npos)return false;
        const int n=std::stoi(value);return n>=it->second.first&&n<=it->second.second;
    }
    // Vietnamese operator message for a rejected value (manager and dashboard).
    static std::string hint(const std::string& key){
        if(key=="food_buy"||key=="food_eat"||key=="potion"||key=="revive"||key=="sell"||key=="equip"||key=="enhance")
            return key+" chỉ nhận enabled hoặc disabled";
        if(key=="food_money"||key=="trade_money")return key+" chỉ nhận bound hoặc bound_then_silver";
        if(key=="enhance_max")return "enhance_max phải là số nguyên từ 0 đến 16";
        if(key=="food_min")return "food_min phải là số nguyên từ 0 đến 50";
        if(key=="food_batch")return "food_batch phải là số nguyên từ 1 đến 50";
        if(key=="potion_hp")return "potion_hp phải là số nguyên từ 1 đến 99";
        if(key=="revive_per_hour")return "revive_per_hour phải là số nguyên từ 0 đến 60";
        return "Khóa hành vi không tồn tại: "+key;
    }
    static bool known(const std::string& key){
        return key=="food_buy"||key=="food_min"||key=="food_batch"||key=="food_money"||key=="food_eat"||
            key=="potion"||key=="potion_hp"||key=="revive"||key=="revive_per_hour"||key=="sell"||key=="equip"||
            key=="enhance"||key=="enhance_max"||key=="trade_money";
    }
    // Unknown or invalid stored values keep the default; the manager never stores them.
    static Behavior from(const std::map<std::string,std::string>& policy){
        Behavior b;
        auto get=[&](const char* key)->std::optional<std::string>{
            auto it=policy.find(key);if(it==policy.end()||!valid(key,it->second))return {};return it->second;};
        auto on=[&](const char* key,bool& out){if(auto v=get(key))out=*v=="enabled";};
        auto num=[&](const char* key,int& out){if(auto v=get(key))out=std::stoi(*v);};
        on("food_buy",b.food_buy);num("food_min",b.food_min);num("food_batch",b.food_batch);
        if(auto v=get("food_money"))b.food_silver=*v=="bound_then_silver";
        on("food_eat",b.food_eat);on("potion",b.potion);num("potion_hp",b.potion_hp);
        on("revive",b.revive);num("revive_per_hour",b.revive_per_hour);
        on("sell",b.sell);on("equip",b.equip);on("enhance",b.enhance);num("enhance_max",b.enhance_max);
        if(auto v=get("trade_money"))b.trade_silver=*v=="bound_then_silver";
        return b;
    }
};
} // namespace ktmbot::contracts
