#pragma once
// Contract Tần Lăng (KiemTheMobile#397, AGENTS.md mục cùng tên): hoạt động "emperor_tomb", một mình, chỉ tầng đầu. Hàm thuần bên dưới không gửi gói,
// không đọc config. Tiêu chí xong: tests/emperor_tomb_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace ktmbot::gameplay::activities {
struct EmperorTombPorts { Mover& mover; Hunter& hunter; };
// Activity id "emperor_tomb". Khóa activity_emperor_tomb, emperor_tomb_minutes, hunt_max_kill_ms, hunt_kill_slack_percent, revive.
// GameData::emperor_tomb() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_emperor_tomb(std::shared_ptr<const ktmbot::contracts::GameData> data, EmperorTombPorts ports);

inline constexpr std::uint64_t kTombMinStayMs = 300000;   // còn ít hơn chừng này (giờ của mình, hoặc tới lúc đóng) thì không vào nữa
inline constexpr std::uint64_t kTombOutMs = 60000;        // còn chừng này thì tự đi ra, không đợi server đưa ra giữa bầy quái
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
[[nodiscard]] bool emperor_tomb_fit(const ktmbot::contracts::EmperorTombDef& def, double rate, std::uint64_t limit_ms);

// Chỗ đánh quái monster: mọi quái thường mã đó nằm ngoài mọi vòng của keep_out (tâm, bán kính), giữ thứ tự trong file.
[[nodiscard]] std::vector<ktmbot::contracts::SpawnArea> emperor_tomb_spots(const ktmbot::contracts::EmperorTombDef& def, int monster,
                                                                           const std::vector<ktmbot::contracts::SpawnArea>& keep_out);
} // namespace ktmbot::gameplay::activities
