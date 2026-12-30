// KiemTheMobile#387 trên config server thật: ở mọi ải giết quái của độ dễ, Hunter đứng ở cửa vào phải nhận từng loại quái và đi tới đúng chỗ của
// nó. Không có config thì thoát 77 (CTest ghi bỏ qua).
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <cstdlib>
#include <filesystem>
#include <set>
using namespace t;
namespace g=ktmbot::gameplay;
int main(int argc,char** argv){try{
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=argc>1&&*argv[1]?argv[1]:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    std::string error;const auto data=ktmbot::gamedata::load_game_data(root,error);
    check(bool(data),"nạp config: "+error);
    const auto xoyo=data->xoyo();check(bool(xoyo),"đọc được XoYo.xml");
    int stages=0,hunts=0;std::string stuck;
    for(const auto& stage:xoyo->maps){
        if(stage.difficulty!=1||!stage.kill_only)continue;
        ++stages;std::set<int> kinds;for(const auto& f:stage.foes)kinds.insert(f.monster);
        for(const int monster:kinds){
            ++hunts;
            MockMover m;World w;auto h=g::combat::make_hunter(data,{m});
            h->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000})"));
            w.bind(stage.map,stage.enter.x,stage.enter.y,{},50);w.tick(*h);
            g::HuntGoal goal{stage.map,monster,0,0,0,"xoyo",true};
            for(const auto& f:stage.foes)if(f.monster==monster)goal.areas.push_back({f.at,0,1});
            const bool taken=h->hunt(goal);
            for(int i=0;i<10&&m.goals.empty();++i)w.tick(*h);
            if(!taken||(m.goals.empty()?h->status().reason!="waiting for visible quest monsters":m.goals.front().map!=stage.map))
                stuck+=" "+std::to_string(monster)+" ở map "+std::to_string(stage.map)+" ("+h->status().reason+")";
        }
    }
    check(stages>0,"có ải độ dễ");
    check(stuck.empty(),"Hunter không đánh được:"+stuck);
    std::cout<<"combat-ground-real=PASS stages="<<stages<<" hunts="<<hunts<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-ground-real=FAIL "<<e.what()<<"\n";return 1;}}
