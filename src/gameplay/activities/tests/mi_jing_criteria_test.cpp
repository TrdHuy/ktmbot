// Tiêu chí xong của contract Bí Cảnh (KiemTheMobile#392, AGENTS.md mục cùng tên). Máu quái chép từ KT_CopyScenes/MiJing.xml: dữ liệu test.
#include "../contract/mi_jing.hpp"
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static c::MiJingDef def(int mobs = 30) {
    c::MiJingDef d;
    d.min_level = 80; d.rounds_per_day = 2; d.duration_ms = 7200000; d.map = 343;
    for (int i = 0; i < mobs; ++i) d.foes.push_back({2038, {i + 1, 10}, 1675, 132, false});
    d.foes.push_back({21048, {900, 1}, 134000, 10520, true});
    return d;
}
static void day() {
    const auto d = def();
    check(a::mi_jing_left(d, {0, 0}) && a::mi_jing_left(d, {1, 1}), "còn lượt, mới hỏng một lần");
    check(!a::mi_jing_left(d, {2, 0}), "hết lượt trong ngày");
    check(!a::mi_jing_left(d, {0, a::kMiJingMisses}), "hẹn hỏng đủ số lần thì thôi tới mai");
}
static void fit() {
    const auto d = def();   // cấp 80: 1675 + 132 * 80 = 12.235 máu
    check(a::mi_jing_fit(d, 80, 12235.0 / 120, 120000) && !a::mi_jing_fit(d, 80, 101, 120000), "vừa đủ 120 giây");
    check(!a::mi_jing_fit(d, 90, 12235.0 / 120, 120000), "đội cao cấp hơn thì quái trâu hơn");
    check(!a::mi_jing_fit(d, 80, 0, 120000) && !a::mi_jing_fit(def(0), 80, 1e9, 120000), "chưa đo sức, không có quái thường");
}
static void share() {
    const auto d = def();
    for (int n : {1, 2, 4, 6}) {
        std::multiset<int> all;
        std::size_t least = 99, most = 0;
        for (int i = 0; i < n; ++i) {
            const auto part = a::mi_jing_share(d, i, n);
            least = std::min(least, part.size()); most = std::max(most, part.size());
            for (std::size_t k = 0; k < part.size(); ++k) {
                all.insert(part[k].at.x);
                check(k == 0 || part[k].at.x == part[k - 1].at.x + 1, "đoạn liền theo thứ tự trong file");
            }
        }
        check(all.size() == 30 && std::set<int>(all.begin(), all.end()).size() == 30 && *all.rbegin() == 30, "mỗi chỗ đúng một người, không có Tinh Anh");
        check(most - least <= 1, "chia đều");
    }
    check(a::mi_jing_share(d, 6, 6).size() == 30 && a::mi_jing_share(d, -1, 6).size() == 30 && a::mi_jing_share(def(2), 0, 3).size() == 2, "số lạ: cả danh sách");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"day", &day}, {"fit", &fit}, {"share", &share}})
        try { run(); std::cout << "mi-jing-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "mi-jing-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "mi-jing-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
