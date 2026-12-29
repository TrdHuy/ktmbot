// Bot không bao giờ tự ra khinh công, khống chế (KiemTheMobile#336), kể cả khi người quản lý ưu tiên, ghim ô hay đổi thứ tự ra chiêu, và
// khi mọi chiêu tấn công bị tắt. Luật chọn chiêu và thanh mặc định ở player_skills_criteria_test.cpp.
#include "skill_sim.hpp"
using namespace sim;
namespace {
constexpr int dash=64,trap=71;
std::shared_ptr<Data> field_with_player_skills(){
    auto d=field();
    auto run=def(dash,1,30,false,false);run.damage=false;run.target_enemy=false;
    auto snare=def(trap,5,40,false,false);snare.damage=false;
    d->skill_list[dash]=run;d->skill_list[trap]=snare;
    d->faction_list[0].routes[0].skills={old_skill,dash,trap,aura,support,strong};
    return d;
}
void never_cast(const std::string& config){
    Sim f(config,std::string("-1|-1|-1|-1|-1|-1|-1|-1|-1|-1"),field_with_player_skills());
    f.levels[dash]=10;f.levels[trap]=5;f.table();f.attacks(10);
    CHECK(f.hits()>=10,config+": vẫn đánh");
    CHECK(f.count(45009,dash)==0&&f.count(45009,trap)==0&&f.count(45003,dash)==0&&f.count(45003,trap)==0,config+": bot tự ra chiêu");
}
}
int main(){try{
    for(const char* order:{"measured","strongest","route_order","basic_only"})
        never_cast(std::string("{\"hunt_skill_order\":\"")+order+"\",\"skill_priority\":[\"64\",\"71\"],\"hunt_self_buffs\":\"all\"}");
    never_cast("{\"skill_bar\":[\"1:64\",\"2:71\"]}");
    never_cast("{\"skill_off\":[\"21\",\"24\"],\"skill_priority\":[\"71\",\"64\"]}");
    std::cout<<"gameplay-combat-player-skills-sim=PASS checks="<<checks<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"gameplay-combat-player-skills-sim=FAIL "<<e.what()<<"\n";return 1;}}
