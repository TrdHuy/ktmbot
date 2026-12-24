# Module `src/session`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Một kết nối game của một bot: đăng nhập SDK, chọn role, vào thế giới, nhịp tim, xung vị trí, qua cổng và đăng nhập lại có giới hạn. Bọc ktmcore; không ra quyết định gameplay.

## Contract cung cấp

`make_connection_pool(max_auth)` trả `contracts::ConnectionPool`; `open(config)` trả `contracts::GameConnection` (`libs/gametypes/src/contract/connection.hpp`). Worker gắn `ConnectionHooks` để duyệt chuyển vùng, nhận role và đóng ý định khi mất kết nối.

## Contract dùng

ktmcore; `src/contract/` (connection, common, protocol, state).

## Code chuyển về đây

Đã dời (giữ nguyên logic):

- src/client.hpp → `client.hpp`
- src/protocol/* → gốc module (`async_network.hpp`, `async_sdk.hpp`, `dispatcher.hpp`, `gameplay_catalog.hpp`,
  `session_monitor.hpp`, `wire_helpers.hpp`); trước đây ở `protocol/`
- src/state/* → gốc module (`world_projection.hpp`); trước đây ở `state/`
- tests/{session_monitor,world_projection,dispatcher,async_network}_test.cpp → `tests/`

- phần kết nối trong src/worker/async_bot.hpp (login, phase, backoff, region enter, transmit) → `connection_pool.cpp`
  cài `make_connection_pool`; đường cũ trong worker đã xóa ở PR ghép

Đóng socket game: không `close()` thẳng. `Pool` gửi FIN bằng `shutdown(SHUT_WR)`, đọc bỏ dữ liệu tới khi
server đóng (tối đa 2 giây) rồi mới `close()` (`socket_close.hpp`). `close()` lúc còn dữ liệu chưa đọc làm
Linux gửi TCP reset, server ghi `client_reset`.

`protocol/` và `state/` đã gộp vào gốc module (architecture §8 quy tắc 6): không có gì đáng khai báo contract
riêng, và ngoài session chỉ còn test gốc `tests/` và `app/poc/` include thẳng các header này (module khác
trong `src/` không include).

## Build và test riêng

- Target `ktmbot_session` (STATIC `connection_pool.cpp`, khai báo trong `CMakeLists.txt` của module).
- `ctest -R 'module_session|session_|world_projection|dispatcher|async_network'` chạy test trong `tests/`
  của module; `session_connection` kiểm vòng đời kết nối không cần server, `session_connection_role_frame` kiểm gói 104
  lúc bắt tay tới `on_frame` (để kênh xem bắt đầu phiên), `session_socket_close` kiểm
  đóng socket ra FIN chứ không phải RST.

## Điều cấm

Không chứa luật chơi. Không đọc store. Không ghi mật khẩu/token ra log.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
