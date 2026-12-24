// Tiêu chí xong của PR cài đặt module economy (contract B4, architecture §9): quy tắc thuần trong contract/economy.hpp.
// Chỉ build khi bật -DKTMBOT_B4_CRITERIA=ON; PR cài đặt bỏ cờ này. Giá trị kỳ vọng tính tay theo đúng công thức server
// dẫn trong contract (ItemValueCalculation, GetEnhItem, CalcMaxEnhanceTimes, IsCanUsing). Mã vật phẩm chỉ là dữ liệu
// test, không phải danh sách duyệt tay.
#include "../contract/economy.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace e = ktmbot::gameplay::economy;

static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

struct Data final : c::GameData {
    std::string sha = std::string(64, 'e');
    std::vector<c::Gate> gate_list;
    std::map<int, c::ItemDef> item_list;
    std::map<int, c::SkillDef> skill_list;
    std::vector<c::FactionDef> faction_list;
    std::vector<c::RecipeDef> recipe_list;
    std::map<int, std::vector<c::ShopOffer>> offer_list;
    c::EquipValueTable table;
    const std::string& source_sha() const override { return sha; }
    const c::MapInfo* map(int) const override { return nullptr; }
    std::vector<c::NpcSpot> npcs(int) const override { return {}; }
    const std::vector<c::Gate>& gates() const override { return gate_list; }
    std::vector<c::MonsterSpawn> spawns(int) const override { return {}; }
    const c::AttackSkill* basic_attack() const override { return nullptr; }
    std::vector<c::ShopOffer> offers(int item) const override { auto it = offer_list.find(item); return it == offer_list.end() ? std::vector<c::ShopOffer>{} : it->second; }
    const c::QuestDef* quest(int) const override { return nullptr; }
    std::vector<int> main_line() const override { return {}; }
    std::vector<c::FactionDef> factions() const override { return faction_list; }
    const c::SkillDef* skill(int id) const override { auto it = skill_list.find(id); return it == skill_list.end() ? nullptr : &it->second; }
    const c::ItemDef* item(int id) const override { auto it = item_list.find(id); return it == item_list.end() ? nullptr : &it->second; }
    std::vector<c::ItemDef> items() const override { std::vector<c::ItemDef> out; for (const auto& [id, i] : item_list) out.push_back(i); return out; }
    c::EquipValueTable equip_values() const override { return table; }
    std::vector<c::RecipeDef> recipes() const override { return recipe_list; }
};

static c::ItemDef gear(int id, int genre, int detail, int category, int level, std::int64_t value, std::vector<c::ItemRequirement> req = {}) {
    c::ItemDef i;
    i.id = id; i.genre = genre; i.detail = detail; i.category = category; i.level = level; i.value = value; i.requirements = std::move(req);
    i.price = 10;
    return i;
}

static Data make() {
    Data d;
    d.item_list[10] = gear(10, 1, 1, 16, 3, 100, {{6, 11}});          // chùy, chỉ phái 11
    d.item_list[11] = gear(11, 1, 1, 12, 3, 300);                     // kiếm
    d.item_list[12] = gear(12, 1, 1, 16, 7, 400, {{5, 20}});          // chùy cần cấp 20
    d.item_list[13] = gear(13, 1, 2, 0, 1, 10);                       // vũ khí xa, type_rate 50
    d.item_list[20] = gear(20, 1, 9, 0, 1, 50, {{8, 1}});             // mũ nữ
    d.item_list[21] = gear(21, 1, 9, 0, 1, 80);
    d.item_list[22] = gear(22, 4, 9, 0, 1, 80);
    d.item_list[22].magic = {{"lifemax_v", 3}};
    d.item_list[30] = gear(30, 1, 16, 0, 1, 10);                      // Ngũ Hành Ấn
    d.item_list[40] = gear(40, 1, 3, 0, 10, 1);
    d.item_list[41] = gear(41, 1, 3, 0, 10, 1); d.item_list[41].artifact = true;
    d.item_list[42] = gear(42, 1, 3, 0, 9, 1);
    d.item_list[43] = gear(43, 1, 3, 0, 6, 1);
    d.item_list[183] = gear(183, 18, 1, 0, 1, 100); d.item_list[183].particular = 1;
    d.item_list[184] = gear(184, 18, 1, 0, 2, 360); d.item_list[184].particular = 1;
    d.item_list[185] = gear(185, 18, 1, 0, 1, 999); d.item_list[185].particular = 2;
    d.table.type_rate = {{1, 400}, {2, 50}, {3, 100}, {9, 100}};
    d.table.level_rate = {{1, 100}, {3, 200}, {7, 100}};
    d.table.enhance_value = {{1, 400}, {2, 1000}};
    d.table.magic_position_rate = {{1, 100}};
    d.table.magic_value = {{{"lifemax_v", 3}, 300}};
    d.table.combine_source = {{"lifemax_v", 1}};
    d.table.combine_target = {{"lifemax_v", {100, 400}}};

    c::SkillDef s194; s194.id = 194; s194.damage = true; s194.target_enemy = true; s194.type = 1; s194.weapon_limit = 16;
    c::SkillDef s196; s196.id = 196; s196.type = 3;
    c::SkillDef s768; s768.id = 768; s768.damage = true; s768.target_enemy = true; s768.type = 1; s768.weapon_limit = 11;
    d.skill_list = {{194, s194}, {196, s196}, {768, s768}};
    c::FactionRoute mace; mace.id = 1; mace.skills = {194, 196, 768};
    c::FactionRoute hand; hand.id = 2; hand.skills = {196, 768};
    c::FactionDef f; f.id = 11; f.routes = {mace, hand};
    d.faction_list = {f};

    auto recipe = [](int id, int skill, int level, int cost, std::vector<c::ItemCount> in, std::vector<c::RecipeDef::Product> out) {
        c::RecipeDef r; r.id = id; r.skill = skill; r.skill_level = level; r.cost = cost; r.materials = std::move(in); r.products = std::move(out); return r;
    };
    d.recipe_list = {recipe(1286, 1, 1, 5, {{2384, 2}}, {{2385, 70, 1}, {2384, 30, 0}}),
                     recipe(1290, 1, 50, 0, {}, {{2385, 100, 0}}),
                     recipe(1291, 6, 1, 0, {{2385, 1}}, {{3787, 100, 0}}),
                     recipe(1300, 6, 5, 0, {}, {{3787, 100, 0}})};

    auto offer = [](int shop, int offer_id, int price, const char* currency, int discount = 0) {
        c::ShopOffer o; o.map = 6; o.npc = 6782; o.shop = o.tab = shop; o.offer = offer_id; o.item = 128; o.price = price;
        o.currency = currency; o.discount = discount; return o;
    };
    auto restricted = offer(50, 900, 0, "bound_silver"); restricted.restricted = true;
    auto barter = offer(51, 901, 0, "bound_silver"); barter.barter_item = 2384; barter.barter_count = 1;
    d.offer_list[128] = {offer(201, 821, 2, "bound_silver"), offer(21, 822, 1, "silver"), offer(202, 823, 2, "bound_silver", 50),
                         restricted, barter};
    return d;
}

int main() try {
    const auto d = make();
    const e::Wearer me{12, 11, 1, 2, 0};

    // can_wear: IsCanUsing.
    check(e::can_wear(d.item_list.at(10), me), "đúng phái thì mặc được");
    check(!e::can_wear(d.item_list.at(12), me), "thiếu cấp thì không");
    check(!e::can_wear(d.item_list.at(20), me), "khác giới tính thì không");
    check(e::can_wear(d.item_list.at(21), me), "không yêu cầu thì mặc được");
    check(!e::can_wear(d.item_list.at(183), me), "không phải trang bị thì không");

    // equip_slot: g_anEquipPos.
    check(e::equip_slot(d.item_list.at(10)) == 3 && e::equip_slot(d.item_list.at(13)) == 3, "vũ khí ở vị trí 3");
    check(e::equip_slot(d.item_list.at(21)) == 0 && e::equip_slot(d.item_list.at(30)) == 14, "mũ ở 0, Ngũ Hành Ấn ở 14");
    check(e::equip_slot(d.item_list.at(183)) == -1, "Huyền Tinh không mặc");

    // equip_value: ItemValueCalculation.
    check(e::equip_value(d, 10, 0) == 800, "100 * 200/100 * 400/100");
    check(e::equip_value(d, 10, 2) == 6400, "cộng enhance 400 + 1000 nhân 400/100");
    check(e::equip_value(d, 11, 0) == 2400, "kiếm");
    check(e::equip_value(d, 21, 0) == 80, "mũ level_rate 100");
    check(e::equip_value(d, 22, 0) == 393, "thuộc tính 300 và phần kết hợp floor(600 * 0.0225) = 13");
    check(e::equip_value(d, 30, 5) == 10, "DetailType > 11 trả value");
    check(e::equip_value(d, 9999, 0) == 0, "không có vật phẩm");

    // route_weapon_categories.
    check(e::route_weapon_categories(d, d.faction_list[0].routes[0]) == std::set<int>{16}, "nhánh chùy cần Category 16");
    check(e::route_weapon_categories(d, d.faction_list[0].routes[1]).empty(), "weapon_limit 11 và bị động không tính");

    // better_equipment.
    const std::vector<e::Gear> owned{{1, 11, 0, 3}, {2, 10, 0, -1}, {3, 12, 0, -1}, {4, 21, 0, -1}, {5, 22, 0, -1}, {6, 20, 0, -1}};
    using Picks = std::vector<std::pair<std::int64_t, int>>;
    check(e::better_equipment(d, me, {16}, owned) == Picks{{5, 0}, {2, 3}}, "vũ khí sai loại coi như 0, mũ trống lấy món giá trị cao nhất");
    check(e::better_equipment(d, me, {}, owned) == Picks{{5, 0}}, "không đòi loại vũ khí thì giữ kiếm giá trị cao hơn");

    // sellable, surplus_equipment.
    check(!e::sellable(d.item_list.at(30), 0, false), "Ngũ Hành Ấn không bán được");
    check(!e::sellable(d.item_list.at(10), 8, false) && e::sellable(d.item_list.at(10), 7, false), "cường hóa >= 8 không bán");
    check(!e::sellable(d.item_list.at(10), 0, true), "có hạn dùng không bán");
    const std::vector<e::Gear> bag{{2, 10, 0, 3}, {5, 22, 0, 0}, {1, 11, 0, -1}, {3, 12, 0, -1}, {4, 21, 0, -1}, {6, 20, 0, -1}, {7, 30, 0, -1}};
    check(e::surplus_equipment(d, me, bag, {}) == std::vector<std::int64_t>{4, 6}, "mũ kém hơn và mũ nữ là đồ thừa; đồ cần cấp cao giữ lại");
    check(e::surplus_equipment(d, me, bag, {20}) == std::vector<std::int64_t>{4}, "keep thì giữ");

    // max_forge, is_crystal, enhance_quote.
    check(e::max_forge(d.item_list.at(10)) == 4 && e::max_forge(d.item_list.at(43)) == 8 && e::max_forge(d.item_list.at(12)) == 12 &&
          e::max_forge(d.item_list.at(42)) == 14 && e::max_forge(d.item_list.at(40)) == 14 && e::max_forge(d.item_list.at(41)) == 16 &&
          e::max_forge(d.item_list.at(30)) == 0, "CalcMaxEnhanceTimes");
    check(e::is_crystal(d.item_list.at(183)) && !e::is_crystal(d.item_list.at(185)), "IsHuyenTinh");
    const auto q = e::enhance_quote(d, 10, 0, {183, 183, 184});
    check(q && q->money == 160 && q->prob == 38 && q->true_prob == 38, "cost 4 * 400, money 160, 560 / 1440");
    const auto full = e::enhance_quote(d, 21, 1, {184, 184, 184});
    check(full && full->money == 100 && full->true_prob == 120 && full->prob == 100, "tỉ lệ thật giữ trên 100");
    check(!e::enhance_quote(d, 10, 4, {183}), "đã tới cấp tối đa");
    check(!e::enhance_quote(d, 10, 0, {183, 185}), "có món không phải Huyền Tinh");
    check(!e::enhance_quote(d, 13, 0, {183}), "type_rate 50 chia nguyên 100 là 0 như server");

    // plan_craft.
    auto plan = e::plan_craft(d, 3787, 1, {}, {{2385, 1}}, false);
    check(plan.feasible && plan.missing.empty() && plan.steps.size() == 1 && plan.steps[0].recipe == 1291 && plan.steps[0].times == 1,
          "đủ nguyên liệu: một bước");
    plan = e::plan_craft(d, 3787, 2, {}, {{2385, 5}}, false);
    check(plan.feasible && plan.steps.size() == 1 && plan.steps[0].times == 2, "chế hai món");
    plan = e::plan_craft(d, 3787, 1, {}, {}, false);
    check(!plan.feasible && plan.steps.empty() && plan.missing.size() == 1 && plan.missing[0].item == 2385 && plan.missing[0].count == 1,
          "công thức tốn điểm không được phép, cấp chưa đủ: phải mua nguyên liệu");
    plan = e::plan_craft(d, 3787, 1, {}, {{2384, 2}}, true);
    check(plan.feasible && plan.steps.size() == 2 && plan.steps[0].recipe == 1286 && plan.steps[1].recipe == 1291, "nguyên liệu chế trước");
    plan = e::plan_craft(d, 3787, 1, {}, {}, true);
    check(!plan.feasible && plan.steps.empty() && plan.missing.size() == 1 && plan.missing[0].item == 2384 && plan.missing[0].count == 2,
          "không lặp lại vật phẩm đang lập");
    plan = e::plan_craft(d, 3787, 1, {{1, 50}}, {}, false);
    check(plan.feasible && plan.steps.size() == 2 && plan.steps[0].recipe == 1290, "đủ cấp thì chọn công thức Rate 100");
    plan = e::plan_craft(d, 3787, 1, {}, {{3787, 1}}, false);
    check(plan.feasible && plan.steps.empty() && plan.missing.empty(), "đã đủ thì không cần bước nào");
    plan = e::plan_craft(d, 9999, 1, {}, {}, true);
    check(!plan.feasible && plan.steps.empty() && plan.missing.empty(), "không có công thức");

    // cheapest_offer.
    const auto bound = e::cheapest_offer(d, 128, false);
    check(bound && bound->offer == 823, "giảm 50% thì rẻ nhất; bỏ restricted, bỏ đổi vật phẩm");
    const auto any = e::cheapest_offer(d, 128, true);
    check(any && any->offer == 823, "bằng giá thì bạc khóa trước");
    check(!e::cheapest_offer(d, 9999, true), "không ai bán");

    std::cout << "economy-b4-criteria=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << "\n";
    return 1;
}
