# Module `src/persistence`

Trạng thái: đã chuyển

## Làm gì

Kho SQLite (WAL) cho bot, lease, cấu hình theo phạm vi, lịch sử, audit và nhật ký ý định.

## Contract cung cấp

`open_store(path)` trả `contracts::Store` (`libs/gametypes/src/contract/store.hpp`).

## Contract dùng

SQLite; `src/contract/` (store, protocol, behavior, activity).

## Code chuyển về đây

- src/persistence/store.hpp

## Build và test riêng

- Target `ktmbot_persistence` (contract là public, phần cài đặt private).
- `ctest -R module_persistence` chạy test trong `tests/` của module.

## Điều cấm

Không biết manager hay worker. Kiểm tra giá trị cấu hình bằng hàm trong contract, không tự định nghĩa lại.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
