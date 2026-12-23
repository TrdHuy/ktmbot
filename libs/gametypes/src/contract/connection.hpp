#pragma once
// Một kết nối game của một bot: đăng nhập SDK, vào thế giới, giữ nhịp tim, qua cổng, đăng nhập lại có giới hạn.
// Cài đặt (bọc ktmcore) nằm trong module session; worker chỉ thấy giao diện này.
#include "common.hpp"
#include "state.hpp"
#include "trace.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <ktmcore/serialization/framing.hpp>
#include <ktmcore/serialization/message.hpp>
#include <ktmcore/session/batch.hpp>
#include <ktmcore/session/world.hpp>

namespace ktmbot::contracts {

struct ConnectionConfig {
    std::string bot_id, world_id;
    std::string user, password;            // chỉ giữ trong bộ nhớ, không bao giờ ghi log
    std::string host = "127.0.0.1";
    int sdk_port = 23870, game_port = 23011;
    int world_server_id = 1;
    std::int64_t expected_role = 0;
    int reconnect_budget = 3, retry_backoff_ms = 5500, connect_timeout_ms = 15000;
    int region_enter_delay_ms = 1000;      // chờ sau 106 rồi mới gửi 124 (sửa lỗi qua cổng)
    std::size_t max_queued_bytes = 1048576;
    std::uint64_t lease_epoch = 0;
    // Worker còn giữ lease không. false thì không gửi gói nào, và lỗi lúc dừng ghi "interrupted by stop".
    std::function<bool()> owns_lease;
    // Gọi khi server tải role (gói 104): ghi role vào store. false thì không vào thế giới.
    std::function<bool(std::int64_t role)> assign_role;
    // Bot có chạy gameplay không: quyết định gửi 124 ban đầu và các dòng log gameplay-*.
    bool gameplay = false;
    bool observe_gameplay = false;          // KTM_BOT_OBSERVE_GAMEPLAY
    // Catalog gói gameplay. nullptr với observe_gameplay = true thì session dùng catalog gameplay mặc định của nó.
    std::shared_ptr<const ktmcore::serialization::Schema> catalog;
    BotTracer* tracer = nullptr;            // mượn; sống lâu hơn kết nối
};

// Các điểm worker được hỏi hoặc được báo trong vòng đời kết nối. Gọi đồng bộ trong poll().
struct ConnectionHooks {
    // Sau 104, trước 105. identity đã hợp lệ (role, lease, thế hệ kết nối). false thì dừng vào thế giới.
    std::function<bool(const SessionIdentity&)> on_role_loaded;
    // Server báo chuyển vùng (106) tới map đích. Trả true nếu gameplay đang chờ lần chuyển này
    // (đã kiểm lease và policy); false thì kết nối suspend("server-map-transition-resync").
    std::function<bool(const SessionIdentity&, int destination_map)> approve_region_entry;
    // Đã gửi 124 và server đặt nhân vật lên lưới. Gameplay có thể gọi reload() ngay trong hook.
    std::function<void(const SessionIdentity&)> on_region_entered;
    // Trước khi hủy socket, với identity cũ: đóng mọi ý định đang chờ thành indeterminate.
    std::function<void(const SessionIdentity& old_identity, const std::string& reason)> on_disconnect;
    // Mỗi gói kết nối đã gửi đi thành công, kể cả gói đăng nhập và nhịp tim do session tự gửi;
    // body đã bỏ lớp XOR. Dùng cho bên nhận khung (kênh xem).
    std::function<void(int command, std::span<const std::uint8_t> body)> on_sent;
};

enum class ConnectionPhase : std::uint8_t { offline, connecting, online, backoff, failed };

struct ConnectionMetrics {
    std::uint64_t frames = 0, hb_sent = 0, hb_ack = 0, auth_attempts = 0, reconnects = 0, online_ms = 0;
    std::uint64_t last_ack_ms = 0;
    std::string state = "offline", error;
};

class GameConnection {
public:
    using OnFrame = std::function<void(const ktmcore::serialization::Frame&, const ktmcore::session::WorldEvent&)>;
    virtual ~GameConnection() = default;
    virtual void set_hooks(ConnectionHooks hooks) = 0;
    // Góc nhìn trạng thái cho gameplay: thời điểm quan sát, cần resync map hay không.
    [[nodiscard]] virtual CoreStateView view() const = 0;
    // Chạy một vòng I/O: đọc gói, cập nhật World, gọi on_frame cho từng gói, xử lý đăng nhập lại.
    virtual void poll(std::uint64_t now_ms, const OnFrame& on_frame) = 0;
    [[nodiscard]] virtual ConnectionPhase phase() const = 0;
    [[nodiscard]] virtual const ConnectionMetrics& metrics() const = 0;
    // Danh tính phiên hiện tại (role, lease, thế hệ kết nối); invalid khi chưa online.
    [[nodiscard]] virtual SessionIdentity identity() const = 0;
    virtual bool transmit(const ktmcore::serialization::Frame& frame) = 0;
    [[nodiscard]] virtual std::size_t queued_bytes() const = 0;
    // Xung vị trí/tầm nhìn bình thường của client.
    virtual bool tick_scene(std::uint64_t now_ms, std::uint64_t wall_ms) = 0;
    // Yêu cầu nạp lại trạng thái từ server bằng đăng nhập lại, không tính vào ngân sách lỗi mạng.
    virtual void reload(std::string reason) = 0;
    virtual void suspend(std::string reason) = 0;
    virtual void close() = 0;
    [[nodiscard]] virtual ktmcore::session::Receiver& receiver() = 0;
    [[nodiscard]] virtual const ktmcore::serialization::Schema& schema() const = 0;
};

// Mọi kết nối của một worker dùng chung giới hạn đăng nhập SDK và một vòng chờ socket.
class ConnectionPool {
public:
    virtual ~ConnectionPool() = default;
    [[nodiscard]] virtual std::unique_ptr<GameConnection> open(const ConnectionConfig& config) = 0;
    // Số lượt đăng nhập SDK đang chờ (in trong worker-heartbeat pending-auth=).
    [[nodiscard]] virtual std::size_t pending_auth() const = 0;
    // Chờ tới khi có socket sẵn sàng hoặc hết timeout, rồi gom kết quả đăng nhập SDK về từng kết nối.
    // Không gọi GameConnection::poll(): worker tự gọi poll() của từng kết nối sau wait().
    virtual void wait(int timeout_ms) = 0;
};

} // namespace ktmbot::contracts
