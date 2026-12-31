#pragma once
// Contract Tranh đoạt lãnh thổ (KiemTheMobile#398, AGENTS.md mục cùng tên): hoạt động "guild_war". Hàm thuần bên dưới không gửi gói, không đọc config hành vi.
// Tiêu chí xong: tests/guild_war_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ktmbot::gameplay::activities {
struct GuildWarPorts { Mover& mover; Duelist& duelist; };
// Activity id "guild_war". Khóa activity_guild_war. GameData::guild_war() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_guild_war(std::shared_ptr<const ktmbot::contracts::GameData> data, GuildWarPorts ports);

// Luật server, chỉ có trong code C# (GuidWarManager.cs, GuildWarMap.cs).
inline constexpr int kGuildWarEvent = 50;                // 50063 EventID
inline constexpr int kGuildWarPillars = 3;               // giữ ít nhất chừng này trụ lúc hết trận thì được lãnh thổ
inline constexpr int kGuildWarAwardLevel = 80;
inline constexpr int kGuildMaster = 1;                   // RoleData thẻ 38
inline constexpr std::int64_t kGuildWarEarlyMs = 600000; // bang chủ tới Quan Lãnh Thổ sớm chừng này, vì chỉ có 5 phút tuyên chiến

// soon: sắp mở, chỉ bang chủ cần đi. declare: đang tuyên chiến. fight: đang đánh. last: chặng cuối của trận. award: đang nhận thưởng.
enum class GuildWarPhase { none, soon, declare, fight, last, award };
// Lúc mở tuyên chiến của trận đang diễn ra hoặc sắp mở trong kGuildWarEarlyMs, cùng gốc với server_ms (ms từ 1/1/0001, giờ máy chủ). Tính cả trận mở hôm trước mà
// qua nửa đêm chưa xong. Không có thì nullopt.
[[nodiscard]] std::optional<std::int64_t> guild_war_open(const ktmbot::contracts::GuildWarDef& def, std::int64_t server_ms);
// opened: lúc mở tuyên chiến, theo lịch hoặc theo thông báo của server (GM mở).
[[nodiscard]] GuildWarPhase guild_war_phase(const ktmbot::contracts::GuildWarDef& def, std::int64_t opened, std::int64_t server_ms);
// Thông báo toàn server cho biết pha vừa bắt đầu: declare, fight hoặc award; câu khác: none.
[[nodiscard]] GuildWarPhase guild_war_notice(const std::string& text);
// Lãnh thổ trong câu "Bang hội đã Tuyên Chiến Thành công với lãnh thổ [tên] !" của kênh bang; câu khác hoặc tên lạ: 0.
[[nodiscard]] int guild_war_declared(const ktmbot::contracts::GuildWarDef& def, const std::string& text);

// Lãnh thổ sẽ tuyên chiến: cái đầu tiên của order mà hội thoại có đưa ra và chưa thua. Đã thua hết thì cái đầu tiên được đưa ra. order theo thứ tự trong file
// nên hai bang bot thường chọn cùng một chỗ và có trận để đánh. Không có cái nào: 0.
[[nodiscard]] int guild_war_choice(const std::vector<int>& order, const std::set<int>& offered, const std::set<int>& lost);
// Lãnh thổ đánh được mà không phải tuyên chiến: liền kề với lãnh thổ (không phải thôn) bang đang giữ, chưa phải của bang. Xếp theo thứ tự trong file rồi xoay theo
// ngày, để cả bang tới cùng một chỗ và lần sau đổi chỗ khác.
[[nodiscard]] std::vector<int> guild_war_neighbours(const ktmbot::contracts::GuildWarDef& def, const std::set<int>& owned, std::int64_t day);

struct GuildWarPillar { ktmbot::contracts::Point at; bool mine = false; };
struct GuildWarTarget { std::size_t index = 0; bool hold = false; };
// Trụ cần tới. hold: đã giữ hết, hoặc last và giữ đủ kGuildWarPillars; đứng ở trụ mình gần me nhất. Không thì trụ chưa phải của mình gần các trụ của mình nhất, chưa
// giữ trụ nào thì trụ đầu tiên: cả bang chọn cùng một trụ mà không cần báo nhau. pillars rỗng: nullopt.
[[nodiscard]] std::optional<GuildWarTarget> guild_war_target(const std::vector<GuildWarPillar>& pillars, ktmbot::contracts::Point me, bool last);
// Chữ của gói 50150, 50123 bỏ thẻ màu và khoảng trắng hai đầu.
[[nodiscard]] std::string guild_war_plain(const std::string& text);
} // namespace ktmbot::gameplay::activities
