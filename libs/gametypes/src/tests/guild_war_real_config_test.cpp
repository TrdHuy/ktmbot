// Tranh đoạt lãnh thổ trên config server thật (KiemTheMobile#398): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>

namespace c = ktmbot::contracts;
// Có ô đi được cách at không quá near.
static bool stands(const c::MapInfo& m, c::Point at, float near) {
    const int span = int(near) / m.cell + 1;
    for (int x = at.x / m.cell - span; x <= at.x / m.cell + span; ++x)
        for (int y = at.y / m.cell - span; y <= at.y / m.cell + span; ++y)
            if (x >= 0 && y >= 0 && x < m.cols && y < m.rows && m.walkable[std::size_t(x) * std::size_t(m.rows) + std::size_t(y)] == 1 &&
                std::hypot(float(x * m.cell + m.cell / 2 - at.x), float(y * m.cell + m.cell / 2 - at.y)) <= near) return true;
    return false;
}
int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    const auto d = data->guild_war();
    if (!d) { std::cout << "gamedata guild_war real config: không có Tranh đoạt lãnh thổ: PASS\n"; return 0; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    std::cout << "mở " << d->open.first << ":" << d->open.second << " tuyên chiến=" << d->register_ms / 1000 << " đánh=" << d->war_ms / 1000 << " chặng cuối=" << d->last_ms / 1000
              << " nhận thưởng=" << d->award_ms / 1000 << " giây, Quan Lãnh Thổ=" << d->clerks.size() << " lựa chọn=";
    for (const int s : d->selections) std::cout << s << " ";
    std::cout << "\n";
    for (const int day : d->days) check(day >= 1 && day <= 7, "thứ trong tuần");
    check(d->selections.size() == 2, "một lựa chọn tuyên chiến, một lựa chọn nhận thưởng");
    // Map nào đi tới được từ chỗ Quan Lãnh Thổ bằng cổng và NPC dịch chuyển.
    std::set<int> seen;
    std::vector<int> todo;
    for (const auto& k : d->clerks) { check(data->map(k.map) != nullptr, "Quan Lãnh Thổ ở map có thật"); if (seen.insert(k.map).second) todo.push_back(k.map); }
    while (!todo.empty()) {
        const int from = todo.back();
        todo.pop_back();
        const auto step = [&](int to) { const auto* m = data->map(to); if (m && !m->copy_scene && seen.insert(to).second) todo.push_back(to); };
        for (const auto& g : data->gates()) if (g.from_map == from) step(g.to_map);
        for (const auto& s : data->services(c::NpcServiceKind::travel)) if (s.npc > 0 && s.map == from) step(s.to_map);
    }
    int villages = 0, shut = 0;
    for (const auto& land : d->lands) {
        const auto* m = data->map(land.fight_map);
        check(m && m->allow_attack && m->type == "fight" && !m->walkable.empty(), land.name + ": đánh được, là map thường nên ngã thì Sống sót lo");
        if (!m) continue;
        villages += land.village();
        const auto standing = std::count_if(land.pillars.begin(), land.pillars.end(), [&](const auto& p) { return stands(*m, p, 200); });
        for (const auto& p : land.pillars) {
            const auto at = std::size_t(p.x / m->cell) * std::size_t(m->rows) + std::size_t(p.y / m->cell);
            if (at >= m->walkable.size() || m->walkable[at] != 1) { ++shut; std::cout << land.name << ": trụ ở ô bị chặn " << p.x << "," << p.y << "\n"; }
        }
        check(standing >= 3, land.name + ": ít nhất 3 trụ có chỗ đứng");
        check(data->seek_range(land.pillar).has_value(), land.name + ": long trụ có trong danh mục quái");
        check(seen.contains(land.fight_map), land.name + ": có đường tới map " + std::to_string(land.fight_map));
    }
    check(villages > 0 && std::size_t(villages) < d->lands.size(), "có cả thôn lẫn đất ngoài");
    std::cout << "đất=" << d->lands.size() << " thôn=" << villages << " trụ ở ô bị chặn=" << shut << "\n";
    std::cout << "gamedata guild_war real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
