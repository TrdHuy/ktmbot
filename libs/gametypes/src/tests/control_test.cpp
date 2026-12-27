// Test contract người điều khiển bot (KiemTheMobile#294): danh sách chặn, câu hiện cho người chơi, giới hạn.
#include "../contract/control.hpp"
#include "../contract/journal.hpp"
#include <iostream>
#include <set>
#include <string>

using namespace ktmbot::contracts;

// Đăng nhập, chọn/tạo/xóa role, đăng xuất, sang máy chủ khác, gói làm server đóng kết nối.
static_assert(control_packet_rule(20) == PacketRule::forbidden && control_packet_rule(22) == PacketRule::forbidden);
static_assert(control_packet_rule(98) == PacketRule::forbidden && control_packet_rule(104) == PacketRule::forbidden);
static_assert(control_packet_rule(1141) == PacketRule::forbidden && control_packet_rule(0xffff) == PacketRule::forbidden);
static_assert(control_packet_rule(-1) == PacketRule::forbidden && control_packet_rule(0x10000) == PacketRule::forbidden);
// Server không có chỗ xử lý nên đóng kết nối: báo chuyển máy chủ, đổi tên, lệnh giữa các máy chủ, nút mua gói đồng.
static_assert(control_packet_rule(14000) == PacketRule::forbidden && control_packet_rule(14001) == PacketRule::forbidden);
static_assert(control_packet_rule(10000) == PacketRule::forbidden && control_packet_rule(30767) == PacketRule::forbidden);
static_assert(control_packet_rule(50200) == PacketRule::forbidden);
// Sát hai đầu dải vẫn gửi; lệnh của người chơi có số lớn (32123, 40000 và từ 45001) cũng vậy.
static_assert(control_packet_rule(9999) == PacketRule::relay && control_packet_rule(30768) == PacketRule::relay);
static_assert(control_packet_rule(32123) == PacketRule::relay && control_packet_rule(40000) == PacketRule::relay);
static_assert(control_packet_rule(45001) == PacketRule::relay && control_packet_rule(50154) == PacketRule::relay);
// Session tự gửi: bỏ im lặng.
static_assert(control_packet_rule(23) == PacketRule::session_owned && control_packet_rule(106) == PacketRule::session_owned);
static_assert(control_packet_rule(105) == PacketRule::session_owned && control_packet_rule(124) == PacketRule::session_owned);
static_assert(control_packet_rule(123) == PacketRule::map_change);
// Danh sách chặn chứ không phải danh sách cho phép: chơi, mua bằng đồng, giao dịch, lệnh chưa biết đều được gửi.
static_assert(control_packet_rule(107) == PacketRule::relay && control_packet_rule(45009) == PacketRule::relay);
static_assert(control_packet_rule(128) == PacketRule::relay && control_packet_rule(172) == PacketRule::relay);
static_assert(control_packet_rule(50006) == PacketRule::relay && control_packet_rule(61234) == PacketRule::relay);
// Gói tự động không giữ quyền điều khiển mãi.
static_assert(control_packet_is_automatic(112) && control_packet_is_automatic(613) && control_packet_is_automatic(23));
static_assert(!control_packet_is_automatic(107) && !control_packet_is_automatic(45009) && !control_packet_is_automatic(50006));

int main() {
    int failures = 0;
    std::set<std::string_view> names;
    for (int i = 0; i <= int(ControlCode::not_controller); ++i) {
        const auto code = ControlCode(i);
        const auto name = control_code_name(code), text = control_code_text(code);
        bool ok = names.insert(name).second && name.empty() == (code == ControlCode::none) && text.empty() == name.empty();
        for (const char ch : name) ok = ok && ((ch >= 'a' && ch <= 'z') || ch == '_');
        for (const char ch : text) ok = ok && static_cast<unsigned char>(ch) >= 0x20 && ch != '"' && ch != '\\';   // đặt thẳng vào JSON
        if (!ok) { ++failures; std::cerr << "FAIL mã " << i << " '" << name << "'\n"; }
    }
    if (names.size() != kControlTexts.size()) { ++failures; std::cerr << "FAIL bảng câu có dòng thừa\n"; }
    for (const auto state : {ControlState::bot, ControlState::yielding, ControlState::human, ControlState::returning})
        if (control_state_name(state).empty()) ++failures;
    const auto line = classify_journal_line("bot-control=human bot=b1 by=10.0.0.5 waited-ms=120");
    if (line.kind != JournalKind::session || line.event != "bot-control") { ++failures; std::cerr << "FAIL loại nhật ký\n"; }
    if (failures) return 1;
    std::cout << "control-contract=PASS\n";
    return 0;
}
