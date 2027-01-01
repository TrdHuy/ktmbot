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

// Chữ thường, giữ dấu (dấu rời ghép lại thành dạng dựng sẵn), phần còn lại như fold_text. word_text(t) == fold_text(t) nghĩa là câu không có dấu nào.
[[nodiscard]] std::string word_text(const std::string& text);

// Câu này có phải lời nhờ giúp không. Một luật cho cả câu của bot lẫn câu người chơi tự gõ. Nhận nhầm chỉ tốn một chuyến đi, bỏ sót thì người chơi không được giúp, nên chỗ
// nào mơ hồ thì nhận. Bỏ nguyên khúc <link ...>...</link> (tên map do server điền luôn có dấu) và mọi thẻ <...> khác, rồi so nguyên từ, theo thứ tự:
//  1. Câu nhận lời (help_answer_read) hoặc câu rao (shout_read): không.
//  2. Có một trong kHelpNot, hoặc mở đầu bằng một trong kHelpNotFirst: không. Câu có dấu thì so word_text với hai bảng này, để "tới giúp", "chỗ mình giúp", "bản đồ", "mưa" không bị
//     coi là "tôi giúp", "mình giúp", "bán đồ", "mua".
//     Câu không có dấu nào thì so với kHelpNotPlain, kHelpNotPlainFirst: chỉ gồm cụm mà bỏ dấu rồi vẫn khó hiểu nhầm.
//  3. Có một trong kHelpYes trên fold_text: có.
//  4. Còn lại: không.
// people: số ở "N người", 1 tới 5; không có thì 0. level: số sau "cấp"; không có thì 0. place như place_read.
inline constexpr const char* kHelpYes[] = {"giup minh", "giup em", "giup toi", "giup tui", "giup to", "giup voi", "giup do", "giup cai", "giup phat", "giup di", "giup gium", "giup mot tay",
                                           "can giup", "nho giup", "ai giup", "cuu minh", "cuu em", "cuu toi", "cuu tui", "cuu voi", "help"};
// Từ chối, cảm ơn vì đã được giúp; mời giúp người khác; xin tiền, mua bán.
inline constexpr const char* kHelpNot[] = {"không cần giúp", "ko cần giúp", "không cần nữa", "khỏi cần", "khỏi giúp", "hết cần", "đã giúp", "giúp được rồi",
                                           "để mình giúp", "để tôi giúp", "để tui giúp", "để tớ giúp", "để em giúp", "để anh giúp", "ai cần giúp", "ai cần help", "bạn cần giúp không",
                                           "cần giúp gì", "cần giúp thì", "giúp gì không", "giúp gì ko",
                                           "xin bạc", "ít bạc", "cho bạc", "vay bạc", "xin tiền", "ít tiền", "cho tiền", "vay tiền", "mua", "bán", "mật khẩu"};
inline constexpr const char* kHelpNotFirst[] = {"cảm ơn", "cám ơn", "thanks"};
// Không có ở đây vì bỏ dấu là thành câu nhờ thật: "toi giup" (tới giúp), "minh giup" (chỗ mình giúp), "ban" (bạn, bản), "mua" (mưa, mùa), "xin bac" (xin bác), "cho bac" (chỗ bắc),
// "cho tien" (chỗ tiện), "ai can giup" (ải cần giúp).
inline constexpr const char* kHelpNotPlain[] = {"khong can giup", "ko can giup", "khong can nua", "khoi can", "khoi giup", "het can", "da giup", "giup duoc roi",
                                                "de minh giup", "de toi giup", "de tui giup", "de em giup", "de anh giup", "ai can giup khong", "ai can giup ko", "ai can giup goi",
                                                "ai can help", "ban can giup khong", "can giup gi", "can giup thi", "giup gi khong", "giup gi ko",
                                                "it bac", "xin tien", "it tien", "vay tien", "giup minh mua", "giup em mua", "giup toi mua", "mua giup", "ban do giup", "mat khau"};
inline constexpr const char* kHelpNotPlainFirst[] = {"cam on", "thanks"};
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
