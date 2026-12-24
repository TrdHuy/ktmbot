// Tiêu chí xong contract hái vật, ca config server thật (bật bằng -DKTMBOT_GATHER_CRITERIA=ON tới khi bộ đọc cài xong).
// Chạy với -DKTMBOT_SERVER_CONFIG=<resources/Config>; không có tham số thì bỏ qua (mã 77).
// Ca chạy thật: bot dừng ở chính tuyến 199 "Địa Căn Thảo 2/2" (SystemTasks.xml:103) vì chưa biết điểm thu thập.
// Không có danh sách nhiệm vụ viết tay: mọi nhiệm vụ collect lấy từ main_line(), điểm lấy từ grow_points().
#include "../contract/gamedata.hpp"
#include <iostream>
#include <string>

using namespace ktmbot;
using contracts::QuestTarget;

static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }

static bool walkable(const contracts::MapInfo& m, contracts::Point p) {
    if (m.cell <= 0 || p.x < 0 || p.y < 0 || p.x >= m.width || p.y >= m.height) return false;
    const std::size_t col = std::size_t(p.x / m.cell), row = std::size_t(p.y / m.cell);
    const std::size_t at = col * std::size_t(m.rows) + row;
    return at < m.walkable.size() && m.walkable[at] == 1;
}

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]).empty()) {
        std::cout << "gamedata_gather_real_config: bỏ qua (không có KTMBOT_SERVER_CONFIG)\n";
        return 77;
    }
    std::string error;
    auto data = gamedata::load_game_data(argv[1], error);
    if (!data) { std::cerr << "không nạp được config: " << error << "\n"; return 1; }

    // Nhiệm vụ 199 của ca chạy thật.
    const auto* q = data->quest(199);
    check(q && q->kind == 0 && q->target == QuestTarget::collect && q->target_id == 1552 && q->target_map == 55 &&
          q->target_count == 5 && q->target_items.size() == 1 && q->target_items[0].item == 2504 &&
          q->accept_npc == 18 && q->finish_npc == 18, "nhiệm vụ 199: collect 5 món 2504 ở điểm 1552 map 55, NPC 18");
    const auto herb = data->grow_points(1552);
    bool same = herb.size() == 8, first = false;
    for (const auto& g : herb) {
        same = same && g.map == 55 && g.code == 1552 && g.collect_ms == 5000 && g.respawn_ms == 20000 &&
               g.script == 300001 && g.interrupt_on_damage;
        first = first || (g.at.x == 3039 && g.at.y == 2707);
    }
    check(same && first, "grow_points(1552): 8 điểm ở map 55 (CollectTick 5000, RespawnTime 20000, ScriptID 300001)");

    // Độ phủ: mọi nhiệm vụ collect của chính tuyến có điểm ở đúng map, vị trí đi được.
    unsigned collect = 0;
    bool has199 = false;
    for (int id : data->main_line()) {
        const auto* t = data->quest(id);
        if (!t || t->target != QuestTarget::collect) continue;
        ++collect;
        has199 = has199 || id == 199;
        unsigned on_map = 0, open = 0;
        for (const auto& g : data->grow_points(t->target_id)) {
            if (t->target_map > 0 && g.map != t->target_map) continue;
            ++on_map;
            if (const auto* m = data->map(g.map); m && walkable(*m, g.at)) ++open;
        }
        std::cout << "collect task=" << id << " code=" << t->target_id << " map=" << t->target_map
                  << " item=" << (t->target_items.empty() ? 0 : t->target_items[0].item) << " count=" << t->target_count
                  << " points=" << on_map << " walkable=" << open << "\n";
        check(t->target_items.size() == 1, "nhiệm vụ " + std::to_string(id) + ": đúng một vật phẩm mục tiêu");
        check(on_map > 0, "nhiệm vụ " + std::to_string(id) + ": có điểm thu thập ở map mục tiêu");
    }
    check(has199, "main_line() có nhiệm vụ 199");
    std::cout << "collect main-line tasks=" << collect << " sha=" << data->source_sha() << "\n";
    if (failures) { std::cerr << "gamedata_gather_real_config: " << failures << " lỗi\n"; return 1; }
    std::cout << "gamedata_gather_real_config: PASS\n";
    return 0;
}
