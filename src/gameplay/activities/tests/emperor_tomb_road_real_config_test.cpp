// Đường trong các tầng Tần Lăng trên map thật (KiemTheMobile#397): nhận resources/Config qua tham số hoặc KTMBOT_SERVER_CONFIG, không có thì thoát 77.
// Chỉ kiểm quan hệ, không chép số của config.
#include "../contract/emperor_tomb.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <set>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    const auto tomb = data ? data->emperor_tomb() : std::nullopt;
    if (!tomb) { std::cerr << "FAIL: không đọc được Tần Lăng " << error << "\n"; return 1; }
    int bad = 0;
    const auto check = [&](bool ok, const std::string& why) { if (!ok) { ++bad; std::cerr << "FAIL: " << why << "\n"; } };
    const auto apart = [](c::Point x, c::Point y) { return std::hypot(double(x.x - y.x), double(x.y - y.y)); };
    check(tomb->stages.size() > 1 && tomb->pearl > 0, "có tầng trên và mã Dạ Minh Châu");
    for (std::size_t i = 0; i < tomb->stages.size(); ++i) {
        const auto& stage = tomb->stages[i];
        const auto& map = *data->map(stage.map);
        std::vector<c::SpawnArea> lairs, mobs;
        int reach = 0;
        for (const auto& f : stage.foes) {
            const auto seek = data->seek_range(f.monster);
            if (!f.boss) { mobs.push_back({f.at, 0, 1}); reach = std::max(reach, seek.value_or(0)); }
            else if (seek) lairs.push_back({f.at, *seek, 0});
            else std::cout << "tầng " << i + 1 << ": trùm " << f.monster << " không có trong danh mục quái\n";
        }
        auto wide = lairs;
        for (auto& l : wide) l.radius += a::kTombBossGap;
        std::vector<c::SpawnArea> spots;
        std::set<int> codes;
        for (const auto& f : stage.foes) if (!f.boss && codes.insert(f.monster).second) for (const auto& s : a::emperor_tomb_spots(stage, f.monster, wide)) spots.push_back(s);
        std::cout << "tầng " << i + 1 << ": châu=" << stage.pearls << " hồi sinh=" << stage.respawn_ms << " quái=" << mobs.size() << " ngoài vòng trùm=" << spots.size()
                  << " nhóm đông nhất=" << a::emperor_tomb_pack(stage, reach) << "\n";
        check(stage.respawn_ms > 0 && a::emperor_tomb_pack(stage, reach) > 1 && (i == 0) == (stage.pearls == 0), "giờ hồi sinh, nhóm quái, số châu");
        std::vector<c::Point> starts;
        if (!i) starts.push_back(tomb->enter);
        for (const auto& other : tomb->stages) for (const auto& g : other.gates) if (g.to_map == stage.map) starts.push_back(g.arrive);
        for (const auto from : starts) {
            const auto field = a::emperor_tomb_field(map, from, spots, lairs);
            std::cout << "  từ (" << from.x << "," << from.y << ") bãi=" << field.size();
            // Từ tầng trên xuống có thể rơi vào góc bị chỗ trùm vây kín: lúc đó chỉ tránh trùm đang thấy (emperor_tomb.cpp, field).
            bool below = i == 0 && from.x == tomb->enter.x && from.y == tomb->enter.y;
            if (i) for (const auto& g : tomb->stages[i - 1].gates) below = below || (g.arrive.x == from.x && g.arrive.y == from.y);
            check(!(below ? field : a::emperor_tomb_field(map, from, spots, {})).empty(), "có bãi đánh được, từ dưới lên thì không phải qua chỗ trùm");
            for (std::size_t to = 0; to < tomb->stages.size(); ++to) {
                int roads = 0, open = 0;
                double length = 0;
                for (const auto& g : stage.gates) if (g.to_map == tomb->stages[to].map) if (const auto road = a::emperor_tomb_road(map, from, g.at, {}, lairs)) {
                    ++roads;
                    if (!length || road->length < length) length = road->length;
                    check(!road->points.empty() && apart(road->points.back(), g.at) <= a::kTombGateReach, "tới nơi là đứng trong cổng");
                    check(road->points.size() < 60, "đường gọn");
                }
                if (to + 1 != i && to != i + 1) continue;
                check(roads > 0, "có đường tới cổng sang tầng " + std::to_string(to + 1));
                // Mỗi lúc chỉ một trùm nhỏ: bao nhiêu chỗ của nó vẫn để lại đường.
                for (const auto& lair : lairs) for (const auto& g : stage.gates)
                    if (g.to_map == tomb->stages[to].map && a::emperor_tomb_road(map, from, g.at, {lair}, lairs)) { ++open; break; }
                std::cout << " | tầng " << to + 1 << ": " << std::llround(length) << ", còn đường khi trùm ở " << open << "/" << lairs.size() << " chỗ";
            }
            std::cout << "\n";
        }
        // Cạnh mỗi chỗ trùm phải có chỗ chạy ra ngoài tầm.
        for (const auto& l : wide) {
            const auto road = a::emperor_tomb_refuge(map, {l.at.x + 20, l.at.y + 20}, {l});
            check(road && !road->points.empty() && apart(road->points.back(), l.at) >= l.radius, "chạy được khỏi trùm");
        }
    }
    std::cout << "emperor_tomb road real config: " << (bad ? "FAIL" : "PASS") << "\n";
    return bad ? 1 : 0;
}
