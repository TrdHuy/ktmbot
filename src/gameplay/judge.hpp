#pragma once
// Phán quyết ý định treo của phiên trước (contract thao tác treo, AGENTS.md). Hàm thuần trên trạng thái server gửi ở 104.
#include "../../libs/gametypes/src/contract/game_io.hpp"
#include "../../libs/gametypes/src/contract/store.hpp"

namespace ktmbot::gameplay {
[[nodiscard]] contracts::IntentVerdict judge(const contracts::OpenIntent& intent, const ktmcore::session::World& world);
} // namespace ktmbot::gameplay
