// KiemTheMobile#308 trên config server thật: nhiệm vụ săn nào của chính tuyến có bãi gần cổng vào nhất nằm trong vùng quái tự đánh, và bãi mới
// là bãi nào. Nhận thư mục resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG; không có thì thoát 77 (CTest ghi bỏ qua).
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "../danger.hpp"
#include "../terrain.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
namespace c=ktmbot::contracts;
namespace cb=ktmbot::gameplay::combat;
using ktmcore::gameplay::Position;
int main(int argc,char** argv){
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=argc>1&&*argv[1]?argv[1]:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    std::string error;const auto data=ktmbot::gamedata::load_game_data(root,error);
    if(!data){std::cerr<<"FAIL nạp config: "<<error<<"\n";return 1;}
    constexpr float range=520;   // tầm xa nhất của chiêu phái
    int hunts=0,moved=0,unsafe=0,wrong=0;bool ticket=false;
    for(const int id:data->main_line()){
        const auto* q=data->quest(id);
        if(!q||(q->target!=c::QuestTarget::kill_monster&&q->target!=c::QuestTarget::monster_drop))continue;
        for(const auto& s:data->spawns(q->target_id)){
            const auto* info=data->map(s.map);
            if(!s.ordinary||(q->target_map>0&&q->target_map!=s.map)||!info||!cb::Terrain::usable(*info))continue;
            const cb::Terrain grid(*info);std::vector<c::SpawnArea> open;
            for(const auto& a:s.areas)if(grid.walkable({float(a.at.x),float(a.at.y)}))open.push_back(a);
            if(open.empty())continue;
            ++hunts;
            const auto threats=cb::threats_of(*data,s.map);const float clear=cb::safe_margin(threats,open,range);
            const auto far=[&](const c::SpawnArea& a){return std::to_string(int(cb::clearance(threats,Position{float(a.at.x),float(a.at.y)})-cb::corner(a.radius)));};
            std::set<std::string> lines;
            for(const auto& g:data->gates())if(g.to_map==s.map){
                const Position in{float(g.arrive.x),float(g.arrive.y)};
                const auto nearest=[&](bool any){
                    const c::SpawnArea* best=nullptr;float least=0;
                    for(const auto& a:open){
                        const float d=(in-Position{float(a.at.x),float(a.at.y)}).length();
                        if((any||cb::margin(threats,a)>=clear)&&(!best||d<least)){best=&a;least=d;}
                    }
                    return best;
                };
                const auto *was=nearest(true),*now=nearest(false);
                if(!now||cb::margin(threats,*now)<cb::margin(threats,*was)){++wrong;continue;}
                if(was==now)continue;
                if(id==361&&s.map==87)ticket=ticket||(was->at.x==4485&&now->at.x==6034&&now->at.y==5313);
                lines.insert("nhiệm vụ "+std::to_string(id)+" map "+std::to_string(s.map)+" quái "+std::to_string(s.monster)+": bỏ ("+
                    std::to_string(was->at.x)+","+std::to_string(was->at.y)+") cách "+far(*was)+", chọn ("+
                    std::to_string(now->at.x)+","+std::to_string(now->at.y)+") cách "+far(*now));
            }
            for(const auto& l:lines)std::cout<<l<<"\n";
            moved+=!lines.empty();unsafe+=clear<range;
        }
    }
    std::cout<<"nhiệm vụ săn x map: "<<hunts<<", đổi bãi: "<<moved<<", không có bãi an toàn hẳn: "<<unsafe<<"\n";
    if(!hunts||wrong||!ticket){std::cerr<<"combat-avoid-real=FAIL hunts="<<hunts<<" wrong="<<wrong<<" ticket="<<ticket<<"\n";return 1;}
    std::cout<<"combat-avoid-real=PASS\n";return 0;
}
