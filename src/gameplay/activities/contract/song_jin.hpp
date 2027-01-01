#pragma once
// Contract Tống Kim (KiemTheMobile#390, AGENTS.md mục cùng tên): hoạt động "song_jin". Hàm thuần bên dưới không gửi gói, không đọc config.
// Tiêu chí xong: tests/song_jin_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::activities {
// looter, errand (KiemTheMobile#466): nullptr thì trong trận không nhặt đồ, không làm việc Thương Hội, như trước. looter là cái bộ não đang dùng; errand là Activity::errand của Thương Hội.
struct SongJinPorts { Mover& mover; Duelist& duelist; Looter* looter = nullptr; BattleErrand* errand = nullptr; };
// Activity id "song_jin". Khóa activity_song_jin, song_jin_per_day, song_jin_loot. GameData::song_jin() rỗng thì không bao giờ sẵn sàng.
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

// ----- Việc Thương Hội và nhặt đồ trong trận (KiemTheMobile#466). Tiêu chí xong: tests/song_jin_errand_criteria_test.cpp -----
inline constexpr int kSongJinClose = 600;                       // người phe kia trong tầm này là đang ở gần
inline constexpr int kSongJinLootReach = 600;                   // không đi nhặt món ở xa hơn
inline constexpr std::uint64_t kSongJinWaitMs = 300000;         // mỗi lần ra cổng, hoãn đi giao tối đa chừng này
inline constexpr std::int64_t kSongJinLastMs = 600000;          // trận còn chừng này thì việc chỉ làm được trong trận đi ngay
inline constexpr int kSongJinTries = 2;                         // bỏ chừng này con vì quá sức mà chưa hạ được con nào: thôi

// Trận kế tiếp bot còn vào được, hôm nay hoặc ngày mai: lúc trận bắt đầu, ms theo giờ máy chủ (gốc 1/1/0001, thứ Hai). server_ms: lúc này. today: số trận đã vào hôm nay. done: trận đã vào
// hoặc đã thôi, cùng thang; -1 là chưa có. Trận còn vào được tới open + register_ms. Chủ nhật không tính sang ngày mai: 0 giờ thứ Hai là tuần Thương Hội mới, lượt mất khi hủy không còn đáng giữ.
[[nodiscard]] std::optional<std::int64_t> song_jin_chance(const ktmbot::contracts::SongJinDef& def, std::int64_t server_ms, int today, int per_day, std::int64_t done);

// Trận này có kiếm được món do droppers rơi không: vào phe nào trong def.doors cũng có quái phe kia nằm trong droppers. Tướng (general) không tính vì quá nhiều máu. Không có cửa: không.
[[nodiscard]] bool song_jin_drops(const ktmbot::contracts::SongJinDef& def, const std::vector<int>& droppers);

// Chỗ quái phe kia gần me nhất, không tính tướng và các chỗ trong skip (vị trí trong def.foes). Có chỗ nào là quái trong wanted thì chỉ xét các chỗ đó.
[[nodiscard]] std::optional<std::size_t> song_jin_post(const ktmbot::contracts::SongJinDef& def, int camp, contracts::Point me, const std::set<std::size_t>& skip, const std::vector<int>& wanted);

// Lúc này đi tới NPC ở giữa bản đồ hay đánh tiếp. foes, friends: người phe kia, phe mình còn sống đang thấy, không kể mình. close: có người phe kia trong kSongJinClose. talking: đang đứng ở NPC
// và hội thoại chưa xong. waited_ms: đã hoãn bao lâu từ lần ra cổng gần nhất. left_ms: trận còn bao lâu. must: BattleWant::must.
struct SongJinScene { int foes = 0, friends = 0; bool close = false, talking = false, must = false; std::uint64_t waited_ms = 0; std::int64_t left_ms = 0; };
enum class SongJinMove { fight, errand };
// Xét theo thứ tự: talking: errand. must và left_ms <= kSongJinLastMs: errand. close: fight. foes > friends + 1: fight, trừ khi must và đã hoãn đủ kSongJinWaitMs. Còn lại: errand.
[[nodiscard]] SongJinMove song_jin_move(const SongJinScene& scene);

// Có đi nhặt món này không. away: cách mình bao xa. danger: có người phe kia trong kSongJinClose. free: ô túi trống. missing: món Thương Hội còn thiếu mấy cái.
struct SongJinDrop { int item = 0; int away = 0; bool danger = false; };
// Không khi danger hoặc away > kSongJinLootReach. Món còn thiếu: cần một ô. Món khác, và món đã đủ: nhặt xong vẫn phải còn ít nhất kSongJinBagSlots ô cộng một ô cho mỗi món còn thiếu.
[[nodiscard]] bool song_jin_take(const SongJinDrop& drop, int free, const std::map<int, int>& missing);

// Quái rơi lệnh bài quá sức: đã bỏ từ kSongJinTries con mà chưa hạ được con nào.
[[nodiscard]] bool song_jin_beyond(int dropped, int killed);
} // namespace ktmbot::gameplay::activities
