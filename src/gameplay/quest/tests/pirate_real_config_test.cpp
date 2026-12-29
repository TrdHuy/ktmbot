// KiemTheMobile#363 trên config server thật: mọi nhiệm vụ Hải Tặc bot nhận được đều phải có bãi đi tới được từ cổng vào map, vì server luôn
// đặt hải tặc ở ô đi được. In ra con nào có tâm vùng trong Monsters.xml nằm ở ô bị chặn. Nhận thư mục resources/Config qua tham số hoặc
// KTMBOT_SERVER_CONFIG; không có thì thoát 77 (CTest ghi bỏ qua).
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "../contract/quest.hpp"
#include "../daily_quest.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <vector>
namespace c=ktmbot::contracts;
namespace q=ktmbot::gameplay::quest;
// Ô tới được từ các cổng vào map.
static std::vector<char> reachable(const c::GameData& data,const c::MapInfo& m){
    std::vector<char> seen(m.walkable.size(),0);std::vector<std::pair<int,int>> open;
    const auto enter=[&](int x,int y){
        if(x<0||y<0||!q::walkable(&m,{float(x*20+10),float(y*20+10)}))return;
        auto& s=seen[std::size_t(x)*std::size_t(m.rows)+std::size_t(y)];if(!s){s=1;open.push_back({x,y});}
    };
    for(const auto& g:data.gates())if(g.to_map==m.id&&g.from_map!=m.id)enter(g.arrive.x/20,g.arrive.y/20);
    for(std::size_t i=0;i<open.size();++i){const auto [x,y]=open[i];enter(x-1,y);enter(x+1,y);enter(x,y-1);enter(x,y+1);}
    return seen;
}
int main(int argc,char** argv){
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=argc>1&&*argv[1]?argv[1]:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    std::string error;const auto data=ktmbot::gamedata::load_game_data(root,error);
    if(!data){std::cerr<<"FAIL nạp config: "<<error<<"\n";return 1;}
    std::map<int,std::string> codes;   // map -> thư mục trong MapConfig
    const auto read=[](const std::filesystem::path& p){std::ifstream in(p,std::ios::binary);std::ostringstream o;o<<in.rdbuf();return o.str();};
    {   const auto text=read(root/"Config/KT_Map/MapConfig.xml");const std::regex row(R"re(<Map ID="(\d+)" MapCode="([^"]+)")re");
        for(std::sregex_iterator i(text.begin(),text.end(),row),end;i!=end;++i)codes[std::stoi((*i)[1])]=(*i)[2];
    }
    int quests=0,bad=0,moved=0,places=0,islands=0;
    for(const int id:data->quests_of_kind(int(c::QuestKind::pirate))){
        const auto* quest=data->quest(id);
        if(!quest||!q::pirate_supported(quest->target))continue;
        ++quests;
        const auto* m=data->map(quest->target_map);
        std::vector<c::SpawnArea> areas;for(const auto& s:data->spawns(quest->target_id))if(s.map==quest->target_map)areas=s.areas;
        const auto seen=m?reachable(*data,*m):std::vector<char>{};
        const auto reach=[&](const c::SpawnArea& a){
            return q::walkable(m,{float(a.at.x),float(a.at.y)})&&seen[std::size_t(a.at.x/20)*std::size_t(m->rows)+std::size_t(a.at.y/20)];};
        // Bãi hay gặp nhất là nơi đội tập hợp: phải đi bộ tới được.
        if(!m||!m->allow_attack||areas.empty()||!reach(areas.front())){
            ++bad;std::cerr<<"FAIL nhiệm vụ "<<id<<" hải tặc "<<quest->target_id<<" map "<<quest->target_map<<" không có bãi tới được\n";continue;}
        for(const auto& a:areas){++places;islands+=!reach(a);}
        const auto text=read(root/"MapConfig"/codes[m->id]/"Monsters.xml");
        const std::regex row("Code=\""+std::to_string(quest->target_id)+R"re("\s+X="(\d+)"\s+Y="(\d+)"\s+Radius="(\d+)")re");std::smatch raw;
        if(!std::regex_search(text,raw,row)||q::walkable(m,{float(std::stoi(raw[1])),float(std::stoi(raw[2]))}))continue;
        ++moved;std::cout<<"nhiệm vụ "<<id<<" cấp "<<quest->min_level<<"-"<<quest->max_level<<" hải tặc "<<quest->target_id<<" map "<<m->id
                         <<": tâm ("<<raw[1]<<", "<<raw[2]<<") bị chặn, hiện ra ở";
        for(const auto& a:areas)std::cout<<" ("<<a.at.x<<", "<<a.at.y<<") bán kính "<<a.radius<<(reach(a)?"":" [không có đường tới]");
        std::cout<<"\n";
    }
    std::cout<<"nhiệm vụ Hải Tặc: "<<quests<<", tâm vùng bị chặn: "<<moved<<", chỗ hiện ra: "<<places<<", chỗ không có đường tới: "<<islands<<"\n";
    if(!quests||bad){std::cerr<<"quest-pirate-real=FAIL bad="<<bad<<"\n";return 1;}
    std::cout<<"quest-pirate-real=PASS\n";return 0;
}
