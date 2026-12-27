#pragma once
// Contract của module mount (KiemTheMobile#287): lên, xuống ngựa để đi nhanh hơn. Luật và dẫn chứng server ở AGENTS.md của
// module. Mã bài nào nhanh bao nhiêu tra GameData lúc chạy; không có danh sách ngựa hay map viết tay (§7).
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

namespace ktmbot::gameplay::mount {
// Cổng bộ não nối vào, chỉ hỏi khi cần quyết định:
//  - needs_foot: chiêu mạnh nhất của bot không dùng được lúc cưỡi (Hunter::needs_foot);
//  - can_act: nhân vật không bị khống chế (server bỏ lệnh lên, xuống ngựa khi IsCanDoLogic sai).
// Để trống: coi như không cần đứng dưới đất và luôn thao tác được.
struct Ports {
    std::function<bool(const GameIo&)> needs_foot;
    std::function<bool()> can_act;
};
[[nodiscard]] std::unique_ptr<Rider> make_rider(std::shared_ptr<const ktmbot::contracts::GameData> data, Ports ports);

// ----- Quy tắc thuần (tiêu chí xong: tests/mount_criteria_test.cpp) -----

// Luật server: hai lần đổi trạng thái cưỡi cách nhau ít nhất 15 giây (KTGlobal.cs:273), chung cho lên, xuống và lần server tự
// cho xuống khi tháo Mã bài. Bot đếm từ lúc nhận xác nhận (muộn hơn mốc của server) và chừa thêm slack_ms cho nhịp đồng hồ.
inline constexpr std::uint64_t toggle_gap_ms = 15000, slack_ms = 500;

// Server đang báo nhân vật cưỡi: RoleData thẻ 54, kiểu bool (Entity::number(54) luôn trả 0, đừng dùng).
[[nodiscard]] bool riding(const ktmcore::session::World& world);

// Mã bài đang mặc (GoodsData.Using == 10, emEQUIPPOS_HORSE) có ItemDef::ride_speed > 0. nullopt khi không có.
struct Horse { int item = 0; int ride_speed = 0; };
[[nodiscard]] std::optional<Horse> worn_horse(const ktmbot::contracts::GameData& data, const ktmcore::session::World& world);

// Quãng đường (px) và vận tốc (px/giây) đi bộ, cưỡi.
struct Trip { double distance = 0, foot = 0, ride = 0; };
struct RideRules { std::uint64_t min_gain_ms = 0; bool needs_foot = false; };
// Có đáng lên ngựa cho quãng này không:
//  1. thời gian đi bộ trừ thời gian cưỡi không dưới min_gain_ms;
//  2. needs_foot: thời gian cưỡi không dưới toggle_gap_ms + slack_ms, để tới nơi là xuống ngựa đánh được ngay.
// Vận tốc hoặc quãng đường không dương, hay cưỡi không nhanh hơn: false.
[[nodiscard]] bool ride_pays(const Trip& trip, const RideRules& rules);
} // namespace ktmbot::gameplay::mount
