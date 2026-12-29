// Tiêu chí xong của contract Tiêu Dao Cốc (KiemTheMobile#387, AGENTS.md mục cùng tên). Số quái, máu, thời gian của 13 ải dễ chép từ
// KT_CopyScenes/XoYo.xml ngày 29/12/2026. Đây là dữ liệu test, không phải danh sách bot dùng lúc chạy.
#include "../contract/xoyo.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static c::XoyoStage stage(int map, int minutes, int monsters, std::int64_t boss_hp) {
    c::XoyoStage s;
    s.map = map; s.difficulty = 1; s.kill_only = true; s.duration_ms = std::uint64_t(minutes) * 60000;
    for (int i = 0; i < monsters; ++i) s.foes.push_back({2009, {i, i}, 5770, 225, false});
    s.foes.push_back({3223, {9, 9}, boss_hp, 0, true});
    return s;
}
static c::XoyoDef easy() {
    c::XoyoDef d;
    d.min_level = 50; d.rounds_per_day = 2; d.stages = 5; d.rewards[1] = {1, 1, 1, 1, 2};
    for (int twice = 0; twice < 2; ++twice)
        for (auto [map, minutes, monsters] : {std::tuple{298, 10, 45}, {299, 5, 32}, {300, 5, 32}, {301, 5, 29}, {302, 5, 30}})
            d.maps.push_back(stage(map, minutes, monsters, 398700));
    d.maps.push_back(stage(322, 5, 0, 1522000));
    d.maps.push_back(stage(323, 5, 0, 1322000));
    d.maps.push_back(stage(324, 5, 0, 1622000));
    return d;
}

static void estimate() {
    const auto d = easy();
    check(a::xoyo_stage_hp(d.maps[0], 57) == 1235475 && a::xoyo_stage_hp(d.maps[3], 57) == 937955, "tổng máu theo cấp cao nhất đội");
    const auto percent = [&](double rate, int level = 57) { return a::xoyo_pass_percent(d, 1, level, rate); };
    check(percent(3300) == 76, "6 bot mỗi bot 550: 10/13 ải, trượt ba ải chỉ có trùm");
    check(percent(2100) == 15, "6 bot mỗi bot 350: chỉ hai ải map 298");
    check(percent(1000) == 0 && percent(0) == 0 && percent(-5) == 0 && percent(5000) == 100, "hai đầu");
    check(percent(2700) == 46 && percent(2700, 50) > 46, "người cao cấp hơn làm quái trâu hơn");
    auto exact = d;
    exact.maps = {stage(323, 5, 0, 360000)};
    check(a::xoyo_pass_percent(exact, 1, 57, 1000) == 100 && a::xoyo_pass_percent(exact, 1, 57, 999) == 0, "tính cả 60 giây thêm, vừa đủ là qua");
    check(a::xoyo_pass_percent(d, 3, 57, 1e9) == 0, "độ khó không có ải");
    auto levers = d;
    for (auto& s : levers.maps) s.kill_only = false;
    check(a::xoyo_pass_percent(levers, 1, 57, 1e9) == 0, "ải có cơ quan, bẫy: coi như không qua");
}

static void people() {
    const auto d = easy();
    check(a::xoyo_people(d, 1, 57, 550, 50) == 6, "sức 550: 5 người mới qua 6/13 ải, cần 6");
    check(a::xoyo_people(d, 1, 57, 350, 50) == 0, "sức 350: đủ 6 người cũng không đi");
    check(a::xoyo_people(d, 1, 57, 350, 15) == 6 && a::xoyo_people(d, 1, 57, 5000, 100) == 1, "theo khóa phần trăm");
    check(a::xoyo_people(d, 1, 57, 0, 1) == 0, "chưa đo sức: không đi");
}

static void again() {
    const a::XoyoTeam lost{500, 340, {1, 2, 3, 4, 5, 6}};
    const auto may = [&](a::XoyoTeam now) { return a::xoyo_may_retry(lost, now, 20); };
    check(a::xoyo_may_retry({}, lost, 20), "chưa thua: được");
    check(!may(lost) && !may({500, 340, {6, 5, 4, 3, 2, 1}}), "đúng đội, đúng sức cũ: không");
    check(!may({599, 340, lost.members}) && may({600, 340, lost.members}), "mạnh hơn đủ 20 % mới được");
    check(!may({500, 346, lost.members}), "chỉ lên vài cấp, sức đo như cũ: không");
    check(may({500, 346, {1, 2, 3, 4, 5, 7}}) && !may({500, 340, {1, 2, 3, 4, 5, 7}}) && !may({500, 330, {1, 2, 3, 4, 5, 7}}), "người khác vào thay phải làm đội cao cấp hơn");
    const std::optional<a::XoyoTeam> few = a::XoyoTeam{500, 170, {1, 2, 3}};
    check(a::xoyo_may_retry(few, {400, 165, {1, 2, 3, 4}}, 20) && !a::xoyo_may_retry(few, {500, 110, {1, 2}}, 20), "đông hơn thì được, ít hơn thì không");
}

static void second_round() {
    const auto d = easy();
    using R = a::SecondRound;
    const auto left = [&](int rounds, int passed, R rule) { return a::xoyo_round_left(d, 1, {rounds, passed}, rule); };
    for (auto rule : {R::rewarded, R::always, R::never}) check(left(0, 0, rule) && !left(2, 0, rule), "lượt đầu luôn được, hết 2 lượt thì thôi");
    check(left(1, 0, R::rewarded) && left(1, 4, R::rewarded) && !left(1, 5, R::rewarded), "đã qua 5 ải: lượt hai không còn thưởng");
    check(left(1, 5, R::always) && !left(1, 0, R::never), "always, never");
    auto fixed = d;
    fixed.rewards[1] = {1, 1, 1, 1, 2, 1};
    check(a::xoyo_round_left(fixed, 1, {1, 5}, R::rewarded), "đọc bảng thưởng của server, không viết cứng số 5");
}

static void meeting() {
    constexpr std::uint64_t minute = 60000, hour = 60 * minute;
    const auto at = [&](std::uint64_t now) { return a::xoyo_meeting(now, hour, 15 * minute, 10 * minute); };
    check(!at(0) && !at(15 * minute - 1) && at(15 * minute) == 25 * minute && at(25 * minute - 1) == 25 * minute && !at(25 * minute), "phút 15 tới 25");
    check(at(7 * hour + 20 * minute) == 7 * hour + 25 * minute, "nhịp nào cũng vậy");
    for (std::uint64_t m = 0; m < 60; ++m) if (m < 10 || (m >= 30 && m < 40)) check(!at(5 * hour + m * minute), "không trùng Hải Tặc, hạ trùm");
    check(a::xoyo_meeting(2 * hour + 58 * minute, hour, 55 * minute, 10 * minute) == 3 * hour + 5 * minute &&
          a::xoyo_meeting(3 * hour + 2 * minute, hour, 55 * minute, 10 * minute) == 3 * hour + 5 * minute, "giờ hẹn vắt qua nhịp sau");
}

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"estimate", &estimate}, {"people", &people}, {"again", &again}, {"second-round", &second_round}, {"meeting", &meeting}})
        try { run(); std::cout << "xoyo-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "xoyo-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "xoyo-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
