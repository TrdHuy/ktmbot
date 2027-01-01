// Tiêu chí xong của contract nhờ giúp, đi giúp qua chat (KiemTheMobile#468, AGENTS.md mục cùng tên): phần câu chữ. Tên người, map, quái là dữ liệu test.
#include "../contract/help_chat.hpp"
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

namespace g = ktmbot::gameplay;
namespace s = ktmbot::gameplay::social;
static unsigned checks = 0;
static void check(bool ok, const std::string& why) { ++checks; if (!ok) throw std::runtime_error(why); }
static std::size_t chars(const std::string& t) { std::size_t n = 0; for (unsigned char c : t) n += (c & 0xC0) != 0x80; return n; }

static g::HelpAsk bear() {
    g::HelpAsk a;
    a.target = "Hắc Hùng"; a.level = 65; a.hp = 800000; a.people = 4; a.at = {86, {5000, 3000}};
    return a;
}
static void ask() {
    const auto t = s::help_ask_text(bear(), 14 * 60 + 25);
    check(t == "Nhờ giúp: hạ Hắc Hùng cấp 65, 800.000 máu, cần thêm 4 người. Mình ở @GOTO_86_5000_3000, chờ tới 14:25. Tới nơi mình mời vào đội.", "câu mẫu");
    check(chars(t) <= s::kChatChars, "vừa ô nhập của client");
    check(s::help_ask_text(bear(), -1).find("chờ tới") == std::string::npos, "chưa biết giờ máy chủ");
    auto bad = bear(); bad.people = 0; check(s::help_ask_text(bad, 0).empty(), "không cần ai");
    bad = bear(); bad.at.map = 0; check(s::help_ask_text(bad, 0).empty(), "thiếu chỗ");
    const auto h = s::help_read(t);
    check(h && h->people == 4 && h->level == 65 && h->place && h->place->map == 86 && h->place->at.x == 5000 && h->place->at.y == 3000, "bot khác đọc được bằng đúng luật chung");
}
static void fold() {
    check(s::fold_text("  Giúp MÌNH với, Đại  hiệp ơi!!! ") == "giup minh voi dai hiep oi", "bỏ dấu, dấu câu, hoa thường");
    check(s::fold_text("Giu\xCC\x81p") == "giup" && s::fold_text("").empty(), "dấu rời; rỗng");
    check(s::word_text(" GIÚP Đỡ, bản-đồ! ") == "giúp đỡ bản đồ" && s::word_text("Giu\xCC\x81p") == "giúp" && s::word_text("Giup Voi") == s::fold_text("Giup Voi"), "giữ dấu");
}
static void understand() {
    // Câu thật, có dấu và không dấu. Câu không dấu mơ hồ thì nghiêng về nhận.
    for (const auto* t : {
        "giúp mình với", "giup minh voi", "GIÚP EM VỚI!!!", "Ai giúp mình đánh con boss này với", "cần giúp ở Phượng Tường", "bác nào rảnh giúp em một tay",
        "cứu với, bị quái vây", "nhờ giúp nhiệm vụ 342", "ai rảnh cứu mình cái", "anh em giúp tui với", "xin giúp đỡ", "help", "help me", "tới giúp mình với",
        "toi giup minh voi", "ai tới giúp em", "ai toi giup em", "ai tới giúp em với, bị vây rồi", "tới chỗ mình giúp với", "toi cho minh giup voi", "qua chỗ mình giúp cái",
        "qua cho minh giup cai", "giúp mình ở bản đồ Phục Ngưu Sơn", "giup minh o ban do phuc nguu son", "trời mưa to, ai giúp mình với", "mùa này quái đông, giúp em với",
        "mua nay quai dong giup em voi", "giúp mình ở chỗ bắc Phượng Tường", "giup minh cho bac phuong tuong", "xin bác giúp em với", "xin bac giup em voi",
        "các bạn giúp mình với", "ban nao giup minh voi", "giúp mình với, cảm ơn nhiều", "giup em voi cam on a", "đánh không được rồi, giúp với",
        "danh khong duoc roi giup voi", "mình cần giúp không ai tới à", "có ai giúp được không", "bị kẹt ở ải cần giúp với", "ai help mình với", "cuu em voi",
        "giúp phát đi mấy bác"})
        check(s::help_read(t).has_value(), std::string("phải nhận: ") + t);
    for (const auto* t : {
        "", "chào cả nhà", "ai đi Tiêu Dao Cốc không", "cần 2 người đi Tiêu Dao Cốc", "không cần giúp nữa", "khong can giup nua", "ko can giup dau",
        "xong rồi, cảm ơn đã giúp mình", "xong roi cam on da giup minh", "cảm ơn bác giúp em nãy giờ", "cam on bac giup em nha", "ai cần giúp thì gọi mình",
        "ai can giup thi goi minh", "ai cần giúp gọi mình", "có ai cần giúp không", "co ai can giup khong", "ai giúp gì không", "ai giup gi khong", "để mình giúp",
        "de minh giup", "để mình giúp em", "de minh giup em", "để mình giúp cho", "tôi giúp cho", "toi giup cho", "giúp mình ít bạc", "giup minh it bac",
        "cho bạc giúp em với", "xin bạc giúp em", "bán đồ giúp mình", "ban do giup minh", "giúp mình mua cái áo", "giup minh mua cai ao", "giupminh", "helper",
        "TieuLong ơi, mình tới giúp đây.", "TieuLong ơi, mình giúp được. Bạn bấm gửi vị trí vào kênh này nhé."})
        check(!s::help_read(t), std::string("không được nhận: ") + t);
    const std::string link = " <color=#3dfff9><link=\"GoTo_86_5000_3000\">[Phục Ngưu Sơn (250, 150)]</link></color>";
    check(!s::help_read("giup minh it bac" + link) && s::help_read("toi giup minh voi" + link), "tên map có dấu không làm câu thành có dấu");
    const auto h = s::help_read("giúp mình với <color=#3dfff9><link=\"GoTo_86_5000_3000\">[Phục Ngưu Sơn (250, 150)]</link></color> cần 2 người cấp 60");
    check(h && h->people == 2 && h->level == 60 && h->place && h->place->map == 86, "số người, cấp, vị trí");
    const auto plain = s::help_read("giúp mình với");
    check(plain && plain->people == 0 && plain->level == 0 && !plain->place, "không nói gì thêm");
    check(s::help_read("giúp em với, cần 20 người")->people == 0, "số không hợp lý thì bỏ");
    check(s::place_read("đây nè @GOTO_7_188_299 @GOTO_8_1_1")->map == 7 && !s::place_read("GoTo_7") && !s::place_read("ở Phượng Tường"), "vị trí");
}
static void answer() {
    for (const bool where : {false, true}) {
        const auto t = s::help_answer_text("TieuLong", where);
        check(s::help_answer_read(t) == "TieuLong", "đọc lại được tên");
        check(!s::help_read(t), "câu nhận lời không phải lời nhờ");
    }
    check(!s::help_answer_read("TieuLong ơi") && !s::help_answer_read("mình tới giúp đây"), "không đúng mẫu");
}
static void turn() {
    std::set<std::uint64_t> seen;
    for (std::int64_t role = 1; role <= 60; ++role) {
        const auto t = s::help_turn(role, "TieuLong", 0);
        check(t >= 2000 && t <= 12000 && t == s::help_turn(role, "TieuLong", 0), "2 tới 12 giây khi ở gần, không đổi");
        check(s::help_turn(role, "TieuLong", 3) == t + 18000 && s::help_turn(role, "TieuLong", 9) == t + 18000, "ở xa thì nhường người gần");
        check(s::help_turn(role, "TieuLong", -1) == t, "chưa biết chỗ");
        seen.insert(t);
    }
    check(seen.size() >= 5, "các bot không trả lời cùng lúc");
}
static void channel() {
    using C = s::ChatChannel;
    check(s::help_channel(true, true, 60, 0, 0, 0, 2) == C::guild && s::help_channel(false, true, 60, 0, 0, 0, 2) == C::family && s::help_channel(false, false, 60, 0, 0, 0, 2) == C::world, "câu đầu");
    check(!s::help_channel(true, true, 60, 1, s::kHelpWidenMs - 1, 0, 2) && s::help_channel(true, true, 60, 1, s::kHelpWidenMs, 1, 2) == C::world, "câu hai ở thế giới khi còn thiếu người");
    check(!s::help_channel(true, true, 60, 1, s::kHelpWidenMs, 2, 2) && !s::help_channel(true, true, 60, s::kHelpAskMax, 999999, 0, 2), "đủ người; đủ hai câu");
    check(!s::help_channel(false, false, 19, 0, 0, 0, 2) && s::help_channel(true, false, 19, 0, 0, 0, 2) == C::guild, "chưa đủ cấp chat thế giới");
}
int main() {
    int bad = 0;
    for (auto [name, run] : {std::pair{"ask", &ask}, {"fold", &fold}, {"understand", &understand}, {"answer", &answer}, {"turn", &turn}, {"channel", &channel}})
        try { run(); std::cout << "help-chat-criteria " << name << "=PASS\n"; }
        catch (const std::exception& e) { ++bad; std::cerr << "help-chat-criteria " << name << "=FAIL " << e.what() << "\n"; }
    std::cout << "help-chat-criteria checks=" << checks << " failed=" << bad << "\n";
    return bad ? 1 : 0;
}
