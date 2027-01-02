// Thiên Võ Đường trên config server thật (KiemTheMobile#517): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config. Config chưa có Dojo.xml, hoặc Enable="false", thì không có gì để kiểm.
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "../contract/dojo.hpp"
#include "../contract/military_camp.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    const auto def = data->dojo();
    if (!def) { std::cout << "dojo_real_config: server không mở Thiên Võ Đường\n"; return 77; }
    int bad = 0, spots = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    // Mọi bộ có trong Faction.xml: mỗi bộ nhận được ở ít nhất một giới tính; chiêu của bộ có trong config.
    const auto men = a::dojo_kits(*def, data->factions(), 0), women = a::dojo_kits(*def, data->factions(), 1);
    for (const auto& k : def->kits) {
        const auto name = "bộ " + std::to_string(k.faction) + ":" + std::to_string(k.route);
        const auto in = [&](const auto& all) { return std::find(all.begin(), all.end(), ktmbot::gameplay::FactionPick{k.faction, k.route}) != all.end(); };
        check(in(men) || in(women), name + " không có trong Faction.xml");
        check(!k.skills.empty(), name + " không có chiêu");
        for (const int id : k.skills) check(data->skill(id), name + ", chiêu " + std::to_string(id) + " không có trong config");
    }
    check(!men.empty() && !women.empty(), "nam, nữ đều có bộ");
    // Chỗ vào map là X, Y của bước choose hoặc go tới map đó. Đường đi như của Quân doanh, không cổng, không bẫy.
    std::map<int, c::Point> enter;
    for (const auto& g : def->stages) for (const auto& x : g.steps) if (x.kind == c::DojoStepKind::choose || x.kind == c::DojoStepKind::go) enter.emplace(x.map, x.at);
    std::map<int, a::CampPaths> paths;
    for (const auto& [map, at] : enter) {
        const auto* info = data->map(map);
        check(info, "map " + std::to_string(map) + " không có trong config");   // có thể cấm đánh: server cho riêng người trong chuỗi
        if (info) paths.emplace(map, a::CampPaths(*info, {}, {}));
    }
    const auto reach = [&](int stage, int map, c::Point to) {
        ++spots;
        const auto it = paths.find(map);
        check(it != paths.end() && it->second.next(enter.at(map), to) == -1, "chặng " + std::to_string(stage) + ", map " + std::to_string(map) + ": không đi được tới " + std::to_string(to.x) + "," + std::to_string(to.y));
    };
    for (const auto& g : def->stages) for (const auto& x : g.steps) {
        reach(g.id, x.map, x.at);
        for (const auto& f : x.foes) {
            reach(g.id, x.map, f.at);
            check(data->seek_range(f.monster).has_value(), "quái " + std::to_string(f.monster) + " không có trong danh mục");
            if (f.monster == def->boss) for (const auto& call : def->calls) reach(g.id, x.map, call.at);
        }
    }
    std::cout << "dojo_real_config=" << (bad ? "FAIL" : "PASS") << " chặng=" << def->stages.size() << " bộ=" << def->kits.size() << " chỗ=" << spots << "\n";
    return bad ? 1 : 0;
}
