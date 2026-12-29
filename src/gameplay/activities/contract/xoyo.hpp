#pragma once
// Contract Tiêu Dao Cốc (KiemTheMobile#387, AGENTS.md mục cùng tên): hoạt động "xoyo", chỉ độ dễ.
// Hàm thuần bên dưới không gửi gói, không đọc config. Tiêu chí xong: tests/xoyo_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace ktmbot::gameplay::activities {
// squad: một Squad riêng, không dùng chung với Hải Tặc và chính tuyến.
struct XoyoPorts { Mover& mover; Hunter& hunter; Squad& squad; };
// Activity id "xoyo". Khóa activity_xoyo, xoyo_*. GameData::xoyo() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_xoyo(std::shared_ptr<const ktmbot::contracts::GameData> data, XoyoPorts ports);

// Luật server, chỉ có trong code C#.
inline constexpr int kXoyoEasy = 1;                      // XoYo.xml Difficulty của độ dễ, độ duy nhất bot chọn
inline constexpr int kXoyoTeamMax = 6;                   // KTTeamManager.MaxTeamSize
inline constexpr std::uint64_t kXoyoExtraMs = 60000;     // XoYo.FinishWaitTime: hết Duration vẫn đánh được thêm chừng này

// Tổng máu quái và trùm của một ải: hp + hp_per_level * top_level từng con. top_level: cấp người cao nhất đội.
[[nodiscard]] std::int64_t xoyo_stage_hp(const ktmbot::contracts::XoyoStage& stage, int top_level);
// Đội gây team_rate máu mỗi giây vào trùm thì qua được bao nhiêu phần trăm số ải của độ khó này; làm tròn xuống.
// Qua được: ải kill_only, và tổng máu <= team_rate * (duration_ms + kXoyoExtraMs) / 1000. Server chọn đều trong mọi dòng <Map>, nên hai
// dòng cùng mã map là hai ải. Không có ải nào, hoặc team_rate <= 0: 0.
[[nodiscard]] int xoyo_pass_percent(const ktmbot::contracts::XoyoDef& def, int difficulty, int top_level, double team_rate);
// Số người ít nhất, coi ai cũng gây rate như mình, để xoyo_pass_percent đạt min_percent. 0: đủ kXoyoTeamMax người vẫn không đạt.
[[nodiscard]] int xoyo_people(const ktmbot::contracts::XoyoDef& def, int difficulty, int top_level, double rate, int min_percent);

// Đội lúc quyết định vào. rate: Hunter::boss_rate của mình. levels: tổng cấp. members: role ID, thứ tự bất kỳ, gồm cả mình.
struct XoyoTeam { double rate = 0; int levels = 0; std::vector<std::int64_t> members; };
// Lần thua cả lượt gần nhất là lost. Chỉ được vào lại khi có ít nhất một điều:
//  - đông người hơn;
//  - số người * rate không dưới của lần thua * (1 + stronger_percent / 100);
//  - có người không ở đội đã thua, và tổng cấp cao hơn.
// Chờ lâu, sang ngày không phải lý do. lost rỗng: được.
[[nodiscard]] bool xoyo_may_retry(const std::optional<XoyoTeam>& lost, const XoyoTeam& now, int stronger_percent);

// Khóa xoyo_second_round. Hôm nay (theo giờ máy chủ) đã vào mấy lượt, đã qua mấy ải.
enum class SecondRound { rewarded, always, never };
struct XoyoDay { int rounds = 0; int passed = 0; };
// Còn được vào thêm một lượt không. Hết rounds_per_day: không. Lượt đầu: luôn được. Các lượt sau: never thì không; always thì được;
// rewarded thì chỉ khi ải qua kế tiếp trong ngày còn thưởng (XoyoDef::rewards của độ khó có phần tử thứ passed, lớn hơn 0).
[[nodiscard]] bool xoyo_round_left(const ktmbot::contracts::XoyoDef& def, int difficulty, const XoyoDay& day, SecondRound rule);

// Giờ hẹn: [k * every_ms + offset_ms, thêm wait_ms), cùng đồng hồ với giờ hẹn Hải Tặc. Trả lúc hết giờ gom; nullopt khi ngoài giờ hẹn.
[[nodiscard]] std::optional<std::uint64_t> xoyo_meeting(std::uint64_t now_ms, std::uint64_t every_ms, std::uint64_t offset_ms,
                                                       std::uint64_t wait_ms);
} // namespace ktmbot::gameplay::activities
