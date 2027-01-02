// Tiêu chí xong của đòn báo trước và chi phí chiêu cho mượn (contract Thiên Võ Đường, KiemTheMobile#517).
#include "../contract/blast.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace k = ktmbot::gameplay::combat;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static double apart(c::Point a, c::Point b) { return std::hypot(double(a.x - b.x), double(a.y - b.y)); }

static void blasts() {
    check(!k::read_blast(1, {0, 0}, 0, 1500, 10) && !k::read_blast(1, {0, 0}, 180, 0, 10), "khu vực thường không phải đòn báo trước");
    const auto b = k::read_blast(1, {1000, 1000}, 180, 1500, 10);
    check(b && b->boom_ms == 1510, "nổ sau Delay");
    const std::vector<k::Blast> one{*b};
    const auto any = [](c::Point) { return true; };
    check(k::blast_live(*b, 1510) && !k::blast_live(*b, 1510 + k::kBlastLateMs), "mất gói 50051 thì tự hết");
    check(k::in_blast({1180, 1000}, one, 100) && !k::in_blast({1000 + 181 + k::kBlastMargin, 1000}, one, 100) && !k::in_blast({1000, 1000}, one, 9000), "trong, ngoài, đã nổ");
    auto out = k::blast_exit({1000, 1000}, one, 100, any);
    check(out && !k::in_blast(*out, one, 100) && apart(*out, {1000, 1000}) < 180 + k::kBlastMargin + 20, "đứng giữa vệt: ra ngoài, không đi thừa");
    out = k::blast_exit({1100, 1000}, one, 100, any);
    check(out && out->x > 1200 && apart(*out, {1100, 1000}) < 80 + k::kBlastMargin + 20, "ra phía gần nhất");
    out = k::blast_exit({1100, 1000}, one, 100, [](c::Point p) { return p.x < 1000; });
    check(out && out->x < 1000 && !k::in_blast(*out, one, 100), "phía gần là tường thì ra phía khác");
    check(!k::blast_exit({1000, 1000}, one, 100, [](c::Point) { return false; }), "không có chỗ nào");
    out = k::blast_exit({2000, 2000}, one, 100, any);
    check(out && out->x == 2000 && out->y == 2000, "ở ngoài thì đứng yên");
    const std::vector<k::Blast> two{*b, *k::read_blast(2, {1300, 1000}, 180, 1500, 10)};
    out = k::blast_exit({1100, 1000}, two, 100, any);
    check(out && !k::in_blast(*out, two, 100), "không chạy từ vệt này sang vệt kia");
    check(k::crosses_blast({500, 1000}, {1500, 1000}, one, 100) && !k::crosses_blast({500, 500}, {1500, 500}, one, 100) && !k::crosses_blast({500, 1000}, {1500, 1000}, one, 9000),
          "đi xuyên vệt");
}
static void cost() {
    c::DojoDef d;
    d.skill_level = 10; d.max_mana_percent = 4; d.kits = {{9, 2, {169, 171}}};
    c::DojoState s;
    s.stage = 3; s.faction = 9; s.route = 2;
    check(k::trial_cost(d, nullptr, 169, 10, 150, 200) == 150, "không ở trong chuỗi");
    check(k::trial_cost(d, &s, 169, 10, 150, 200) == 0 && k::trial_cost(d, &s, 5, 1, 30, 200) == 30, "trong chuỗi: chiêu của bộ không tốn");
    s.stage = 0; s.fade = 50;
    check(k::trial_cost(d, &s, 169, 3, 150, 200) == 8 && k::trial_cost(d, &s, 169, 3, 3, 200) == 3 && k::trial_cost(d, &s, 169, 3, 150, 10) == 1, "sau bái sư: có trần");
    check(k::trial_cost(d, &s, 169, 0, 150, 200) == 150, "cấp đã học không thua cấp cho mượn");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"blasts", &blasts}, {"cost", &cost}})
        try { run(); std::cout << "combat-dojo-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "combat-dojo-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "combat-dojo-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
