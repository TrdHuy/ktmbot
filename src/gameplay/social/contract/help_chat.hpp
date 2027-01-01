#pragma once
// Contract nhờ giúp, đi giúp qua chat (KiemTheMobile#468, AGENTS.md mục cùng tên): câu chữ và cách hiểu câu chữ. Hàm thuần, không gửi gói, không đọc config,
// không dùng LLM. Tiêu chí xong: tests/help_chat_criteria_test.cpp.
#include "shout.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace ktmbot::gameplay::social {
// Đọc help_ask, help_go, help_people, reply_ms từ config hành vi. Bộ não dựng một cái, đưa vào Thương Hội và hoạt động "help".
[[nodiscard]] std::unique_ptr<HelpDesk> make_help_desk(std::shared_ptr<const ktmbot::contracts::GameData> data);

inline constexpr int kHelpAskMax = 2;                       // mỗi việc nhờ tối đa hai câu
inline constexpr std::uint64_t kHelpWidenMs = 60000;        // nhờ bang, gia tộc mà chừng này chưa đủ người nhận thì nhờ thế giới
inline constexpr std::uint64_t kHelpOpenMs = 90000;         // lời nhờ để ngỏ chừng này; cũng là hạn chờ người nhờ gửi vị trí

// Chữ thường, bỏ dấu tiếng Việt (cả dạng dựng sẵn lẫn dấu rời, đ thành d), mọi ký tự không phải chữ và số thành một dấu cách, không có dấu cách ở hai đầu.
[[nodiscard]] std::string fold_text(const std::string& text);

// Vị trí trong câu: "@GOTO_map_x_y" vừa gõ hoặc thẻ <link="GoTo_map_x_y"> server đã đổi. Nhiều vị trí thì lấy cái đầu. Không có: nullopt.
[[nodiscard]] std::optional<HelpPlace> place_read(const std::string& text);

// Câu bot nhờ. leave_minute: HelpAsk::until theo giờ máy chủ, phút trong ngày; -1 thì bỏ phần "chờ tới". Rỗng khi thiếu target, map, people < 1, hoặc dài quá
// kChatChars.
//   "Nhờ giúp: hạ Hắc Hùng cấp 65, 800.000 máu, cần thêm 4 người. Mình ở @GOTO_86_5000_3000, chờ tới 14:25. Tới nơi mình mời vào đội."
[[nodiscard]] std::string help_ask_text(const HelpAsk& ask, int leave_minute);

// Câu này có phải lời nhờ giúp không. Một luật cho cả câu của bot lẫn câu người chơi tự gõ. Bỏ thẻ <...> rồi xét trên fold_text, so nguyên từ, theo thứ tự:
//  1. Câu nhận lời (help_answer_read) hoặc câu rao (shout_read): không.
//  2. Có một trong kHelpNot: không. Đó là câu từ chối, cảm ơn, mời giúp người khác, xin tiền, mua bán.
//  3. Có một trong kHelpYes: có.
//  4. Còn lại: không.
// people: số ở "N người", 1 tới 5; không có thì 0. level: số sau "cấp"; không có thì 0. place như place_read.
inline constexpr const char* kHelpYes[] = {"giup minh", "giup em", "giup toi", "giup tui", "giup to", "giup voi", "giup do", "giup mot tay", "can giup", "nho giup", "ai giup",
                                           "cuu minh", "cuu em", "cuu toi", "cuu tui", "cuu voi", "help"};
inline constexpr const char* kHelpNot[] = {"khong can", "khoi can", "khoi giup", "het can", "xong roi", "duoc roi", "cam on", "thanks", "minh giup", "toi giup", "tui giup",
                                           "ai can giup", "can giup gi", "can giup khong", "can giup thi", "xin bac", "it bac", "cho bac", "vay bac", "xin tien", "it tien",
                                           "vay tien", "mua", "ban do", "mat khau"};
struct HelpWords { int people = 0; int level = 0; std::optional<HelpPlace> place; };
[[nodiscard]] std::optional<HelpWords> help_read(const std::string& text);

// Câu bot nhận lời. where: chưa biết người đó ở đâu nên hỏi luôn.
//   "TieuLong ơi, mình tới giúp đây."
//   "TieuLong ơi, mình giúp được. Bạn bấm gửi vị trí vào kênh này nhé."
[[nodiscard]] std::string help_answer_text(const std::string& who, bool where);
// Tên người được nhận lời trong câu đúng một trong hai mẫu trên; câu khác: nullopt.
[[nodiscard]] std::optional<std::string> help_answer_read(const std::string& text);

// Đợi bao lâu rồi mới nhận lời, từ 2 tới 30 giây: 6 giây cho mỗi lần đổi map trên đường tới (tính nhiều nhất 3), cộng 0 tới 10 giây theo role và tên người nhờ. Người
// ở gần trả lời trước, và các bot cùng chỗ không trả lời cùng lúc. hops < 0: chưa biết chỗ, coi như 0. Cùng role, who, hops thì luôn ra một số.
[[nodiscard]] std::uint64_t help_turn(std::int64_t role, const std::string& who, int hops);

// Câu nhờ kế tiếp nói ở kênh nào; nullopt: chưa tới lúc hoặc không nói nữa. said: đã nói mấy câu. waited_ms: từ câu đầu. coming: đã có mấy người nhận lời.
//  - Câu đầu: bang, không có bang thì gia tộc, không có cả hai thì thế giới.
//  - Câu hai: khi còn thiếu người và đã qua kHelpWidenMs; luôn ở thế giới.
//  - Kênh thế giới mà chưa tới kWorldChatLevel: bỏ câu đó.
[[nodiscard]] std::optional<ChatChannel> help_channel(bool guild, bool family, int level, int said, std::uint64_t waited_ms, int coming, int people);
} // namespace ktmbot::gameplay::social
