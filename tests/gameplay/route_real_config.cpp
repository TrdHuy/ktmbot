// Probe đường qua cổng trên config server thật (ca chạy thật: bot cấp 12 đi 6 -> 38 bị đánh chết ở map 101).
// Nhận thư mục resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG; không có thì thoát 77 (CTest ghi bỏ qua).
// In cấp/loại map 101, quái thường ở map 101, và đường Mover chọn từ 6 tới 38 cho cấp 12: đường ít chặng nhất,
// đường sau khi đã chết ở 101 (Mover tránh map vừa chết), và đường nếu tránh map có quái thường quá cấp + biên.
// Contract GameData chưa có truy vấn quái theo map, nên probe dò mã quái như real_config_probe dò mã map (chỉ trong test).
#include "../../libs/gametypes/src/contract/gamedata.hpp"
#include "../../src/gameplay/movement/map_route.hpp"
#include <cstdlib>
#include <iostream>
#include <map>

namespace c=ktmbot::contracts;
namespace mv=ktmbot::gameplay::movement;

static std::string text(const std::vector<ktmcore::gameplay::MapId>& path){
    std::string out;for(auto m:path)out+=(out.empty()?"":">")+std::to_string(m);return out.empty()?"(không có)":out;
}
int main(int argc,char** argv){
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=argc>1&&*argv[1]?argv[1]:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    std::string error;
    const auto data=ktmbot::gamedata::load_game_data(root,error);
    if(!data){std::cerr<<"FAIL: "<<error<<"\n";return 1;}
    constexpr int from=6,goal=38,level=12,margin=5,danger=101;
    std::map<int,int> strongest;   // map -> cấp quái thường cao nhất
    for(int id=0;id<=100'000;++id)for(const auto& s:data->spawns(id)){
        if(!s.ordinary)continue;
        auto& top=strongest[s.map];top=std::max(top,s.level);
        if(s.map==danger)std::cout<<"map "<<danger<<" quái "<<s.monster<<" "<<s.name<<" cấp="<<s.level<<" vùng="<<s.areas.size()<<"\n";
    }
    if(const auto* m=data->map(danger))
        std::cout<<"map "<<danger<<" MapLevel="<<m->level<<" MapType="<<m->type<<" quái thường cao nhất="<<strongest[danger]<<"\n";
    const auto gates=mv::collision::gates(data.get(),10);
    const std::vector<ktmcore::gameplay::MapId> goals{goal};
    const auto shortest=mv::choose_map_route(gates,from,level,goals,{});
    std::cout<<"đường ít chặng nhất cấp "<<level<<": "<<text(shortest.path)<<"\n";
    const auto after=mv::choose_map_route(gates,from,level,goals,{},{danger});
    std::cout<<"sau khi chết ở "<<danger<<": "<<text(after.path)<<(after.unsafe?" (unsafe)":"");
    std::cout<<" chặng:";for(auto m:after.path)std::cout<<" "<<m<<"("<<strongest[m]<<")";std::cout<<"\n";
    std::set<int> avoid;
    for(const auto& [map,top]:strongest)if(top>level+margin)avoid.insert(map);
    const auto safe=mv::choose_map_route(gates,from,level,goals,{},avoid);
    std::cout<<"ít map có quái thường cấp > "<<level+margin<<" nhất"<<": "<<text(safe.path)<<(safe.unsafe?" (unsafe)":"");
    std::cout<<" chặng:";for(auto m:safe.path)std::cout<<" "<<m<<"("<<strongest[m]<<")";std::cout<<"\n";
    if(after.path.empty()||std::find(after.path.begin(),after.path.end(),danger)!=after.path.end()){
        std::cerr<<"FAIL: không có đường từ "<<from<<" tới "<<goal<<" tránh map "<<danger<<"\n";return 1;
    }
    std::cout<<"route-real-config=PASS\n";return 0;
}
