#pragma once
// Giao diện một nhịp chơi giữa worker (giữ kết nối) và gameplay (ra quyết định).
// Kiểu dùng chung của hai module anh em nên đặt ở contract gốc (architecture §8, quy tắc 5).
#include "protocol.hpp"
#include "state.hpp"
#include "budget.hpp"
#include "behavior.hpp"
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include <ktmcore/serialization/framing.hpp>
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/session/batch.hpp>
#include <ktmcore/session/world.hpp>

namespace ktmbot::contracts {

// Ghi nhật ký ý định trước khi gửi và kết quả sau khi server xác nhận (đang là QaStartIntent/QaFinishIntent).
using StartIntent = std::function<bool(const ProtocolRequest&, const std::string& before_state)>;
using FinishIntent = std::function<bool(const ProtocolOutcome&, const SessionIdentity& current,
                                        const std::string& receipt, bool reconciled)>;
// Gửi một gói lên server qua kết nối đang giữ lease. Trả false thì không được coi là đã gửi.
using Send = std::function<bool(int command, std::span<const std::uint8_t> body)>;

// Mọi thứ một module gameplay được dùng trong một nhịp. Mượn, không giữ qua nhịp sau.
struct GameIo {
    const CoreStateView& view;
    const WorkerBudget& budget;
    ktmcore::session::Receiver& receiver;
    const ktmcore::serialization::Schema& schema;
    std::uint64_t now_ms = 0;
    const StartIntent& start;
    const FinishIntent& finish;
    const Send& send;
};

enum class TickResult : std::uint8_t {
    idle,     // không có gì để làm ở nhịp này
    working,  // đang làm, đã hoặc chưa gửi gói
    reload,   // cần worker nạp lại trạng thái từ server (đăng nhập lại), không phải lỗi mạng
    done,     // xong mục tiêu được giao
    failed    // dừng hẳn; lý do ở status().reason
};

struct CapabilityStatus {
    bool busy = false;          // đang giữa một hành động không được ngắt (đi dở, chờ xác nhận)
    std::string reason;         // vì sao đang chờ hoặc dừng, tiếng Việt, hiện trên dashboard
};

// Một khả năng có nhịp. Mọi module gameplay con và bộ não gameplay đều theo giao diện này.
class Capability {
public:
    virtual ~Capability() = default;
    virtual TickResult tick(GameIo& io) = 0;
    // Mỗi gói server gửi về, sau khi ktmcore đã cập nhật World.
    virtual void observe(const ktmcore::serialization::Frame& frame,
                         const ktmcore::session::WorldEvent& event, const GameIo& io) = 0;
    // Mất kết nối hoặc mất lease: ý định đang chờ phải được đóng là indeterminate, không gửi lại.
    virtual void interrupted(const FinishIntent& finish) = 0;
    [[nodiscard]] virtual CapabilityStatus status() const = 0;
};

// Bộ não của một bot: sống sót luôn ưu tiên, rồi mới tới hoạt động theo thứ tự cấu hình.
class Brain : public Capability {
public:
    // Hành vi và danh sách hoạt động đọc lại mỗi lần ra quyết định, không cần khởi động lại.
    virtual void set_behavior(const Behavior& behavior) = 0;
    virtual void set_activities(const std::vector<std::string>& ranked) = 0;
    // Hoạt động đang chạy ("" nếu không có), để worker ghi log và dashboard hiển thị.
    [[nodiscard]] virtual std::string activity() const = 0;
    // Có được gửi xung vị trí ở nhịp này không (không gửi khi đang chờ server xác nhận di chuyển).
    [[nodiscard]] virtual bool scene_pulse_allowed() const = 0;
};

} // namespace ktmbot::contracts
