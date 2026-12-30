#pragma once
// Contract đánh người (KiemTheMobile#390, #391; AGENTS.md mục "Đánh người"). Tiêu chí xong: tests/duel_criteria_test.cpp.
#include "combat.hpp"
#include <cstdint>
#include <memory>
#include <optional>

namespace ktmbot::gameplay::combat {
[[nodiscard]] std::unique_ptr<Duelist> make_duelist(std::shared_ptr<const ktmbot::contracts::GameData> data, Ports ports);

inline constexpr int kPeace = 0, kBattleMode = 5;         // PKMode của server: Peace; Custom, chỉ server đặt được
inline constexpr int kNoCamp = -1;                       // không thuộc phe nào
inline constexpr std::uint64_t kPeaceRetryMs = 60000;     // KTGlobal.cs:47: server chỉ cho về hòa bình cách nhau chừng này
inline constexpr int kPeaceTries = 3;

// Mình và đối tượng theo gói server gần nhất (RoleData thẻ 10, 51; gói 151). Chưa nhận được thì nullopt, không thay bằng số khác.
struct DuelSelf { std::int64_t role = 0; int map = 0; std::optional<int> mode, camp; bool alive = false; };
struct DuelTarget { std::int64_t id = 0; bool person = false; std::optional<int> mode, camp; bool alive = false; };
enum class Strike : int { yes = 0, no_permit, expired, event_closed, wrong_map, not_in_battle, down, target_down, target_not_in_battle, same_side };
// Có được ra một đòn vào target lúc này không. Gọi ngay trước MỖI gói ra chiêu. Mọi điều phải đúng, xét theo thứ tự của enum:
//  - goal có, event, map > 0, until_ms <= now_ms + kDuelLeaseMs (no_permit); now_ms < until_ms (expired);
//  - event_open: gói 50063 gần nhất của goal.event có State 1 (event_closed);
//  - self.map == goal.map (wrong_map);
//  - self.mode == kBattleMode, self.camp có và khác kNoCamp (not_in_battle);
//  - self.alive (down); target.alive, target.id khác 0 và khác self.role (target_down);
//  - target.camp có và khác kNoCamp; là người thì thêm target.mode == kBattleMode (target_not_in_battle);
//  - target.camp != self.camp (same_side).
[[nodiscard]] Strike may_strike(const std::optional<DuelGoal>& goal, bool event_open, const DuelSelf& self, const DuelTarget& target,
                                std::uint64_t now_ms);

// Ngoài trận mà còn chế độ chiến trường: self.mode == kBattleMode, còn sống, và (không event_open, hoặc self.map khác event_map).
[[nodiscard]] bool peace_due(const DuelSelf& self, bool event_open, int event_map);
} // namespace ktmbot::gameplay::combat
