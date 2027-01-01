// CampPaths trên config server thật (KiemTheMobile#396): từ chỗ vào, làm lần lượt mọi nhiệm vụ của mọi tầng, chỗ nào cũng tới được bằng đi bộ, cổng và cơ quan mở cửa.
// Nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include "../contract/military_camp.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>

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
    namespace a = ktmbot::gameplay::activities;
    int bad = 0, spots = 0, jumps = 0, doors = 0;
    // start: bắt đầu từng tầng ở chỗ sống lại thay vì chỗ vừa đi tới. mate: thứ tự trong đội, mỗi người thử cơ quan khác nhau trước.
    for (const bool start : {false, true}) for (const int mate : {0, 1}) for (const auto& e : def->events) {
        auto here = e.enter;
        std::vector<c::CampPortal> portals;
        for (std::size_t n = 0; n < e.stages.size(); ++n) {
            const auto& stage = e.stages[n];
            auto open = portals;
            for (const auto& p : stage.portals) if (p.at_start) open.push_back(p);
            if (start) here = stage.revive;
            std::set<std::size_t> opened;
            const auto reach = [&](c::Point to) {
                auto traps = stage.traps;
                for (std::size_t d = 0; d < stage.barriers.size(); ++d) if (!opened.contains(d)) traps.push_back({stage.barriers[d].at, stage.barriers[d].radius, 0});
                const a::CampPaths paths(*data->map(e.map), open, traps);
                for (std::size_t hop = 0; hop <= open.size(); ++hop) {
                    const auto next = paths.next(here, to);
                    if (next == -1) { here = to; return true; }
                    if (!next) return false;
                    here = open[std::size_t(*next)].to;
                    ++jumps;
                }
                return false;
            };
            const auto go = [&](c::Point to, const std::string& what) {
                ++spots;
                while (!reach(to)) {   // bấm cơ quan của một cửa đang đóng như MilitaryCamp::unlock
                    bool pressed = false;
                    for (std::size_t k = 0; k < stage.barriers.size() && !pressed; ++k) {
                        const auto d = (k + std::size_t(mate)) % stage.barriers.size();
                        if (!opened.contains(d) && reach(stage.barriers[d].key_at)) { opened.insert(d); ++doors; pressed = true; }
                    }
                    if (pressed) continue;
                    ++bad;
                    std::cerr << "FAIL: " << e.name << " tầng " << n + 1 << ", " << what << ": không tới được " << to.x << "," << to.y << " từ " << here.x << "," << here.y << "\n";
                    here = to;
                    return;
                }
            };
            for (const auto& t : stage.tasks) {
                for (const auto& s : t.spots) go(s, t.name);
                for (const auto& f : t.foes) go(f.at, t.name);
                if (t.drop) for (const auto& f : stage.foes) if (f.monster == t.drop) go(f.at, t.name);
                if (t.npc) go(t.at, t.name);
                if (t.kind == c::CampTaskKind::escort) go(t.to, t.name);
            }
            portals.insert(portals.end(), stage.portals.begin(), stage.portals.end());
        }
    }
    // Sức cần có, để người đọc nhật ký biết: sát thương mỗi giây mỗi người vừa đủ cho military_camp_fit.
    for (const auto& e : def->events) for (const int level : {90, 110, 130, 150}) for (const int people : {4, 5, 6}) {
        double low = 0, high = 1e7;
        while (high - low > 1) { const double rate = (low + high) / 2; (a::military_camp_fit(e, {level, rate, people}, 120000) ? high : low) = rate; }
        std::cout << e.name << " cấp " << level << ", " << people << " người: máu phải hạ " << a::military_camp_hp(e, level, people) << ", mỗi người cần " << std::int64_t(high) << " sát thương mỗi giây\n";
    }
    std::cout << "camp_paths_real_config=" << (bad ? "FAIL" : "PASS") << " chỗ=" << spots << " lần qua cổng=" << jumps << " cửa đã mở=" << doors << "\n";
    return bad ? 1 : 0;
}
