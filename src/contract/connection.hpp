#pragma once
// Một kết nối game của một bot: đăng nhập SDK, vào thế giới, giữ nhịp tim, qua cổng, đăng nhập lại có giới hạn.
// Cài đặt (bọc ktmcore) nằm trong module session; worker chỉ thấy giao diện này.
#include "common.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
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

using ConnectionFactory = std::function<std::unique_ptr<GameConnection>(const ConnectionConfig&)>;

} // namespace ktmbot::contracts
