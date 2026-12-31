#pragma once
// Nhận thư có quà (contract KiemTheMobile#454). Luật ở ../AGENTS.md, mục cùng tên. Người làm là make_gifts (gifts.hpp).
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace ktmbot::gameplay::activities {
// Server không báo có thư mới, nên hỏi lại hộp thư cách nhau từng này ms.
inline constexpr std::uint64_t kMailRecheckMs = 30 * 60 * 1000;
// Server bỏ qua, không trả lời, khi hai gói thư cách nhau dưới 500 ms (KTGlobal.LimitMailCheckTick). Chừa thêm độ trễ mạng.
inline constexpr std::uint64_t kMailGapMs = 1000;

// Đọc trả lời của gói nhận (367), dạng "mã:role:thư". given: 1. bag_short: -125. refused: mọi mã âm khác. malformed: không đúng dạng, sai
// role hoặc sai thư (không tính là trả lời).
enum class MailReply : int { given, bag_short, refused, malformed };
[[nodiscard]] MailReply read_mail_reply(std::int64_t role, std::int64_t mail, std::string_view body);

// Số ô túi cần cho các món trong thư: mỗi dòng cần count chia stack, làm tròn lên. stack(mã món) không biết thì trả 1. Không cộng vào chồng
// đang có trong túi, để không bao giờ đếm thiếu: server xóa món khỏi thư TRƯỚC khi tạo món vào túi, thiếu ô là mất món.
struct MailItem { int item = 0; int count = 1; };
[[nodiscard]] int mail_slots(const std::vector<MailItem>& items, const std::function<int(int)>& stack);
} // namespace ktmbot::gameplay::activities
