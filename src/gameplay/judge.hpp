#pragma once
// Phán quyết ý định treo của phiên trước (contract thao tác treo, AGENTS.md). Hàm thuần trên trạng thái server gửi ở 104.
#include "../../libs/gametypes/src/contract/game_io.hpp"
#include "../../libs/gametypes/src/contract/store.hpp"

namespace ktmbot::gameplay {
[[nodiscard]] contracts::IntentVerdict judge(const contracts::OpenIntent& intent, const ktmcore::session::World& world);
// Phán quyết khi phiên CÒN SỐNG và module con đã hết giờ chờ (AGENTS.md, "Hết giờ chờ trong phiên"). Server vẫn có thể xử lý gói
// muộn, nên "chưa thấy thay đổi" chỉ đóng được loại mà kết quả tới muộn vô hại; loại khác giữ treo.
[[nodiscard]] contracts::IntentVerdict judge_live(const contracts::OpenIntent& intent, const ktmcore::session::World& world);
} // namespace ktmbot::gameplay
