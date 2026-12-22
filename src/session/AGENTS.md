# Module `src/session`

Trạng thái: đã chuyển (refactor/module). Test `module_boundary` ép quy tắc include cho module này.

## Làm gì

Một kết nối game của một bot: đăng nhập SDK, chọn role, vào thế giới, nhịp tim, xung vị trí, qua cổng và đăng nhập lại có giới hạn. Bọc ktmcore; không ra quyết định gameplay.

## Contract cung cấp

`make_connection_pool(max_auth)` trả `contracts::ConnectionPool`; `open(config)` trả `contracts::GameConnection` (`src/contract/connection.hpp`). Worker gắn `ConnectionHooks` để duyệt chuyển vùng, nhận role và đóng ý định khi mất kết nối.

## Contract dùng

ktmcore; `src/contract/` (connection, common, state, trace).

## Cài đặt bên trong

- `connection_pool.cpp`: `Connection` (cài `GameConnection`) và `Pool` (cài `ConnectionPool`), tách nguyên văn
  từ phần kết nối của `src/worker/async_bot.hpp` cũ.
- `client.hpp`, `session_monitor.hpp`, `world_projection.hpp`, `protocol/`, `state/`: dời từ `src/` gốc.

Quy ước khi dùng pool (worker phải theo):

- `wait(timeout)` gom một lần `::poll` cho mọi socket và nhận kết quả SDK; sự kiện được ghi vào từng kết nối.
  Worker gọi `poll()` của từng kết nối ngay sau đó, trong phạm vi log của bot (`BotScope`), để dòng log giữ hậu tố `bot=`.
- `poll()` lần lượt: xử lý socket (chỉ khi `owns_lease()`), kết quả SDK, xin lượt SDK mới, rồi nhịp kết nối
  (timeout đăng nhập, vào vùng sau cổng, nhịp tim).
- `on_disconnect` được gọi một lần cho mỗi lần hủy kết nối (suspend, reload, close), trước khi hủy socket.
  `old_identity.connection_generation == 0` nghĩa là lúc đó không có socket (SDK hỏng, đang đổi socket).
- `on_role_loaded` ném lỗi thì kết nối suspend với đúng lý do đó.
- `owns_lease` chặn xử lý gói về, gửi 124 ban đầu và gói vào vùng; nhịp tim vẫn gửi như trước.
- `region_enter_delay_ms` (mặc định 1000) là thời gian chờ sau khi server trả 106 rồi mới gửi 124.

## Build và test riêng

- Target `ktmbot_session` (STATIC, khai báo trong `CMakeLists.txt` của module); worker link vào target này.
- Test riêng: `session_connection`, `session_monitor`, `world_projection`, `dispatcher`, `async_network`.
- `ctest -R module_session` chạy test trong `tests/` của module.

## Điều cấm

Không chứa luật chơi. Không đọc store. Không ghi mật khẩu/token ra log.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
