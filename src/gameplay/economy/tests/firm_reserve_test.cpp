// Tiêu chí xong của contract Thương Hội (KiemTheMobile#388, AGENTS.md mục "Giữ đồ cho Thương Hội"): hàm thuần. Số ở đây chỉ là dữ liệu test.
#include "../contract/economy.hpp"
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
static void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }
namespace e = ktmbot::gameplay::economy;
struct Data final : c::GameData {
    std::string sha = "test";
    std::optional<c::FirmDef> def;
    std::map<int, c::QuestDef> list;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int) const override { return nullptr; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { static const std::vector<c::Gate> none; return none; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int id) const override { const auto it = list.find(id); return it == list.end() ? nullptr : &it->second; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<int> quests_of_kind(int kind) const override { std::vector<int> out; for (const auto& [id, q] : list) if (q.kind == kind) out.push_back(id); return out; }
    std::optional<c::FirmDef> firm() const override { return def; }
};

static c::QuestDef need(int id, c::QuestTarget target, int item, int count, int min, int max, c::QuestKind kind = c::QuestKind::firm) {
    c::QuestDef q;
    q.id = id; q.kind = int(kind); q.target = target; q.target_count = count; q.target_items = {{item, count}}; q.min_level = min; q.max_level = max;
    return q;
}

int main() {
    try {
        Data d;
        using T = c::QuestTarget;
        for (const auto& x : {need(1, T::transfer_item, 489, 10, 60, 150), need(2, T::transfer_item, 489, 4, 60, 150), need(3, T::transfer_item, 338, 1, 60, 89),
                              need(4, T::collect, 2941, 3, 60, 150), need(5, T::crafting, 265, 2, 60, 150, c::QuestKind::army)}) d.list[x.id] = x;
        check(e::firm_reserve(d, 80).empty() && e::firm_prestige_keep(d, 80, 20) == 20, "server không có Thương Hội: không giữ gì");
        d.def = c::FirmDef{60, 50, 40, {}};
        check(e::firm_reserve(d, 59).empty() && e::firm_prestige_keep(d, 59, 20) == 20, "chưa đủ cấp: không giữ gì");
        check(e::firm_reserve(d, 60) == std::map<int, int>{{338, 1}, {489, 10}}, "số nhiều nhất của từng món phải nộp, chỉ nhiệm vụ Thương Hội loại chuyển");
        check(e::firm_reserve(d, 90) == std::map<int, int>{{489, 10}}, "nhiệm vụ quá cấp thì thôi giữ");
        check(e::firm_prestige_keep(d, 60, 20) == 50 && e::firm_prestige_keep(d, 60, 80) == 80, "giữ uy danh theo số lớn hơn");
        std::cout << "firm reserve: PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
}
