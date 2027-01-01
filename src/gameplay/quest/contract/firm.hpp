#pragma once
// Contract Thương Hội (KiemTheMobile#388, AGENTS.md mục cùng tên): số cố định và hàm thuần. Không gửi gói, không đọc config.
// Tiêu chí xong: tests/firm_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/game_data.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ktmbot::gameplay::quest {
inline constexpr std::uint64_t kFirmRecheckMs = 600000;            // tạm thôi bao lâu rồi tới NPC xét lại
inline constexpr std::int64_t kFirmPatienceMs = 24 * 3600000LL;    // chờ hoạt động khác mà chừng này (giờ máy chủ) túi không thêm món nào: hủy
inline constexpr std::uint64_t kFirmGatherMs = 30 * 60000;         // hái ở map của điểm mà chừng này không thêm món nào: hủy

// Số lượt NPC ghi trong chữ. done: đã trả trong tuần, không tính nhiệm vụ hủy. left: lượt còn lại, gồm cả lượt của nhiệm vụ đang giữ.
struct FirmMenu { std::optional<int> done, left; };
[[nodiscard]] FirmMenu firm_menu(const std::string& text);

// Con canh với tới điểm hái: khoảng cách từ chỗ sinh không quá tầm tự tìm người cộng độ lệch lúc sinh.
struct FirmGuard { std::int64_t hp = 0; std::uint64_t respawn_ms = 0; };
enum class FirmGather {
    measure,   // có con canh mà chưa đo được sức (rate <= 0): đánh một con để đo
    go,
    cancel     // một con lâu hơn max_kill_ms; hoặc hạ nốt các con còn lại rồi hái một lần không kịp trước khi con hạ đầu mọc lại
};
// rate: Hunter::boss_rate. collect_ms: thời gian một lần hái. respawn_ms 0 là không biết, không xét. Không có con canh thì luôn go.
[[nodiscard]] FirmGather firm_gather(const std::vector<FirmGuard>& guards, std::int64_t collect_ms, double rate, std::uint64_t max_kill_ms);

// Nhờ giúp nhiệm vụ hái quá sức (KiemTheMobile#468). people: cả đội cần mấy người, kể cả mình, coi ai cũng mạnh như mình. kill: hạ hết con canh rồi hái; không thì
// đồng đội đánh giữ chân con canh để mình hái.
struct FirmHelp { int people = 0; bool kill = false; };
// nullopt: không cần nhờ (firm_gather một mình là go với max_kill_ms), hoặc chưa đo được sức. Có giá trị: số người nhỏ nhất từ 2 tới 6 để firm_gather(rate * people,
// limit_ms) là go; không số nào được thì 6 người, kill sai. limit_ms: nửa khóa help_max_ms.
[[nodiscard]] std::optional<FirmHelp> firm_help(const std::vector<FirmGuard>& guards, std::int64_t collect_ms, double rate, std::uint64_t max_kill_ms, std::uint64_t limit_ms);

// Con canh của điểm bị canh nặng nhất (tổng máu lớn nhất) trong các điểm của nhiệm vụ hái: bot không chọn trước được điểm nào còn quả.
[[nodiscard]] std::vector<FirmGuard> firm_guards(const ktmbot::contracts::GameData& data, const ktmbot::contracts::QuestDef& quest);

// Server chỉ nhận trả nhiệm vụ này trong một chiến trường Tống Kim đang mở, chiến trường nào cũng được (FirmTaskManager.CanDeliverHere). Dấu hiệu là
// DestMapCode dương trong SystemTasks.xml; số đó không nói là map nào. Nhiệm vụ khác để 0 hoặc số âm, trả trong thành.
[[nodiscard]] inline bool firm_battle_delivery(const ktmbot::contracts::QuestDef& quest) { return quest.finish_map > 0; }

// Nhiệm vụ nộp món đang giữ: trả, chờ hay hủy (KiemTheMobile#466). battle_only: firm_battle_delivery. battle: firm_song_jin bật và Ports::battle khác rỗng. source: Ports::source khác
// rỗng. fresh: chưa quá kFirmPatienceMs kể từ lần thêm món gần nhất. clock: đã biết giờ máy chủ.
struct FirmHeld { bool battle_only = false; int have = 0, count = 0; bool battle = false, source = false, fresh = true, clock = true; };
enum class FirmHold { turn_in, wait_clock, wait_source, wait_battle, cancel };
// battle_only: thiếu món là cancel (thư đã mất, không lấy lại được); chưa biết giờ là wait_clock; còn trận là wait_battle; không thì cancel. Không bao giờ turn_in: trong thành server không nhận.
// Nhiệm vụ khác, xét theo thứ tự: đủ món là turn_in; chưa biết giờ là wait_clock; source và fresh là wait_source; battle là wait_battle, dù chờ bao lâu; còn lại cancel.
[[nodiscard]] FirmHold firm_hold(const FirmHeld& held);

// Số ô trống server đòi lúc trả (FirmTaskManager.HasSpaceForReward): mỗi món thưởng của nhiệm vụ một ô, cộng ô cho thưởng mốc khi done + 1 đúng một mốc.
[[nodiscard]] int firm_slots(const ktmbot::contracts::GameData& data, const ktmbot::contracts::FirmDef& def, const ktmbot::contracts::QuestDef& quest, int done);
} // namespace ktmbot::gameplay::quest
