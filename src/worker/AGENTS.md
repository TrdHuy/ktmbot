# Module `src/worker`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Tiến trình worker: nhận bot từ store, giữ lease, mỗi bot một kết nối và một bộ não; ghi nhật ký ý định trước khi gửi; đọc lại cấu hình hành vi/hoạt động mỗi giây.

## Contract cung cấp

`run(ports, world)` chạy vòng worker; `WorkerPorts` là những gì gốc phải đưa vào.

## Contract dùng

`src/contract/` (store, connection, game_io, trace, game_data).

## Code chuyển về đây

- src/worker/daemon.cpp
- phần điều phối trong src/worker/async_bot.hpp (lease, budget, gọi brain, log activity); phần kết nối đã tách sang `session` (dùng qua `ConnectionPool`/`GameConnection` và `ConnectionHooks`)
- app/poc/pool.cpp (POC, nếu giữ)

## Build và test riêng

- Target `ktmbot_worker` (contract là public, phần cài đặt private).
- `ctest -R module_worker` chạy test trong `tests/` của module.

## Điều cấm

Không chứa luật chơi: mọi quyết định gameplay đi qua `contracts::Brain`. Không include session/, gameplay/, persistence/ trực tiếp.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
