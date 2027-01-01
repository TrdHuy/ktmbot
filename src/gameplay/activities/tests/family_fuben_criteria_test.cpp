// Tiêu chí xong của contract Vượt ải gia tộc (KiemTheMobile#395, AGENTS.md mục cùng tên). Máu trùm chép từ KT_CopyScenes/FamilyFuBen.xml: dữ liệu test.
#include "../contract/family_fuben.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static c::FamilyFubenDef def(std::int64_t grows = 0) {
    c::FamilyFubenDef d;
    d.min_level = 80; d.rounds_per_week = 2; d.map = 273;
    d.bosses = {{6754, {9843, 7615}, 600000, grows, true}, {6754, {13909, 5286}, 500000, grows, true}};
    return d;
}
static void week() {
    constexpr std::int64_t kDay = 24 * 3600000LL;
    const std::int64_t monday = 739613 * kDay;   // 29/12/2025, thứ Hai; server đếm từ 01/01/0001
    const auto w = a::family_fuben_week(monday);
    check(a::family_fuben_week(monday + 7 * kDay - 1) == w, "tới hết Chủ nhật vẫn là một tuần, dù đã sang năm mới");
    check(a::family_fuben_week(monday - 1) == w - 1 && a::family_fuben_week(monday + 7 * kDay) == w + 1, "0 giờ thứ Hai sang tuần");
}
static void left() {
    const auto d = def();
    check(a::family_fuben_left(d, {}) && a::family_fuben_left(d, {1}), "còn lượt");
    check(!a::family_fuben_left(d, {2}), "hết lượt trong tuần");
}
static void retry() {
    const a::FamilyFubenLoss lost{100, 200};
    check(a::family_fuben_may_retry({}, 100, 0, 20), "chưa thua");
    check(!a::family_fuben_may_retry(lost, 100, 239, 20) && a::family_fuben_may_retry(lost, 100, 240, 20), "trong ngày: mạnh hơn đủ phần trăm mới đi lại");
    check(a::family_fuben_may_retry(lost, 101, 100, 20), "hôm sau thì đi lại, không cần mạnh hơn");
    check(!a::family_fuben_may_retry(a::FamilyFubenLoss{100, 0}, 100, 1e9, 20) && a::family_fuben_may_retry(a::FamilyFubenLoss{100, 0}, 101, 0, 20), "không biết sức lúc thua thì chờ hôm sau");
}
static void fit() {
    const auto d = def();   // 5 người, 10 phút: 600.000 / 5 / 600 = 200 máu mỗi giây
    check(a::family_fuben_fit(d, 200, 5, 600000) && !a::family_fuben_fit(d, 199, 5, 600000), "tính theo trùm trâu nhất");
    check(!a::family_fuben_fit(def(20000), 200, 5, 600000) && a::family_fuben_fit(def(20000), 234, 5, 600000), "máu trùm tăng theo số người");
    check(!a::family_fuben_fit(d, 0, 5, 600000) && !a::family_fuben_fit(d, 1e9, 0, 600000) && !a::family_fuben_fit({}, 1e9, 5, 600000), "chưa đo sức, không người, không trùm");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"week", &week}, {"left", &left}, {"retry", &retry}, {"fit", &fit}})
        try { run(); std::cout << "family-fuben-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "family-fuben-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "family-fuben-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
