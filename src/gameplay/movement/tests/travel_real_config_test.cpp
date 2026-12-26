// Tiêu chí xong trên config server thật (contract đi đường an toàn). Ca chạy thật: Minh Giáo cấp 12 ở map 6 đi tới map
// 38 (nhiệm vụ 137) bị đánh chết ở map quái cấp cao khi chỉ đi cổng. Đạt khi có đường không qua map trung gian nào có
// quái thường cấp > 12 + 5. Chạy ở mọi lần build. Nhận thư mục resources/Config qua tham số
// hoặc KTMBOT_SERVER_CONFIG; không có thì thoát 77 (CTest ghi bỏ qua). Không có map hay NPC nào viết tay ngoài ca
// được giao (6, 38, cấp 12).
#include "../contract/movement.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "../grid.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace c = ktmbot::contracts;
namespace mv = ktmbot::gameplay::movement;

static void print(const c::GameData& data, const char* title, const mv::RoutePlan& plan, int level) {
    std::cout << title << ":";
    if (plan.maps.empty()) { std::cout << " (không có đường)\n"; return; }
    for (int m : plan.maps) std::cout << " " << m << "(" << mv::strongest_ordinary(data, m) << ")";
    std::cout << " chặng:";
    for (const auto& leg : plan.legs) {
        if (leg.kind == mv::LegKind::gate) std::cout << " gate " << leg.from_map << ">" << leg.to_map << "#" << leg.gate;
        else {
            std::cout << " npc " << leg.npc << " " << leg.from_map << ">" << leg.to_map << " chọn";
            for (int s : leg.selections) std::cout << " " << s;
        }
    }
    std::cout << " unsafe:";
    for (int m : plan.unsafe_maps) std::cout << " " << m;
    std::cout << " (cấp " << level << ")\n";
}

// KiemTheMobile#316: bot đứng ở map 28 (12719,3554), cổng sang map 6 đi bộ tới được mà không tìm ra đường. Thử điểm đó và mọi cặp
// (cửa vào, cổng) trên cùng map có lối đi (đi bốn hướng theo ô). Trả số cặp hỏng.
static int unfound_paths(const c::GameData& data) {
    using Position = ktmcore::gameplay::Position;
    std::map<int, std::vector<Position>> starts, ends;
    for (const auto& g : data.gates()) {
        ends[g.from_map].push_back({float(g.at.x), float(g.at.y)});
        starts[g.to_map].push_back({float(g.arrive.x), float(g.arrive.y)});
    }
    starts[28].push_back({12719, 3554});
    int pairs = 0, bad = 0;
    for (const auto& [id, exits] : ends) {
        const auto* m = data.map(id);
        if (!m || m->walkable.empty()) continue;
        const mv::Grid grid(m->width, m->height, m->walkable);
        for (const auto& from : starts[id]) {
            if (!grid.walkable(from)) continue;
            std::vector<char> seen(m->walkable.size());
            std::vector<std::pair<int, int>> open{{int(from.x) / 20, int(from.y) / 20}};
            const auto mark = [&](int x, int y) {
                if (x < 0 || y < 0 || !grid.walkable({float(x * 20 + 10), float(y * 20 + 10)})) return false;
                auto& s = seen[std::size_t(x) * m->rows + y];
                return s ? false : (s = 1, true);
            };
            (void)mark(open[0].first, open[0].second);
            while (!open.empty()) {
                const auto [x, y] = open.back(); open.pop_back();
                for (const auto& [i, j] : {std::pair{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}}) if (mark(i, j)) open.push_back({i, j});
            }
            for (const auto& to : exits) {
                if (!grid.walkable(to) || !seen[std::size_t(int(to.x) / 20) * m->rows + int(to.y) / 20]) continue;
                ++pairs;
                if (grid.journey(from, to, 100000).path) continue;
                ++bad;
                std::cerr << "FAIL: map " << id << " có lối mà không tìm ra: " << from.x << "," << from.y << " -> " << to.x << "," << to.y << "\n";
            }
        }
    }
    std::cout << "đường trong map: " << pairs << " cặp, hỏng " << bad << "\n";
    return bad;
}

int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 && *argv[1] ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }

    constexpr int from = 6, goal = 38, level = 12;
    const std::vector<int> goals{goal};
    // Điểm hồi sinh đầu tiên ở map 6 (nơi bot vào lại sau khi chết), không có thì góc map.
    c::Point here;
    for (const auto& r : data->revive_points()) if (r.map == from) { here = r.at; break; }

    // Ghi tường minh như route_* của config mặc định (RouteRules không có giá trị mặc định).
    auto rules = mv::RouteRules{.level = level, .danger_margin = 5, .travel = true, .max_travel_price = 0, .avoid = {}};
    const auto safe = mv::plan_route(*data, from, here, goals, rules);
    print(*data, "đường an toàn", safe, level);
    auto gates_only = rules; gates_only.travel = false;
    print(*data, "chỉ cổng", mv::plan_route(*data, from, here, goals, gates_only), level);

    int failures = 0;
    if (safe.legs.empty()) { std::cerr << "FAIL: không có đường từ " << from << " tới " << goal << "\n"; ++failures; }
    if (!safe.unsafe_maps.empty()) { std::cerr << "FAIL: đường vẫn qua map nguy hiểm\n"; ++failures; }
    for (std::size_t i = 1; i + 1 < safe.maps.size(); ++i)
        if (mv::strongest_ordinary(*data, safe.maps[i]) > level + rules.danger_margin) {
            std::cerr << "FAIL: map " << safe.maps[i] << " có quái thường cấp " << mv::strongest_ordinary(*data, safe.maps[i]) << "\n";
            ++failures;
        }
    if (!safe.maps.empty() && safe.maps.back() != goal) { std::cerr << "FAIL: không kết thúc ở map " << goal << "\n"; ++failures; }
    failures += unfound_paths(*data);
    if (failures == 0) std::cout << "movement_travel_real_config=PASS\n";
    return failures == 0 ? 0 : 1;
}
