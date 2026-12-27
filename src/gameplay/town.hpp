#pragma once
// Chỗ đứng chờ ở thành khi bot hết việc vì mọi con quái còn lại đều quá sức (KiemTheMobile#298, AGENTS.md mục "Quái quá sức").
#include "../../libs/gametypes/src/contract/ports.hpp"
#include <vector>

namespace ktmbot::gameplay::brain_detail {
// Chỗ đứng NPC ở map có MapType thuộc sit_map_types, gần nhất trước. Map gần nhất theo đúng luật đường đi của Mover (route_*); rỗng khi
// không có map nào tới được.
[[nodiscard]] std::vector<MoveGoal> town_spots(const contracts::GameData& data,const contracts::BehaviorConfig& config,int map,
                                               contracts::Point here,int level);
} // namespace ktmbot::gameplay::brain_detail
