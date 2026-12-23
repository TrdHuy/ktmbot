# Module `src/gameplay`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Bộ não của một bot. Dựng các module con, nối chúng qua các interface trong `libs/capabilities/src/contract/ports.hpp`, và quyết định mỗi nhịp: sống sót luôn trước, sau đó hoạt động đứng đầu danh sách đang bật và sẵn sàng; chỉ đổi hoạt động khi hoạt động cũ không bận.

## Contract cung cấp

`make_brain(config, data)` trả `contracts::Brain`; giao diện chung giữa các con nằm ở thư viện `libs/capabilities`.

## Contract dùng

`src/contract/` (game_io, game_data, behavior, activity) và contract của các con trực tiếp.

## Code chuyển về đây

- phần quyết định trong src/worker/async_bot.hpp (chọn hoạt động mỗi giây)
- các file con liệt kê trong AGENTS.md của từng con

## Build và test riêng

- Target `ktmbot_gameplay` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay` chạy test trong `tests/` của module.

## Điều cấm

Không gửi gói trực tiếp; chỉ con gửi qua `GameIo::send`. Không include phần cài đặt của con.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
