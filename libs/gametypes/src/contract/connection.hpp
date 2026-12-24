#pragma once
// Một kết nối game của một bot: đăng nhập SDK, vào thế giới, giữ nhịp tim, đổi map trong phiên.
// Cài đặt (bọc ktmcore) nằm trong module session; worker chỉ thấy giao diện này.
//
// Contract "luôn ở trong game" (owner chốt 24/12/2026): một kết nối đăng nhập đúng MỘT lần. Như client thật, bot ở
// trong game tới khi người vận hành tắt bot trên dashboard hoặc mất kết nối thật. Kết nối không bao giờ tự đăng nhập
// lại, vì bất kỳ lý do gì (qua cổng, Xa Phu, kẹt đường, đòn bị từ chối, xác nhận vị trí, hồi sinh, đổi trạng thái).
// Phiên kết thúc thì kết nối ở pha ended mãi; chỉ worker mở kết nối mới, khi người vận hành tắt rồi bật lại bot.
#include "common.hpp"
#include "state.hpp"
#include "trace.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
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
    // CHUYỂN TIẾP: reconnect_budget, retry_backoff_ms không còn nghĩa (không tự đăng nhập lại). PR cài đặt xóa hai
    // trường này; test bảo vệ tests/in_game_guard_test.py kiểm đã xóa.
    int reconnect_budget = 3, retry_backoff_ms = 5500;
    int connect_timeout_ms = 15000;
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

// Ai hoặc cái gì kết thúc phiên. Mỗi giá trị là một tên ổn định trong log `bot-session=` (xem session_end_cause_name).
enum class SessionEndCause : std::uint8_t {
    operator_stop,   // người vận hành tắt bot trên dashboard (desired khác online), worker mất lease hoặc worker thoát
    network,         // mất kết nối mạng: lỗi socket, không nối được, hết hạn chờ ACK nhịp tim, quá hạn một bước đăng nhập
    server_closed,   // server đóng kết nối hoặc đá bot ra; server_code là mã server gửi trước khi đóng (0 = không có)
    login_rejected,  // SDK hoặc GameServer từ chối đăng nhập, vào thế giới hay role (sai tài khoản, role không khớp...)
    bot_fault        // lỗi trong bot: ngoại lệ khi xử lý gói, gói bắt buộc không gửi được, hàng đợi đầy
};

[[nodiscard]] constexpr const char* session_end_cause_name(SessionEndCause cause) noexcept {
    switch (cause) {
    case SessionEndCause::operator_stop: return "operator_stop";
    case SessionEndCause::network: return "network";
    case SessionEndCause::server_closed: return "server_closed";
    case SessionEndCause::login_rejected: return "login_rejected";
    case SessionEndCause::bot_fault: return "bot_fault";
    }
    return "bot_fault";
}

// Phiên kết thúc: vì sao và ai gây ra. reason là tiếng Việt hoặc nguyên văn lỗi, không bao giờ chứa mật khẩu hay token.
struct SessionEnd {
    SessionEndCause cause = SessionEndCause::bot_fault;
    std::string reason;
    std::int64_t server_code = 0;
};

// Các điểm worker được báo trong vòng đời kết nối. Gọi đồng bộ trong poll(). Vòng đời một kết nối:
//   (on_role_loaded → on_online → (on_map_change → on_region_entered)*)? → on_ended (đúng một lần)
// Không có nhánh quay lại đăng nhập: sau on_ended kết nối ở pha ended, không gọi hook nào nữa.
struct ConnectionHooks {
    // Sau 104, trước 105. identity đã hợp lệ (role, lease, thế hệ kết nối). false thì dừng vào thế giới.
    std::function<bool(const SessionIdentity&)> on_role_loaded;
    // Đăng nhập xong: server trả 106 (PLAY_GAME) và kết nối đã gửi 124 (ENTERMAP) lần đầu, pha thành online.
    // view() lúc này có map, tọa độ, cấp của role từ gói 104. Gọi đúng một lần cho mỗi kết nối.
    std::function<void(const SessionIdentity&)> on_online;
    // Server báo đổi map thành công (123, ErrorCode -1): role đã mang map và tọa độ mới của gói 123. Như client
    // (PlayZone_Network.cs:599-614 → ServerMapConversion), kết nối LUÔN làm theo trên cùng socket: tải map, gửi 106,
    // nhận 106, gửi 124. Không hỏi gameplay, không từ chối, không đăng nhập lại. Hook chỉ để báo (log, bộ não).
    std::function<void(const SessionIdentity&, int destination_map)> on_map_change;
    // Đã gửi 124 và server đặt nhân vật lên lưới map mới; kết nối đã về online trên cùng socket, cùng thế hệ.
    std::function<void(const SessionIdentity&)> on_region_entered;
    // Phiên kết thúc, trước khi hủy socket, với identity cũ: đóng mọi ý định đang chờ thành indeterminate. Gọi đúng
    // một lần (cả khi close()). end.cause cho biết ai gây ra; chưa từng on_online thì đây là lần đăng nhập lỗi.
    std::function<void(const SessionIdentity& old_identity, const SessionEnd& end)> on_ended;
    // CHUYỂN TIẾP: approve_region_entry thay bằng on_map_change (kết nối không hỏi, không từ chối đổi map);
    // on_disconnect thay bằng on_ended. PR cài đặt xóa hai trường này.
    std::function<bool(const SessionIdentity&, int destination_map)> approve_region_entry;
    std::function<void(const SessionIdentity& old_identity, const std::string& reason)> on_disconnect;
    // Mỗi gói kết nối đã gửi đi thành công, kể cả gói đăng nhập và nhịp tim do session tự gửi;
    // body đã bỏ lớp XOR. Dùng cho bên nhận khung (kênh xem).
    std::function<void(int command, std::span<const std::uint8_t> body)> on_sent;
};

// offline: chưa poll lần nào; connecting: đang đăng nhập (SDK, token, role, 104, 105, 106) hoặc đang đổi map
// (106/124 sau gói 123); online: trong game; ended: phiên đã kết thúc (ended() có giá trị), không bao giờ rời pha này.
// CHUYỂN TIẾP: backoff và failed thuộc đường tự đăng nhập lại cũ; PR cài đặt xóa, failed đổi thành ended.
enum class ConnectionPhase : std::uint8_t { offline, connecting, online, backoff, failed, ended };

struct ConnectionMetrics {
    // CHUYỂN TIẾP: reconnects luôn 0 khi không tự đăng nhập lại; PR cài đặt xóa trường này.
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
    // Chạy một vòng I/O: lần đầu bắt đầu đăng nhập; đọc gói, cập nhật World, gọi on_frame cho từng gói, đổi map
    // trong phiên. Pha ended thì không làm gì (không đăng nhập lại).
    virtual void poll(std::uint64_t now_ms, const OnFrame& on_frame) = 0;
    [[nodiscard]] virtual ConnectionPhase phase() const = 0;
    [[nodiscard]] virtual const ConnectionMetrics& metrics() const = 0;
    // Danh tính phiên hiện tại (role, lease, thế hệ kết nối); invalid khi chưa online.
    [[nodiscard]] virtual SessionIdentity identity() const = 0;
    virtual bool transmit(const ktmcore::serialization::Frame& frame) = 0;
    [[nodiscard]] virtual std::size_t queued_bytes() const = 0;
    // Xung vị trí/tầm nhìn bình thường của client.
    virtual bool tick_scene(std::uint64_t now_ms, std::uint64_t wall_ms) = 0;
    // Kết thúc phiên (worker gọi khi lỗi trong bot hoặc mất quyền; session tự gọi khi mất mạng, server đóng,
    // đăng nhập bị từ chối): gọi on_ended đúng một lần, hủy socket, pha thành ended, ended() trả end.
    // Không bao giờ hẹn đăng nhập lại. Gọi lần nữa khi đã ended thì không làm gì.
    // CHUYỂN TIẾP: thân mặc định gọi suspend để build không gãy; PR cài đặt đổi thành `= 0`.
    virtual void end(SessionEnd end) { suspend(end.reason); }
    // Lý do phiên kết thúc; nullopt khi phiên chưa kết thúc. CHUYỂN TIẾP: PR cài đặt đổi thành `= 0`.
    [[nodiscard]] virtual std::optional<SessionEnd> ended() const { return std::nullopt; }
    // Người vận hành tắt bot (hoặc worker thoát): như end({operator_stop, ...}); sau đó pha ended.
    virtual void close() = 0;
    // CHUYỂN TIẾP — CẤM dùng: hai hàm của đường tự đăng nhập lại cũ. PR cài đặt xóa; test bảo vệ kiểm đã xóa.
    virtual void reload(std::string reason) = 0;
    virtual void suspend(std::string reason) = 0;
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
