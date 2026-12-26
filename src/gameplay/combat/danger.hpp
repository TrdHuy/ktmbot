#pragma once
// Tránh quái tự đánh khi chọn bãi (KiemTheMobile#308, AGENTS.md mục "Tránh quái tự đánh"). Chỉ tính toán: không đi, không log.
#include "../../../libs/gametypes/src/contract/game_data.hpp"
#include <ktmcore/gameplay/route.hpp>
#include <algorithm>
#include <limits>
#include <vector>

namespace ktmbot::gameplay::combat {
// Tầm tự tìm người của tinh anh, thủ lĩnh, boss, hải tặc, quái chữ đỏ (Monster_AI.cs:221-231). Server gán cứng cho mọi quái, bỏ qua
// SeekRange trong Monsters.xml (MonsterManager.cs:251), nên không đọc được từ GameData. Luật của server, không phải ngưỡng của bot.
inline constexpr float monster_seek=600;

// Một con tự đánh: ở đâu, có thể lệch bao xa. actor khác 0: đang thấy, 0: vùng xuất hiện trong config.
struct Threat { ktmcore::gameplay::Position at;float spread=0;int monster=0;std::int64_t actor=0; };

// Server đặt quái trong hình vuông nửa cạnh radius (KTGlobal_Conversion.cs:297-316): xa nhất là góc.
inline float corner(int radius){return float(radius)*1.41421356f;}

// Mọi vùng quái không phải loại thường của map. Loại 1-7 đều tự tìm người; loại 8-10 (đứng yên, NPC) không đặt trong Monsters.xml.
inline std::vector<Threat> threats_of(const contracts::GameData& data,int map){
    std::vector<Threat> out;
    for(const auto& s:data.map_spawns(map))if(!s.ordinary)for(const auto& a:s.areas)
        out.push_back({{float(a.at.x),float(a.at.y)},corner(a.radius),s.monster,0});
    return out;
}
// Con gần p nhất, đã trừ độ lệch; nullptr khi không có con nào.
inline const Threat* closest(const std::vector<Threat>& all,ktmcore::gameplay::Position p){
    const Threat* best=nullptr;float least=0;
    for(const auto& t:all)if(const float d=(p-t.at).length()-t.spread;!best||d<least){best=&t;least=d;}
    return best;
}
inline float clearance(const std::vector<Threat>& all,ktmcore::gameplay::Position p){
    const auto* t=closest(all,p);return t?(p-t->at).length()-t->spread:std::numeric_limits<float>::max();
}
inline float clearance(const std::vector<Threat>& all,const contracts::SpawnArea& a){
    return clearance(all,ktmcore::gameplay::Position{float(a.at.x),float(a.at.y)})-corner(a.radius);
}
// Mức cách xa tối thiểu của bãi được chọn. Bot có thể đứng cách quái tới range, nên bãi an toàn khi cả bãi cách mọi con tự đánh ít nhất
// tầm tự tìm cộng range. Không bãi nào đạt thì lấy mức của bãi xa nhất: luôn còn ít nhất một bãi.
inline float safe_distance(const std::vector<Threat>& all,const std::vector<contracts::SpawnArea>& areas,float range){
    float best=std::numeric_limits<float>::lowest();
    for(const auto& a:areas)best=std::max(best,clearance(all,a));
    return std::min(best,monster_seek+range);
}
} // namespace ktmbot::gameplay::combat
