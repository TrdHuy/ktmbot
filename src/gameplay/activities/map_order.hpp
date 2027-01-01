#pragma once
// Các map đi tới được từ from, gần trước theo số lần đổi map (cổng và NPC dịch chuyển, cùng luật với train.cpp). Dùng để chọn NPC gần nhất.
#include "../../../libs/gametypes/src/contract/ports.hpp"
#include <map>
#include <set>
#include <vector>

namespace ktmbot::gameplay::activities {
inline std::vector<int> maps_by_distance(const contracts::GameData& data, const contracts::BehaviorConfig& config, int from, int level) {
    std::multimap<int, int> edges;
    for (const auto& g : data.gates()) edges.emplace(g.from_map, g.to_map);
    if (config.flag("route_travel")) for (const auto& s : data.services(contracts::NpcServiceKind::travel))
        if (s.item == 0 && s.npc > 0 && s.price <= config.integer("route_travel_max_price")) edges.emplace(s.map, s.to_map);
    std::vector<int> order{from};
    std::set<int> seen{from};
    for (std::size_t i = 0; i < order.size(); ++i)
        for (auto [it, end] = edges.equal_range(order[i]); it != end; ++it) {
            const auto* m = data.map(it->second);
            if (m && !m->copy_scene && m->level <= level && seen.insert(it->second).second) order.push_back(it->second);
        }
    return order;
}
} // namespace ktmbot::gameplay::activities
