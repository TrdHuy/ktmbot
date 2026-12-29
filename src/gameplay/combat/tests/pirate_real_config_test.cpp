// KiemTheMobile#363 trên config server thật: đứng cách mỗi con hải tặc 1000, Hunter phải đi tới bãi của nó chứ không đứng im
// ("hunt requires current-map monster/skill metadata"). Không có config thì thoát 77 (CTest ghi bỏ qua).
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "../contract/combat.hpp"
#include "behavior_fixture.hpp"
#include "harness.hpp"
#include <cstdlib>
#include <filesystem>
using namespace t;
namespace g=ktmbot::gameplay;
int main(int argc,char** argv){try{
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=argc>1&&*argv[1]?argv[1]:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    std::string error;const auto data=ktmbot::gamedata::load_game_data(root,error);
    check(bool(data),"nạp config: "+error);
    int hunts=0;std::string stuck;
    for(const int id:data->quests_of_kind(int(c::QuestKind::pirate))){
        const auto* q=data->quest(id);
        if(!q||q->target!=c::QuestTarget::kill_monster)continue;
        ++hunts;
        MockMover m;World w;auto h=g::combat::make_hunter(data,{m});
        h->set_behavior_config(fixture::behavior(R"({"decision_ms":500,"reply_ms":3000})"));
        for(const auto& s:data->spawns(q->target_id))if(s.map==q->target_map&&!s.areas.empty())
            w.bind(s.map,s.areas.front().at.x+1000,s.areas.front().at.y,{},q->min_level);
        const bool taken=h->hunt({q->target_map,q->target_id,1,0,0,"pirate "+std::to_string(id),true});
        for(int i=0;i<10&&m.goals.empty();++i)w.tick(*h);
        if(!taken||m.goals.empty())stuck+=" "+std::to_string(id)+" (hải tặc "+std::to_string(q->target_id)+", "+h->status().reason+")";
    }
    check(hunts>0,"có nhiệm vụ Hải Tặc");
    check(stuck.empty(),"Hunter đứng im ở nhiệm vụ:"+stuck);
    std::cout<<"combat-pirate-real=PASS hunts="<<hunts<<"\n";return 0;
}catch(const std::exception& e){std::cerr<<"combat-pirate-real=FAIL "<<e.what()<<"\n";return 1;}}
