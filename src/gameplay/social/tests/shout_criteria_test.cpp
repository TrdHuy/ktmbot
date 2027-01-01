// Tiêu chí xong của contract rao tìm tổ đội (KiemTheMobile#467, AGENTS.md mục cùng tên). Mã map, role là dữ liệu test.
#include "../contract/shout.hpp"
#include <climits>
#include <iostream>
#include <stdexcept>
#include <string>

namespace s = ktmbot::gameplay::social;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static std::size_t chars(const std::string& t) { std::size_t n = 0; for (unsigned char c : t) n += (c & 0xC0) != 0x80; return n; }
static bool has(const std::string& t, const std::string& part) { return t.find(part) != t.npos; }

static s::Shout xoyo() { return {"Tiêu Dao Cốc", 50, INT_MAX, 3, 341, {5000, 3000}, 14 * 60 + 25, 9}; }
static void text() {
    check(s::shout_text(xoyo()) == "Tiêu Dao Cốc tìm đội: cấp 50 trở lên, còn 3 chỗ. Hẹn ở @GOTO_341_5000_3000, 14:25 đi. Tới nơi mình mời vào đội.", "câu mẫu");
    auto x = xoyo();
    x.title = "Hải Tặc"; x.max_level = 59; x.leave_minute = 9 * 60 + 5;
    check(has(s::shout_text(x), "Hải Tặc tìm đội: cấp 50 tới 59,") && has(s::shout_text(x), "09:05 đi"), "khoảng cấp, giờ hai chữ số");
    x.min_level = 1; x.max_level = INT_MAX; x.leave_minute = -1;
    check(has(s::shout_text(x), "mọi cấp") && has(s::shout_text(x), "khoảng 9 phút nữa đi"), "mọi cấp; chưa biết giờ máy chủ");
    x.seats = -1;
    check(has(s::shout_text(x), "càng đông càng tốt") && !has(s::shout_text(x), "chỗ."), "không giới hạn người");
    for (const auto* title : {"Hải Tặc", "Tiêu Dao Cốc", "Bí Cảnh", "Quân doanh", "Hạ trùm chính tuyến", "Vượt ải gia tộc"}) {
        auto y = xoyo();
        y.title = title; y.min_level = 120; y.max_level = 129; y.map = 1234; y.at = {12345, 12345};
        check(!s::shout_text(y).empty() && chars(s::shout_text(y)) <= s::kChatChars, "vừa ô nhập của client");
    }
    auto bad = xoyo();
    bad.title = "Đội #1"; check(s::shout_text(bad).empty(), "server đổi #1 thành biểu cảm");
    bad.title = ""; check(s::shout_text(bad).empty(), "thiếu tên");
    bad = xoyo(); bad.map = 0; check(s::shout_text(bad).empty(), "thiếu chỗ hẹn");
}
static void read() {
    const auto h = s::shout_read(s::shout_text(xoyo()));
    check(h && h->title == "Tiêu Dao Cốc" && h->map == 341 && h->seats == 3, "đọc lại câu vừa viết");
    const auto sent = s::shout_read("Tiêu Dao Cốc tìm đội: cấp 50 trở lên, còn 1 chỗ. Hẹn ở <color=#3dfff9><link=\"GoTo_341_5000_3000\">[Phòng báo danh (250, 150)]</link></color>, 14:25 đi. Tới nơi mình mời vào đội.");
    check(sent && sent->title == "Tiêu Dao Cốc" && sent->map == 341 && sent->seats == 1, "dạng server gửi lại");
    auto many = xoyo(); many.seats = -1;
    check(s::shout_read(s::shout_text(many)) && s::shout_read(s::shout_text(many))->seats < 0, "không giới hạn người");
    for (const auto* t : {"", "ai đi tiêu dao cốc không", "Tiêu Dao Cốc tìm đội", "Hẹn ở @GOTO_341_5000_3000", "tìm đội: cấp 50 trở lên, còn 3 chỗ. Hẹn ở @GOTO_341_5000_3000"})
        check(!s::shout_read(t), "không đúng mẫu");
}
static void when() {
    constexpr std::uint64_t again = 300000;
    s::ShoutNow n;
    n.level = 50; n.role = 22; n.seats = 5; n.now = 1000000; n.since = 1000000; n.until = 1600000;
    check(s::shout_turn(22) == 0 && s::shout_turn(23) == s::kShoutTurnMs && s::shout_turn(32) == 10 * s::kShoutTurnMs, "lượt theo role");
    check(s::may_shout(n, again), "tới lượt thì rao ngay");
    auto x = n; x.role = 24; check(!s::may_shout(x, again), "chưa tới lượt");
    x.now += 2 * s::kShoutTurnMs; check(s::may_shout(x, again), "đã tới lượt");
    x.heard = true; check(!s::may_shout(x, again), "nghe đội khác rao rồi thì thôi");
    x = n; x.said = 1; x.last = n.now; x.now += again - 1; check(!s::may_shout(x, again), "chưa đủ 5 phút");
    x.now += 1; check(s::may_shout(x, again), "câu thứ hai");
    x.seats = 0; check(!s::may_shout(x, again), "đội đầy");
    x.seats = -1; check(s::may_shout(x, again), "không giới hạn người thì luôn còn chỗ");
    x.said = s::kShoutMax; check(!s::may_shout(x, again), "không quá hai câu");
    x = n; x.now = x.until - s::kShoutLastMs + 1; check(!s::may_shout(x, again), "sắp đi, không ai kịp tới");
    x = n; x.level = 19; check(!s::may_shout(x, again), "dưới cấp 20 không chat thế giới được");
    x.channel = s::ChatChannel::family; check(s::may_shout(x, again), "kênh gia tộc không đòi cấp");
}
static void seats() {
    constexpr std::uint64_t until = 600000, hold = 120000;
    check(s::takes_seat(1, 2, 0, until, hold) && s::takes_seat(3, 2, 0, until, hold) && !s::takes_seat(4, 2, 0, until, hold), "bốn bot vào, chừa hai chỗ");
    check(!s::takes_seat(4, 2, until - hold - 1, until, hold) && s::takes_seat(4, 2, until - hold, until, hold) && s::takes_seat(5, 2, until - 1, until, hold), "gần giờ đi thì lấp nốt");
    check(!s::takes_seat(6, 2, until - 1, until, hold) && s::takes_seat(5, 0, 0, until, hold), "đội đầy; không chừa");
    check(s::takes_seat(5, 2, 0, hold, hold), "giờ gom ngắn hơn phần cuối thì không chừa");
    check(s::waits_for_seat(5, {}, 2) && s::waits_for_seat(5, {3}, 2) && !s::waits_for_seat(5, {3, 4}, 2) && s::waits_for_seat(5, {6, 7, 8}, 2), "chỉ hai người ID nhỏ nhất chờ");
    check(!s::waits_for_seat(5, {}, 0), "không chừa thì không ai phải chờ");
}
static void swap() {
    check(s::seat_ask_text("TieuLong") == "Có bạn TieuLong xin vào mà đội đủ người rồi. Ai đổi đội được thì nhường một chỗ nhé, không ai nhường cũng không sao.", "câu nhờ nhường chỗ");
    check(s::seat_told_text("TieuLong") == "TieuLong ơi, mình nhường chỗ rồi. Bạn bấm xin vào đội lần nữa nhé.", "câu nhắn người xin");
    for (const auto* name : {"TieuLong", "Gió Lạnh", "", "a#1", "<b>"}) {
        const auto t = s::seat_ask_text(name);
        check(s::seat_ask_read(t) && chars(t) <= s::kChatChars && t.find_first_of("#<>@") == t.npos, "đọc lại được, tên lạ thì bỏ");
    }
    for (const auto* t : {"", "Có bạn TieuLong xin vào", "ai nhường một chỗ nhé", "TieuLong ơi, mình nhường chỗ rồi. Bạn bấm xin vào đội lần nữa nhé."})
        check(!s::seat_ask_read(t), "câu khác: không ai rời");
    check(!s::seat_ask_read(s::shout_text(xoyo())) && !s::shout_read(s::seat_ask_text("A")), "không lẫn với câu rao");
    const std::vector<std::int64_t> team{11, 16, 13, 12, 15, 14};
    check(s::seat_turn(16, 11, team) == s::kSeatTurnMs && s::seat_turn(15, 11, team) == 2 * s::kSeatTurnMs && s::seat_turn(12, 11, team) == 5 * s::kSeatTurnMs, "ID lớn nhường trước");
    check(s::seat_turn(15, 16, team) == s::kSeatTurnMs, "không kể đội trưởng");
    check(s::seat_turn(12, 11, team) + s::kSeatTurnMs <= s::kSeatAskMs, "đội trưởng chờ hết lượt của mọi người");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"text", &text}, {"read", &read}, {"when", &when}, {"seats", &seats}, {"swap", &swap}})
        try { run(); std::cout << "shout-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "shout-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "shout-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
