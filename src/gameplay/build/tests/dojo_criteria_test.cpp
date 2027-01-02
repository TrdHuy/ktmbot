// Tiêu chí xong của rank_picks (contract Thiên Võ Đường, KiemTheMobile#517). Mã phái là dữ liệu test.
#include "../contract/build.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace g = ktmbot::gameplay;
namespace b = ktmbot::gameplay::build;
using V = std::vector<g::FactionPick>;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

int main() try {
    std::vector<c::FactionDef> f(3);
    for (std::size_t i = 0; i < f.size(); ++i) {
        f[i].id = int(i) + 1; f[i].routes.resize(2);
        f[i].routes[0].id = 1; f[i].routes[0].physical = true; f[i].routes[1].id = 2;
    }
    const V all{{1, 1}, {1, 2}, {2, 1}, {2, 2}, {3, 1}, {3, 2}};
    const auto second = [](std::size_t) { return std::size_t(1); };
    check(b::rank_picks(f, all, {3, 2, "role_id", 10}, second) == V{{3, 2}, {3, 1}, {1, 2}, {1, 1}, {2, 2}, {2, 1}}, "phái, nhánh chỉ định trước, rồi vòng lại");
    check(b::rank_picks(f, all, {0, 0, "physical", 11}, second) == V{{2, 1}, {2, 2}, {3, 1}, {3, 2}, {1, 1}, {1, 2}}, "phái ngẫu nhiên, nhánh ngoại công");
    check(b::rank_picks(f, all, {1, 0, "magic", 10}, second).front() == g::FactionPick{1, 2}, "nhánh nội công");
    check(b::rank_picks(f, all, {1, 0, "role_id", 11}, second).front() == g::FactionPick{1, 2} &&
          b::rank_picks(f, all, {1, 0, "role_id", 10}, second).front() == g::FactionPick{1, 1}, "nhánh theo mã nhân vật");
    std::size_t asked = 0;
    const auto r = b::rank_picks(f, {{1, 1}, {3, 1}}, {2, 7, "role_id", 11}, [&](std::size_t n) { asked = n; return std::size_t(0); });
    check(r == V{{1, 1}, {3, 1}} && asked == 2, "chỉ định không có trong among thì chọn như để 0");
    check(b::rank_picks(f, {}, {1, 1, "role_id", 1}, second).empty(), "không có bộ nào");
    std::cout << "build-dojo-criteria=PASS checks=" << checks << "\n";
    return 0;
} catch (const std::exception& e) { std::cerr << "build-dojo-criteria=FAIL " << e.what() << "\n"; return 1; }
