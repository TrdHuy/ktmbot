// Từ cổng phe ra tới Chủ Thương Hội giữa map trận Tống Kim (KiemTheMobile#466), trên lưới map của config server thật, bằng chính bộ tìm đường của Mover.
// Nhận thư mục resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG; không có thì thoát 77 (CTest ghi bỏ qua).
// Bot không biết trước chỗ cổng thả ra: server bốc ngẫu nhiên trong mã C#, không có trong config. Các chỗ đó chép ở đây chỉ để kiểm đường.
#include "../../libs/gametypes/src/contract/gamedata.hpp"
#include "../../src/gameplay/movement/grid.hpp"
#include "../../src/gameplay/activities/contract/song_jin.hpp"
#include "../../src/gameplay/quest/contract/firm.hpp"
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <set>

namespace c=ktmbot::contracts;
namespace a=ktmbot::gameplay::activities;
using ktmcore::gameplay::Position;
int main(int argc,char** argv){
    const char* env=std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root=argc>1&&*argv[1]?argv[1]:env?env:"";
    if(root.empty()||!std::filesystem::is_directory(root)){std::cout<<"bỏ qua: không có config server thật\n";return 77;}
    std::string error;
    const auto data=ktmbot::gamedata::load_game_data(root,error);
    if(!data){std::cerr<<"FAIL: "<<error<<"\n";return 1;}
    // Battel_SongJin_Manager.cs, UseTeleport.
    const std::map<int,std::vector<c::Point>> outs{
        {a::kSongCamp,{{3380,2392},{3989,2154},{4831,2000},{5449,2376},{5639,2685},{5063,2849},{4443,2996},{3690,2789}}},
        {a::kJinCamp,{{14111,7410},{14715,7139},{14387,6818},{13572,6627},{12855,6836},{12546,7206},{12779,7520},{13503,7677}}}};
    int bad=0,routes=0;
    const auto fail=[&](const std::string& why){++bad;std::cerr<<"FAIL: "<<why<<"\n";};
    std::set<int> npcs,items;
    for(int id:data->quests_of_kind(int(c::QuestKind::firm))){
        const auto* q=data->quest(id);if(!q)continue;
        if(ktmbot::gameplay::quest::firm_battle_delivery(*q))npcs.insert(q->finish_npc);
        for(const auto& d:data->song_jin())for(const auto& t:q->target_items)if(a::song_jin_drops(d,data->droppers(t.item)))items.insert(t.item);
    }
    std::cout<<"NPC giao trong trận:";for(int n:npcs)std::cout<<" "<<n;
    std::cout<<"; món rơi trong trận:";for(int i:items)std::cout<<" "<<i;std::cout<<"\n";
    if(npcs.empty())std::cout<<"config này chưa có nhiệm vụ giao trong trận\n";
    std::set<int> maps;
    for(const auto& d:data->song_jin()){
        if(!maps.insert(d.map).second)continue;
        const auto* m=data->map(d.map);if(!m){fail("không có map "+std::to_string(d.map));continue;}
        const ktmbot::gameplay::movement::Grid grid(m->width,m->height,m->walkable);
        for(int npc:npcs){
            std::vector<c::Point> spots;for(const auto& s:data->npcs(npc))if(s.map==d.map)spots.push_back(s.at);
            if(spots.empty()){fail("map "+std::to_string(d.map)+" không có NPC "+std::to_string(npc));continue;}
            for(const auto& [camp,all]:outs)for(const auto& from:all){
                const Position p{float(from.x),float(from.y)},to{float(spots[0].x),float(spots[0].y)};
                const auto where="map "+std::to_string(d.map)+" phe "+std::to_string(camp)+" từ "+std::to_string(from.x)+","+std::to_string(from.y);
                if(!grid.walkable(p)||!grid.walkable(to)){fail(where+": điểm đầu hoặc NPC nằm trên ô bị chặn");continue;}
                const auto path=grid.journey(p,to,100000).path.value_or(std::vector<Position>{});   // khóa search_limit mặc định
                if(path.size()<2){fail(where+": không có đường");continue;}
                double length=0;for(std::size_t i=1;i<path.size();++i){length+=(path[i]-path[i-1]).length();if(!grid.clear(path[i-1],path[i]))fail(where+": đường cắt ô bị chặn");}
                ++routes;std::cout<<where<<": dài "<<int(length)<<" px\n";
            }
        }
    }
    std::cout<<"battle-npc-real-config="<<(bad?"FAIL":"PASS")<<" map="<<maps.size()<<" đường="<<routes<<"\n";return bad?1:0;
}
