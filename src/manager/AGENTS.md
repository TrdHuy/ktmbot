# Module `src/manager`

Trạng thái: đã chuyển

## Làm gì

Admin HTTP API (Bearer token) cho dashboard: danh sách bot, desired state, cấu hình theo phạm vi, rollback, hành vi và hoạt động.

## Contract cung cấp

`handle_request` (thuần, để test) và `serve` (vòng HTTP).

## Contract dùng

`libs/gametypes/src/contract/store.hpp`, `libs/gametypes/src/contract/behavior.hpp`, `libs/gametypes/src/contract/activity.hpp`.

## Code chuyển về đây

- src/manager/server.cpp

## Build và test riêng

- Target `ktmbot_manager` (contract là public, phần cài đặt private).
- `ctest -R module_manager` chạy test trong `tests/` của module.

## Điều cấm

Không mở SQLite trực tiếp. Không in token ra log.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
