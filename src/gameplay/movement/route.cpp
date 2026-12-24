// Đi đường an toàn: quy tắc thuần của contract/movement.hpp (strongest_ordinary, dangerous, plan_route, route_rules).
// Đồ thị map gồm cổng (GameData::gates) và NPC dịch chuyển (GameData::services(travel), item == 0); cấp quái tra
// GameData::map_spawns lúc chạy. Không có danh sách map hay NPC viết tay (§7).
#include "route.hpp"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <queue>

namespace ktmbot::gameplay::movement {
namespace {

namespace c = ktmbot::contracts;

// Thứ tự ưu tiên 1–4 của plan_route: map nguy hiểm, số chặng, số chặng NPC, tổng giá.
struct Cost {
    int danger = 0, legs = 0, npc = 0;
    std::int64_t price = 0;
    auto operator<=>(const Cost&) const = default;
    Cost operator+(const Cost& o) const { return {danger + o.danger, legs + o.legs, npc + o.npc, price + o.price}; }
};

struct Edge {
    LegKind kind = LegKind::gate;
    int from = 0, to = 0;
    int code = 0;                              // mã cổng hoặc mã NPC
    std::vector<c::Point> spots;               // cổng: tâm cổng; NPC: mọi NpcSpot của NPC trên from
    std::vector<int> selections;
    c::Point arrive;
    std::int64_t price = 0;
    std::string currency;
};

std::int64_t distance2(c::Point a, c::Point b) {
    const std::int64_t dx = std::int64_t(a.x) - b.x, dy = std::int64_t(a.y) - b.y;
    return dx * dx + dy * dy;
}

c::Point nearest(const std::vector<c::Point>& spots, c::Point p) {
    c::Point best = spots.front();
    for (const auto& s : spots)
        if (distance2(s, p) < distance2(best, p) || (distance2(s, p) == distance2(best, p) && std::pair{s.x, s.y} < std::pair{best.x, best.y}))
            best = s;
    return best;
}

std::vector<Edge> edges(const c::GameData& data, const std::vector<MapGate>& gates, const RouteRules& rules,
                        const std::set<TravelBan>& banned) {
    std::vector<Edge> out;
    for (const auto& g : gates) {
        if (g.min_level > rules.level) continue;
        Edge e;
        e.kind = LegKind::gate;
        e.from = g.from;
        e.to = g.gate.destination;
        e.code = g.gate.id;
        e.spots = {{int(g.gate.position.x), int(g.gate.position.y)}};
        e.arrive = {int(g.gate.exit.x), int(g.gate.exit.y)};
        out.push_back(std::move(e));
    }
    if (!rules.travel) return out;
    for (const auto& s : data.services(c::NpcServiceKind::travel)) {
        if (s.kind != c::NpcServiceKind::travel || s.item != 0 || s.npc <= 0 || s.map <= 0 || s.to_map <= 0 ||
            s.to_map == s.map || s.selections.empty() || s.price < 0 || s.price > rules.max_travel_price ||
            banned.contains({s.map, s.npc, s.to_map}))
            continue;
        const auto* from = collision::info(&data, s.map);
        const auto* to = collision::info(&data, s.to_map);
        if (!from || !to || to->copy_scene || to->level > rules.level) continue;
        Edge e;
        e.kind = LegKind::npc_travel;
        e.from = s.map;
        e.to = s.to_map;
        e.code = s.npc;
        for (const auto& spot : data.npcs(s.npc))
            if (spot.map == s.map && spot.npc == s.npc) e.spots.push_back(spot.at);
        if (e.spots.empty()) continue;
        e.selections = s.selections;
        e.arrive = s.arrive;
        e.price = s.price;
        e.currency = s.currency;
        out.push_back(std::move(e));
    }
    return out;
}

std::optional<std::int64_t> integer(const PolicyValues& p, const char* key) {
    const auto it = p.find(key);
    if (it == p.end()) return std::nullopt;
    std::int64_t v = 0;
    const auto& s = it->second;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (s.empty() || ec != std::errc{} || end != s.data() + s.size()) return std::numeric_limits<std::int64_t>::min();
    return v;
}

} // namespace

int strongest_ordinary(const c::GameData& data, int map) {
    int best = 0;
    for (const auto& s : data.map_spawns(map))
        if (s.ordinary) best = std::max(best, s.level);
    return best;
}

bool dangerous(const c::GameData& data, int map, int level, int margin) {
    return strongest_ordinary(data, map) > level + margin;
}

RoutePlan plan_route_on(const c::GameData& data, const std::vector<MapGate>& gates, int from_map, c::Point here,
                        std::span<const int> goals, const RouteRules& rules, const std::set<TravelBan>& banned) {
    RoutePlan plan;
    const auto goal = [&](int map) { return std::find(goals.begin(), goals.end(), map) != goals.end(); };
    if (from_map <= 0 || goals.empty()) return plan;
    if (goal(from_map)) { plan.maps = {from_map}; return plan; }

    const auto all = edges(data, gates, rules, banned);
    std::map<int, bool> risky;
    const auto unsafe = [&](int map) {
        if (map == from_map || goal(map)) return false;
        const auto [it, fresh] = risky.try_emplace(map, false);
        if (fresh) it->second = rules.avoid.contains(map) || dangerous(data, map, rules.level, rules.danger_margin);
        return it->second;
    };
    const auto cost = [&](const Edge& e) {
        return Cost{unsafe(e.to) ? 1 : 0, 1, e.kind == LegKind::npc_travel ? 1 : 0, e.price};
    };

    // Chi phí tốt nhất từ mỗi map tới đích: Dijkstra ngược từ mọi map đích.
    std::multimap<int, const Edge*> into;
    for (const auto& e : all) into.emplace(e.to, &e);
    std::map<int, Cost> best;
    using Item = std::pair<Cost, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    for (int g : goals) if (best.emplace(g, Cost{}).second) queue.push({Cost{}, g});
    while (!queue.empty()) {
        const auto [d, map] = queue.top();
        queue.pop();
        if (best.at(map) < d) continue;
        for (auto [it, end] = into.equal_range(map); it != end; ++it) {
            const auto& e = *it->second;
            const auto next = d + cost(e);
            if (const auto known = best.find(e.from); known == best.end() || next < known->second) {
                best[e.from] = next;
                queue.push({next, e.from});
            }
        }
    }
    if (!best.contains(from_map)) return plan;

    // Đi xuôi theo cạnh tối ưu; ngang nhau thì điểm bắt đầu chặng gần nhất, rồi map và mã nhỏ hơn.
    int map = from_map;
    c::Point at = here;
    plan.maps.push_back(map);
    while (!goal(map) && plan.legs.size() <= best.size()) {
        const Edge* chosen = nullptr;
        c::Point chosen_at;
        Cost chosen_cost;
        for (const auto& e : all) {
            if (e.from != map) continue;
            const auto rest = best.find(e.to);
            if (rest == best.end()) continue;
            const auto total = cost(e) + rest->second;
            const auto spot = nearest(e.spots, at);
            const auto key = std::tuple{total, distance2(spot, at), e.to, int(e.kind), e.code};
            if (!chosen || key < std::tuple{chosen_cost, distance2(chosen_at, at), chosen->to, int(chosen->kind), chosen->code}) {
                chosen = &e;
                chosen_at = spot;
                chosen_cost = total;
            }
        }
        if (!chosen) return {};
        RouteLeg leg;
        leg.kind = chosen->kind;
        leg.from_map = chosen->from;
        leg.to_map = chosen->to;
        leg.at = chosen_at;
        if (chosen->kind == LegKind::gate) leg.gate = chosen->code;
        else leg.npc = chosen->code;
        leg.selections = chosen->selections;
        leg.arrive = chosen->arrive;
        leg.price = chosen->price;
        leg.currency = chosen->currency;
        plan.legs.push_back(std::move(leg));
        map = chosen->to;
        at = chosen->arrive;
        plan.maps.push_back(map);
    }
    if (!goal(map)) return {};
    for (std::size_t i = 1; i + 1 < plan.maps.size(); ++i)
        if (unsafe(plan.maps[i])) plan.unsafe_maps.push_back(plan.maps[i]);
    return plan;
}

RoutePlan plan_route(const c::GameData& data, int from_map, c::Point here, std::span<const int> goals, const RouteRules& rules) {
    return plan_route_on(data, collision::gates(&data, 0.0f), from_map, here, goals, rules);
}

bool route_rules(const PolicyValues& policy, RouteRules& out, std::string& error) {
    // Thiếu khóa: mặc định của RouteRules; level và avoid giữ nguyên.
    const RouteRules defaults;
    RouteRules r = out;
    r.travel = defaults.travel;
    r.danger_margin = defaults.danger_margin;
    r.max_travel_price = defaults.max_travel_price;
    if (const auto it = policy.find("route_travel"); it != policy.end()) {
        if (it->second == "enabled") r.travel = true;
        else if (it->second == "disabled") r.travel = false;
        else { error = "route_travel phải là enabled hoặc disabled"; return false; }
    }
    if (const auto v = integer(policy, "route_danger_margin")) {
        if (*v < 0 || *v > 50) { error = "route_danger_margin phải là số nguyên 0–50"; return false; }
        r.danger_margin = int(*v);
    }
    if (const auto v = integer(policy, "route_travel_max_price")) {
        if (*v < 0 || *v > 1'000'000) { error = "route_travel_max_price phải là số nguyên 0–1000000"; return false; }
        r.max_travel_price = *v;
    }
    out = std::move(r);
    return true;
}

} // namespace ktmbot::gameplay::movement
