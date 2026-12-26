// Tiêu chí xong của contract trang-bi-theo-cap trên config server thật (economy/AGENTS.md, mục "Trang bị theo cấp"):
// các ca của tests/gear_criteria_test.cpp chạy với GameData nạp từ thư mục resources/Config (tham số hoặc
// KTMBOT_SERVER_CONFIG); không có thì thoát 77 (CTest ghi bỏ qua). Chỉ build khi bật -DKTMBOT_GEAR_CRITERIA=ON; PR cài đặt
// bỏ cờ. Mã ghi trong test (phái 7, map 6, các ItemID) là ca được giao, không phải danh sách bot dùng.
#include "../contract/economy.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace c = ktmbot::contracts;
namespace e = ktmbot::gameplay::economy;

static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }

int main(int argc, char** argv) {
    const char* env = std::getenv("KTMBOT_SERVER_CONFIG");
    const std::filesystem::path root = argc > 1 && *argv[1] ? argv[1] : env ? env : "";
    if (root.empty() || !std::filesystem::is_directory(root)) { std::cout << "bỏ qua: không có config server thật\n"; return 77; }
    std::string error;
    const auto data = ktmbot::gamedata::load_game_data(root, error);
    if (!data) { std::cerr << "FAIL: " << error << "\n"; return 1; }

    // Thú cưỡi (KiemTheMobile#287): config thật có Mã bài bán bằng bạc và nhanh hơn đi bộ.
    int horses = 0;
    for (const auto& item : data->items())
        if (item.genre == 1 && item.detail == 12 && item.ride_speed > 0)
            for (const auto& o : data->offers(item.id))
                if (o.currency == "silver") { ++horses; std::cout << "ngựa " << item.id << " +" << item.ride_speed << "% giá " << o.price << " bạc, map " << o.map << "\n"; }
    check(horses > 0, "có tiệm bán Mã bài bằng bạc");
    // Đổi bạc khóa lấy bạc thường: có Chủ Thương Hội ở thành có tiệm Ngựa; ngựa rẻ nhất vừa một phần 10.000.
    std::set<int> bank;
    for (int id : data->quests_of_kind(int(c::QuestKind::firm)))
        if (const auto* q = data->quest(id)) for (const auto& n : data->npcs(q->accept_npc)) bank.insert(n.map);
    e::GearShopping ride; ride.allow_silver = true; ride.max_spend = 50000;
    for (int m : bank) ride.map_hops[m] = 0;
    const auto cheap = e::cheapest_mount(*data, {50, 7, 1, 4, 0}, {}, ride);
    check(cheap && cheap->offer.currency == "silver" && cheap->offer.price == 2400, "ngựa rẻ nhất 2.400 bạc bán ở thành có Chủ Thương Hội");
    std::cout << "Chủ Thương Hội ở map"; for (int m : bank) std::cout << " " << m; std::cout << "\n";

    // Ca 1: Cái Bang (7) nhánh Chưởng Cái (1). Mọi nhánh của mọi phái đều có loại vũ khí từ WeaponLimit.
    const c::FactionRoute* palm = nullptr;
    for (const auto& f : data->factions())
        for (const auto& r : f.routes) {
            const auto cats = e::route_weapon_categories(*data, r);
            std::cout << "phái " << f.id << " nhánh " << r.id << " " << r.name << ": Category";
            for (int x : cats) std::cout << " " << x;
            std::cout << "\n";
            if (f.id > 0) check(!cats.empty(), "phái " + std::to_string(f.id) + " nhánh " + std::to_string(r.id) + " có loại vũ khí");
        }
    std::vector<c::FactionDef> factions = data->factions();
    for (const auto& f : factions) if (f.id == 7) for (const auto& r : f.routes) if (r.id == 1) palm = &r;
    check(palm != nullptr, "có Cái Bang nhánh 1");
    if (!palm) return 1;
    const auto cats = e::route_weapon_categories(*data, *palm);
    check(cats == std::set<int>{11}, "Chưởng Cái cần Category 11");
    const e::Wearer palm12{12, 7, 1, 4, 0}, palm27{27, 7, 1, 4, 0};
    check(e::better_equipment(*data, palm12, cats, {{1, 3737, 0, 3}, {2, 3727, 0, -1}}) ==
          std::vector<std::pair<std::int64_t, int>>{{2, 3}}, "cầm Đồng Kiếm: mặc Thô Bố Triền Thủ");
    e::GearShopping shop;
    shop.map_hops = {{6, 0}}; shop.money = {{"silver", 100}}; shop.allow_silver = true; shop.max_spend = 50000;
    shop.slots = {3};
    const auto weapon = e::gear_to_buy(*data, palm12, cats, {}, shop);
    check(weapon && weapon->offer.item == 3727 && weapon->offer.currency == "silver", "cấp 12 không vũ khí: mua Thô Bố Triền Thủ ở map 6");
    if (weapon) std::cout << "mua vũ khí: item " << weapon->offer.item << " npc " << weapon->offer.npc << " shop " << weapon->offer.shop << "\n";

    // Ca 2: bot nam cấp 27 mặc đồ cấp 1, túi có sáu món cấp 3.
    const std::vector<e::Gear> worn{{1, 3152, 0, 1}, {2, 3304, 0, 4}, {3, 3212, 0, 2}, {4, 3375, 0, 5}, {5, 3141, 0, 6}, {6, 3854, 0, 7}, {7, 3399, 0, 0}};
    auto bag = worn;
    for (auto [db, id] : std::vector<std::pair<std::int64_t, int>>{{11, 3154}, {12, 3306}, {13, 3214}, {14, 3377}, {15, 3143}, {16, 3856}, {17, 3401}, {18, 3153}})
        bag.push_back({db, id, 0, -1});
    check(e::better_equipment(*data, palm27, cats, bag) ==
          std::vector<std::pair<std::int64_t, int>>{{11, 1}, {13, 2}, {12, 4}, {14, 5}, {15, 6}, {16, 7}}, "thay sáu món cấp 3");
    check(e::surplus_equipment(*data, palm27, bag, {}).empty(), "không bán món tốt hơn món đang mặc");
    const auto* belt = data->item(3214);
    check(belt && belt->basic.size() == 1 && belt->basic[0].min[0] == 11 && belt->basic[0].max[0] == 15, "ListBasicProp của 3214");

    // Ca 4: ô thắt lưng trống ở map 6.
    auto empty_belt = worn;
    std::erase_if(empty_belt, [](const e::Gear& g) { return g.slot == 2; });
    shop.slots = {2};
    const auto buy = e::gear_to_buy(*data, palm27, cats, empty_belt, shop);
    check(buy && buy->offer.item == 3214 && buy->offer.shop == 11 && buy->offer.map == 6, "mua Thanh Thú Yêu Đái ở ShopID 11, map 6");
    if (buy) std::cout << "mua thắt lưng: item " << buy->offer.item << " npc " << buy->offer.npc << " shop " << buy->offer.shop
                       << " offer " << buy->offer.offer << "\n";
    auto bound = shop; bound.allow_silver = false; bound.money = {{"bound_silver", 100000}};
    check(!e::gear_to_buy(*data, palm27, cats, empty_belt, bound), "chỉ bạc khóa: không mua được ở cửa hàng trang bị cấp 1–5");

    if (failures == 0) std::cout << "economy_gear_real_config=PASS\n";
    return failures == 0 ? 0 : 1;
}
