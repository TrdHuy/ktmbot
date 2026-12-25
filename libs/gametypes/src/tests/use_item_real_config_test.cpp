// Tiêu chí xong của contract dùng vật phẩm tại chỗ, ca config server thật (libs/gametypes/src/AGENTS.md, mục "Dùng vật
// phẩm tại chỗ"). Chạy với -DKTMBOT_SERVER_CONFIG=<resources/Config>; không có tham số thì bỏ qua (mã 77).
// Ca chạy thật (KiemTheMobile#238): bot dừng ở chính tuyến 236 "Tâm Pháp Mật Tịch 3/9" (SystemTasks.xml:140) vì không có
// dịch vụ consume cho Trang Sách 1702. Không có danh sách nhiệm vụ viết tay: độ phủ lấy từ main_line().
// Chạy ở mọi lần build (PR cài đặt đã bỏ cờ KTMBOT_USE_ITEM_CRITERIA).
#include "../contract/gamedata.hpp"
#include <iostream>
#include <string>

using namespace ktmbot;
using contracts::NpcServiceKind;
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
        std::cout << "gamedata_use_item_real_config: bỏ qua (không có KTMBOT_SERVER_CONFIG)\n";
        return 77;
    }
    std::string error;
    auto data = gamedata::load_game_data(argv[1], error);
    if (!data) { std::cerr << "không nạp được config: " << error << "\n"; return 1; }

    const auto consume = data->services(NpcServiceKind::consume);
    auto services_of = [&](int item) {
        std::vector<contracts::NpcService> out;
        for (const auto& s : consume) if (s.item == item) out.push_back(s);
        return out;
    };

    // Nhiệm vụ 236 của ca chạy thật.
    const auto* q = data->quest(236);
    check(q && q->kind == 0 && q->target == QuestTarget::use_item && q->target_map == 63 && q->target_count == 1 &&
          q->target_items.size() == 1 && q->target_items[0].item == 1702 && !q->target_pos && q->accept_npc == 493 &&
          q->finish_npc == 493 && q->next == 237, "nhiệm vụ 236: dùng 1 Trang Sách 1702 ở map 63, NPC 493, tiếp 237");
    const auto* page = data->item(1702);
    check(page && page->script == 200075, "item(1702): ScriptID 200075 (TrangSach.lua)");
    const auto pages = services_of(1702);
    check(pages.size() == 1 && pages[0].script == 200075 && pages[0].selections.empty() && pages[0].npc == 0 &&
          pages[0].map == 0, "services(consume) có đúng một dịch vụ dùng thẳng cho 1702");
    bool spot = false;
    for (const auto& n : data->npcs(493))
        if (n.map == 63 && n.at.x == 6399 && n.at.y == 5149)
            if (const auto* m = data->map(63)) spot = walkable(*m, n.at);
    check(spot, "Đường Phi 493 ở (6399, 5149) map 63, ô đi được (client hiện (319, 257))");

    // Độ phủ: mọi nhiệm vụ use_item của chính tuyến có dịch vụ consume và chỗ dùng đi được.
    unsigned uses = 0;
    for (int id : data->main_line()) {
        const auto* t = data->quest(id);
        if (!t || t->target != QuestTarget::use_item) continue;
        ++uses;
        const int item = t->target_items.size() == 1 ? t->target_items[0].item : 0;
        const auto found = services_of(item);
        unsigned open = 0;
        if (t->target_pos) {
            if (const auto* m = data->map(t->target_map); m && t->target_map > 0 && walkable(*m, *t->target_pos)) ++open;
        } else {
            for (const auto& n : data->npcs(t->finish_npc))
                if (const auto* m = data->map(n.map); m && walkable(*m, n.at)) ++open;
        }
        std::cout << "use_item task=" << id << " item=" << item << " count=" << t->target_count << " map=" << t->target_map
                  << " finish_npc=" << t->finish_npc << " services=" << found.size()
                  << " selections=" << (found.empty() ? -1 : int(found[0].selections.size())) << " spots=" << open << "\n";
        check(item > 0 && found.size() == 1 && found[0].selections.size() <= 1,
              "nhiệm vụ " + std::to_string(id) + ": một dịch vụ consume, tối đa một lựa chọn");
        check(open > 0, "nhiệm vụ " + std::to_string(id) + ": có chỗ dùng đi được");
    }
    check(uses >= 2, "chính tuyến có nhiệm vụ use_item (config QA: 112, 236)");
    std::cout << "use_item main_line=" << uses << "\n";
    if (failures == 0) std::cout << "gamedata-use-item-real-config=PASS\n";
    return failures == 0 ? 0 : 1;
}
