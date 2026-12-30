// Tiêu chí xong của contract Du Long Các (KiemTheMobile#389, AGENTS.md mục cùng tên). Số chép từ KT_CopyScenes/YouLong.xml ngày 30/12/2026.
// Đây là dữ liệu test, bot đọc GameData::you_long() lúc chạy.
#include "../contract/you_long.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace c = ktmbot::contracts;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static c::YouLongDef server() {
    c::YouLongDef d;
    d.min_level = 50; d.fights_per_day = 20; d.ticket_item = 1026; d.idle_kick_ms = 360000;
    d.boss_hp = 10000; d.boss_hp_per_level = 1000; d.again_max = 3;
    return d;
}

static void winnable() {
    const auto d = server();
    check(a::you_long_boss_hp(d, 57) == 67000 && a::you_long_boss_hp(d, 60) == 70000, "máu theo cấp người vào");
    const auto can = [&](double rate, std::uint64_t limit = 120000) { return a::you_long_can_win(d, 57, rate, limit); };
    check(can(559) && !can(558), "luật 2 phút: cấp 57 cần 558,4 máu mỗi giây");
    check(!can(0) && !can(-1), "chưa đo sức: không vào");
    check(!a::you_long_can_win(d, 60, 559, 120000), "cấp cao hơn thì đối thủ trâu hơn");
    check(can(187, 3600000) && !can(186, 3600000), "nới hunt_max_kill_ms cũng không vượt được mốc server đưa ra");
    auto even = d;
    even.boss_hp = 60000; even.boss_hp_per_level = 0;
    check(a::you_long_can_win(even, 57, 500, 120000) && !a::you_long_can_win(even, 57, 499, 120000), "vừa đủ là được");
}

static void next() {
    const auto d = server();
    using Ask = a::YouLongAsk;
    const auto then = [&](int fights, int tickets, int again, bool go = true) { return a::you_long_next(d, {fights, tickets, again, go}); };
    check(then(1, 5, 0) == Ask::again && then(3, 3, 2) == Ask::again, "còn lần đánh lại: giữ danh sách");
    check(then(4, 2, 3) == Ask::fresh, "hết lần đánh lại: danh sách mới");
    check(then(1, 0, 0) == Ask::leave && then(1, 0, 3) == Ask::leave, "hết Chiến Thư: ra ngay");
    check(then(19, 5, 0) == Ask::again && then(20, 5, 0) == Ask::leave && then(21, 5, 0) == Ask::leave, "đủ lượt trong ngày: ra");
    check(then(1, 5, 0, false) == Ask::leave, "bị tắt, phải nhường hoặc không đủ sức: ra");
    auto changed = d;
    changed.fights_per_day = 2; changed.again_max = 0;
    check(a::you_long_next(changed, {1, 5, 0, true}) == Ask::fresh && a::you_long_next(changed, {2, 5, 0, true}) == Ask::leave, "đọc số của server, không viết cứng");
}

int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"winnable", &winnable}, {"next", &next}})
        try { run(); std::cout << "you-long-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "you-long-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "you-long-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
