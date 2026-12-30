// Tiêu chí xong của PR cài đặt module survival (contract B4, architecture §9): quy tắc thuần thay file luật
// hunt-recovery, combat-potions, hunt-food, food-shop. Chỉ build khi bật -DKTMBOT_B4_CRITERIA=ON; PR cài đặt bỏ cờ.
// Ca map 38 (fight) lấy từ lần chạy thật trên QA: bot chết ở đó bị chặn "dead role outside reviewed town revival
// maps"; theo server, về thành ở map thường luôn về NewbieVillages, nên phải có nơi hồi sinh mà không cần danh sách.
#include "../contract/survival.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace s = ktmbot::gameplay::survival;

static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

struct Data final : c::GameData {
    std::optional<c::YouLongDef> duel;
    std::optional<c::YouLongDef> you_long() const override { return duel; }
    std::string sha = std::string(64, 's');
    std::vector<c::Gate> gate_list;
    std::map<int, c::MapInfo> maps;
    std::map<int, c::ItemDef> item_list;
    std::vector<c::RevivePoint> villages;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int id) const override { auto it = maps.find(id); return it == maps.end() ? nullptr : &it->second; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int) const override { return {}; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    const c::ItemDef* item(int id) const override { auto it = item_list.find(id); return it == item_list.end() ? nullptr : &it->second; }
    std::vector<c::ItemDef> items() const override { std::vector<c::ItemDef> out; for (const auto& [id, i] : item_list) out.push_back(i); return out; }
    std::vector<c::RevivePoint> revive_points() const override { return villages; }
};

static c::ItemDef medicine(int id, int buff, std::vector<c::ItemEffect> effects, int level = 0, bool consumed = true, int script = 0) {
    c::ItemDef i;
    i.id = id; i.genre = 17; i.buff = buff; i.effects = std::move(effects); i.req_level = level; i.consumed = consumed; i.script = script;
    return i;
}

static c::MapInfo map(int id, const char* type, bool copy = false) {
    c::MapInfo m; m.id = id; m.type = type; m.copy_scene = copy; return m;
}

int main() try {
    Data d;
    d.item_list[100] = medicine(100, 100021, {{"lifepotion_v", 100, 5000}});
    d.item_list[101] = medicine(101, 100022, {{"manapotion_v", 80, 5000}}, 30);
    d.item_list[128] = medicine(128, 100020, {{"lifegrow_v", 15, 1800000}, {"managrow_v", 15, 1800000}});
    d.item_list[129] = medicine(129, 100020, {{"lifegrow_v", 0, 1800000}, {"managrow_v", 30, 1800000}}, 30);
    d.item_list[140] = medicine(140, 100030, {{"lifepotion_v", 500, 5000}}, 0, true, 200001);   // có script: bot không dùng
    d.item_list[141] = medicine(141, 100031, {{"lifegrow_v", 10, 1000}}, 0, false);              // không mất khi dùng
    d.item_list[150] = medicine(150, 100040, {{"fireresist_v", 10, 1000}});                      // không hồi phục
    c::ItemDef weapon; weapon.id = 3727; weapon.genre = 1;
    d.item_list[3727] = weapon;

    // consumables: thay combat-potions và hunt-food.
    const auto all = s::consumables(d);
    check(all.size() == 4, "chỉ bình và thức ăn genre 17, consumed, không script, có hồi phục > 0");
    if (all.size() == 4) {
        check(all[0].item == 100 && !all[0].food && all[0].resource == 0 && all[0].per_tick == 100 && all[0].duration_ms == 5000 &&
              all[0].buff == 100021 && all[0].min_level == 0, "bình máu");
        check(all[1].item == 101 && !all[1].food && all[1].resource == 1 && all[1].min_level == 30, "bình nội lực");
        check(all[2].item == 128 && all[2].food && all[2].resource == 0 && all[2].per_tick == 15 && all[2].duration_ms == 1800000,
              "thức ăn theo effect đầu tiên");
        check(all[3].item == 129 && all[3].food && all[3].resource == 1 && all[3].per_tick == 30, "effect giá trị 0 bỏ qua");
    }
    check(s::recovery_buffs(d) == std::vector<int>{100020, 100021, 100022, 100030, 100031}, "mọi buff hồi phục, tăng dần, không trùng");

    // usable_here: thay dòng "map" của hunt-food và combat-potions.
    d.maps[6] = map(6, "village"); d.maps[6].banned_items = {129};
    d.maps[7] = map(7, "fight"); d.maps[7].allow_use_item = false;
    d.maps[38] = map(38, "fight");
    check(s::usable_here(d, 6, 128) && !s::usable_here(d, 6, 129), "BanItems");
    check(!s::usable_here(d, 7, 128), "AllowUseItem false");
    check(s::usable_here(d, 38, 128) && !s::usable_here(d, 999, 128), "map không có thì không");

    // revive_destinations: thay town của hunt-recovery.
    d.villages = {{6, {7800, 3400}}};
    d.maps[300] = map(300, "xoyogame");
    d.maps[343] = map(343, "fight", true);
    d.maps[24] = map(24, "faction");
    const auto from38 = s::revive_destinations(d, 38);
    check(from38.size() == 1 && from38[0].map == 6 && from38[0].at.x == 7800 && from38[0].at.y == 3400,
          "chết ở map 38 (fight) thì về NewbieVillages, không cần danh sách map");
    check(s::revive_destinations(d, 6).size() == 1 && s::revive_destinations(d, 24).size() == 1, "thành, map phái");
    check(s::revive_destinations(d, 300).empty() && s::revive_destinations(d, 343).empty() && s::revive_destinations(d, 999).empty(),
          "sự kiện, phụ bản, map không có: server xử lý riêng");
    d.duel.emplace().map = 343;
    check(s::revive_destinations(d, 343).size() == 1, "Du Long Các: phụ bản nhưng phải bấm về thành (KiemTheMobile#389)");
    d.duel.reset();
    d.villages.push_back({1, {3230, 3410}});
    check(s::revive_destinations(d, 38).size() == 2, "nhiều điểm thì trả hết (server chọn ngẫu nhiên)");

    std::cout << "survival-b4-criteria=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << "\n";
    return 1;
}
