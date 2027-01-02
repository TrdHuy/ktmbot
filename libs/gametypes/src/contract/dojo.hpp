#pragma once
// Trạng thái chuỗi người mới "Thiên Võ Đường" (KiemTheMobile#517) theo gói 50155 gần nhất. Kịch bản: DojoDef ở game_data.hpp. Luật: src/gameplay/activities/AGENTS.md.
#include <string>

namespace ktmbot::contracts {
// Việc server chờ bấm. none: cứ làm bước hiện tại.
enum class DojoNext : int { none = 0, choose = 1, go = 2, join = 3 };
// Mỗi gói là trạng thái đầy đủ, nên gói mới thay hẳn gói cũ. Session giải mã, module khác chỉ đọc qua CoreStateView::dojo.
struct DojoState {
    int stage = 0;                 // trường 1: chặng; 0 là đã bái sư
    int faction = 0, route = 0;    // 2, 3: phái, nhánh đang thử; 0 là chưa chọn
    std::string title, goal;       // 4, 5: chỉ để ghi log và hiện lý do
    int done = 0, total = 0;       // 6, 7: cộng dồn cả chặng
    int map = 0, x = 0, y = 0;     // 8, 9, 10: nơi cần tới; map 0 là không có
    DojoNext next = DojoNext::none;// 11
    int fade = 0;                  // 14: sau bái sư, sức của chiêu thử còn lại, phần trăm
    std::string refusal;           // 15: lý do từ chối yêu cầu vừa gửi
};
} // namespace ktmbot::contracts
