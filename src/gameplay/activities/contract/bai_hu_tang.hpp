#pragma once
// Contract Bạch Hổ Đường (KiemTheMobile#394, AGENTS.md mục cùng tên): hoạt động "bai_hu_tang".
// Hàm thuần bên dưới không gửi gói, không đọc config. Tiêu chí xong: tests/bai_hu_tang_criteria_test.cpp.
#include "../../../../libs/gametypes/src/contract/ports.hpp"
#include <cstdint>
#include <memory>
#include <optional>

namespace ktmbot::gameplay::activities {
// squad: một Squad riêng, chỉ để cùng đội thì không đánh nhau. Không có cổng nào đánh người: chỗ nối vào contract "đánh người"
// (KiemTheMobile#390) sẽ thêm ở đây sau.
struct BaiHuPorts { Mover& mover; Hunter& hunter; Squad& squad; };
// Activity id "bai_hu_tang". Khóa activity_bai_hu_tang, bai_hu_tang_*. GameData::bai_hu_tang() rỗng thì không bao giờ sẵn sàng.
[[nodiscard]] std::unique_ptr<Activity> make_bai_hu_tang(std::shared_ptr<const ktmbot::contracts::GameData> data, BaiHuPorts ports);

// Đang mở báo danh thì còn bao nhiêu mili giây tới lúc đóng; nullopt khi đang đóng. server_ms: giờ máy chủ (gói nhịp tim).
[[nodiscard]] std::optional<std::uint64_t> bai_hu_register_left(const ktmbot::contracts::BaiHuDef& def, std::int64_t server_ms);

// Cửa cho cấp này: min_level <= level <= max_level, lấy map nhỏ nhất để mọi bot vào cùng một cửa. nullptr: không có.
[[nodiscard]] const ktmbot::contracts::BaiHuDoor* bai_hu_door(const ktmbot::contracts::BaiHuDef& def, int level);

// Sức của đội ở lần thua: máu trùm mỗi giây do mình gây ra, số người trong đội.
struct BaiHuTeam { double rate = 0; int people = 0; };
// Thua là rời Bạch Hổ Đường mà chưa hạ được trùm nào. Chỉ đi lại khi đông người hơn, hoặc rate không dưới lost.rate * (1 + percent / 100).
// lost rỗng: được. lost.rate <= 0 (chưa kịp đánh trùm): chỉ cần rate > 0.
[[nodiscard]] bool bai_hu_may_retry(const std::optional<BaiHuTeam>& lost, const BaiHuTeam& now, int stronger_percent);

// Bị người ở attacker đánh: chạy tới chỗ nào trong các chỗ trùm ra (foes có boss) và cổng (exit) xa attacker nhất; bằng nhau thì lấy chỗ đứng trước.
[[nodiscard]] ktmbot::contracts::Point bai_hu_retreat(const ktmbot::contracts::BaiHuStage& stage, ktmbot::contracts::Point attacker);
} // namespace ktmbot::gameplay::activities
