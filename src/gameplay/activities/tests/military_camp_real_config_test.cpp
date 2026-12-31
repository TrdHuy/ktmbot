// CampPaths trên config server thật (KiemTheMobile#396): từ chỗ vào, làm lần lượt mọi nhiệm vụ của mọi tầng, chỗ nào cũng tới được bằng đi bộ và cổng.
// Nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "../contract/military_camp.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>

namespace c = ktmbot::contracts;
int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }
    const auto def = data->military_camp();
    if (!def) { std::cout << "camp_paths_real_config=PASS không có Quân doanh\n"; return 0; }
    int bad = 0, spots = 0, jumps = 0;
    for (const auto& e : def->events) {
        auto here = e.enter;
        std::vector<c::CampPortal> portals;
        for (std::size_t n = 0; n < e.stages.size(); ++n) {
            const auto& stage = e.stages[n];
            auto open = portals;
            for (const auto& p : stage.portals) if (p.at_start) open.push_back(p);
            const ktmbot::gameplay::activities::CampPaths paths(*data->map(e.map), open, stage.traps);
            const auto go = [&](c::Point to, const std::string& what) {
                ++spots;
                for (std::size_t hop = 0; hop <= open.size(); ++hop) {
                    const auto next = paths.next(here, to);
                    if (next == -1) { here = to; return; }
                    if (!next) break;
                    here = open[std::size_t(*next)].to;
                    ++jumps;
                }
                ++bad;
                std::cerr << "FAIL: " << e.name << " tầng " << n + 1 << ", " << what << ": không tới được " << to.x << "," << to.y << " từ " << here.x << "," << here.y << "\n";
                here = to;
            };
            for (const auto& t : stage.tasks) {
                for (const auto& s : t.spots) go(s, t.name);
                for (const auto& f : t.foes) go(f.at, t.name);
                if (t.npc) go(t.at, t.name);
                if (t.kind == c::CampTaskKind::escort) go(t.to, t.name);
            }
            portals.insert(portals.end(), stage.portals.begin(), stage.portals.end());
        }
    }
    std::cout << "camp_paths_real_config=" << (bad ? "FAIL" : "PASS") << " chỗ=" << spots << " lần qua cổng=" << jumps << "\n";
    return bad ? 1 : 0;
}
