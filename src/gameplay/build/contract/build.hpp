#pragma once
// Contract của module build: dựng Builder và ba quy tắc thuần (không gửi gói) để test được độc lập.
// Quy tắc chi tiết, gói tin và tiêu chí xong ở AGENTS.md của module.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::gameplay::build {
// Nguồn ngẫu nhiên: trả một số trong [0, n), n > 0. Để trống thì Builder dùng nguồn ngẫu nhiên của hệ thống;
// test truyền hàm cố định.
using Pick = std::function<std::size_t(std::size_t n)>;
// clicks: nhịp click vật phẩm dùng chung với quest và survival (vào phái bằng vật phẩm là một lần click);
// nullptr thì Builder không dùng dịch vụ mở bằng vật phẩm, chỉ đi tới NPC.
struct Ports { Mover& mover; ClickClock* clicks = nullptr; Pick pick; };
[[nodiscard]] std::unique_ptr<Builder> make_builder(std::shared_ptr<const ktmbot::contracts::GameData> data,
                                                    Ports ports);

// Các phái chọn được khi FactionGoal::faction = 0, theo thứ tự factions(): id > 0, sex_limit là -1 hoặc bằng sex
// (0 nam, 1 nữ) và có ít nhất một NpcService join_faction dùng được cho phái đó (faction bằng id, hoặc faction = 0
// và faction_selection_base > 0). Dịch vụ NPC dùng được khi map của nó có trong GameData; dịch vụ vật phẩm dùng
// được khi item có trong bag_items (mã vật phẩm đang có trong túi, server báo).
[[nodiscard]] std::vector<int> eligible_factions(const ktmbot::contracts::GameData& data, int sex,
                                                 const std::vector<int>& bag_items);

// Chia remaining điểm tiềm năng theo potential_weights của nhánh (Sức mạnh, Thân pháp, Ngoại công, Nội công):
// mỗi ô nhận phần nguyên của remaining * w / tổng w; điểm dư chia lần lượt cho ô có phần lẻ lớn nhất, bằng nhau
// thì ô đứng trước. Tổng trọng số 0 hoặc remaining <= 0 thì trả bốn số 0. Tổng kết quả luôn bằng remaining
// trong trường hợp còn lại.
[[nodiscard]] std::array<int, 4> split_potential(const ktmbot::contracts::FactionRoute& route, int remaining);

// Cộng points điểm kỹ năng cho nhánh ở cấp level. current: cấp đã cộng của từng kỹ năng server báo (45000);
// kỹ năng không có trong current là server chưa cho cộng, bỏ qua. Duyệt route.skills theo thứ tự, mỗi kỹ năng
// cộng tới trần min(max_level, level - require_level + 1) rồi sang kỹ năng sau, tới khi hết điểm. Trả các cặp
// (kỹ năng, số điểm thêm) > 0 theo thứ tự duyệt; kỹ năng không có SkillDef thì bỏ qua.
[[nodiscard]] std::vector<std::pair<int, int>> plan_skill_points(const ktmbot::contracts::GameData& data,
                                                                 const ktmbot::contracts::FactionRoute& route,
                                                                 int level, int points,
                                                                 const std::map<int, int>& current);

// Bảng kỹ năng (KiemTheMobile#340; tiêu chí xong: tests/skill_points_criteria_test.cpp). wanted: (kỹ năng, cấp muốn đạt) theo thứ tự khóa
// skill_points, mã lặp thì mục đầu có hiệu lực. Cộng cho wanted trước, mỗi chiêu tới min(cấp muốn đạt, trần ở cấp level). Điểm còn dư cộng
// cho các chiêu của route không có trong wanted, đúng như plan_skill_points. Không bao giờ cộng quá cấp muốn đạt, kể cả khi còn dư điểm.
// Chiêu không thuộc route hoặc không có trong current thì bỏ qua. route đã xếp theo build_skill_order.
[[nodiscard]] std::vector<std::pair<int, int>> plan_wanted_points(const ktmbot::contracts::GameData& data,
                                                                  const ktmbot::contracts::FactionRoute& route,
                                                                  int level, int points,
                                                                  const std::map<int, int>& current,
                                                                  const std::vector<std::pair<int, int>>& wanted);

// Chọn phái thử của Thiên Võ Đường (KiemTheMobile#517; tiêu chí xong: tests/dojo_criteria_test.cpp).
// faction, branch, branch_auto: khóa build_faction, build_branch, build_branch_auto. role: mã nhân vật.
struct PickRule { int faction = 0, branch = 0; std::string branch_auto; std::int64_t role = 0; };
// among xếp lại, mỗi bộ đúng một lần, cùng cách join_faction chọn hôm nay:
//  - Phái: rule.faction nếu among có; không thì pick(số phái của among, kể theo thứ tự xuất hiện). Sau đó tới các phái kế tiếp, hết danh sách thì vòng lại đầu.
//  - Nhánh trong phái: rule.branch nếu among có; không thì physical, magic là nhánh đầu tiên đúng loại, còn lại là nhánh thứ role % số nhánh của phái trong
//    factions. Sau đó là các nhánh khác theo thứ tự của among.
[[nodiscard]] std::vector<FactionPick> rank_picks(const std::vector<ktmbot::contracts::FactionDef>& factions, const std::vector<FactionPick>& among,
                                                  const PickRule& rule, const Pick& pick);
} // namespace ktmbot::gameplay::build
