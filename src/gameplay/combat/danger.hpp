#pragma once
// Tránh quái tự đánh khi chọn bãi (KiemTheMobile#308, AGENTS.md mục "Tránh quái tự đánh"). Chỉ tính toán: không đi, không log.
#include "../../../libs/gametypes/src/contract/game_data.hpp"
#include <ktmcore/gameplay/route.hpp>
#include <algorithm>
#include <limits>
#include <vector>

namespace ktmbot::gameplay::combat {
// Tầm đuổi (SeekRange) của một con ở map này. Mã không có trong danh mục: tầm xa nhất trong các quái của map (AGENTS.md "Tầm đuổi").
inline float longest_seek(const contracts::GameData& data,int map){
    int most=0;for(const auto& s:data.map_spawns(map))most=std::max(most,data.seek_range(s.monster).value_or(0));return float(most);
}
inline float seek_of(const contracts::GameData& data,int map,int monster){
    const auto own=data.seek_range(monster);return own?float(*own):longest_seek(data,map);
}

// Một con tự đánh: ở đâu, có thể lệch bao xa. actor khác 0: đang thấy, 0: vùng xuất hiện trong config.
struct Threat { ktmcore::gameplay::Position at;float spread=0;int monster=0;std::int64_t actor=0;float seek=0; };

// Server đặt quái trong hình vuông nửa cạnh radius (KTGlobal_Conversion.cs:297-316): xa nhất là góc.
inline float corner(int radius){return float(radius)*1.41421356f;}

// Mọi vùng quái không phải loại thường của map. Loại 1-7 đều tự tìm người; loại 8-10 (đứng yên, NPC) không đặt trong Monsters.xml.
inline std::vector<Threat> threats_of(const contracts::GameData& data,int map){
    std::vector<Threat> out;
    for(const auto& s:data.map_spawns(map))if(!s.ordinary)if(const float seek=seek_of(data,map,s.monster);seek>0)for(const auto& a:s.areas)
        out.push_back({{float(a.at.x),float(a.at.y)},corner(a.radius),s.monster,0,seek});
    return out;
}
// Con mà p gần mép tầm của nó nhất, đã trừ độ lệch; nullptr khi không có con nào.
inline const Threat* closest(const std::vector<Threat>& all,ktmcore::gameplay::Position p){
    const Threat* best=nullptr;float least=0;
    for(const auto& t:all)if(const float d=(p-t.at).length()-t.spread-t.seek;!best||d<least){best=&t;least=d;}
    return best;
}
inline float clearance(const std::vector<Threat>& all,ktmcore::gameplay::Position p){
    const auto* t=closest(all,p);return t?(p-t->at).length()-t->spread:std::numeric_limits<float>::max();
}
// Phần dư: p cách mép tầm đuổi của mọi con ít nhất bao xa. Âm là đang trong tầm một con.
inline float margin(const std::vector<Threat>& all,ktmcore::gameplay::Position p){
    const auto* t=closest(all,p);return t?(p-t->at).length()-t->spread-t->seek:std::numeric_limits<float>::max();
}
inline float margin(const std::vector<Threat>& all,const contracts::SpawnArea& a){
    return margin(all,ktmcore::gameplay::Position{float(a.at.x),float(a.at.y)})-corner(a.radius);
}
// Phần dư tối thiểu của bãi được chọn. Bot có thể đứng cách quái tới range, nên bãi an toàn khi phần dư của cả bãi với mọi con ít nhất
// bằng range. Không bãi nào đạt thì lấy phần dư của bãi dư nhiều nhất: luôn còn ít nhất một bãi.
inline float safe_margin(const std::vector<Threat>& all,const std::vector<contracts::SpawnArea>& areas,float range){
    float best=std::numeric_limits<float>::lowest();
    for(const auto& a:areas)best=std::max(best,margin(all,a));
    return std::min(best,range);
}
} // namespace ktmbot::gameplay::combat
