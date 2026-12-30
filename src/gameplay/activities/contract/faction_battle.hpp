#pragma once
// Contract Thi đấu môn phái (KiemTheMobile#391, AGENTS.md mục cùng tên): hoạt động "faction_battle". Hàm thuần bên dưới không gửi gói, không đọc
// config. Đánh người chỉ qua Duelist (#390). Tiêu chí xong: tests/faction_battle_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace ktmbot::gameplay::activities {
struct FactionBattlePorts { Mover& mover; Duelist& duelist; };
// Activity id "faction_battle". Khóa activity_faction_battle. GameData::faction_battle() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_faction_battle(std::shared_ptr<const ktmbot::contracts::GameData> data, FactionBattlePorts ports);

// Luật server, chỉ có trong code C#.
inline constexpr int kFactionBattleEvent = 21;           // 50063 EventID
inline constexpr int kChampionFlagNpc = 2702;            // Cờ Quán Quân, NPC nhận thưởng trong map đấu
inline constexpr int kChampionChoice = -3, kAwardChoice = -4;   // lựa chọn trên dây của NPC đó: thưởng quán quân, thưởng thường
inline constexpr std::int64_t kFactionBattleLeadMs = 300000;    // đi trước giờ mở, vì báo danh chỉ mở vài phút

// Kỳ báo danh lúc day_ms (ms từ 0 giờ, giờ máy chủ) của thứ weekday (1..7). Trả lúc mở báo danh, tính bằng ms trong ngày. Có giá trị trong
// [open - kFactionBattleLeadMs, open + register_ms).
[[nodiscard]] std::optional<std::int64_t> faction_battle_slot(const ktmbot::contracts::FactionBattleDef& def, int weekday, std::int64_t day_ms);

// Bảng 50061. unknown: không nhận ra chữ, coi như không được đánh.
//  - fighting: "Vòng PK Hỗn Chiến" hoặc "Thời gian tỉ thí còn:", detail là "TIME|<giây>" với giây > 0;
//  - award: "Thời gian nhận thưởng:";
//  - waiting: mọi tên khác của trận: "Pk tự do bắt đầu sau :", "Thời gian tìm cờ :", "Thời gian tìm cờ đã hết", "Tỉ thí sẽ bắt đầu sau:",
//    "Thời gian chuẩn bị thi đấu", "Thời gian đấu loại trực tiếp", "Thời gian tỉ thí đã kết thúc", "Thời gian thi đấu đã kết thúc"; và hai tên
//    của fighting khi detail khác.
// So tên không kể khoảng trắng và dấu ':' ở hai đầu.
enum class FactionBattlePhase { unknown, waiting, fighting, award };
struct FactionBattleBoard { FactionBattlePhase phase = FactionBattlePhase::unknown; int seconds = -1; };
[[nodiscard]] FactionBattleBoard faction_battle_board(const std::string& name, const std::string& detail);
} // namespace ktmbot::gameplay::activities
