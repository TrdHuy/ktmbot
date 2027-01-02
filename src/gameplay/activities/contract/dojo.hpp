#pragma once
// Contract Thiên Võ Đường (KiemTheMobile#517, AGENTS.md mục cùng tên): hoạt động "dojo". Hàm thuần bên dưới không gửi gói, không đọc config hành vi.
// Tiêu chí xong: tests/dojo_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ktmbot::gameplay::activities {
struct DojoPorts { Mover& mover; Hunter& hunter; const Builder& builder; };
// Activity id "dojo" (contracts::opening_activity), không nằm trong activity_order. Khóa activity_dojo. GameData::dojo() rỗng, hoặc chưa có gói 50155 với
// stage > 0, thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_dojo(std::shared_ptr<const ktmbot::contracts::GameData> data, DojoPorts ports);

inline constexpr int kDojoCommand = 50155;
inline constexpr int kDojoTries = 3;                     // xin một bộ chừng này lần mà vẫn bị từ chối thì đổi bộ
inline constexpr std::uint64_t kDojoRetryMs = 3000;      // bị từ chối, hoặc Hunter, Mover không nhận việc: thử lại sau chừng này
inline constexpr std::uint64_t kDojoStuckMs = 300000;    // stage, done, map không đổi suốt chừng này là kẹt

// Gói client gửi: "action:phái:nhánh".
enum class DojoAction : int { refresh = 0, choose = 1, go = 2, join = 3 };
[[nodiscard]] std::string dojo_request(DojoAction action, int faction = 0, int route = 0);

// Bộ server sẽ nhận: có trong def.kits, phái và nhánh có trong factions, hợp giới tính (0 nam, 1 nữ). Giữ thứ tự của def.kits.
[[nodiscard]] std::vector<FactionPick> dojo_kits(const ktmbot::contracts::DojoDef& def, const std::vector<ktmbot::contracts::FactionDef>& factions, int sex);

// Việc phải làm lúc này. wait: chưa có gì để làm, chờ gói sau. unknown: gói không khớp Dojo.xml (không có chặng đó, hoặc total khác).
enum class DojoJob { wait, unknown, choose, go, join, kill, reach };
// step, done: chỉ có với kill (cả rescue) và reach; done là số đã đếm trong riêng bước đó. step trỏ vào def.
struct DojoTask { DojoJob job = DojoJob::wait; const ktmbot::contracts::DojoStep* step = nullptr; int done = 0; };
// next khác none thì theo next. Không thì bỏ qua các bước không đếm, cộng dồn count() của các bước: bước đầu tiên chưa đủ là bước hiện tại. Đủ hết, hoặc
// stage 0: wait.
[[nodiscard]] DojoTask dojo_task(const ktmbot::contracts::DojoDef& def, const ktmbot::contracts::DojoState& state);

// Con nên đánh: giao thẳng cho HuntGoal. kills: còn phải hạ mấy con. areas: chỗ đứng của chúng, radius 0.
struct DojoPrey { int monster = 0; int kills = 0; std::vector<ktmbot::contracts::SpawnArea> areas; };
// seen: mã các quái còn sống đang thấy quanh mình. Xét theo thứ tự:
//  1. Bước có trùm mà đang thấy lâu la trong def.calls: lâu la trước, vì lúc đó trùm không nhận sát thương.
//  2. Bỏ done con đầu danh sách, như server dựng lại khi vào lại game. Trong các con còn lại: mã đầu tiên đang thấy.
//  3. Đang thấy quái của bước mà mã đó không có trong phần còn lại (chiêu lan đã hạ lệch thứ tự): đánh nó, kills là 1, areas là mọi chỗ của mã đó trong bước.
//  4. Không thấy con nào: mã đầu tiên của phần còn lại.
// Hết con để đánh: nullopt.
[[nodiscard]] std::optional<DojoPrey> dojo_prey(const ktmbot::contracts::DojoDef& def, const ktmbot::contracts::DojoStep& step, int done, const std::set<int>& seen);
} // namespace ktmbot::gameplay::activities
