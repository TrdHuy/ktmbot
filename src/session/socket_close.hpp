#pragma once
// Đóng socket TCP của bot bằng FIN, không gây RST (cài đặt riêng của module session).
// Linux gửi RST thay cho FIN khi close() lúc hàng đợi nhận còn dữ liệu chưa đọc, và cũng trả RST
// cho dữ liệu đến sau khi socket đã close(). Server game đẩy gói liên tục (nhịp tim, đồng bộ),
// nên đóng ngay giữa phiên có thể bị server ghi nhận là client reset.
// Trình tự: shutdown(SHUT_WR) gửi FIN ngay, vẫn đọc bỏ dữ liệu tới khi server đóng (EOF), rồi mới close().
#include <sys/socket.h>
#include <cerrno>
#include <cstddef>
#include <cstdint>

namespace ktmbot::session {

// Đọc bỏ mọi byte đang có, không chặn. true khi socket đã xong (EOF hoặc lỗi), có thể close() an toàn.
inline bool drain_socket(int fd, std::size_t max_bytes = 4u * 1024u * 1024u) {
    if (fd < 0) return true;
    std::uint8_t buf[32768];
    std::size_t total = 0;
    while (total < max_bytes) {
        const ssize_t n = ::recv(fd, buf, sizeof buf, MSG_DONTWAIT);
        if (n == 0) return true;
        if (n < 0) {
            if (errno == EINTR) continue;
            return !(errno == EAGAIN || errno == EWOULDBLOCK);
        }
        total += static_cast<std::size_t>(n);
    }
    return false;
}

// Bắt đầu đóng: gửi FIN và đọc bỏ phần đã đến. true khi phải chờ server đóng (gọi drain_socket khi
// socket đọc được, close() khi nó trả true). false khi close() được ngay: server đã đóng, hoặc socket
// không còn kết nối (chưa nối xong, đã lỗi) nên không còn phiên TCP nào để gửi RST.
inline bool begin_graceful_close(int fd) {
    if (fd < 0) return false;
    if (::shutdown(fd, SHUT_WR) != 0) return false;
    return !drain_socket(fd);
}

} // namespace ktmbot::session
