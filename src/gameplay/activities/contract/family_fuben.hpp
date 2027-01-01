#pragma once
// Contract Vượt ải gia tộc (KiemTheMobile#395, AGENTS.md mục cùng tên): hoạt động "family_fuben". Hàm thuần bên dưới không gửi gói, không đọc
// config. Tiêu chí xong: tests/family_fuben_criteria_test.cpp.
#include "xoyo.hpp"   // xoyo_meeting: giờ hẹn dùng chung

namespace ktmbot::gameplay::activities {
// squad: một Squad riêng. looter: chỉ đọc has_pending_drop và dropped; việc nhặt là của Looter, bộ não cho nó lượt trước hoạt động.
struct FamilyFubenPorts { Mover& mover; Hunter& hunter; Squad& squad; const Looter& looter; };
// Activity id "family_fuben". Khóa activity_family_fuben, family_fuben_*. GameData::family_fuben() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_family_fuben(std::shared_ptr<const ktmbot::contracts::GameData> data, FamilyFubenPorts ports);

// Hai số chỉ có trong code server, không có trong dữ liệu (GameServer/KiemThe/CopySceneEvents/Family/FamilyFuBen_EventScript.cs, CheckCondition).
inline constexpr int kFamilyFubenPeople = 5;        // dòng 172: ít nhất từng này người cùng gia tộc, kể cả tộc trưởng
inline constexpr int kFamilyFubenRadius = 1500;     // dòng 153: đứng quanh tộc trưởng trong bán kính này
inline constexpr int kFamilyFubenMisses = 2;        // hẹn mà không vào được chừng này lần trong ngày thì thôi tới ngày mai
inline constexpr int kFamilyFubenBagRoom = 10;       // KiemTheMobile#490: tới giờ hẹn thì dọn túi cho trống chừng này ô
inline constexpr int kFamilyFubenBagFloor = 4;       // KiemTheMobile#490: dọn rồi mà vẫn ít hơn chừng này thì không đi: hai trùm, mỗi con hai món riêng
inline constexpr std::uint64_t kFamilyFubenLootMs = 8000;   // trùm chết rồi thì đứng lại ít nhất chừng này để nhặt đồ

// Tuần của giờ máy chủ, đổi vào 0 giờ thứ Hai như TimeUtil.GetIso8601WeekOfYear của server.
[[nodiscard]] std::int64_t family_fuben_week(std::int64_t server_ms);

// Tuần này đã vào mấy lượt.
struct FamilyFubenWeek { int rounds = 0; };
[[nodiscard]] bool family_fuben_left(const ktmbot::contracts::FamilyFubenDef& def, const FamilyFubenWeek& week);
// Lần thua gần nhất. day: ngày theo giờ máy chủ. rate: sức đánh của mình lúc thua; 0 là không biết (trí nhớ bản cũ không ghi).
struct FamilyFubenLoss { std::int64_t day = 0; double rate = 0; };
// Thua rồi thì nghỉ; đi lại khi điều nào tới trước: sang ngày khác, hoặc rate không dưới của lần thua * (1 + stronger_percent / 100), cùng phép tính với xoyo_may_retry.
// lost rỗng: được. Không biết sức lúc thua hoặc lúc này (rate <= 0): chỉ còn chờ sang ngày.
[[nodiscard]] bool family_fuben_may_retry(const std::optional<FamilyFubenLoss>& lost, std::int64_t day, double rate, int stronger_percent);

// people người, mỗi người rate máu mỗi giây, hạ xong trùm trâu nhất trong limit_ms. Máu trùm là hp + hp_per_level * people. rate <= 0, people < 1, hoặc
// không có trùm nào: sai.
[[nodiscard]] bool family_fuben_fit(const ktmbot::contracts::FamilyFubenDef& def, double rate, int people, std::uint64_t limit_ms);
} // namespace ktmbot::gameplay::activities
