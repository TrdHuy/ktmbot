#pragma once
// Contract đi giúp người khác (KiemTheMobile#468, AGENTS.md mục cùng tên): hoạt động "help". Hàm thuần bên dưới không gửi gói, không đọc config.
// Tiêu chí xong: tests/help_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/game_data.hpp"
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ktmbot::gameplay::activities {
// Đường tới map đích với luật đi đường của bot: số lần đổi map, 0 là đang ở đó; nullopt là không có đường. Bộ não nối bằng movement::plan_route.
using HelpRoute = std::function<std::optional<int>(const GameIo& io, int map)>;
// squad: một Squad riêng. desk: cái bộ não dùng chung với Thương Hội.
struct HelpPorts { Mover& mover; Hunter& hunter; Squad& squad; HelpDesk& desk; HelpRoute route; };
// Activity id "help" (contracts::help_activity), không nằm trong activity_order. Khóa help_go, help_max_hops, help_max_ms, help_per_person_hour,
// route_danger_margin.
[[nodiscard]] std::unique_ptr<Activity> make_help(std::shared_ptr<const ktmbot::contracts::GameData> data, HelpPorts ports);

inline constexpr int kHelpPerHour = 4;                                  // giúp mọi người cộng lại trong một giờ
inline constexpr std::uint64_t kHelpHourMs = 3600000;
inline constexpr std::uint64_t kHelpGrudgeMs = 24 * 3600000ULL;         // đi giúp ai mà ngã thì chừng này không giúp người đó nữa
inline constexpr std::uint64_t kHelpTravelMs = 300000;                  // đi đường lâu hơn thì thôi
inline constexpr std::uint64_t kHelpJoinMs = 60000;                     // tới nơi mà chừng này chưa chung đội thì thôi
inline constexpr std::uint64_t kHelpQuietMs = 60000;                    // chung đội mà chừng này không có gì để đánh là xong việc
inline constexpr std::uint64_t kHelpFirstMs = 15000;                    // chờ người nhờ ra tay trước
inline constexpr int kHelpReach = 1000;                                 // chỉ đánh quái cách người nhờ không quá chừng này

// Một lần đã đi giúp. hurt: mình đã ngã trong lần đó.
struct HelpPast { std::string who; std::uint64_t at = 0; bool hurt = false; };
// Bot lúc này. rested: đang farm hoặc đứng không, không ở đội nào, không hẹn, còn sống, đủ bình và thức ăn, không có người điều khiển.
struct HelpSelf { bool rested = false; int level = 0; int margin = 0; int max_hops = 0; int per_person = 0; std::uint64_t now = 0; };
// Chỗ người nhờ, tra GameData lúc chạy. strongest: cấp cao nhất của quái thường ở map đó.
struct HelpGround { bool known = false; bool copy_scene = false; bool team = false; std::optional<int> hops; int map_level = 0; int strongest = 0; };
enum class HelpVerdict {
    go,
    ask_place,    // mọi điều khác đều được, chỉ chưa biết chỗ: nhận lời và hỏi vị trí
    busy, often, grudge,
    bad_map,      // map lạ, phụ bản, cấm tổ đội, không có đường tới, hoặc chưa đủ cấp vào
    far, too_strong
};
// Xét theo thứ tự: busy; grudge (từng ngã khi giúp người này trong kHelpGrudgeMs); often (đủ per_person lần với người này, hoặc kHelpPerHour lần với mọi người, trong
// kHelpHourMs); ask_place (call.at rỗng); bad_map; far (hops > max_hops); too_strong (quái của map, hoặc cấp ghi trong lời nhờ, cao hơn level + margin).
[[nodiscard]] HelpVerdict help_verdict(const HelpSelf& self, const HelpCall& call, const HelpGround& ground, const std::vector<HelpPast>& past);

// Quái đang thấy quanh người nhờ.
struct HelpSight { std::int64_t actor = 0; int level = 0; contracts::Point at; std::int64_t hp = 0, hp_max = 0; };
// Đánh con nào. Chỉ xét con còn sống, cách người nhờ không quá kHelpReach, cấp không quá max_level.
//  1. Có con đã mất máu: lấy con hp_max lớn nhất; bằng nhau thì con gần người nhờ nhất.
//  2. Chưa ai ra tay mà idle_ms chưa tới kHelpFirstMs: nullopt, chờ.
//  3. Quá kHelpFirstMs: lấy như bước 1 trong mọi con.
[[nodiscard]] std::optional<std::int64_t> help_target(const std::vector<HelpSight>& seen, contracts::Point asker, int max_level, std::uint64_t idle_ms);

// Một chuyến đi giúp. arrived, joined: 0 là chưa. fought: lần gần nhất có quái để đánh, chưa có thì bằng joined.
struct HelpTrip {
    std::uint64_t now = 0, left = 0, arrived = 0, joined = 0, fought = 0;
    bool fighting = false;       // con đang đánh còn sống
    bool down = false;           // mình ngã
    bool gone = false;           // người nhờ rời đội, thoát game, hoặc sang map khác
    bool called = false;         // có hẹn hoặc việc của chính mình
    bool off = false;            // help_go vừa tắt
};
enum class HelpEnd { stay, down, gone, slow, not_joined, done, over, called, off };
// Xét theo thứ tự: down; gone; slow (chưa tới mà đi quá kHelpTravelMs); not_joined (tới rồi, chưa chung đội, quá kHelpJoinMs); over (quá max_ms kể từ lúc tới, kể cả
// đang đánh); đang đánh thì stay; called; off; done (quá kHelpQuietMs không có gì đánh); còn lại stay.
[[nodiscard]] HelpEnd help_end(const HelpTrip& trip, std::uint64_t max_ms);
} // namespace ktmbot::gameplay::activities
