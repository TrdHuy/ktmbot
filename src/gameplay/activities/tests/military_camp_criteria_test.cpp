// Tiêu chí xong của contract Quân doanh (KiemTheMobile#396, AGENTS.md mục cùng tên). Mã map, quái, tên nhiệm vụ là dữ liệu test.
#include "../contract/military_camp.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static c::CampEvent event(int map, std::int64_t exp, std::int64_t hp) {
    c::CampEvent e;
    e.map = map; e.exp = exp; e.duration_ms = 5400000; e.enter = {50, 50};
    c::CampTask gong, boss, herb, herbs;
    gong.name = "Gõ chiêng (lần 1)"; gong.kind = c::CampTaskKind::summon; gong.foes = {{1, {10, 10}, 100, 10, false}, {1, {20, 10}, 100, 10, false}};
    boss.name = "Tiêu diệt Thủ Lĩnh"; boss.kind = c::CampTaskKind::boss; boss.foes = {{2, {30, 10}, hp, 0, true}};
    herb.name = "Thu thập"; herb.kind = c::CampTaskKind::collect;
    herbs.name = "Thu thập hoa"; herbs.kind = c::CampTaskKind::collect;
    e.stages = {{{herb, herbs, gong}, {}, {}, {{9, {5, 5}, 999999999, 0, false}}}, {{boss}, {}, {}, {}}};
    return e;
}
static c::MilitaryCampDef def() {
    c::MilitaryCampDef d;
    d.min_level = 90; d.min_members = 1; d.rounds_per_week = 2;
    d.events = {event(556, 1500000, 1000000), event(560, 3000000, 2000000), event(493, 3000000, 2000000)};
    return d;
}
static void week() {
    constexpr std::int64_t kDay = 24 * 3600000LL;
    const std::int64_t monday = 105713LL * 7 * kDay;   // giờ máy chủ tính từ 01/01/0001, một ngày thứ Hai
    const auto w = a::military_camp_week(monday);
    check(a::military_camp_week(monday + 7 * kDay - 1) == w && a::military_camp_week(monday - 1) == w - 1 && a::military_camp_week(monday + 7 * kDay) == w + 1, "0 giờ thứ Hai sang tuần");
}
static void choices() {
    const auto d = def();
    check(a::military_camp_hp(d.events[0], 90) == 1000000 + 2 * (100 + 900), "trùm và quái của cơ quan, không tính quái thường của tầng");
    // 2 người, 45 phút: 2.002.000 / 2 / 2700 = 371 máu mỗi giây.
    check(a::military_camp_fit(d.events[1], 90, 371, 2) && !a::military_camp_fit(d.events[1], 90, 370, 2), "tính theo phần thời gian cho phép");
    check(!a::military_camp_fit(d.events[1], 90, 0, 2) && !a::military_camp_fit(d.events[1], 90, 1e9, 0), "chưa đo sức, không người");
    auto strict = d;
    strict.min_members = 6;
    check(a::military_camp_people(d, 5) == 5 && a::military_camp_people(strict, 5) == 6 && a::military_camp_people(d, 1) == 1, "số người của khóa; server đòi nhiều hơn thì theo server");
    using V = std::vector<int>;
    check(a::military_camp_choices(d, {}, 90, 1e6, 2) == V{1, 2, 0}, "nhiều kinh nghiệm trước, ngang nhau thì theo thứ tự trong file");
    check(a::military_camp_choices(d, {}, 90, 200, 2) == V{0}, "quá sức thì bỏ");
    check(a::military_camp_choices(d, {{{560, 2}, {556, 1}}, {}}, 90, 1e6, 2) == V{2, 0}, "lượt tính riêng cho từng phó bản");
    check(a::military_camp_choices(d, {{{493, 1}}, {493}}, 90, 1e6, 2) == V{1, 0}, "đã thua thì thôi tới tuần sau, dù còn lượt");
}
static void board() {
    const auto e = event(556, 1, 1);
    const auto b = a::military_camp_board(e, {"Tầng 1/2", "Thu thập hoa: mỗi người 5 Hoa, đã đủ 1/2 người", "Gõ chiêng (lần 1)"});
    check(b.stage == 0 && !b.done && b.tasks.size() == 2, "tầng và các nhiệm vụ đang làm");
    check(b.tasks.contains(1) && b.tasks.at(1) == "mỗi người 5 Hoa, đã đủ 1/2 người" && b.tasks.at(2).empty(), "tên nhiệm vụ này là phần đầu của tên kia");
    check(a::military_camp_board(e, {"Đã hoàn thành, sắp rời phụ bản."}).done, "xong phó bản");
    check(a::military_camp_board(e, {}).stage == -1 && a::military_camp_board(e, {"Tầng 3/3"}).stage == -1, "không đọc được");
    check(a::military_camp_count("cả đội Dây 2/6") == std::pair{2, 6} && a::military_camp_count("mỗi người 5 Hoa, đã đủ 1/2 người") == std::pair{1, 2} && !a::military_camp_count("còn 3 quái"), "a/b");
    const auto g = a::military_camp_guess("từ 26 đến 50, lượt của [Tên [x]], đã đoán 2/6");
    check(g && g->from == 26 && g->to == 50 && g->who == "Tên [x]" && !a::military_camp_guess(""), "đoán số");
}
static void seats() {
    const auto s = a::military_camp_seat(20, {30, 10, 20});
    check(s.rank == 1 && s.people == 3, "theo role ID tăng dần");
    check(a::military_camp_seat(7, {}).people == 1 && a::military_camp_seat(7, {}).rank == 0, "một mình");
}
// Map 60 x 20 ô, tường dọc ở cột 20 và 40: ba phòng. Cổng 0 đưa phòng một sang phòng hai, cổng 1 phòng hai sang phòng ba.
static void paths() {
    c::MapInfo m;
    m.cell = 20; m.cols = 60; m.rows = 20; m.width = 1200; m.height = 400;
    m.walkable.assign(60 * 20, 1);
    for (int x : {20, 40}) for (int y = 0; y < 20; ++y) m.walkable[std::size_t(x * 20 + y)] = 0;
    const std::vector<c::CampPortal> doors{{{350, 200}, {450, 50}, true}, {{700, 350}, {1100, 50}, true}};
    const a::CampPaths p(m, doors, {});
    check(p.next({50, 50}, {150, 350}) == -1, "cùng phòng thì đi bộ");
    check(p.next({50, 50}, {500, 50}) == 0 && p.next({50, 50}, {1000, 50}) == 0 && p.next({500, 50}, {1000, 50}) == 1, "qua lần lượt từng cổng");
    check(!p.next({1000, 50}, {50, 50}), "cổng chỉ có một chiều");
    // Bẫy chắn ngang phòng một: phía sau bẫy không đi bộ tới được.
    const a::CampPaths trapped(m, doors, {{{200, 200}, 200, 1}});
    check(!trapped.next({20, 20}, {500, 50}), "không đi xuyên bẫy");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"week", &week}, {"choices", &choices}, {"board", &board}, {"seats", &seats}, {"paths", &paths}})
        try { run(); std::cout << "military-camp-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "military-camp-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "military-camp-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
