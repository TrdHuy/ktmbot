// Tiêu chí xong của contract đi giúp người khác (KiemTheMobile#468, AGENTS.md mục cùng tên). Tên người, mã map, mã quái là dữ liệu test.
#include "../contract/help.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace g = ktmbot::gameplay;
namespace a = ktmbot::gameplay::activities;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static void verdict() {
    using V = a::HelpVerdict;
    a::HelpSelf me; me.rested = true; me.level = 60; me.margin = 5; me.max_hops = 3; me.per_person = 2; me.now = 100 * a::kHelpHourMs;
    a::HelpGround here; here.known = here.team = true; here.hops = 2; here.map_level = 60; here.strongest = 65;
    g::HelpCall call; call.who = "TieuLong"; call.at = g::HelpPlace{86, {1, 1}};
    check(a::help_verdict(me, call, here, {}) == V::go, "rảnh, đủ sức, tới được");
    auto m = me; m.rested = false; check(a::help_verdict(m, call, here, {}) == V::busy, "đang bận thì không bỏ dở");
    auto c = call; c.at.reset(); check(a::help_verdict(me, c, {}, {}) == V::ask_place, "chưa biết chỗ thì hỏi");
    check(a::help_verdict(m, c, {}, {}) == V::busy, "bận thì không hỏi");
    for (int i = 0; i < 5; ++i) {
        auto x = here;
        if (i == 0) x.known = false; else if (i == 1) x.copy_scene = true; else if (i == 2) x.team = false; else if (i == 3) x.hops.reset(); else x.map_level = 61;
        check(a::help_verdict(me, call, x, {}) == V::bad_map, "map không tới, " + std::to_string(i));
    }
    auto x = here; x.hops = 4; check(a::help_verdict(me, call, x, {}) == V::far, "xa quá");
    x = here; x.strongest = 66; check(a::help_verdict(me, call, x, {}) == V::too_strong, "quái của map quá sức");
    c = call; c.level = 66; check(a::help_verdict(me, c, here, {}) == V::too_strong, "con cần hạ quá sức");
    const auto ago = [&](std::uint64_t ms) { return me.now - ms; };
    check(a::help_verdict(me, call, here, {{"TieuLong", ago(1000)}}) == V::go && a::help_verdict(me, call, here, {{"TieuLong", ago(1000)}, {"TieuLong", ago(2000)}}) == V::often, "hai lần một giờ cho một người");
    check(a::help_verdict(me, call, here, {{"TieuLong", ago(a::kHelpHourMs)}, {"TieuLong", ago(2000)}}) == V::go, "quá một giờ thì thôi tính");
    check(a::help_verdict(me, call, here, {{"A", ago(1)}, {"B", ago(2)}, {"C", ago(3)}, {"D", ago(4)}}) == V::often, "bốn lần một giờ cho mọi người");
    check(a::help_verdict(me, call, here, {{"TieuLong", ago(5 * a::kHelpHourMs), true}}) == V::grudge && a::help_verdict(me, call, here, {{"A", ago(5 * a::kHelpHourMs), true}}) == V::go, "từng ngã vì người này");
    check(a::help_verdict(me, call, here, {{"TieuLong", ago(a::kHelpGrudgeMs), true}}) == V::go, "một ngày sau thì quên");
}
static void target() {
    const std::vector<a::HelpSight> seen{{1, 60, {100, 0}, 500, 500}, {2, 60, {900, 0}, 9000, 9000}, {3, 60, {200, 0}, 300, 500}, {4, 60, {1100, 0}, 1, 99999}, {5, 70, {10, 0}, 1, 99999}, {6, 60, {10, 0}, 0, 99999}};
    check(a::help_target(seen, {0, 0}, 65, 0) == 3, "con đang bị đánh; bỏ con ở xa, quá cấp, đã chết");
    const std::vector<a::HelpSight> fresh{seen[0], seen[1]};
    check(!a::help_target(fresh, {0, 0}, 65, a::kHelpFirstMs - 1) && a::help_target(fresh, {0, 0}, 65, a::kHelpFirstMs) == 2, "chờ người nhờ ra tay, lâu quá thì đánh con nhiều máu nhất");
    check(a::help_target({{1, 60, {300, 0}, 400, 500}, {2, 60, {200, 0}, 400, 500}}, {0, 0}, 65, 0) == 2, "bằng nhau thì con gần người nhờ");
    check(!a::help_target({}, {0, 0}, 65, 999999), "không có gì đánh");
}
static void end() {
    using E = a::HelpEnd;
    constexpr std::uint64_t max = 1200000;
    a::HelpTrip t; t.left = 1000; t.now = 1000 + a::kHelpTravelMs;
    check(a::help_end(t, max) == E::stay, "đang đi"); t.now += 1; check(a::help_end(t, max) == E::slow, "đi quá lâu");
    t.arrived = 10000; t.now = 10000 + a::kHelpJoinMs; check(a::help_end(t, max) == E::stay, "chờ vào đội"); t.now += 1; check(a::help_end(t, max) == E::not_joined, "không ai cho vào đội");
    t.joined = t.fought = 20000; t.now = 20000 + a::kHelpQuietMs; check(a::help_end(t, max) == E::stay, "vừa hết quái"); t.now += 1; check(a::help_end(t, max) == E::done, "xong việc");
    t.called = true; t.now = 21000; check(a::help_end(t, max) == E::called, "có hẹn của mình"); t.fighting = true; check(a::help_end(t, max) == E::stay, "đánh nốt con đang đánh");
    t.now = t.arrived + max + 1; check(a::help_end(t, max) == E::over, "hết giờ thì đi, kể cả đang đánh");
    t.gone = true; check(a::help_end(t, max) == E::gone, "người nhờ đi rồi"); t.down = true; check(a::help_end(t, max) == E::down, "ngã thì thôi");
    a::HelpTrip o; o.left = o.arrived = o.joined = o.fought = o.now = 1000; o.off = true; check(a::help_end(o, max) == E::off, "vừa tắt trên dashboard");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"verdict", &verdict}, {"target", &target}, {"end", &end}})
        try { run(); std::cout << "help-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "help-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "help-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
