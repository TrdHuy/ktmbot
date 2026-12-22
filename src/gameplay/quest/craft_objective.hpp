#pragma once
#include "mainline.hpp"
#include <ktmcore/session/play_actions.hpp>
#include <sstream>

namespace ktmbot::gameplay::quest {
// One reviewed LifeSkill.xml recipe for a Crafting (10) quest item. Only
// recipes with a single certain product and a single material are generated.
// The server needs no NPC or place: skill level, points, material and one slot.
struct CraftRule {
    int item=0,recipe=0,profession=0,gene=-1,skill_level=0,cost=0,material=0,material_count=0,make_ms=0;
    std::string source_sha;
    bool valid()const{return item>0&&recipe>0&&profession>0&&(gene==0||gene==1)&&skill_level>0&&cost>=0&&
        material>0&&material!=item&&material_count>0&&make_ms>0&&make_ms<=60000&&
        source_sha.size()==64&&source_sha.find_first_not_of("0123456789abcdef")==std::string::npos;}
};
inline std::optional<std::map<int,CraftRule>> parse_craft_rules(std::string_view text){
    std::map<int,CraftRule> out;std::istringstream lines{std::string(text)};std::string line,extra;
    while(std::getline(lines,line)){
        std::istringstream row(line);CraftRule r;
        if(!(row>>r.item>>r.recipe>>r.profession>>r.gene>>r.skill_level>>r.cost>>r.material>>r.material_count
              >>r.make_ms>>r.source_sha)||(row>>extra)||!r.valid()||out.size()>=1024||!out.emplace(r.item,r).second)return {};
    }
    if(out.empty())return {};
    return out;
}
struct CraftObjective {
    int task=0,map=0;
    std::int64_t task_db=0,material_before=0,item_before=0;
    CraftRule rule;
    // Core sends 50058 with the recipe and remembers the profession for 50059.
    [[nodiscard]] ktmcore::session::PlayAction action()const{
        ktmcore::session::PlayAction a{};
        a.kind=ktmcore::session::PlayAction::Kind::craft;a.id=rule.recipe;a.profession=rule.profession;
        return a;
    }
};
struct CraftPlan {std::optional<CraftObjective> objective;std::string reason;};
inline std::int64_t life_skill_level(const ktmcore::session::World& world,int profession){
    const auto* jobs=wire::get<wire::Object>(world.character.role.fields,56);
    const auto* job=jobs?wire::get<wire::Object>(*jobs,profession):nullptr;
    return job?wire::number(*job,2):0;
}
inline CraftPlan plan_craft(const Task& t,const Active& a,const CraftRule& rule,const ktmcore::session::World& world){
    const auto deny=[](const char* why){return CraftPlan{{},why};};
    const auto item=required_item(t);const auto& role=world.character.role;
    if(t.target_type!=10||!item||a.task_id!=t.id||a.db_id<=0||a.progress<0||ready(t,a))return deny("no unfinished craft objective");
    if(!rule.valid()||rule.item!=*item)return deny("no reviewed recipe for the quest item");
    if(role.number(16)<=0||role.number(12)<=0)return deny("role not alive on a map");
    if(!item_totals(world))return deny("bag not verified");
    if(life_skill_level(world,rule.profession)<rule.skill_level)return deny("life skill level not observed or too low");
    // LifeSkill.xml Gene 1 spends gather points (RoleData 22), 0 make points (23).
    if(role.number(rule.gene==1?22:23)<rule.cost)return deny("not enough gather/make points");
    const auto material=unequipped_count(world,rule.material),before=unequipped_count(world,*item);
    if(before<0||material<rule.material_count)return deny("craft material missing");
    if(role.number(25)<=0||world.goods.storage.rows(0).size()+1>std::uint64_t(role.number(25)))return deny("no free bag slot to craft");
    return {CraftObjective{t.id,int(role.number(12)),a.db_id,material,before,rule},{}};
}
// 50058 = accepted; 50059 "-1" = refused before the material was taken, anything
// else = finished. A refusal is only a clean rejection when the bag is unchanged.
class CraftReceipt {
    bool began_=false,finished_=false,refused_=false;
public:
    void observe(int command,std::string_view payload){
        if(command==50058)began_=true;
        if(command==50059){if(payload.substr(0,payload.find(':'))=="-1")refused_=true;else finished_=true;}
    }
    [[nodiscard]] bool finished()const{return began_&&finished_&&!refused_;}
    [[nodiscard]] bool rejected(const CraftObjective& o,const ktmcore::session::World& world)const{
        return refused_&&!began_&&!finished_&&unequipped_count(world,o.rule.material)==o.material_before&&
            unequipped_count(world,o.rule.item)==o.item_before;
    }
    // Contradictory, or refused after the server already touched the bag.
    [[nodiscard]] bool ambiguous(const CraftObjective& o,const ktmcore::session::World& world)const{
        return refused_&&!rejected(o,world);
    }
};
// Server recounts the bag when the product arrives, so progress equals the
// number of unequipped copies. The product is kept at turn-in.
inline bool crafted(const CraftObjective& o,const Active* current,const ktmcore::session::World& world){
    if(!current||current->task_id!=o.task||current->db_id!=o.task_db||!item_totals(world))return false;
    const auto count=unequipped_count(world,o.rule.item);
    return count==o.item_before+1&&current->progress==count&&
        unequipped_count(world,o.rule.material)==o.material_before-o.rule.material_count;
}
}
