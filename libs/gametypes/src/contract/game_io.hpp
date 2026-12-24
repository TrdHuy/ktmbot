#pragma once
// Giao diện một nhịp chơi giữa worker (giữ kết nối) và gameplay (ra quyết định).
// Kiểu dùng chung của hai module anh em nên đặt ở thư viện (architecture §8, quy tắc 5, 9).
#include "protocol.hpp"
#include "state.hpp"
#include "budget.hpp"
#include "behavior_config.hpp"
#include "trace.hpp"
#include <optional>
#include <cstdint>
#include <functional>
#include <memory>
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
    // Mover là module duy nhất ghi vào đây: vị trí của role (thẻ 13, 14, 15 của World) theo đường đang đi dự tính, như
    // client đặt Coordinate mỗi khung hình (Client GSprite_Moving.cs:56-69, 115-118). Module khác chỉ đọc.
    ktmcore::session::Receiver& receiver;
    const ktmcore::serialization::Schema& schema;
    std::uint64_t now_ms = 0;
    const StartIntent& start;
    const FinishIntent& finish;
    const Send& send;
    BotTracer* trace = nullptr;            // vết chi tiết của bot (dialog, hit, cast, hunt...); nullptr = không ghi
};

// Bộ não đang chờ server chuyển bot sang map khác (qua cổng, hồi sinh về thành) trong phiên session.
struct RegionEntry { SessionIdentity session; int destination_map = 0; };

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
    // Config hành vi hiệu lực (contract config-hanh-vi, config/README.md). Worker gọi trên Brain trước nhịp đầu và mỗi
    // lần file config của bot đổi (bản mới đã hợp lệ); Brain chuyển cho mọi module con. Module đọc khóa từ bản mới nhất
    // ở mỗi quyết định, không giữ giá trị mặc định riêng. Thân rỗng cho module không đọc khóa nào (ví dụ Mover giả của
    // test); module có khóa override và chưa nhận config thì không làm gì có side effect.
    virtual void set_behavior_config(std::shared_ptr<const BehaviorConfig> config) { (void)config; }
};

// Bộ não của một bot: sống sót luôn ưu tiên, rồi mới tới hoạt động theo thứ tự cấu hình.
// Hành vi và danh sách hoạt động (activity_order, activity_<id>) đều đọc từ config hành vi (set_behavior_config), không
// cần khởi động lại; không còn kênh Behavior hay danh sách hoạt động dựng từ bảng settings.
class Brain : public Capability {
public:
    // Hoạt động đang chạy ("" nếu không có), để worker ghi log và dashboard hiển thị.
    [[nodiscard]] virtual std::string activity() const = 0;
    // Có được gửi xung vị trí 112 ở nhịp này không. Client gửi 112 mỗi 800 ms cả lúc đang đi, với vị trí tự tính
    // (Client GScene.cs:37-42, GScene_BackgroundWork.cs:68-84, TCPGame.cs:539-559); bot cũng gửi khi Mover đang đi bộ
    // (Mover::walking). Không gửi khi đang qua cổng/NPC, đang chờ đối chiếu sau khi đăng nhập lại, hoặc đang hồi phục.
    [[nodiscard]] virtual bool scene_pulse_allowed() const = 0;

    // Vòng đời phiên, worker gọi theo thứ tự: role_loaded → (region_entry/region_entered)* → socket_closed.
    // Server tải role (104) ở phiên mới, trước 105. false thì worker dừng vào thế giới, không gửi lại gì
    // (lý do ở status().reason, ví dụ đối chiếu di chuyển dở thất bại).
    [[nodiscard]] virtual bool role_loaded(const GameIo& io) = 0;
    // Khi server báo cần đồng bộ map: có giá trị nghĩa là bộ não đang chờ đúng lần chuyển này; worker
    // gửi 106 rồi 124 cho destination_map. Không có giá trị thì worker suspend("server-map-transition-resync").
    [[nodiscard]] virtual std::optional<RegionEntry> region_entry() const = 0;
    // Sau khi server đặt bot lên lưới map mới. true: đã ghi nhận, worker đăng nhập lại để server xác nhận
    // (log main-portal-region=PASS); false: worker suspend vì mất quyền.
    [[nodiscard]] virtual bool region_entered(const GameIo& io) = 0;
    // Socket cũ đã hủy (mất mạng, mất lease, đóng chủ động). Không gọi khi chỉ xin nạp lại trong cùng phiên.
    // Ý định đang chờ của phiên old đóng là indeterminate qua finish; now_ms để tính hạn thử lại.
    virtual void socket_closed(const SessionIdentity& old, std::uint64_t now_ms, const FinishIntent& finish) = 0;
};

} // namespace ktmbot::contracts
