// Tiêu Dao Cốc trên config server thật (KiemTheMobile#387): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì
// thoát 77. Chỉ kiểm quan hệ, không chép số của config: server đổi số quái, máu, giờ mở thì ca này vẫn đạt.
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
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
    const auto x = data->xoyo();
    if (!x) { std::cerr << "FAIL: không đọc được XoYo.xml\n"; return 1; }

    int roads = 0;
    for (const auto& s : data->services(ktmbot::contracts::NpcServiceKind::travel)) {
        if (s.to_map != x->register_map) continue;
        ++roads;
        std::cout << "đường: npc=" << s.npc << " map=" << s.map << " -> " << s.to_map << " (" << s.arrive.x << "," << s.arrive.y << ") giá=" << s.price << "\n";
    }
    check(roads > 0, "có NPC đưa tới phòng báo danh");
    const auto* lobby = data->map(x->register_map);
    check(lobby && !lobby->copy_scene, "phòng báo danh không phải phụ bản, Mover đi được");
    const auto spots = data->npcs(x->register_npc);
    check(std::any_of(spots.begin(), spots.end(), [&](const auto& s) { return s.map == x->register_map; }), "NPC ghi danh đứng ở phòng báo danh");
    check(!x->open_hours.empty(), "đọc được giờ mở");
    check(x->min_level > 0 && x->rounds_per_day > 0 && x->stages > 0, "cấp, lượt, số ải");
    std::cout << "npc=" << x->register_npc << " cấp=" << x->min_level << " lượt=" << x->rounds_per_day << " giờ=";
    for (const auto& [from, to] : x->open_hours) std::cout << from << "-" << to << " ";
    for (const auto& [difficulty, selection] : x->selections) {
        int stages = 0, kill_only = 0;
        for (const auto& m : x->maps) if (m.difficulty == difficulty) { ++stages; kill_only += m.kill_only; }
        std::cout << "\nđộ khó " << difficulty << ": lựa chọn=" << selection << " ải=" << stages << " giết quái=" << kill_only;
        check(stages > 0 && x->rewards.contains(difficulty), "độ khó " + std::to_string(difficulty) + " có ải và thưởng");
    }
    std::cout << "\n";
    check(x->selections.contains(1), "độ dễ chọn được");
    for (const auto& m : x->maps) {
        const auto* map = data->map(m.map);
        const auto name = "ải map " + std::to_string(m.map);
        check(map && map->copy_scene && map->allow_attack, name + " là phụ bản, đánh được");
        check(std::any_of(m.foes.begin(), m.foes.end(), [](const auto& f) { return f.boss; }), name + " có trùm");
        check(std::all_of(m.foes.begin(), m.foes.end(), [&](const auto& f) { return f.hp > 0 && f.hp_per_level >= 0 && data->seek_range(f.monster); }), name + ": quái có máu và có trong danh mục");
    }
    // Không bỏ sót con nào: mọi thẻ Monster, Guardian (hộ vệ của ải cơ quan), Boss ngoài chú thích đều thành một foe.
    std::ostringstream raw;
    raw << std::ifstream(root / "Config/KT_CopyScenes/XoYo.xml", std::ios::binary).rdbuf();
    auto xml = raw.str();
    for (auto from = xml.find("<!--"); from != std::string::npos; from = xml.find("<!--", from)) {
        const auto end = xml.find("-->", from);
        xml.erase(from, end == std::string::npos ? end : end + 3 - from);
    }
    std::size_t tags = 0, foes = 0;
    for (const std::string tag : {"<Monster ", "<Guardian ", "<Boss "})
        for (auto i = xml.find(tag); i != std::string::npos; i = xml.find(tag, i + 1)) ++tags;
    for (const auto& m : x->maps) foes += m.foes.size();
    check(tags > 0 && tags == foes, "đủ mọi quái trong XoYo.xml: " + std::to_string(foes) + "/" + std::to_string(tags));
    std::cout << "gamedata xoyo real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
