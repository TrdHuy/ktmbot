// Tiêu chí xong của contract luyện nghề, chế đồ (KiemTheMobile#331): điểm của bình, ruột của rương và luật rơi đọc từ config server thật. Chạy với
// -DKTMBOT_SERVER_CONFIG=<resources/Config>; không có tham số thì bỏ qua (mã 77).
#include "../contract/gamedata.hpp"
#include <algorithm>
#include <iostream>
#include <string>

using namespace ktmbot;
static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; } }

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]).empty()) { std::cout << "gamedata_energy_real_config: bỏ qua (không có KTMBOT_SERVER_CONFIG)\n"; return 77; }
    std::string error;
    auto data = gamedata::load_game_data(argv[1], error);
    if (!data) { std::cerr << "không nạp được config: " << error << "\n"; return 1; }
    auto energy = [&](int id, int gather, int make, int per_day) {
        const auto* i = data->item(id);
        check(i && i->energy.gather == gather && i->energy.make == make && i->energy.per_day == per_day, "điểm của bình " + std::to_string(id));
    };
    energy(508, 500, 0, 15); energy(509, 0, 500, 15); energy(348, 500, 0, 15); energy(351, 0, 500, 15);
    energy(265, 0, 0, 0);
    auto opens = [&](int box, int item) {
        const auto* i = data->item(box);
        check(i && i->opens.item == item && i->opens.count == 10, "rương " + std::to_string(box) + " mở ra 10 món " + std::to_string(item));
        const auto all = data->services(contracts::NpcServiceKind::consume);
        check(std::count_if(all.begin(), all.end(), [&](const auto& s) { return s.item == box && s.selections == std::vector<int>{1}; }) == 1, "mở rương bằng lựa chọn 1");
    };
    for (int k = 0; k < 4; ++k) { opens(301 + k, 265 + k); opens(311 + k, 275 + k); opens(321 + k, 285 + k); }
    // Mở rương ngẫu nhiên, lệnh bài (KiemTheMobile#438).
    const auto* box = data->item(335);
    check(box && box->random_box.free_slots == 6 && !box->random_box.per_day && !box->random_box.per_week && !box->opens.item, "rương thi đấu môn phái cần 6 ô");
    const auto uses = data->services(contracts::NpcServiceKind::consume);
    check(std::count_if(uses.begin(), uses.end(), [](const auto& s) { return s.item == 335 && s.selections == std::vector<int>{1}; }) == 1, "mở rương 335 bằng lựa chọn 1");
    for (int k = 0; k < 3; ++k) {
        const auto* i = data->item(338 + k);
        check(i && i->repute.points == (k == 0 ? 30 : k == 1 ? 60 : 100) && i->repute.per_day == 5 && !i->random_box.free_slots, "lệnh bài " + std::to_string(338 + k));
    }
    const auto* army = data->item(343);
    check(army && army->repute.points == 20 && army->repute.per_day == 0, "Lệnh Bài Nghĩa Quân: 20 điểm, không có trần");
    int tokens = 0;
    for (const auto& i : data->items()) tokens += i.repute.points > 0;
    std::cout << "lệnh bài đọc được=" << tokens << "\n";
    // Server có luật rơi (KiemTheMobile#330) thì mọi bình trong bảng phải đọc được điểm. Chưa có thì bảng rỗng, vẫn nạp được.
    const auto drop = data->energy_drop();
    for (const auto& t : drop.tiers) for (int id : t.items) { const auto* i = data->item(id); check(i && i->energy.gather + i->energy.make > 0, "bình rơi " + std::to_string(id)); }
    if (!drop.tiers.empty()) {
        check(drop.daily_limit > 0 && drop.elite_rate > 0 && drop.leader_rate > 0, "trần và tỉ lệ rơi");
        energy(16001, 10, 0, 0); energy(16006, 0, 50, 0); energy(16003, 100, 0, 0); energy(16008, 0, 200, 0);
    }
    std::cout << "gamedata_energy_real_config tiers=" << drop.tiers.size() << " failures=" << failures << "\n";
    return failures ? 1 : 0;
}
