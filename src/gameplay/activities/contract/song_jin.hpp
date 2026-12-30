#pragma once
// Contract Tống Kim (KiemTheMobile#390, AGENTS.md mục cùng tên): hoạt động "song_jin". Hàm thuần bên dưới không gửi gói, không đọc config.
// Tiêu chí xong: tests/song_jin_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::activities {
struct SongJinPorts { Mover& mover; Duelist& duelist; };
// Activity id "song_jin". Khóa activity_song_jin, song_jin_per_day. GameData::song_jin() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_song_jin(std::shared_ptr<const ktmbot::contracts::GameData> data, SongJinPorts ports);

// Luật server, chỉ có trong code C#.
inline constexpr int kSongJinEvent = 20;                 // 50063 EventID
inline constexpr int kSongCamp = 10, kJinCamp = 20;
inline constexpr int kSongJinBagSlots = 7;               // ô trống phải có mới nhận được thưởng
inline constexpr int kSongJinGuardRange = 500;           // đứng gần tướng phe mình trong tầm này thì được cộng điểm tới 1000

// Chiến trường của cấp này: bậc đầu tiên có min_level <= level <= max_level. level == max_level thì nullptr, vì server cho vào mà không
// tính điểm. Không có bậc nào: nullptr.
[[nodiscard]] const ktmbot::contracts::SongJinDef* song_jin_tier(const std::vector<ktmbot::contracts::SongJinDef>& defs, int level);

// Trận đang báo danh hoặc đang mở lúc day_ms (ms từ 0 giờ, giờ máy chủ) của thứ weekday (1..7). Trả lúc trận bắt đầu, tính bằng ms trong
// ngày. Có giá trị từ open - register_ms tới open + register_ms: tới trễ hơn thì còn ít thời gian, bot không vào.
[[nodiscard]] std::optional<std::int64_t> song_jin_slot(const ktmbot::contracts::SongJinDef& def, int weekday, std::int64_t day_ms);

// Phe sẽ báo danh. counts: (số Tống, số Kim) đọc được ở hội thoại; không đọc được thì nullopt. Ít người hơn thì chọn; bằng nhau hoặc không
// biết thì role chẵn là Tống, lẻ là Kim. Chỉ chọn phe có cửa trong def.doors; không có cửa nào: 0.
[[nodiscard]] int song_jin_side(const ktmbot::contracts::SongJinDef& def, std::int64_t role, std::optional<std::pair<int, int>> counts);

// Bảng 50061. unknown: không nhận ra chữ, coi như không được đánh.
enum class SongJinPhase { unknown, waiting, fighting, over };
struct SongJinBoard { SongJinPhase phase = SongJinPhase::unknown; int seconds = -1; int score = -1; };
// waiting: tên "Chiến trường sẽ bắt đầu sau:". fighting: "Tống Kim Công Báo" và detail là "TIME|<giây>" với giây > 0. over: "Tống Kim Công
// Báo" với detail khác, hoặc "Thời gian nhận thưởng còn :". So tên không kể khoảng trắng và dấu ':' ở hai đầu. score từ dòng "Tích Lũy : n".
[[nodiscard]] SongJinBoard song_jin_board(const std::string& name, const std::string& detail, const std::vector<std::string>& lines);
} // namespace ktmbot::gameplay::activities
