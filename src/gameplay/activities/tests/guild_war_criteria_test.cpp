// Tiêu chí xong của contract Tranh đoạt lãnh thổ (KiemTheMobile#398, AGENTS.md mục cùng tên). Mã map, tên lãnh thổ là dữ liệu test.
#include "../contract/guild_war.hpp"
#include <iostream>
#include <stdexcept>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
using P = a::GuildWarPhase;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
// Giờ máy chủ đếm từ 1/1/0001. 30/12/2026 là thứ Tư, ngày 739979 theo gói thật.
static constexpr std::int64_t minute = 60000, hour = 60 * minute, day = 24 * hour, saturday = 739982;

static c::GuildWarDef def() {
    c::GuildWarDef d;
    d.lands = {{1, 30, "Vân Trung Trấn", 3424, {{100, 100}}}, {7, 36, "Long Tuyền Thôn", 3424, {{100, 100}}}, {86, 86, "Thái Hành Cổ Kính", 3424, {{100, 100}}},
               {87, 87, "Đại Tán Quan", 3424, {{100, 100}}}, {100, 100, "Phong Lăng Độ", 3424, {{100, 100}}}};
    d.near = {{86, {87, 100, 999}}, {1, {7}}};
    d.days = {6, 7}; d.open = {20, 0};
    d.register_ms = 300000; d.war_ms = 3000000; d.last_ms = 300000; d.award_ms = 300000;
    return d;
}
static void hours() {
    auto d = def();
    const auto open = saturday * day + 20 * hour;
    check(!a::guild_war_open(d, open - a::kGuildWarEarlyMs - 1) && a::guild_war_open(d, open - a::kGuildWarEarlyMs) == open, "tới sớm một quãng");
    check(a::guild_war_open(d, open + 60 * minute - 1) == open && !a::guild_war_open(d, open + 60 * minute), "hết giờ nhận thưởng là hết");
    check(!a::guild_war_open(d, open - day) && !a::guild_war_open(d, open + 2 * day) && a::guild_war_open(d, open + day) == open + day, "chỉ thứ Bảy, Chủ nhật");
    const auto at = [&](std::int64_t m) { return a::guild_war_phase(d, open, open + m); };
    check(at(-1) == P::soon && at(0) == P::declare && at(5 * minute - 1) == P::declare && at(5 * minute) == P::fight, "tuyên chiến rồi đánh");
    check(at(50 * minute - 1) == P::fight && at(50 * minute) == P::last && at(55 * minute) == P::award && at(60 * minute) == P::none, "chặng cuối, nhận thưởng");
    d.open = {23, 30};
    check(a::guild_war_open(d, (saturday + 2) * day + 10 * minute) == (saturday + 1) * day + 23 * hour + 30 * minute, "qua nửa đêm vẫn là trận hôm trước");
    d.days = {};
    check(!a::guild_war_open(d, open), "không có ngày nào");
}
static void words() {
    const auto d = def();
    check(a::guild_war_notice("Lãnh thổ chiến đang bước vào thời kỳ tuyên chiến, hãy đến Quan Lãnh Thổ các thành để xác định mục tiêu chinh chiến!") == P::declare, "mở tuyên chiến");
    check(a::guild_war_notice("Lãnh thổ chiến đã bước vào thời kỳ Chinh Chiến,các Bang Hội hãy mau di chuyển tới địa điểm chiến đấu!") == P::fight, "vào trận");
    check(a::guild_war_notice("Tranh đoạt lãnh thổ đã tới hồi kết thúc! Hãy tới Quan Lãnh Thổ để nhận thưởng") == P::award, "hết trận");
    check(a::guild_war_notice("Tống Kim sắp bắt đầu") == P::none, "câu khác");
    const std::string say = "<color=#ff0>Bang hội đã Tuyên Chiến Thành công với lãnh thổ [Long Tuyền Thôn] !</color>";
    check(a::guild_war_declared(d, say) == 7, "đọc được lãnh thổ");
    check(a::guild_war_declared(d, "Mọi người tới [Long Tuyền Thôn] nhé") == 0 && a::guild_war_declared(d, "Bang hội đã Tuyên Chiến Thành công với lãnh thổ [Nơi lạ] !") == 0, "câu khác, tên lạ");
    check(a::guild_war_plain("<b><color=#00ff2a> Thiên Hạ </color></b>") == "Thiên Hạ", "bỏ thẻ màu");
}
static void choice() {
    const std::vector<int> order{1, 7, 86};
    check(a::guild_war_rivals("Vân Trung Trấn | Đã tuyên chiến:2") == 2 && a::guild_war_rivals("Vân Trung Trấn | Đã tuyên chiến:0") == 0 && a::guild_war_rivals("Ta sẽ quay lại sau!") == 0, "đọc số bang đã tuyên chiến");
    using M = std::map<int, int>;
    check(a::guild_war_choice(order, {{7, 0}, {1, 0}}, {}, 20) == 1 && a::guild_war_choice(order, {{7, 0}, {1, 0}}, {}, 21) == 7, "còn trống hết: mã bang liền nhau thì hai đất khác nhau");
    for (const std::int64_t guild : {20, 21, 22}) check(a::guild_war_choice(order, {{1, 1}, {7, 0}, {86, 1}}, {}, guild) == 7, "có bang nhắm rồi thì chọn đất trống");
    check(a::guild_war_choice(order, {{1, 2}, {7, 1}}, {}, 20) == 7, "hết đất trống thì tới chỗ ít bang nhất");
    check(a::guild_war_choice(order, {{7, 0}, {1, 0}}, {1}, 20) == 7, "thua đất nào thì đổi đất");
    check(a::guild_war_choice(order, {{7, 1}, {1, 0}}, {1}, 20) == 1, "đất trống đã thua vẫn hơn đất có bang khác");
    check(a::guild_war_choice(order, {{7, 1}, {1, 1}, {86, 2}}, {1}, 20) == 7 && a::guild_war_choice(order, {{7, 2}, {1, 1}}, {1}, 20) == 1, "hết đất trống: ít bang nhất, ngang nhau thì chưa thua trước");
    check(a::guild_war_choice(order, {{7, 1}, {1, 0}}, {1, 7}, 20) == 1 && a::guild_war_choice(order, M{{55, 0}}, {}, 20) == 0 && a::guild_war_choice(order, {}, {}, 20) == 0, "thua hết thì làm lại; không có chỗ nào");
    check(a::guild_war_turn(22) == 0 && a::guild_war_turn(23) == a::kGuildWarTurnMs && a::guild_war_turn(32) == 10 * a::kGuildWarTurnMs, "lượt theo mã bang");
    check(a::kGuildWarTurns * a::kGuildWarTurnMs < std::int64_t(def().register_ms) / 2, "lượt cuối vẫn còn nhiều giờ tuyên chiến");
    // Mười bang vào lần lượt, tám đất: tám bang đầu mỗi bang một đất, hai bang sau mới trùng, và không đất nào quá hai bang.
    std::vector<int> lands;
    M seen;
    for (int map = 1; map <= 8; ++map) { lands.push_back(map); seen[map] = 0; }
    for (int guild = 40; guild < 50; ++guild) {
        const int map = a::guild_war_choice(lands, seen, {}, guild * 3);
        check(seen[map] == (guild < 48 ? 0 : 1), "hết đất trống mới trùng");
        ++seen[map];
    }
    const auto d = def();
    check(a::guild_war_neighbours(d, {1, 86}, {}, 0) == std::vector<int>{87, 100} && a::guild_war_neighbours(d, {1, 86}, {}, 1) == std::vector<int>{100, 87}, "liền kề, xoay theo lượt, bỏ map không mở");
    check(a::guild_war_neighbours(d, {86}, {87}, 0) == std::vector<int>{100, 87} && a::guild_war_neighbours(d, {86}, {87}, 1) == std::vector<int>{100, 87}, "đất chưa có chủ trước");
    check(a::guild_war_neighbours(d, {86, 87}, {}, 0) == std::vector<int>{100}, "bỏ lãnh thổ đã có");
    check(a::guild_war_neighbours(d, {1}, {}, 0).empty() && a::guild_war_neighbours(d, {}, {}, 0).empty(), "chỉ có thôn thì không có liền kề");
}
static void target() {
    std::vector<a::GuildWarPillar> p{{{0, 0}}, {{1000, 0}}, {{1100, 0}}, {{3000, 0}}};
    auto t = a::guild_war_target(p, {3000, 0}, false);
    check(t && t->index == 0 && !t->hold, "chưa có trụ nào: trụ đầu tiên, đứng đâu cũng vậy");
    p[1].mine = true; t = a::guild_war_target(p, {0, 0}, true);
    check(t && t->index == 2 && !t->hold, "chiếm tiếp trụ gần trụ của mình");
    p[0].mine = p[2].mine = true;
    check(a::guild_war_target(p, {0, 0}, false)->index == 3, "đủ trụ mà còn giờ thì chiếm thêm");
    t = a::guild_war_target(p, {900, 0}, true);
    check(t && t->hold && t->index == 1, "chặng cuối đủ trụ thì giữ trụ gần nhất");
    p[3].mine = true; check(a::guild_war_target(p, {2900, 0}, false)->hold, "giữ hết thì đứng giữ");
    check(!a::guild_war_target({}, {0, 0}, false), "không có trụ");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"hours", &hours}, {"words", &words}, {"choice", &choice}, {"target", &target}})
        try { run(); std::cout << "guild-war-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "guild-war-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "guild-war-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
