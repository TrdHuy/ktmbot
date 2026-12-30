// Bí Cảnh trên config server thật (KiemTheMobile#392): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config.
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
    const auto d = data->mi_jing();
    if (!d) { std::cerr << "FAIL: không đọc được MiJing.xml\n"; return 1; }
    int bad = 0, normal = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    for (const auto& f : d->foes) normal += !f.boss;
    std::cout << "map=" << d->map << " cấp=" << d->min_level << " lượt=" << d->rounds_per_day << " phút=" << d->duration_ms / 60000 << " bản đồ=" << d->ticket
              << " npc=" << d->gate_npc << " ở map=" << d->gate_map << " quái thường=" << normal << "/" << d->foes.size() << " lựa chọn=";
    for (const int s : d->selections) std::cout << s << " ";
    std::cout << "\n";
    check(d->min_level > 0 && d->rounds_per_day > 0 && d->duration_ms > 0 && d->ticket > 0, "cấp, lượt, thời gian, bản đồ");
    const auto* map = data->map(d->map);
    const auto* town = data->map(d->gate_map);
    check(map && map->copy_scene && map->allow_attack, "map Bí Cảnh là phụ bản, đánh được");
    check(town && !town->copy_scene && town->team.change_leader, "chỗ hẹn không phải phụ bản, đổi đội trưởng được");
    const auto spots = data->npcs(d->gate_npc);
    check(std::any_of(spots.begin(), spots.end(), [&](const auto& s) { return s.map == d->gate_map; }), "Quan Quân Nhu đứng ở chỗ hẹn");
    check(!d->selections.empty(), "đọc được chuỗi lựa chọn");
    check(normal > 0 && std::all_of(d->foes.begin(), d->foes.end(), [&](const auto& f) { return f.hp > 0 && data->seek_range(f.monster); }), "quái có máu và có trong danh mục");
    std::cout << "gamedata mi_jing real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
