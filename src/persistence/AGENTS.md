# Module `src/persistence`

Trạng thái: đã chuyển

## Làm gì

Kho SQLite (WAL) cho bot, lease, cấu hình theo phạm vi, lịch sử, audit và nhật ký ý định.

## Contract cung cấp

`open_store(path)` trả `contracts::Store` (`libs/gametypes/src/contract/store.hpp`).

Contract config-hanh-vi: cài `audit`, `audits`, `audit_row` (bảng `audit`, cột `bot_id` là subject) và `settings()`
(mọi dòng bảng `settings`). `policy_value` bỏ nhánh `Behavior::known`: khóa hành vi không còn lưu trong `settings`.
Persistence không biết schema hành vi; manager từ chối khóa của schema trước khi gọi `config_set`.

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

## Chặng đi đóng theo dự tính như client (contract `contract/di-nhu-client`)

`finish_gameplay_intent` nhận `Evidence::client_prediction` (`libs/gametypes/src/contract/protocol.hpp`) chỉ khi
`outcome.predicted_for(current)`, `reconciled == false` và receipt không rỗng. Khi đó ghi status `confirmed` hoặc
`superseded`. `superseded` không dùng với `Evidence::server`. Tiêu chí xong là
`tests/client_prediction_criteria_test.cpp`, chạy sau cờ `KTMBOT_CLIENT_MOVE_CRITERIA`.
