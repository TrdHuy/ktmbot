#pragma once
// Contract rao tìm tổ đội (KiemTheMobile#467, AGENTS.md mục cùng tên): số cố định và hàm thuần. Không gửi gói, không đọc config, không nhớ gì.
// Tiêu chí xong: tests/shout_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ktmbot::gameplay::social {
// Số kênh của gói 159 (ChatChannel, GameServer KiemThe/Entities/Enumeration.cs:667).
enum class ChatChannel : int { guild = 2, family = 3, team = 4, near = 5, faction = 6, whisper = 7, world = 8 };

// Luật server, không phải hành vi nên không thành khóa.
inline constexpr int kWorldChatLevel = 20;                 // dưới cấp này server không cho chat thế giới (KT_TCPHandler_Chat.cs:193)
inline constexpr std::uint64_t kWorldChatGapMs = 15000;    // hai câu thế giới của một người (KPlayer_Data.cs, CanChat); kênh khác ngắn hơn
inline constexpr int kTeamSeats = 6;                       // KTTeamManager.MaxTeamSize
// Ô nhập chat của client chỉ nhận chừng này chữ. Server không giới hạn, nhưng bot không gửi câu mà người chơi không gõ được.
inline constexpr std::size_t kChatChars = 150;

// Luật rao.
inline constexpr int kShoutMax = 2;                        // mỗi chuyến tối đa hai câu
inline constexpr std::uint64_t kShoutLastMs = 60000;       // sắp đi trong chừng này thì thôi rao: không ai kịp tới
inline constexpr std::uint64_t kShoutHeardMs = 600000;     // câu rao nghe được còn tính chừng này, kể cả nghe lúc mình chưa bắt đầu gom
inline constexpr int kShoutTurns = 11;
inline constexpr std::uint64_t kShoutTurnMs = 3000;        // đủ để câu của người trước tới nơi

struct Shout {
    std::string title;                 // tên hoạt động như người chơi gọi
    int min_level = 0, max_level = 0;  // max_level <= 0 hoặc >= 1000: không giới hạn trên. min_level <= 1 và không giới hạn trên: "mọi cấp"
    int seats = 0;                     // còn mấy chỗ trong tổ đội; nhỏ hơn 0: không giới hạn người
    int map = 0; contracts::Point at;  // chỗ hẹn
    int leave_minute = -1;             // giờ xuất phát theo giờ máy chủ, phút trong ngày 0..1439; -1: chưa biết giờ máy chủ
    int minutes_left = 0;              // còn mấy phút nữa thì đi; dùng khi leave_minute là -1
};
// Câu rao. Chỗ hẹn ghi "@GOTO_map_x_y": server đổi thành tên map bấm vào là tự đi tới, như nút gửi vị trí của client. Không có '#', '<', '>', vì server
// đổi '#số' thành biểu cảm và xóa thẻ. Rỗng khi thiếu title, map, hoặc title có ký tự đó, hoặc câu dài quá kChatChars.
//   "Tiêu Dao Cốc tìm đội: cấp 50 trở lên, còn 3 chỗ. Hẹn ở @GOTO_341_5000_3000, 14:25 đi. Tới nơi mình mời vào đội."
[[nodiscard]] std::string shout_text(const Shout& shout);

// Đọc câu rao của người khác: cả dạng vừa gõ lẫn dạng server đã đổi vị trí thành thẻ <link="GoTo_map_x_y">. Câu không đúng mẫu: nullopt.
// Ai gõ đúng mẫu cũng được tin như nhau: bot không biết người gõ là bot hay người chơi.
struct HeardShout { std::string title; int map = 0; int seats = 0; };
[[nodiscard]] std::optional<HeardShout> shout_read(const std::string& text);

// Đội trưởng chờ chừng này kể từ lúc lập đội rồi mới rao câu đầu: role chia kShoutTurns lấy dư, mỗi lượt kShoutTurnMs. Ai tới lượt sau đã nghe được câu của
// người trước.
[[nodiscard]] std::uint64_t shout_turn(std::int64_t role);

// Một đội trưởng đang gom đội.
struct ShoutNow {
    int level = 0;                     // cấp của mình
    ChatChannel channel = ChatChannel::world;
    std::int64_t role = 0;
    int seats = 0;                     // như Shout::seats
    std::uint64_t now = 0, since = 0, until = 0;   // lúc này; lúc thành đội trưởng ở chỗ hẹn; hết giờ gom
    int said = 0;                      // đã rao mấy câu trong chuyến này, kể cả câu server không nhận
    std::uint64_t last = 0;            // lúc rao câu gần nhất
    bool heard = false;                // trong kShoutHeardMs gần nhất đã nghe người khác rao cùng title, cùng map
};
// Có rao ở nhịp này không. Câu đầu khi tới lượt (shout_turn), câu hai khi đã qua again_ms. Không rao khi: đã đủ kShoutMax câu; đội đầy; đã nghe người khác rao;
// còn chưa tới kShoutLastMs là đi; kênh thế giới mà chưa đủ cấp.
[[nodiscard]] bool may_shout(const ShoutNow& now, std::uint64_t again_ms);

// ----- Chừa chỗ cho người tới sau -----
// Bot tự áp dụng cho chính mình, nên không ai phải biết ai là bot. kept: khóa party_seats_kept. hold_ms: khóa party_hold_ms.

// Mình có nhận lời mời của đội đang có size người không. Còn hơn hold_ms mới đi thì phải chừa lại ít nhất kept chỗ sau khi mình vào; gần giờ đi thì cứ vào
// chỗ còn trống.
[[nodiscard]] bool takes_seat(int size, int kept, std::uint64_t now, std::uint64_t until, std::uint64_t hold_ms);

// Đội đang thấy chỉ còn chỗ chừa: mình đứng chờ tới gần giờ đi, hay đi lập đội khác. waiting: role ID của những người hợp, chưa có đội, đang thấy, không kể mình.
// Chỉ kept người có ID nhỏ nhất chờ, người còn lại lập đội theo luật thường.
[[nodiscard]] bool waits_for_seat(std::int64_t me, const std::vector<std::int64_t>& waiting, int kept);

// ----- Đội đầy mà có người chơi xin vào (AGENTS.md mục cùng tên) -----
inline constexpr std::uint64_t kSeatTurnMs = 5000;         // mỗi lượt nhường: đủ để người sau thấy người trước đã rời
inline constexpr std::uint64_t kSeatAskMs = 35000;         // quá năm lượt mà không ai rời thì đội trưởng tự nhường
inline constexpr std::uint64_t kSeatFreedMs = 30000;       // chỗ vừa trống của đội từng đầy để cho người xin vào trong chừng này

// Câu đội trưởng nói ở kênh đội. Tên trống hoặc có ký tự server đổi thì bỏ tên.
//   "Có bạn TieuLong xin vào mà đội đủ người rồi. Ai đổi đội được thì nhường một chỗ nhé, không ai nhường cũng không sao."
[[nodiscard]] std::string seat_ask_text(const std::string& name);
// Có phải câu trên không, tên nào cũng được.
[[nodiscard]] bool seat_ask_read(const std::string& text);
// Câu đội trưởng nhắn mật cho người xin sau khi tự nhường: "TieuLong ơi, mình nhường chỗ rồi. Bạn bấm xin vào đội lần nữa nhé."
[[nodiscard]] std::string seat_told_text(const std::string& name);
// Chờ bao lâu từ lúc nghe câu nhờ rồi mới rời. members: bảng đội, có cả mình và đội trưởng. Không kể đội trưởng, ID lớn nhất rời sau một kSeatTurnMs,
// người kế thêm một lượt. Hết lượt cuối vẫn trước kSeatAskMs.
[[nodiscard]] std::uint64_t seat_turn(std::int64_t me, std::int64_t leader, const std::vector<std::int64_t>& members);
} // namespace ktmbot::gameplay::social
