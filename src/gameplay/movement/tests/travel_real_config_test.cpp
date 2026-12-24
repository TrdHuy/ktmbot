// Tiêu chí xong trên config server thật (contract đi đường an toàn). Ca chạy thật: Minh Giáo cấp 12 ở map 6 đi tới map
// 38 (nhiệm vụ 137) bị đánh chết ở map quái cấp cao khi chỉ đi cổng. Đạt khi có đường không qua map trung gian nào có
// quái thường cấp > 12 + 5. Chạy ở mọi lần build. Nhận thư mục resources/Config qua tham số
// hoặc KTMBOT_SERVER_CONFIG; không có thì thoát 77 (CTest ghi bỏ qua). Không có map hay NPC nào viết tay ngoài ca
// được giao (6, 38, cấp 12).
#include "../contract/movement.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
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
    if (failures == 0) std::cout << "movement_travel_real_config=PASS\n";
    return failures == 0 ? 0 : 1;
}
