#pragma once
// Một kết nối game của một bot: đăng nhập SDK, vào thế giới, giữ nhịp tim, đổi map trong phiên.
// Cài đặt (bọc ktmcore) nằm trong module session; worker chỉ thấy giao diện này.
//
// Contract "luôn ở trong game" (owner chốt 24/12/2026): một kết nối đăng nhập đúng MỘT lần. Như client thật, bot ở
// trong game tới khi người vận hành tắt bot trên dashboard hoặc mất kết nối thật. Kết nối không bao giờ tự đăng nhập
// lại, vì bất kỳ lý do gì (qua cổng, Xa Phu, kẹt đường, đòn bị từ chối, xác nhận vị trí, hồi sinh, đổi trạng thái).
// Phiên kết thúc thì kết nối ở pha ended mãi; chỉ worker mở kết nối mới, khi người vận hành tắt rồi bật lại bot.
#include "common.hpp"
#include "control.hpp"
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

// Ai hoặc cái gì kết thúc phiên. Mỗi giá trị là một tên ổn định trong log `bot-session=` (xem session_end_cause_name).
enum class SessionEndCause : std::uint8_t {
    operator_stop,   // người vận hành tắt bot trên dashboard (desired khác online) hoặc worker thoát
    network,         // mất kết nối mạng: lỗi socket, không nối được, hết hạn chờ ACK nhịp tim, quá hạn một bước đăng nhập
    server_closed,   // server đóng kết nối hoặc đá bot ra; server_code là mã server gửi trước khi đóng (0 = không có)
    login_rejected,  // SDK hoặc GameServer từ chối đăng nhập, vào thế giới hay role (sai tài khoản, role không khớp...)
    bot_fault,       // lỗi trong bot: ngoại lệ khi xử lý gói, gói bắt buộc không gửi được, hàng đợi đầy
    lease_lost       // worker không còn quyền giữ bot: worker khác đã nhận (epoch đổi) hoặc lease đã bị trả; không ai tắt
                     // bot. Quá hạn mà chưa ai nhận thì chưa phải lease_lost: worker gia hạn và giữ phiên (#261)
};

struct ConnectionConfig {
    std::string bot_id, world_id;
    std::string user, password;            // chỉ giữ trong bộ nhớ, không bao giờ ghi log
    std::string host = "127.0.0.1";
    int sdk_port = 23870, game_port = 23011;
    int world_server_id = 1;
    std::int64_t expected_role = 0;
    int connect_timeout_ms = 15000;
    int region_enter_delay_ms = 1000;      // chờ sau 106 rồi mới gửi 124 (sửa lỗi qua cổng)
    std::size_t max_queued_bytes = 1048576;
    std::uint64_t lease_epoch = 0;
    // Worker còn giữ lease không. false thì không gửi gói nào, và lỗi lúc dừng ghi "interrupted by stop".
    std::function<bool()> owns_lease;
    // Gọi khi owns_lease trả false và phiên phải kết thúc: operator_stop (người vận hành đã tắt bot) hoặc lease_lost
    // (worker khác đã nhận bot). Không đặt thì session dùng operator_stop như trước.
    std::function<SessionEndCause()> stop_cause;
    // Gọi khi server tải role (gói 104): ghi role vào store. false thì không vào thế giới.
    std::function<bool(std::int64_t role)> assign_role;
    // Bot có chạy gameplay không: quyết định gửi 124 ban đầu và các dòng log gameplay-*.
    bool gameplay = false;
    bool observe_gameplay = false;          // KTM_BOT_OBSERVE_GAMEPLAY
    // Catalog gói gameplay. nullptr với observe_gameplay = true thì session dùng catalog gameplay mặc định của nó.
    std::shared_ptr<const ktmcore::serialization::Schema> catalog;
    BotTracer* tracer = nullptr;            // mượn; sống lâu hơn kết nối
};

[[nodiscard]] constexpr const char* session_end_cause_name(SessionEndCause cause) noexcept {
    switch (cause) {
    case SessionEndCause::operator_stop: return "operator_stop";
    case SessionEndCause::network: return "network";
    case SessionEndCause::server_closed: return "server_closed";
    case SessionEndCause::login_rejected: return "login_rejected";
    case SessionEndCause::bot_fault: return "bot_fault";
    case SessionEndCause::lease_lost: return "lease_lost";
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
    // Mỗi gói kết nối đã gửi đi thành công, kể cả gói đăng nhập và nhịp tim do session tự gửi;
    // body đã bỏ lớp XOR. Dùng cho bên nhận khung (kênh xem).
    std::function<void(int command, std::span<const std::uint8_t> body)> on_sent;
};

// offline: chưa poll lần nào; connecting: đang đăng nhập (SDK, token, role, 104, 105, 106) hoặc đang đổi map
// (106/124 sau gói 123); online: trong game; ended: phiên đã kết thúc (ended() có giá trị), không bao giờ rời pha này.
enum class ConnectionPhase : std::uint8_t { offline, connecting, online, ended };

struct ConnectionMetrics {
    std::uint64_t frames = 0, hb_sent = 0, hb_ack = 0, auth_attempts = 0, online_ms = 0;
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
    // ----- Người điều khiển bot (KiemTheMobile#294; src/session/AGENTS.md, mục cùng tên) -----
    // Thân mặc định là "chưa có tính năng"; session thật cài cả ba hàm.
    // Gửi một gói của người điều khiển, packet = [u16 command LE][body]. none: đã gửi, hoặc bỏ im lặng vì session_owned.
    // Mã khác: không gửi gì. Gói sai không bao giờ làm phiên kết thúc.
    //   malformed    ngắn hơn 2 byte, dài hơn kMaxControlPacket; hoặc 107, 112, 123, 413 giải mã không được hay có role
    //                khác role của phiên (server đóng kết nối với gói như vậy);
    //   forbidden    control_packet_rule là forbidden; hoặc 123 có TeleportID < 0 khi server không có gói 162 đang chờ trả
    //                lời (server đóng kết nối: KT_TCPHandler_Map.cs, nhánh teleportID < 0);
    //   changing_map pha không phải online, hoặc còn gói 162 chưa trả lời và gói này không phải 123. Gói client tự gửi
    //                (control_packet_is_automatic) lúc đó thì bỏ im lặng, trả none.
    // Gửi 107 (điểm đầu), 112, 413 xong thì ghi vị trí trong gói vào World (thẻ 13, 14; 413 thêm 15), vì server không gửi
    // lại chuyển động của chính nhân vật. 161, 45016, 45020 của server vẫn ghi đè như thường.
    [[nodiscard]] virtual ControlCode relay(std::span<const std::uint8_t> packet) {
        (void)packet;
        return ControlCode::disabled;
    }
    // Server đã gửi 162 mà chưa ai trả lời bằng 123.
    [[nodiscard]] virtual bool transfer_waiting() const { return false; }
    // Dọn những gì người điều khiển để dở trên server, gọi lặp mỗi vòng tới khi trả true. true khi pha online và:
    //   - không còn 162 chờ: session tự trả lời 123 với TeleportID -1 như client;
    //   - nhân vật đứng: gói đi cuối của người (107) chưa có 413 thì gửi 413 tại vị trí trong World;
    //   - không còn giao dịch (172, Cancel) hay gian hàng (175, Cancel) người đã mở trong lượt này. Còn gian hàng thì
    //     server bỏ im lặng mọi 107 của bot (KT_TCPHandler_Moving.cs, StallDataItem != null).
    // Không gửi lại cùng một gói dọn trong reply_ms. Phiên ended thì trả true.
    [[nodiscard]] virtual bool settle_control(std::uint64_t now_ms, std::uint64_t reply_ms) {
        (void)now_ms; (void)reply_ms;
        return true;
    }
    // Kết thúc phiên (worker gọi khi lỗi trong bot hoặc mất quyền; session tự gọi khi mất mạng, server đóng,
    // đăng nhập bị từ chối): gọi on_ended đúng một lần, hủy socket, pha thành ended, ended() trả end.
    // Không bao giờ hẹn đăng nhập lại. Gọi lần nữa khi đã ended thì không làm gì.
    virtual void end(SessionEnd end) = 0;
    // Lý do phiên kết thúc; nullopt khi phiên chưa kết thúc.
    [[nodiscard]] virtual std::optional<SessionEnd> ended() const = 0;
    // Người vận hành tắt bot (hoặc worker thoát): như end({operator_stop, ...}); sau đó pha ended.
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
