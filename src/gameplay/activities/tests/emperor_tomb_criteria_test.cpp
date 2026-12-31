// Tiêu chí xong của contract Tần Lăng (KiemTheMobile#397, AGENTS.md mục cùng tên). Số chép từ EmperorTomb.xml và Activity.xml ngày 01/01/2027: dữ liệu
// test, không phải số bot dùng lúc chạy.
#include "../contract/emperor_tomb.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static constexpr std::int64_t kMinute = 60000, kHour = 60 * kMinute, kDay = 24 * kHour;

static c::EmperorTombDef server() {
    c::EmperorTombDef d;
    d.min_level = 100; d.duration_ms = 7200000; d.monster_level = 115; d.map = 1536; d.enter = {3991, 6362};
    d.opens_at = 18 * 60; d.open_ms = 22 * kHour;
    d.foes = {{2270, {6240, 5275}, 845440, 225, false}, {2427, {6569, 5274}, 845440, 225, false}, {2427, {6163, 3973}, 845440, 225, false},
              {2429, {5403, 2796}, 22222000, 3100, true}};
    return d;
}
static void cycle() {
    const auto d = server();
    const auto at = [&](std::int64_t day, std::int64_t in) { return a::emperor_tomb_cycle(d, day * kDay + in); };
    check(at(9, 18 * kHour) && at(9, 18 * kHour)->from == 9 * kDay + 18 * kHour && at(9, 18 * kHour)->left_ms == 22 * kHour, "vừa mở");
    check(!at(9, 18 * kHour - 1) && !at(9, 16 * kHour) && !at(9, 17 * kHour), "16:00 tới 18:00 là đóng");
    const auto night = at(10, 2 * kHour);
    check(night && night->from == 9 * kDay + 18 * kHour && night->left_ms == 14 * kHour, "qua nửa đêm vẫn là chu kỳ cũ");
    check(at(10, 16 * kHour - 1)->left_ms == 1, "sát giờ đóng");
    auto day = d;
    day.opens_at = 8 * 60; day.open_ms = 2 * kHour;
    check(a::emperor_tomb_cycle(day, 5 * kDay + 9 * kHour)->left_ms == 1 * kHour && !a::emperor_tomb_cycle(day, 5 * kDay + 10 * kHour), "đọc số của server, không viết cứng");
}
static void left() {
    const auto d = server();
    check(a::emperor_tomb_left(d, 0, 0) == 7200000 && a::emperor_tomb_left(d, 0, 7000000) == 200000 && a::emperor_tomb_left(d, 0, 9000000) == 0, "hết thời gian server cho");
    check(a::emperor_tomb_left(d, 30, 0) == 1800000 && a::emperor_tomb_left(d, 30, 1700000) == 100000 && a::emperor_tomb_left(d, 30, 1800001) == 0, "người vận hành cho ít hơn");
    check(a::emperor_tomb_left(d, 600, 0) == 7200000, "không bao giờ hơn server");
}
static void seconds() {
    check(a::emperor_tomb_seconds("TIME|7200") == 7200u && a::emperor_tomb_seconds("TIME|0") == 0u, "bảng của server");
    for (const char* bad : {"", "TIME|", "TIME|-5", "TIME|12x", "7200", "Đã kết thúc!"}) check(!a::emperor_tomb_seconds(bad), bad);
}
static void fit() {
    const auto d = server();   // 845440 + 225 * 115 = 871315
    check(a::emperor_tomb_fit(d, 7261, 120000) && !a::emperor_tomb_fit(d, 7260, 120000), "tính cả phần máu theo cấp, không tính trùm");
    check(!a::emperor_tomb_fit(d, 0, 120000) && !a::emperor_tomb_fit({}, 9999999, 120000), "chưa đo, không có quái: không đi");
}
static void spots() {
    const auto d = server();
    check(a::emperor_tomb_spots(d, 2427, {}).size() == 2 && a::emperor_tomb_spots(d, 2270, {}).size() == 1, "theo mã quái");
    check(a::emperor_tomb_spots(d, 2429, {}).empty(), "trùm không bao giờ là chỗ đánh");
    const auto clear = a::emperor_tomb_spots(d, 2427, {{{5403, 2796}, 1500, 0}});
    check(clear.size() == 1 && clear[0].at.x == 6569, "bỏ chỗ trong vòng của trùm");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"cycle", &cycle}, {"left", &left}, {"seconds", &seconds}, {"fit", &fit}, {"spots", &spots}})
        try { run(); std::cout << "emperor-tomb-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cout << "emperor-tomb-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "emperor-tomb-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad != 0;
}
