// Tiêu chí xong của contract đánh người (KiemTheMobile#390, AGENTS.md mục "Đánh người").
#include "../contract/duel.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

namespace b = ktmbot::gameplay::combat;
using ktmbot::gameplay::DuelGoal;
using S = b::Strike;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }

static constexpr std::uint64_t now = 1000000;
static DuelGoal goal() { return {20, 1635, now + 1000, {}, 0, "song_jin"}; }
static b::DuelSelf me() { return {7, 1635, 5, 10, true}; }
static b::DuelTarget foe() { return {8, true, 5, 20, true}; }

static void allowed() {
    check(b::may_strike(goal(), true, me(), foe(), now) == S::yes, "trong trận, khác phe: được đánh");
    auto mob = foe(); mob.person = false; mob.mode = {};
    check(b::may_strike(goal(), true, me(), mob, now) == S::yes, "quái không có chế độ PK, chỉ xét phe");
}
static void permit() {
    check(b::may_strike({}, true, me(), foe(), now) == S::no_permit, "không có phép");
    auto g = goal(); g.event = 0;
    check(b::may_strike(g, true, me(), foe(), now) == S::no_permit, "phép không nói sự kiện nào");
    g = goal(); g.map = 0;
    check(b::may_strike(g, true, me(), foe(), now) == S::no_permit, "phép không nói map nào");
    g = goal(); g.until_ms = now + ktmbot::gameplay::kDuelLeaseMs + 1;
    check(b::may_strike(g, true, me(), foe(), now) == S::no_permit, "không nhận phép dài");
    g = goal();
    check(b::may_strike(g, true, me(), foe(), g.until_ms) == S::expired, "không giao lại thì phép tự hết");
}
static void left_battle() {
    check(b::may_strike(goal(), false, me(), foe(), now) == S::event_closed, "server báo hết sự kiện");
    auto s = me(); s.map = 23;
    check(b::may_strike(goal(), true, s, foe(), now) == S::wrong_map, "đã ra map khác, dù còn chế độ và phe cũ");
    for (int mode : {0, 1, 2, 3, 4, 6}) { s = me(); s.mode = mode; check(b::may_strike(goal(), true, s, foe(), now) == S::not_in_battle, "mình không ở chế độ chiến trường"); }
    s = me(); s.mode = {}; check(b::may_strike(goal(), true, s, foe(), now) == S::not_in_battle, "chưa biết chế độ của mình");
    s = me(); s.camp = -1; check(b::may_strike(goal(), true, s, foe(), now) == S::not_in_battle, "server đã bỏ phe của mình");
    s = me(); s.camp = {}; check(b::may_strike(goal(), true, s, foe(), now) == S::not_in_battle, "chưa biết phe của mình");
    s = me(); s.alive = false; check(b::may_strike(goal(), true, s, foe(), now) == S::down, "đang ngã");
}
static void target() {
    auto t = foe(); t.camp = 10; check(b::may_strike(goal(), true, me(), t, now) == S::same_side, "cùng phe");
    t = foe(); t.camp = -1; check(b::may_strike(goal(), true, me(), t, now) == S::target_not_in_battle, "người không thuộc phe nào");
    t = foe(); t.camp = {}; check(b::may_strike(goal(), true, me(), t, now) == S::target_not_in_battle, "chưa biết phe của họ");
    for (std::optional<int> mode : {std::optional<int>{}, std::optional<int>{0}, std::optional<int>{3}}) {
        t = foe(); t.mode = mode; check(b::may_strike(goal(), true, me(), t, now) == S::target_not_in_battle, "người không ở chế độ chiến trường");
    }
    t = foe(); t.alive = false; check(b::may_strike(goal(), true, me(), t, now) == S::target_down, "đã ngã");
    t = foe(); t.id = 7; check(b::may_strike(goal(), true, me(), t, now) == S::target_down, "chính mình");
}
static void peace() {
    check(!b::peace_due(me(), true, 1635), "đang trong trận: để yên");
    check(b::peace_due(me(), false, 1635) && b::peace_due(me(), false, 0), "sự kiện đã đóng mà còn chế độ chiến trường");
    auto s = me(); s.map = 23; check(b::peace_due(s, true, 1635), "ra map khác mà server quên trả");
    s.alive = false; check(!b::peace_due(s, true, 1635), "đang ngã thì chờ sống lại");
    for (std::optional<int> mode : {std::optional<int>{}, std::optional<int>{0}, std::optional<int>{1}, std::optional<int>{3}}) {
        s = me(); s.mode = mode; check(!b::peace_due(s, false, 0), "chế độ khác là do người chọn, không đụng vào");
    }
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"allowed", &allowed}, {"permit", &permit}, {"left-battle", &left_battle}, {"target", &target}, {"peace", &peace}})
        try { run(); std::cout << "duel-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "duel-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "duel-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
