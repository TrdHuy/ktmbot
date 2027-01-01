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
    e.map = map; e.duration_ms = 5400000; e.enter = {50, 50};
    e.awards = {{true, 90, exp, 100, 5}, {true, 110, exp * 2, 200, 9}, {false, 90, exp / 4, 300, 2}};
    c::CampTask gong, boss, herb, herbs;
    gong.name = "Gõ chiêng (lần 1)"; gong.kind = c::CampTaskKind::summon; gong.foes = {{1, {10, 10}, 100, 10, false}, {1, {20, 10}, 100, 10, false}};
    boss.name = "Tiêu diệt Thủ Lĩnh"; boss.kind = c::CampTaskKind::boss; boss.foes = {{2, {30, 10}, hp, 0, true}}; boss.guards = {{3, {30, 20}, 777777777, 0, false}};
    herb.name = "Thu thập"; herb.kind = c::CampTaskKind::collect;
    herbs.name = "Thu thập hoa"; herbs.kind = c::CampTaskKind::collect;
    e.stages = {{{herb, herbs, gong}, {}, {}, {{9, {5, 5}, 999999999, 0, false}}}, {{boss}, {}, {}, {}}};
    return e;
}
static c::MilitaryCampDef def() {
    c::MilitaryCampDef d;
    d.min_level = 90; d.min_members = 4; d.rounds_per_day = 4; d.main_awards = 4; d.daily_silver = 4;
    d.events = {event(556, 1500000, 1000000), event(560, 3000000, 2000000), event(493, 3000000, 2000000)};
    return d;
}
static void week() {
    constexpr std::int64_t kDay = 24 * 3600000LL;
    const std::int64_t monday = 105713LL * 7 * kDay;   // giờ máy chủ tính từ 01/01/0001, một ngày thứ Hai
    const auto w = a::military_camp_week(monday);
    check(a::military_camp_week(monday + 7 * kDay - 1) == w && a::military_camp_week(monday - 1) == w - 1 && a::military_camp_week(monday + 7 * kDay) == w + 1, "0 giờ thứ Hai sang tuần");
}
static void strength() {
    const auto d = def();
    check(a::military_camp_level({90, 90, 91}) == 91 && a::military_camp_level({90, 92}) == 91 && a::military_camp_level({}) == 0, "cấp quái: trung bình đội, làm tròn lên");
    check(a::military_camp_hp(d.events[0], 90, 5) == 1000000 + 2 * (100 + 900), "trùm và quái của cơ quan, không tính quái thường của tầng, quái phụ của trùm");
    // 2 người, 45 phút: 2.002.000 / 2 / 2700 = 371 máu mỗi giây.
    check(a::military_camp_fit(d.events[1], {90, 371, 2}, 120000) && !a::military_camp_fit(d.events[1], {90, 370, 2}, 120000), "tính theo phần thời gian cho phép");
    check(!a::military_camp_fit(d.events[1], {90, 0, 2}, 120000) && !a::military_camp_fit(d.events[1], {90, 1e9, 0}, 120000), "chưa đo sức, không người");
    // Quái rơi món: đường máu gốc nên phần cố định âm. Mỗi người 5 món, mỗi con một món.
    auto e = event(1, 1, 1);
    c::CampTask tags;
    tags.kind = c::CampTaskKind::loot; tags.drop = 9; tags.items = {{3063, 5}}; tags.each_member = true;
    e.stages = {{{tags}, {}, {}, {{9, {5, 5}, -148500, 5140, false}, {9, {6, 6}, -148500, 5140, false}, {8, {7, 7}, 1, 0, false}}}};
    check(a::military_camp_hp(e, 90, 4) == 20 * 314100LL, "mỗi người đủ số: số con theo số người");
    e.stages[0].tasks[0].each_member = false;
    check(a::military_camp_hp(e, 90, 4) == 5 * 314100LL, "cả đội góp chung");
    // Cả đội dồn vào một con: 314.100 / 120 giây = 2617,5 máu mỗi giây cho cả đội.
    check(a::military_camp_fit(e, {90, 524, 5}, 120000) && !a::military_camp_fit(e, {90, 523, 5}, 120000), "quá 2 phút một quái thường là không nổi, dù còn nhiều giờ");
    check(!a::military_camp_focus(314100, 2618, 120000) && a::military_camp_focus(314100, 2617, 120000) && a::military_camp_focus(1, 0, 120000), "một mình hạ quá mốc thì cả đội dồn");
    auto strict = d;
    strict.min_members = 6;
    check(a::military_camp_people(d, 5) == 5 && a::military_camp_people(strict, 5) == 6 && a::military_camp_people(d, 1) == 4, "số người của khóa; server đòi nhiều hơn thì theo server");
}
static void rewards() {
    auto d = def();
    const auto& e = d.events[0];
    check(a::military_camp_reward(d, e, 109, 3) == a::CampReward{1500000, 100, 5, 0}, "bốn lượt đầu tuần: mức chính tuyến, dòng cấp cao nhất mà mình đạt tới");
    check(a::military_camp_reward(d, e, 110, 0).exp == 3000000, "đủ cấp thì lấy dòng cao hơn");
    check(a::military_camp_reward(d, e, 150, 4) == a::CampReward{375000, 300, 2, 0}, "lượt thứ năm: mức hằng ngày");
    check(a::military_camp_reward(d, e, 150, 7).silver == 300 && a::military_camp_reward(d, e, 150, 8).silver == 0 && a::military_camp_reward(d, e, 150, 8).exp == 375000, "mức hằng ngày chỉ có bạc ở bốn lượt");
    check(a::military_camp_reward(d, e, 89, 0) == a::CampReward{}, "không có dòng nào cho cấp này");
    d.events[0].stages[1].tasks[0].chest = 3;
    check(a::military_camp_reward(d, d.events[0], 90, 0).chests == 1, "rương chắc chắn được");
}
static void choices() {
    const auto d = def();
    using V = std::vector<int>;
    const auto pick = [&](const a::MilitaryCampRecord& record, double rate) { return a::military_camp_choices(d, record, 90, {90, rate, 2}, 120000, 20); };
    check(pick({}, 1e6) == V{1, 2, 0}, "nhiều thưởng trước, ngang nhau thì theo thứ tự trong file");
    check(pick({}, 200) == V{0}, "quá sức thì bỏ");
    check(pick({3, 0, {}}, 1e6).size() == 3 && pick({4, 0, {}}, 1e6).empty(), "lượt trong ngày tính chung mọi phó bản");
    check(pick({0, 0, {{560, 2e6}}}, 1e6) == V{2, 0} && pick({0, 0, {{560, 2e6}}}, 1.19e6) == V{2, 0}, "thua thì đổi sang phó bản khác");
    check(pick({0, 0, {{560, 2e6}}}, 1.2e6) == V{1, 2, 0}, "sức cả đội cao hơn hẳn thì thử lại");
    check(a::military_camp_may_retry({0, 0, {{560, 0}}}, 560, {90, 1, 1}, 20) && !a::military_camp_may_retry({0, 0, {{560, 0}}}, 560, {90, 0, 1}, 20), "lần thua chưa biết sức: có số đo là thử lại");
}
static void board() {
    const auto e = event(556, 1, 1);
    const auto b = a::military_camp_board(e, {"Tầng 1/2", "Thu thập hoa: mỗi người 5 Hoa, đã đủ 1/2 người", "Gõ chiêng (lần 1)"});
    check(b.stage == 0 && !b.done && b.tasks.size() == 2, "tầng và các nhiệm vụ đang làm");
    check(b.tasks.contains(1) && b.tasks.at(1) == "mỗi người 5 Hoa, đã đủ 1/2 người" && b.tasks.at(2).empty(), "tên nhiệm vụ này là phần đầu của tên kia");
    check(a::military_camp_board(e, {"Đã hoàn thành, sắp rời phụ bản."}).done, "xong phó bản");
    check(a::military_camp_board(e, {}).stage == -1 && a::military_camp_board(e, {"Tầng 3/3"}).stage == -1, "không đọc được");
    check(a::military_camp_count("cả đội Dây 2/6") == std::pair{2, 6} && a::military_camp_count("mỗi người 5 Hoa, đã đủ 1/2 người") == std::pair{1, 2} && !a::military_camp_count("còn 3 quái"), "a/b");
    check(a::military_camp_count("lượt 2/3, chọn một trong các số 5, 60, 7, đã chọn 2 người") == std::pair{2, 3}, "đoán số xui: lượt thứ mấy");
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
    for (auto [name, run] : {std::pair{"week", &week}, {"strength", &strength}, {"rewards", &rewards}, {"choices", &choices}, {"board", &board}, {"seats", &seats}, {"paths", &paths}})
        try { run(); std::cout << "military-camp-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "military-camp-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "military-camp-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
