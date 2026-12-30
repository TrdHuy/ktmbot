// Tiêu chí xong của contract Thi đấu môn phái (KiemTheMobile#391, AGENTS.md mục cùng tên). Số chép từ KT_Battle/Faction_Battle.xml ngày
// 30/12/2026: dữ liệu test, không phải số bot dùng lúc chạy.
#include "../contract/faction_battle.hpp"
#include <iostream>
#include <stdexcept>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
using P = a::FactionBattlePhase;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static constexpr std::int64_t minute = 60000, hour = 60 * minute;

static void slot() {
    c::FactionBattleDef d;
    d.days = {2, 5}; d.open = {20, 0}; d.register_ms = 200000;
    const auto open = 20 * hour;
    check(a::faction_battle_slot(d, 2, open) == open && a::faction_battle_slot(d, 5, open) == open, "đúng ngày, đúng giờ mở");
    check(a::faction_battle_slot(d, 2, open - 5 * minute) == open && !a::faction_battle_slot(d, 2, open - 5 * minute - 1), "đi trước 5 phút");
    check(a::faction_battle_slot(d, 2, open + 199999) == open && !a::faction_battle_slot(d, 2, open + 200000), "hết báo danh thì thôi");
    check(!a::faction_battle_slot(d, 3, open) && !a::faction_battle_slot(d, 7, open), "ngày không có thi đấu");
    d.days.clear();
    check(!a::faction_battle_slot(d, 2, open), "không đọc được ngày");
}
static void board() {
    for (const char* name : {"Vòng PK Hỗn Chiến", "Thời gian tỉ thí còn:"}) {
        const auto b = a::faction_battle_board(name, "TIME|42");
        check(b.phase == P::fighting && b.seconds == 42, std::string("đang đánh: ") + name);
        check(a::faction_battle_board(name, "TIME|0").phase == P::waiting, "hết giây: thôi đánh");
    }
    check(a::faction_battle_board("Vòng PK Hỗn Chiến", "Kết Thúc Hỗn Chiến").phase == P::waiting, "hết hỗn chiến");
    for (const char* name : {"Pk tự do bắt đầu sau :", "Thời gian tìm cờ :", "Thời gian tìm cờ đã hết", "Tỉ thí sẽ bắt đầu sau:", "Thời gian chuẩn bị thi đấu",
                             "Thời gian đấu loại trực tiếp", "Thời gian tỉ thí đã kết thúc", "Thời gian thi đấu đã kết thúc"})
        check(a::faction_battle_board(name, "TIME|60").phase == P::waiting, std::string("chưa được đánh: ") + name);
    const auto b = a::faction_battle_board("Thời gian nhận thưởng:", "TIME|300");
    check(b.phase == P::award && b.seconds == 300, "nhận thưởng");
    for (const char* name : {"", "Tống Kim Công Báo", "Tiêu Dao Cốc (Dễ) - ải 3"})
        check(a::faction_battle_board(name, "TIME|60").phase == P::unknown, "không nhận ra thì không được đánh");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"slot", &slot}, {"board", &board}})
        try { run(); std::cout << "faction-battle-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "faction-battle-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "faction-battle-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
