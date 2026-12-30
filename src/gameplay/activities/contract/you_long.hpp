#pragma once
// Contract Du Long Các (KiemTheMobile#389, AGENTS.md mục cùng tên): hoạt động "you_long", đánh một mình, chỉ dùng Chiến Thư sẵn có trong túi.
// Hàm thuần bên dưới không gửi gói, không đọc config. Tiêu chí xong: tests/you_long_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>

namespace ktmbot::gameplay::activities {
struct YouLongPorts { Mover& mover; Hunter& hunter; };
// Activity id "you_long". Khóa activity_you_long, hunt_max_kill_ms. GameData::you_long() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_you_long(std::shared_ptr<const ktmbot::contracts::GameData> data, YouLongPorts ports);

// Mã chỉ có trong code C# của server.
inline constexpr int kYouLongFight = -1;       // hội thoại NPC trong phụ bản: "Ta đến tỷ võ" (YouLong_Script_Main.cs:306)
// Nội dung gói 50095 gửi đi (KT_TCPHandler_YouLong.cs:85-113). 2 là đổi món thưởng ra Tiền Du Long: bot không gửi.
enum class YouLongAsk : int { draw = 0, take = 1, again = 3, fresh = 4, leave = -1 };

// Máu đối thủ khi người vào có cấp level: boss_hp + boss_hp_per_level * level.
[[nodiscard]] std::int64_t you_long_boss_hp(const ktmbot::contracts::YouLongDef& def, int level);
// Có nên vào không: máu đối thủ <= rate * min(max_kill_ms, idle_kick_ms) / 1000. rate là Hunter::boss_rate, max_kill_ms là hunt_max_kill_ms.
// rate <= 0 (chưa đo): không. Mốc của server là idle_kick_ms, tính từ lúc trận bắt đầu, kể cả đang đánh.
[[nodiscard]] bool you_long_can_win(const ktmbot::contracts::YouLongDef& def, int level, double rate, std::uint64_t max_kill_ms);

// Việc kế tiếp sau khi đã nhận thưởng. again và fresh đều tốn một Chiến Thư và một lượt; món đã nhận không mất.
struct YouLongState {
    int fights_today = 0;    // số trận đã bắt đầu hôm nay, bot tự đếm
    int tickets = 0;         // số YouLongDef::ticket_item trong túi
    int again_used = 0;      // đã chọn again mấy lần với danh sách thưởng này
    bool may_go_on = true;   // sai khi: hoạt động bị tắt hoặc phải nhường, túi hết ô, thiếu bình hay thức ăn, hoặc you_long_can_win sai
};
// leave khi không may_go_on, hết Chiến Thư, hoặc đủ fights_per_day. Còn lại: again khi again_used < again_max, không thì fresh.
[[nodiscard]] YouLongAsk you_long_next(const ktmbot::contracts::YouLongDef& def, const YouLongState& now);
} // namespace ktmbot::gameplay::activities
