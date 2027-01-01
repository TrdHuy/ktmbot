#pragma once
// Contract Tần Lăng (KiemTheMobile#397, AGENTS.md mục cùng tên): hoạt động "emperor_tomb", một mình, lên tầng khi đủ châu và dọn nhanh. Hàm thuần bên dưới không gửi gói,
// không đọc config. Tiêu chí xong: tests/emperor_tomb_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ktmbot::gameplay::activities {
struct EmperorTombPorts { Mover& mover; Hunter& hunter; };
// Activity id "emperor_tomb". Khóa activity_emperor_tomb, emperor_tomb_minutes, hunt_max_kill_ms, hunt_kill_slack_percent, revive.
// GameData::emperor_tomb() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_emperor_tomb(std::shared_ptr<const ktmbot::contracts::GameData> data, EmperorTombPorts ports);

inline constexpr std::uint64_t kTombMinStayMs = 300000;   // còn ít hơn chừng này (giờ của mình, hoặc tới lúc đóng) thì không vào nữa
inline constexpr std::uint64_t kTombOutMs = 60000;        // còn chừng này thì tự đi ra, không đợi server đưa ra giữa bầy quái
inline constexpr int kTombBagRoom = 10;                  // KiemTheMobile#490: sắp đi thì dọn túi cho trống chừng này ô
inline constexpr int kTombBagFloor = 5;                  // KiemTheMobile#490: dọn rồi mà vẫn ít hơn chừng này thì chưa vào
inline constexpr int kTombBossGap = 400;                  // chỗ đánh phải cách mép tầm đuổi của trùm ít nhất chừng này, vì bot đứng cách quái một tầm chiêu

// Chu kỳ đang mở lúc server_ms (giờ máy chủ): from là lúc chu kỳ bắt đầu, dùng làm mã chu kỳ; left_ms là còn bao lâu thì đóng. Đang đóng: nullopt.
// Chu kỳ đi qua nửa đêm vẫn là một chu kỳ. Thời gian đã dùng, lần thua, lần bị từ chối chỉ có nghĩa trong chu kỳ của nó.
struct TombCycle { std::int64_t from = 0; std::uint64_t left_ms = 0; };
[[nodiscard]] std::optional<TombCycle> emperor_tomb_cycle(const ktmbot::contracts::EmperorTombDef& def, std::int64_t server_ms);

// Còn được ở trong bao lâu trong chu kỳ này: min(duration_ms, minutes phút) - used_ms, không âm. minutes <= 0: chỉ theo duration_ms.
[[nodiscard]] std::uint64_t emperor_tomb_left(const ktmbot::contracts::EmperorTombDef& def, std::int64_t minutes, std::uint64_t used_ms);

// Số giây trong ShortDetail của bảng 50061: "TIME|7200" (GameMapEvent.cs:UpdateEventDetails). Chữ khác, số âm: nullopt.
[[nodiscard]] std::optional<std::uint64_t> emperor_tomb_seconds(std::string_view detail);

// Mọi quái thường của tầng hạ xong trong limit_ms với rate máu mỗi giây (Hunter::boss_rate). rate <= 0, hoặc không có quái thường nào: sai.
[[nodiscard]] bool emperor_tomb_fit(const ktmbot::contracts::EmperorTombDef& def, const ktmbot::contracts::EmperorTombStage& stage, double rate, std::uint64_t limit_ms);

// Chỗ đánh quái monster: mọi quái thường mã đó nằm ngoài mọi vòng của keep_out (tâm, bán kính), giữ thứ tự trong file.
[[nodiscard]] std::vector<ktmbot::contracts::SpawnArea> emperor_tomb_spots(const ktmbot::contracts::EmperorTombStage& stage, int monster,
                                                                           const std::vector<ktmbot::contracts::SpawnArea>& keep_out);

// ----- Lên tầng -----
inline constexpr int kTombRounds = 3;                     // giữ được nhịp dọn nhanh qua chừng này lượt hồi sinh mới tin
inline constexpr std::uint64_t kTombDownMs = 180000;      // còn chừng này tới nửa đêm thì rời tầng mà cổng xuống sẽ lại đòi châu
inline constexpr int kTombGateReach = 80;                 // đứng cách tâm cổng chừng này là server đưa đi (bán kính 100)
inline constexpr int kTombDear = 10;                      // một bước trong vòng nên tránh tính dài gấp chừng này

// Số Dạ Minh Châu server đòi để vào stage: pearls nhân hệ số theo tổng tài phú wealth (RoleData trường 60). Hệ số viết cứng trong server
// (EmperorTomb_ActivityScript.GetMultiplyNightPearl): dưới 24.000 vạn 1, từ 24.000 vạn 2, từ 60.000 vạn 3, từ 120.000 vạn 5, từ 300.000 vạn 9.
[[nodiscard]] int emperor_tomb_pearls(const ktmbot::contracts::EmperorTombStage& stage, std::int64_t wealth);

// Nhóm quái đông nhất: số quái thường nhiều nhất trong bán kính reach quanh một con, tính cả nó.
[[nodiscard]] int emperor_tomb_pack(const ktmbot::contracts::EmperorTombStage& stage, int reach);

// Dọn nhanh: trong kTombRounds lượt hồi sinh gần nhất bot hạ được ít nhất pack con mỗi lượt. Nhịp đó thì cả nhóm đông nhất cũng hết trước khi con đầu sống
// lại, tức là phải chờ hoặc sang nhóm khác. since: lúc bắt đầu đánh ở tầng này; chưa đủ kTombRounds lượt thì sai. kills: lúc hạ từng con, tăng dần.
[[nodiscard]] bool emperor_tomb_fast(int pack, std::uint64_t respawn_ms, std::uint64_t since, std::uint64_t now, std::span<const std::uint64_t> kills);

// Vì sao chưa lên tầng trên; rỗng là lên. left_ms: còn được ở lại bao lâu (giờ của mình, giờ đóng, nửa đêm nếu có). road_ms: đi tới cổng mất bao lâu.
// Đã trả châu cho tầng đó trong ngày thì pearls_need = 0.
struct TombClimb { bool fast = false, fit = false; int pearls_need = 0, pearls_have = 0; std::uint64_t left_ms = 0; std::optional<std::uint64_t> road_ms; };
[[nodiscard]] std::string emperor_tomb_stay(const TombClimb& climb);

// ----- Đường trong tầng, trên lưới của map -----
// walls: không đi vào, trừ vòng đang đứng trong đó, khi ấy ra bằng đường ngắn nhất. wary: đi vòng nếu không quá xa (kTombDear).
// points không gồm from; đi thẳng từ điểm này tới điểm kế được. length là độ dài thật.
struct TombRoad { std::vector<ktmbot::contracts::Point> points; double length = 0; };
// Tới to, hoặc chỗ đứng được cách to không quá kTombGateReach. nullopt: không có đường.
[[nodiscard]] std::optional<TombRoad> emperor_tomb_road(const ktmbot::contracts::MapInfo& map, ktmbot::contracts::Point from, ktmbot::contracts::Point to,
                                                        const std::vector<ktmbot::contracts::SpawnArea>& walls, const std::vector<ktmbot::contracts::SpawnArea>& wary);
// Tới chỗ gần nhất nằm ngoài mọi vòng của away, vòng nào cũng nên tránh trên đường đi.
[[nodiscard]] std::optional<TombRoad> emperor_tomb_refuge(const ktmbot::contracts::MapInfo& map, ktmbot::contracts::Point from,
                                                          const std::vector<ktmbot::contracts::SpawnArea>& away);
// Bãi của mình: các chỗ trong spots đi bộ tới được từ from mà không vào walls. Quái có thể đứng ở ô bị chặn: tới được trong vòng 200 là được.
[[nodiscard]] std::vector<ktmbot::contracts::SpawnArea> emperor_tomb_field(const ktmbot::contracts::MapInfo& map, ktmbot::contracts::Point from,
                                                                          const std::vector<ktmbot::contracts::SpawnArea>& spots, const std::vector<ktmbot::contracts::SpawnArea>& walls);
} // namespace ktmbot::gameplay::activities
