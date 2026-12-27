// Tiêu chí xong của contract do-danh-vong trên config server thật (economy/AGENTS.md, mục "Đồ danh vọng"): GameData nạp từ
// thư mục resources/Config (tham số hoặc KTMBOT_SERVER_CONFIG); không có thì thoát 77 (CTest ghi bỏ qua). Chỉ build khi
// bật -DKTMBOT_REPUTE_CRITERIA=ON; PR cài đặt bỏ cờ. Mã ghi trong test (NPC 2711, ShopTab 37–48, ItemID 12440, DBID 101)
// là ca được giao, chép từ NPC/Common/QuanQuanNhu.lua và KT_Shop, không phải danh sách bot dùng.
#include "../contract/economy.hpp"
#include "../../../../libs/gametypes/src/contract/gamedata.hpp"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>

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

    // QuanQuanNhu.lua, lựa chọn 1: phái -> ShopTab.
    const std::map<int, int> expected{{1, 37}, {2, 38}, {3, 39}, {4, 41}, {11, 40}, {5, 43}, {6, 44}, {12, 42}, {7, 46}, {8, 45}, {9, 47}, {10, 48}};
    std::map<int, int> seen;
    std::map<int, int> maps;
    for (const auto& s : data->services(c::NpcServiceKind::shop)) {
        if (s.npc != 2711) continue;
        check(s.selections == std::vector<int>{1}, "Quân Nhu: lựa chọn 1");
        seen[s.faction] = s.shop;
        maps[s.map] = 0;
    }
    check(seen == expected, "Quân Nhu: mỗi phái một ShopTab đúng script");
    std::cout << "Quân Nhu 2711 ở " << maps.size() << " map\n";

    const auto offers = data->offers(12440);
    const auto it = std::find_if(offers.begin(), offers.end(), [](const c::ShopOffer& o) { return o.shop == 46 && o.offer == 1294; });
    check(it != offers.end() && it->repute == 101 && it->repute_level == 2 && it->faction == 7 && it->price == 1500 &&
          it->currency == "silver" && !it->other_limits, "1294: danh vọng 101 cấp 2, phái 7, 1500 bạc thường");
    check(data->offers(11961).empty(), "ShopTab 216–220 không NPC nào mở: không bán");

    // Cái Bang nam cấp 34, Nghĩa Quân cấp 2, ô bội trống, đứng ở map có Quân Nhu.
    e::GearShopping shop;
    shop.slots = {9};
    shop.map_hops = maps;
    shop.money = {{"silver", 1000000}, {"bound_silver", 0}};
    shop.allow_silver = true;
    shop.max_spend = 50000;
    shop.need = e::GearShopping::Need::repute;
    shop.repute = {{101, 2}};
    const auto pick = e::gear_to_buy(*data, {34, 7, 1, 4, 0}, {}, {}, shop);
    check(pick && pick->offer.npc == 2711 && pick->offer.shop == 46 && pick->offer.repute == 101 && pick->offer.repute_level <= 2,
          "Cái Bang cấp 34, Nghĩa Quân 2: mua bội danh vọng ở Quân Nhu");
    if (pick) std::cout << "mua bội: item " << pick->offer.item << " offer " << pick->offer.offer << " shop " << pick->offer.shop
                        << " map " << pick->offer.map << " giá " << pick->offer.price << "\n";
    shop.repute = {{101, 1}};
    check(!e::gear_to_buy(*data, {34, 7, 1, 4, 0}, {}, {}, shop), "Nghĩa Quân 1: chưa đủ mức");

    if (failures) { std::cerr << failures << " check(s) failed\n"; return 1; }
    std::cout << "economy_repute_real_config=PASS\n";
    return 0;
}
