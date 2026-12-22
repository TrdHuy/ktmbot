# Module `src/observability`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Log trace theo từng bot, file có giới hạn dung lượng, bật tắt từng bot.

## Contract cung cấp

`make_trace_book(options)` trả `contracts::TraceBook` (`src/contract/trace.hpp`).

## Contract dùng

`src/contract/trace.hpp`.

## Code chuyển về đây

- src/observability/trace.hpp

## Build và test riêng

- Target `ktmbot_observability` (contract là public, phần cài đặt private).
- `ctest -R module_observability` chạy test trong `tests/` của module.

## Điều cấm

Không đọc store. Không ghi thông tin đăng nhập.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
