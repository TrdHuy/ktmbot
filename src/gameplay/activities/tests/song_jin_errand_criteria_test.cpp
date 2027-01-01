// Tiêu chí xong của contract Thương Hội trong Tống Kim (KiemTheMobile#466, AGENTS.md mục "Tống Kim"). Mã quái, mã món, chỗ đứng là dữ liệu test.
#include "../contract/song_jin.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
constexpr std::int64_t kHour = 3600000, kDay = 24 * kHour, kMonday = 739000 / 7 * 7 * kDay;
constexpr int kCaptain = 11, kDeputy = 12, kGeneral = 13, kSoldier = 9;

static c::SongJinDef battle() {
    c::SongJinDef d; d.tier = 1; d.map = 1635; d.min_level = 1; d.max_level = 90;
    d.days = {1, 2, 3, 4, 5, 6, 7}; d.opens = {{11, 0}, {17, 0}, {23, 0}}; d.register_ms = 600000;
    d.doors = {{1, 1, a::kSongCamp, 1}, {2, 1, a::kJinCamp, 1}};
    d.foes = {{kSoldier, {100, 0}, a::kJinCamp}, {kCaptain, {500, 0}, a::kJinCamp}, {kCaptain, {900, 0}, a::kJinCamp}, {kGeneral, {50, 0}, a::kJinCamp, true, 600000},
              {kCaptain + 10, {10, 0}, a::kSongCamp}, {kDeputy, {20, 0}, a::kSongCamp}};
    return d;
}
static void chance() {
    const auto d = battle(); const auto at = [](int day, int hour, int minute = 0) { return kMonday + day * kDay + hour * kHour + minute * 60000LL; };
    check(a::song_jin_chance(d, at(0, 8), 0, 1, -1) == at(0, 11), "sáng thứ Hai: trận 11 giờ");
    check(a::song_jin_chance(d, at(0, 11, 9), 0, 1, -1) == at(0, 11) && a::song_jin_chance(d, at(0, 11, 10), 0, 1, -1) == at(0, 17), "trễ quá thì trận sau");
    check(a::song_jin_chance(d, at(0, 11, 5), 0, 1, at(0, 11)) == at(0, 17), "trận đã thôi thì trận sau");
    check(a::song_jin_chance(d, at(0, 12), 1, 1, at(0, 11)) == at(1, 11), "đủ số trận hôm nay: mai");
    check(a::song_jin_chance(d, at(0, 12), 1, 2, at(0, 11)) == at(0, 17), "còn suất hôm nay");
    check(a::song_jin_chance(d, at(0, 23, 30), 0, 1, -1) == at(1, 11), "hết trận hôm nay: mai");
    check(a::song_jin_chance(d, at(6, 20), 0, 1, -1) == at(6, 23) && !a::song_jin_chance(d, at(6, 23, 30), 0, 1, -1), "tối Chủ nhật: không sang tuần sau");
    auto some = d; some.days = {1, 3}; check(!a::song_jin_chance(some, at(0, 23, 30), 0, 1, -1) && a::song_jin_chance(some, at(1, 12), 0, 1, -1) == at(2, 11), "chỉ xét hôm nay và ngày mai");
    check(!a::song_jin_chance(d, at(0, 8), 0, 0, -1), "không được đi trận nào");
}
static void drops() {
    const auto d = battle();
    check(a::song_jin_drops(d, {kCaptain, kCaptain + 10}), "phe nào cũng có quái rơi món");
    check(!a::song_jin_drops(d, {kCaptain}), "vào phe Kim thì không có con nào của phe kia rơi");
    auto one = d; one.doors.pop_back(); check(a::song_jin_drops(one, {kCaptain}), "chỉ vào được phe Tống");
    check(!a::song_jin_drops(one, {kGeneral}), "tướng không tính");
    check(!a::song_jin_drops(d, {}), "không quái nào rơi");
    one.doors.clear(); check(!a::song_jin_drops(one, {kCaptain, kCaptain + 10}), "không có cửa vào");
}
static void post() {
    const auto d = battle();
    check(a::song_jin_post(d, a::kSongCamp, {0, 0}, {}, {}) == 0U, "không cần món: chỗ gần nhất, bỏ tướng");
    check(a::song_jin_post(d, a::kSongCamp, {0, 0}, {}, {kCaptain}) == 1U, "cần lệnh bài: chỗ có quái đó, dù xa hơn");
    check(a::song_jin_post(d, a::kSongCamp, {0, 0}, {1}, {kCaptain}) == 2U, "chỗ đó trống thì chỗ kế");
    check(a::song_jin_post(d, a::kSongCamp, {0, 0}, {1, 2}, {kCaptain}) == 0U, "hết chỗ thì đánh như thường");
    check(a::song_jin_post(d, a::kJinCamp, {0, 0}, {}, {kDeputy}) == 5U, "phe kia theo phe mình đang đứng");
    check(!a::song_jin_post(d, a::kSongCamp, {0, 0}, {0, 1, 2}, {}), "không còn chỗ nào");
}
static void move() {
    using M = a::SongJinMove;
    a::SongJinScene s; s.must = true; s.left_ms = 2400000;
    check(a::song_jin_move(s) == M::errand, "đường vắng: đi ngay khi trận bắt đầu");
    s.foes = 1; check(a::song_jin_move(s) == M::errand, "một người thì vẫn đi");
    s.foes = 2; check(a::song_jin_move(s) == M::fight, "phe kia đông hơn: đánh tiếp, chờ");
    s.friends = 1; check(a::song_jin_move(s) == M::errand, "có đồng minh đi cùng");
    s.friends = 0; s.waited_ms = a::kSongJinWaitMs; check(a::song_jin_move(s) == M::errand, "chờ đủ lâu thì đi");
    s.close = true; check(a::song_jin_move(s) == M::fight, "có người ở gần: đánh xong đã");
    s.left_ms = a::kSongJinLastMs; check(a::song_jin_move(s) == M::errand, "sắp hết trận: đi bằng mọi giá");
    s.must = false; check(a::song_jin_move(s) == M::fight, "việc trả được trong thành thì không liều");
    s.close = false; check(a::song_jin_move(s) == M::fight, "và không đi khi phe kia đông, dù chờ lâu");
    s.close = s.talking = true; check(a::song_jin_move(s) == M::errand, "đang nói chuyện thì nói cho xong");
}
static void take() {
    const std::map<int, int> need{{645, 2}};
    const int slots = a::kSongJinBagSlots;
    check(a::song_jin_take({645, 300, false}, 1, need), "món cần: một ô là nhặt");
    check(!a::song_jin_take({645, 300, false}, 0, need), "túi đầy");
    check(!a::song_jin_take({645, 300, true}, 9, need), "có người phe kia ở gần: không nhặt");
    check(!a::song_jin_take({645, a::kSongJinLootReach + 1, false}, 9, need), "xa quá");
    check(a::song_jin_take({7, 300, false}, slots + 3, need) && !a::song_jin_take({7, 300, false}, slots + 2, need), "món khác: chừa ô nhận thưởng và ô cho hai món còn thiếu");
    check(a::song_jin_take({7, 300, false}, slots + 1, {}) && !a::song_jin_take({7, 300, false}, slots, {}), "không thiếu gì: chừa ô nhận thưởng");
    check(!a::song_jin_take({645, 300, false}, slots, {{645, 0}}), "đủ rồi thì là món thường");
}
static void beyond() {
    check(!a::song_jin_beyond(1, 0) && a::song_jin_beyond(a::kSongJinTries, 0), "hai con không nổi thì thôi");
    check(!a::song_jin_beyond(5, 1), "hạ được một con thì còn làm");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"chance", &chance}, {"drops", &drops}, {"post", &post}, {"move", &move}, {"take", &take}, {"beyond", &beyond}})
        try { run(); std::cout << "song-jin-errand " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "song-jin-errand " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "song-jin-errand checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
