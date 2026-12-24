#pragma once
// Chọn đường qua cổng và NPC dịch chuyển (contract đi đường an toàn). plan_route của contract dựng cổng từ GameData;
// Mover gọi bản này với chính danh sách cổng nó dùng để đi (cùng sai số tới nơi) và các cạnh NPC vừa hỏng.
#include "contract/movement.hpp"
#include "map_route.hpp"
#include <set>
#include <span>
#include <tuple>
#include <vector>

namespace ktmbot::gameplay::movement {

// Cạnh NPC bỏ tạm sau main-travel=REJECTED: (map đặt NPC, mã NPC, map đích).
using TravelBan = std::tuple<int, int, int>;

[[nodiscard]] RoutePlan plan_route_on(const contracts::GameData& data, const std::vector<MapGate>& gates, int from_map,
                                      contracts::Point here, std::span<const int> goals, const RouteRules& rules,
                                      const std::set<TravelBan>& banned = {});

} // namespace ktmbot::gameplay::movement
