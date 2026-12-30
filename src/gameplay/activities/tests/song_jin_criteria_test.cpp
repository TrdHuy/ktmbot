// Tiêu chí xong của contract Tống Kim (KiemTheMobile#390, AGENTS.md mục cùng tên). Số chép từ KT_Battle/Battle_SongJin_*.xml ngày 30/12/2026:
// dữ liệu test, không phải danh sách bot dùng lúc chạy.
#include "../contract/song_jin.hpp"
#include <iostream>
#include <stdexcept>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
using P = a::SongJinPhase;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static constexpr std::int64_t minute = 60000, hour = 60 * minute;

static c::SongJinDef def(int tier, int map, int low, int high) {
    c::SongJinDef d;
    d.tier = tier; d.map = map; d.min_level = low; d.max_level = high; d.days = {1, 2, 3, 4, 5, 6, 7};
    d.opens = {{11, 0}, {17, 0}, {19, 0}, {21, 0}, {23, 0}};
    d.register_ms = 600000; d.fight_ms = 2700000; d.award_ms = 900000; d.award_points = 1000;
    d.doors = {{2607, 23, 10, tier}, {2608, 23, 20, tier}};
    return d;
}
static void tier() {
    const std::vector<c::SongJinDef> all{def(1, 1635, 1, 90), def(2, 1641, 90, 210), def(3, 1642, 210, 210)};
    const auto at = [&](int level) { const auto* d = a::song_jin_tier(all, level); return d ? d->tier : 0; };
    check(at(57) == 1 && at(89) == 1 && at(91) == 2 && at(209) == 2, "đúng bậc");
    check(at(90) == 0 && at(210) == 0, "server cho vào mà không tính điểm: không đi");
    check(at(0) == 0 && !a::song_jin_tier({}, 57), "không có bậc nào");
}
static void slot() {
    auto d = def(1, 1635, 1, 90);
    check(!a::song_jin_slot(d, 3, 10 * hour + 50 * minute - 1) && a::song_jin_slot(d, 3, 10 * hour + 50 * minute) == 11 * hour, "mở báo danh 10 phút trước");
    check(a::song_jin_slot(d, 3, 11 * hour + 10 * minute - 1) == 11 * hour && !a::song_jin_slot(d, 3, 11 * hour + 10 * minute), "trễ 10 phút thì thôi");
    check(a::song_jin_slot(d, 7, 23 * hour) == 23 * hour && !a::song_jin_slot(d, 7, 12 * hour), "trận cuối ngày; giữa hai trận");
    d.days = {2, 5};
    check(!a::song_jin_slot(d, 3, 11 * hour) && a::song_jin_slot(d, 5, 11 * hour), "theo thứ trong config");
}
static void side() {
    auto d = def(1, 1635, 1, 90);
    check(a::song_jin_side(d, 4, std::pair{3, 1}) == a::kJinCamp && a::song_jin_side(d, 5, std::pair{0, 1}) == a::kSongCamp, "phe ít người hơn");
    check(a::song_jin_side(d, 4, std::pair{2, 2}) == a::kSongCamp && a::song_jin_side(d, 5, {}) == a::kJinCamp, "bằng nhau thì theo mã nhân vật");
    d.doors.pop_back();
    check(a::song_jin_side(d, 5, std::pair{9, 0}) == a::kSongCamp, "chỉ một phe có cửa");
    d.doors.clear();
    check(a::song_jin_side(d, 5, {}) == 0, "không có cửa báo danh");
}
static void board() {
    auto b = a::song_jin_board("Chiến trường sẽ bắt đầu sau:", "TIME|540", {"Báo Danh Tống : 3", "Báo Danh Kim : 2", ""});
    check(b.phase == P::waiting && b.seconds == 540 && b.score == -1, "đang chờ");
    b = a::song_jin_board("Tống Kim Công Báo", "TIME|2400", {"Giết Địch : 2", "Bị Giết : 1", "Tích Lũy : 315", "Hạng Hiện Tại :3", ""});
    check(b.phase == P::fighting && b.seconds == 2400 && b.score == 315, "đang đánh");
    b = a::song_jin_board("Tống Kim Công Báo", "Chiến trường đã kết thúc!", {"Tích Lũy : 1005"});
    check(b.phase == P::over && b.score == 1005, "hết giờ: thôi đánh");
    check(a::song_jin_board("Tống Kim Công Báo", "TIME|0", {}).phase == P::over, "còn 0 giây: thôi đánh");
    check(a::song_jin_board("Thời gian nhận thưởng còn :", "TIME|900", {""}).phase == P::over, "nhận thưởng");
    for (const char* name : {"", "Vòng PK Hỗn Chiến", "Tiêu Dao Cốc (Dễ) - ải 3"})
        check(a::song_jin_board(name, "TIME|60", {}).phase == P::unknown, "không nhận ra thì không được đánh");
    check(a::song_jin_board("Tống Kim Công Báo", "TIME|abc", {}).phase != P::fighting, "số giây hỏng");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"tier", &tier}, {"slot", &slot}, {"side", &side}, {"board", &board}})
        try { run(); std::cout << "song-jin-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "song-jin-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "song-jin-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
