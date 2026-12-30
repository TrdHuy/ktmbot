// Tiêu chí xong của contract Bạch Hổ Đường (KiemTheMobile#394, AGENTS.md mục cùng tên). Số chép từ config server: dữ liệu test.
#include "../contract/bai_hu_tang.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
constexpr std::int64_t kMinute = 60000, kDay = 1440 * kMinute;

static c::BaiHuDef def() {
    c::BaiHuDef d;
    d.register_at = {530, 710, 890, 1190}; d.register_ms = 600000;   // 08:50, 11:50, 14:50, 19:50
    d.doors = {{225, 2658, {1}, 229, 60, 89}, {225, 2655, {1}, 226, 60, 89}, {233, 2655, {1}, 234, 90, 200}};
    return d;
}
static void times() {
    const auto d = def();
    const auto left = [&](std::int64_t ms) { return a::bai_hu_register_left(d, 700 * kDay + ms); };
    check(!left(530 * kMinute - 1) && left(530 * kMinute) == 600000 && left(539 * kMinute) == 60000 && !left(540 * kMinute), "mở 08:50, đóng 09:00");
    check(left(1190 * kMinute) == 600000 && !left(0) && !left(12 * 60 * kMinute), "cả bốn lần trong ngày, đúng 12 giờ là đã đóng");
    auto late = d; late.register_at = {1435};
    check(a::bai_hu_register_left(late, 700 * kDay + 2 * kMinute) == std::uint64_t(3 * kMinute), "vắt qua nửa đêm");
}
static void door() {
    const auto d = def();
    check(a::bai_hu_door(d, 60)->map == 226 && a::bai_hu_door(d, 89)->map == 226 && a::bai_hu_door(d, 90)->map == 234, "mọi bot cùng một cửa, đúng khoảng cấp");
    check(!a::bai_hu_door(d, 59) && !a::bai_hu_door(d, 201), "ngoài khoảng cấp");
}
static void again() {
    const a::BaiHuTeam lost{500, 6};
    check(a::bai_hu_may_retry({}, {0, 1}, 20), "chưa thua: được, kể cả chưa đo sức");
    check(!a::bai_hu_may_retry(lost, {599, 6}, 20) && a::bai_hu_may_retry(lost, {600, 6}, 20) && a::bai_hu_may_retry(lost, {600, 2}, 20), "mạnh hơn đủ 20 %");
    check(a::bai_hu_may_retry(a::BaiHuTeam{500, 3}, {400, 4}, 20) && !a::bai_hu_may_retry(lost, {500, 5}, 20), "đông hơn");
    check(!a::bai_hu_may_retry(a::BaiHuTeam{0, 6}, {0, 6}, 20) && a::bai_hu_may_retry(a::BaiHuTeam{0, 6}, {1, 6}, 20), "chết trước khi gặp trùm");
}
static void retreat() {
    c::BaiHuStage s;
    s.exit = {4240, 2116};
    s.foes = {{2660, {9000, 9000}, 1000, 300, false}, {2661, {2684, 1441}, 10000, 100000, true}, {2661, {1969, 943}, 10000, 100000, true}};
    const auto far = a::bai_hu_retreat(s, {4200, 2100}), out = a::bai_hu_retreat(s, {2000, 900});
    check(far.x == 1969 && far.y == 943 && out.x == 4240 && out.y == 2116, "chỗ xa kẻ đánh nhất, không tính chỗ quái thường");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"times", &times}, {"door", &door}, {"again", &again}, {"retreat", &retreat}})
        try { run(); std::cout << "bai-hu-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "bai-hu-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "bai-hu-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
