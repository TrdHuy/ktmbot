// Bạch Hổ Đường trên config server thật (KiemTheMobile#394): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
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
    const auto d = data->bai_hu_tang();
    if (!d) { std::cerr << "FAIL: không đọc được Bạch Hổ Đường\n"; return 1; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    std::cout << "báo danh:";
    for (const int at : d->register_at) std::cout << " " << at / 60 << ":" << at % 60;
    std::cout << " trong " << d->register_ms / 60000 << " phút\n";
    for (const auto& door : d->doors) {
        std::cout << "cửa npc=" << door.npc << " map=" << door.hall_map << "->" << door.map << " cấp=" << door.min_level << "-" << door.max_level << " lựa chọn=" << door.selections.at(0) << "\n";
        const auto spots = data->npcs(door.npc);
        const auto* hall = data->map(door.hall_map);
        check(hall && !hall->copy_scene && std::any_of(spots.begin(), spots.end(), [&](const auto& s) { return s.map == door.hall_map; }), "Hộ Vệ đứng ở Đại Điện, Mover đi được");
        bool in = false, out = false;
        for (const auto& s : data->services(ktmbot::contracts::NpcServiceKind::travel)) { in = in || s.to_map == door.hall_map; out = out || s.map == door.hall_map; }
        for (const auto& g : data->gates()) { in = in || g.to_map == door.hall_map; out = out || g.from_map == door.hall_map; }
        check(in, "có đường tới Đại Điện " + std::to_string(door.hall_map));
        check(out, "có đường ra khỏi Đại Điện " + std::to_string(door.hall_map));
    }
    for (const auto& s : d->stages) {
        const auto* map = data->map(s.map);
        const auto name = "tầng " + std::to_string(s.round) + " map " + std::to_string(s.map);
        check(map && map->allow_attack, name + " đánh được");
        check(std::all_of(s.foes.begin(), s.foes.end(), [&](const auto& f) { return f.hp > 0 && data->seek_range(f.monster); }), name + ": quái có trong danh mục");
        check(std::any_of(s.foes.begin(), s.foes.end(), [](const auto& f) { return !f.boss; }), name + " có quái thường");
        check(!s.next_map || std::any_of(d->stages.begin(), d->stages.end(), [&](const auto& x) { return x.map == s.next_map && x.round == s.round + 1; }), name + ": tầng sau có thật");
    }
    std::cout << "cửa=" << d->doors.size() << " tầng=" << d->stages.size() << "\n";
    std::cout << "gamedata bai_hu_tang real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
