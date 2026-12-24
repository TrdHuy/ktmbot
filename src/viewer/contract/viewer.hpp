#pragma once
// Kênh xem (#228): cho client Godot ở chế độ khán giả thấy đúng những gì bot thấy, live.
// Worker đưa mọi khung đi qua kết nối của bot vào BotFeed; FeedHub giữ ảnh chụp và phát cho
// người xem qua socket loopback. Dashboard nối vào hub, kiểm ticket rồi chuyển sang WebSocket.
// Kênh xem không bao giờ gửi gì lên server game.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ktmbot::viewer {

enum class Direction : std::uint8_t {
    server_to_bot = 0,   // khung server gửi bot, nguyên dạng [u32 độ dài][u16 command][body]
    bot_to_server = 1    // khung bot gửi lên, CHỈ các command trong FeedOptions::bot_commands
};

struct FeedOptions {
    // Khung bot gửi lên được chép cho người xem, để client vẽ chuyển động và kỹ năng của bot
    // (server không gửi lại chuyển động của chính nhân vật). Mặc định: di chuyển, dừng, kỹ năng, vị trí.
    std::vector<int> bot_commands{107, 413, 45009, 50008, 112};
    // Giới hạn ảnh chụp (từ lần vào map gần nhất) cho người xem vào giữa chừng.
    std::size_t max_snapshot_bytes = 4u << 20;
    // Mỗi người xem có hàng đợi riêng; đầy thì người đó bị ngắt với lý do "chậm", bot không bị chặn.
    std::size_t max_viewer_backlog_bytes = 1u << 20;
    std::size_t max_viewers_per_bot = 4;
};

// Một bot. Mọi hàm không chặn, không ném lỗi ra ngoài và không bao giờ làm bot chậm.
class BotFeed {
public:
    virtual ~BotFeed() = default;
    // Gọi cho từng khung sau khi worker đã xử lý. Trước khung 104 (role_data) của phiên hiện tại,
    // mọi khung bị bỏ: kênh xem không chứa gói đăng nhập, SDK hay danh sách role.
    virtual void frame(Direction direction, int command, std::span<const std::uint8_t> body) = 0;
    // Kết nối của bot đóng; ảnh chụp bị xóa tới phiên sau. Theo reason:
    //   "bot dừng": người xem nhận bản ghi kết thúc (loại 3) ngay.
    //   lý do khác ("bot mất kết nối"): giữ người xem, chờ phiên mới (khung 104, khi người vận hành bật lại bot)
    //   tối đa 120 giây; quá hạn thì gửi loại 3 với lý do đó. Bot không tự vào lại phiên.
    virtual void disconnected(const std::string& reason) = 0;
};

// Một worker. Nghe ở loopback; port in vào log `viewer-port=` để dashboard tìm.
class FeedHub {
public:
    virtual ~FeedHub() = default;
    [[nodiscard]] virtual std::unique_ptr<BotFeed> open(const std::string& bot_id) = 0;
    // Phục vụ người xem; gọi trong vòng lặp của worker, chờ tối đa timeout_ms.
    virtual void poll(int timeout_ms) = 0;
    [[nodiscard]] virtual std::uint16_t port() const = 0;
};

// bind phải là địa chỉ loopback; port 0 = hệ điều hành chọn. Lỗi mở socket thì ném std::runtime_error.
[[nodiscard]] std::unique_ptr<FeedHub> make_feed_hub(const FeedOptions& options,
                                                     const std::string& bind = "127.0.0.1",
                                                     std::uint16_t port = 0);

// Giao thức socket loopback hub <-> dashboard (dashboard là bên nối vào):
//   dashboard gửi một dòng: "WATCH <bot_id>\n"
//   hub trả từng bản ghi: [u8 loại][u32 độ dài nội dung, little-endian][nội dung]
//     loại 0: khung server_to_bot, nội dung = [u32 độ dài][u16 command][body] như trên dây
//     loại 1: khung bot_to_server đã bỏ lớp XOR, cùng dạng
//     loại 2: hết ảnh chụp, từ đây là live
//     loại 3: kết thúc, nội dung = lý do (UTF-8), một trong: "bot không online", "bot dừng",
//             "bot mất kết nối" (hết hạn chờ phiên mới), "chậm",
//             "quá nhiều người xem", "lệnh không hợp lệ", "kênh xem dừng"
//   Giữa hai phiên, người xem đang nối nhận khung 104 của phiên mới rồi live tiếp, không có loại 2 mới.
inline constexpr std::uint8_t kRecordServer = 0, kRecordBot = 1, kRecordLive = 2, kRecordEnd = 3;

} // namespace ktmbot::viewer
