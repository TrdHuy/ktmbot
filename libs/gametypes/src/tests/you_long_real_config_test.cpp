// Du Long Các trên config server thật (KiemTheMobile#389): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config.
#include "../contract/gamedata.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>

int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    const auto y = data->you_long();
    if (!y) { std::cerr << "FAIL: không đọc được Du Long Các\n"; return 1; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    std::set<int> maps;
    for (const auto& s : data->npcs(y->entry_npc)) maps.insert(s.map);
    std::cout << "npc=" << y->entry_npc << " lựa chọn=" << y->entry_selection << " số map=" << maps.size() << " phụ bản=" << y->map << " chủ=" << y->host_npc
              << " đối thủ=" << y->boss << " máu=" << y->boss_hp << "+" << y->boss_hp_per_level << "/cấp vé=" << y->ticket_item << " trận=" << y->fights_per_day
              << " đánh lại=" << y->again_max << " mốc=" << y->idle_kick_ms << "\n";
    check(maps.size() == 8 && y->entry_selection > 0, "NPC vào có ở tám map");
    const auto* room = data->map(y->map);
    check(room && room->copy_scene && room->allow_attack, "phòng tỷ võ là phụ bản, đánh được");
    check(y->min_level > 0 && y->fights_per_day > 0 && y->idle_kick_ms > 0 && y->boss_hp > 0 && y->boss_hp_per_level > 0 && y->again_max > 0, "đủ số");
    check(y->host_at.x > 0 && y->boss_at.x > 0 && data->seek_range(y->boss).has_value(), "chỗ đứng, đối thủ có trong danh mục");
    check(data->item(y->ticket_item) != nullptr, "Chiến Thư có trong danh mục vật phẩm");
    std::cout << "gamedata you_long real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
