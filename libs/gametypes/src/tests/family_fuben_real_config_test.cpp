// Vượt ải gia tộc trên config server thật (KiemTheMobile#395): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config. Đạt với cả dữ liệu trước và sau KiemTheMobile#460.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <queue>
#include <string>
#include <vector>

namespace c = ktmbot::contracts;
int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    const auto d = data->family_fuben();
    if (!d) { std::cerr << "FAIL: không đọc được FamilyFuBen.xml\n"; return 1; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    const auto apart = [](c::Point a, c::Point b) { return std::hypot(double(a.x - b.x), double(a.y - b.y)); };
    std::cout << "cấp=" << d->min_level << " lượt tuần=" << d->rounds_per_week << " phút=" << d->duration_ms / 60000 << " map=" << d->map << " npc=" << d->gate_npc << " ở map=" << d->gate_map
              << " (" << d->gate.x << "," << d->gate.y << ") trùm=" << d->bosses.size() << " đồng=" << d->coin << "x" << d->coin_per_boss << " lựa chọn=";
    for (const int x : d->selections) std::cout << x << " ";
    std::cout << "\n";
    check(d->min_level > 0 && d->rounds_per_week > 0 && d->prepare_ms > 0 && d->duration_ms > d->prepare_ms && !d->selections.empty(), "đủ số");
    const auto* town = data->map(d->gate_map);
    check(town && !town->copy_scene && town->team.create && town->team.invite && town->team.leave, "chỗ hẹn không phải phụ bản, lập và rời đội được");
    check(d->coin > 0 && data->item(d->coin), "Đồng Tiền Cổ có trong danh mục vật phẩm, để Looter nhặt");
    const auto* m = data->map(d->map);
    check(m && m->copy_scene && m->allow_attack, "map là phụ bản, đánh được");
    if (!m) return 1;
    // Mọi chỗ đi bộ tới được từ chỗ vào (8 hướng, theo số ô).
    const auto id = [&](int col, int row) { return std::size_t(col) * m->rows + row; };
    const auto open = [&](int col, int row) { return col >= 0 && row >= 0 && col < m->cols && row < m->rows && m->walkable[id(col, row)]; };
    std::vector<int> from(std::size_t(m->cols) * m->rows, -1);
    std::queue<std::pair<int, int>> todo;
    const std::pair start{d->enter.x / m->cell, d->enter.y / m->cell};
    check(open(start.first, start.second), "chỗ vào đứng được");
    from[id(start.first, start.second)] = int(id(start.first, start.second));
    todo.push(start);
    while (!todo.empty()) {
        const auto [col, row] = todo.front(); todo.pop();
        for (const auto& [dc, dr] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}})
            if (open(col + dc, row + dr) && open(col + dc, row) && open(col, row + dr) && from[id(col + dc, row + dr)] < 0) {
                from[id(col + dc, row + dr)] = int(id(col, row));
                todo.push({col + dc, row + dr});
            }
    }
    const auto reach = [&](c::Point at) {
        double best = 1e9;
        for (int col = std::max(0, (at.x - 300) / m->cell); col <= std::min(m->cols - 1, (at.x + 300) / m->cell); ++col)
            for (int row = std::max(0, (at.y - 300) / m->cell); row <= std::min(m->rows - 1, (at.y + 300) / m->cell); ++row)
                if (from[id(col, row)] >= 0) best = std::min(best, apart({col * m->cell, row * m->cell}, at));
        return best;
    };
    for (const auto& b : d->bosses) {
        std::cout << "trùm " << b.monster << " (" << b.at.x << "," << b.at.y << ") hp=" << b.hp << " cách chỗ đi được " << reach(b.at) << "\n";
        check(b.hp > 0 && data->seek_range(b.monster).has_value() && reach(b.at) <= 100, "trùm có máu, có trong danh mục, đi bộ tới được");
    }
    check(d->exit.has_value(), "có cổng ra");
    if (d->exit) { std::cout << "cổng ra (" << d->exit->x << "," << d->exit->y << ") cách chỗ đi được " << reach(*d->exit) << "\n"; check(reach(*d->exit) <= 100, "cổng ra đi bộ tới được"); }
    std::cout << "gamedata family_fuben real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
