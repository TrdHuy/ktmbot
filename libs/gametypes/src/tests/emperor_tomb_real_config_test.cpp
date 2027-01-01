// Tần Lăng trên config server thật (KiemTheMobile#397): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <queue>
#include <set>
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
    const auto t = data->emperor_tomb();
    if (!t) { std::cerr << "FAIL: không đọc được Tần Lăng\n"; return 1; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    const auto apart = [](c::Point a, c::Point b) { return std::hypot(double(a.x - b.x), double(a.y - b.y)); };
    std::int64_t most = 0;
    std::vector<c::XoyoFoe> bosses, mobs;
    for (const auto& f : t->stages.front().foes) { (f.boss ? bosses : mobs).push_back(f); if (!f.boss) most = std::max(most, f.hp + f.hp_per_level * t->monster_level); }
    std::cout << "cấp=" << t->min_level << " map=" << t->map << " mở=" << t->opens_at / 60 << ":" << t->opens_at % 60 << " trong " << t->open_ms / 60000 << " phút, mỗi lần mở được "
              << t->duration_ms / 60000 << " phút, quái=" << mobs.size() << " máu nhiều nhất=" << most << " chỗ trùm=" << bosses.size() << "\ncửa:";
    std::set<int> cities;
    for (const auto& d : t->doors) {
        std::cout << " " << d.map << "/" << d.npc << "(" << d.at.x << "," << d.at.y << ")x" << d.selections.size();
        cities.insert(d.map);
        check(!d.selections.empty() && d.to_map == t->map && data->map(d.map), "cửa vào đủ phần");
    }
    std::cout << "\nra: " << t->exit.npc << " tới " << t->exit.to_map << " qua " << t->exit.selections.size() << " bước\n";
    check(t->min_level > 0 && t->duration_ms > 0 && t->open_ms > t->duration_ms && t->open_ms < 86400000 && most > 0, "đủ số, có lúc đóng");
    check(!cities.empty(), "có NPC vào");
    check(t->exit.npc > 0 && !t->exit.selections.empty() && cities.contains(t->exit.to_map), "có lối ra về một thành có NPC vào");
    check(!t->safe.empty() && apart(t->safe.front().at, t->enter) <= t->safe.front().radius && apart(t->safe.front().at, t->exit.at) <= t->safe.front().radius, "chỗ vào và NPC ra ở trong khu an toàn");
    check(!bosses.empty() && !mobs.empty(), "có quái và trùm");
    const auto* m = data->map(t->map);
    check(m && !m->copy_scene && m->allow_attack, "map thường, đánh được");
    if (!m) return 1;
    // Đường ngắn nhất từ chỗ vào (8 hướng, theo số ô), rồi xem nó tới gần trùm nhất bao nhiêu.
    const auto id = [&](int col, int row) { return std::size_t(col) * m->rows + row; };
    const auto open = [&](int col, int row) { return col >= 0 && row >= 0 && col < m->cols && row < m->rows && m->walkable[id(col, row)]; };
    std::vector<int> from(std::size_t(m->cols) * m->rows, -1);
    std::queue<std::pair<int, int>> todo;
    const std::pair start{t->enter.x / m->cell, t->enter.y / m->cell};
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
    double tight = 1e9;
    int far = 0;
    std::set<int> codes;
    for (const auto& f : mobs) {
        codes.insert(f.monster);
        check(data->seek_range(f.monster).has_value(), "quái có trong danh mục");
        // Quái đứng ở ô bị chặn thì tới ô đi được gần nhất trong tầm đánh.
        int goal = -1; double best = 200;
        for (int col = std::max(0, (f.at.x - 200) / m->cell); col <= std::min(m->cols - 1, (f.at.x + 200) / m->cell); ++col)
            for (int row = std::max(0, (f.at.y - 200) / m->cell); row <= std::min(m->rows - 1, (f.at.y + 200) / m->cell); ++row)
                if (from[id(col, row)] >= 0) if (const auto d = apart({col * m->cell, row * m->cell}, f.at); d < best) { best = d; goal = int(id(col, row)); }
        if (goal < 0) { ++far; std::cerr << "không tới được (" << f.at.x << "," << f.at.y << ")\n"; continue; }
        for (int at = goal; from[at] != at; at = from[at])
            for (const auto& b : bosses) tight = std::min(tight, apart({at / m->rows * m->cell, at % m->rows * m->cell}, b.at) - data->seek_range(b.monster).value_or(0));
    }
    std::cout << "mã quái=" << codes.size() << " chỗ không tới được=" << far << " đường đi cách tầm trùm ít nhất " << std::llround(tight) << "\n";
    check(!far, "mọi chỗ quái đi bộ tới được từ chỗ vào");
    check(tight > 0, "đường tới các chỗ quái không qua tầm của trùm");
    for (const auto& b : bosses) check(data->seek_range(b.monster).value_or(0) > 0, "trùm có tầm đuổi");
    std::cout << "gamedata emperor_tomb real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
