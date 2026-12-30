// Tống Kim trên config server thật (KiemTheMobile#390): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config. Bậc không có cửa báo danh là việc của server, chỉ in ra.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    const auto all = data->song_jin();
    check(!all.empty(), "đọc được trận Tống Kim");
    std::size_t doors = 0;
    for (const auto& d : all) {
        const auto name = "bậc " + std::to_string(d.tier);
        std::cout << name << ": map=" << d.map << " cấp=" << d.min_level << "-" << d.max_level << " điểm=" << d.award_points << " cửa=";
        for (const auto& x : d.doors) std::cout << x.npc << "@" << x.map << "/" << x.camp << "/" << x.selection << " ";
        std::cout << "giờ=";
        for (const auto& [h, m] : d.opens) std::cout << h << ":" << m << " ";
        std::cout << "\n";
        doors += d.doors.size();
        const auto* map = data->map(d.map);
        check(map && map->type == "battle", name + ": map trận");
        check(!d.days.empty() && !d.opens.empty() && d.register_ms > 0 && d.fight_ms > 0 && d.award_ms > 0 && d.award_points > 0, name + ": giờ và mức điểm");
        check(d.clerks.size() == 2 && d.gates.size() == 2, name + ": NPC nhận thưởng và cổng của cả hai phe");
        for (const auto& [camp, gate] : d.gates) check(gate.id != 0 && gate.radius > 0, name + ": cổng phe " + std::to_string(camp));
        for (const int camp : {10, 20})
            check(std::any_of(d.foes.begin(), d.foes.end(), [&](const auto& f) { return f.camp == camp && f.general; }), name + ": có tướng của phe " + std::to_string(camp));
        for (const auto& x : d.doors) {
            const auto spots = data->npcs(x.npc);
            check(std::any_of(spots.begin(), spots.end(), [&](const auto& s) { return s.map == x.map; }), name + ": NPC báo danh có chỗ đứng");
        }
    }
    check(doors > 0, "có ít nhất một bậc báo danh được");
    if (!bad) std::cout << "song_jin_real_config: đạt\n";
    return bad ? 1 : 0;
}
