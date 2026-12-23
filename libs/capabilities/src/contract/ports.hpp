#pragma once
// Năng lực gameplay dùng chung (Mover, Hunter, Buyer, Survival, Looter, Builder, Activity). Module gameplay con
// cài đặt hoặc dùng các interface này; cha (gameplay) dựng con và nối chúng (architecture §8 quy tắc 5, 9).
#include "../../../gametypes/src/contract/game_data.hpp"
#include "../../../gametypes/src/contract/game_io.hpp"
#include <cstdint>
#include <map>
#include <string>

namespace ktmbot::gameplay {

using contracts::Capability;
using contracts::CapabilityStatus;
using contracts::GameIo;
using contracts::Point;
using contracts::TickResult;

// Giá trị chính sách đã duyệt (thời gian chờ, giới hạn...). Khóa của từng module ghi trong AGENTS.md của module đó.
using PolicyValues = std::map<std::string, std::string>;

// Đi tới một điểm, qua cổng nếu khác map. Hủy được khi chưa gửi gói.
struct MoveGoal { int map = 0; Point at; int tolerance = 0; std::string why; };
class Mover : public Capability {
public:
    virtual bool go(const MoveGoal& goal) = 0;   // false nếu đang bận hoặc mục tiêu không tới được
    virtual void cancel() = 0;
    [[nodiscard]] virtual bool arrived() const = 0;
};

// Đánh quái tới khi đủ số lượng hoặc đủ vật phẩm rơi.
struct HuntGoal { int map = 0; int monster = 0; int kills = 0; int drop_item = 0; int drop_count = 0; std::string why; };
class Hunter : public Capability {
public:
    virtual bool hunt(const HuntGoal& goal) = 0;
    virtual void stop() = 0;
};

// Mua ở NPC bán hàng; số tiền tối đa luôn có giới hạn.
struct PurchaseGoal { contracts::ShopOffer offer; int count = 0; int max_spend = 0; bool allow_silver = false; std::string why; };
class Buyer : public Capability {
public:
    virtual bool buy(const PurchaseGoal& goal) = 0;
    [[nodiscard]] virtual int count_in_bag(int item) const = 0;
};

// Sống sót: hồi sinh, ngồi hồi, ăn thức ăn, uống bình, mua lại thức ăn. Luôn được ưu tiên trước hoạt động.
class Survival : public Capability {
public:
    // true khi sống sót cần nắm quyền điều khiển ở nhịp này (chết, máu thấp, hết thức ăn...).
    [[nodiscard]] virtual bool needs_control() const = 0;
    virtual void set_behavior(const contracts::Behavior& behavior) = 0;
};

// Nhặt đồ rơi quanh bot khi an toàn.
class Looter : public Capability {
public:
    [[nodiscard]] virtual bool has_pending_drop() const = 0;
};

// Phát triển nhân vật: điểm tiềm năng, vào phái, nhánh, kỹ năng.
struct FactionGoal { int faction = 0; int branch = 0; std::string why; };
class Builder : public Capability {
public:
    virtual bool join_faction(const FactionGoal& goal) = 0;
    [[nodiscard]] virtual int faction() const = 0;
};

// Một hoạt động game (chính tuyến, Bạch Hổ Đường, Quân Doanh...). Sống sót không phải hoạt động.
class Activity : public Capability {
public:
    [[nodiscard]] virtual const std::string& id() const = 0;
    [[nodiscard]] virtual bool ready(const GameIo& io) const = 0;   // đủ điều kiện tham gia lúc này
    virtual void set_active(bool active) = 0;                       // tắt thì làm xong việc dở, không bắt đầu việc mới
};

} // namespace ktmbot::gameplay
