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
- src/session_monitor.hpp, src/world_projection.hpp → `session_monitor.hpp`, `world_projection.hpp` (chuyển tiếp)
- src/protocol/* → `protocol/`
- src/state/* → `state/`
- tests/{session_monitor,world_projection,dispatcher,async_network}_test.cpp → `tests/`

Còn lại:

- phần kết nối trong src/worker/async_bot.hpp (login, phase, backoff, region enter, transmit), chờ contract mới

## Build và test riêng

- Target `ktmbot_session` (INTERFACE, khai báo trong `CMakeLists.txt` của module).
- `ctest -R module_session` chạy test trong `tests/` của module.

## Điều cấm

Không chứa luật chơi. Không đọc store. Không ghi mật khẩu/token ra log.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
