# Module `src/persistence`

Trạng thái: đã chuyển

## Làm gì

Kho SQLite (WAL) cho bot, lease, cấu hình theo phạm vi, lịch sử, audit và nhật ký ý định.

## Contract cung cấp

`open_store(path)` trả `contracts::Store` (`libs/gametypes/src/contract/store.hpp`).

Contract config-hanh-vi: cài `audit`, `audits`, `audit_row` (bảng `audit`, cột `bot_id` là subject) và `settings()`
(mọi dòng bảng `settings`). `policy_value` bỏ nhánh `Behavior::known`: khóa hành vi không còn lưu trong `settings`.
Persistence không biết schema hành vi; manager từ chối khóa của schema trước khi gọi `config_set`.

Contract bản config đang chạy (`config/README.md`, mục "Bản đang chạy"): cài `put_running_behavior`,
`running_behavior`, `clear_running_behavior` trên bảng mới `behavior_running (bot_id TEXT PRIMARY KEY, worker, sha,
values_json, applied_ms, checked_ms, file_ok, problems_json)`; `put` là upsert theo `bot_id`, `clear` chỉ xóa khi
`worker` khớp. Không ghi audit, không đọc schema. Tiêu chí xong: `tests/running_criteria_test.cpp`
(`module_persistence_running_criteria`) đạt, bỏ điều kiện `KTMBOT_RUNNING_CONFIG_CRITERIA` cho test này.

Contract giữ lease khi worker bị đứng (KiemTheMobile#261): `renew` là một câu `UPDATE` với điều kiện `worker`, `epoch` khớp và
lease chưa trả (`expires <> 0`), không đòi còn hạn; `holds` và hai hàm ý định vẫn đòi còn hạn. Tiêu chí xong: phần Store của
`tests/lease_stall_criteria_test.cpp` ở gốc.

Contract kho bận (KiemTheMobile#275): mọi hàm theo mục "Báo lỗi" ở đầu `class Store` trong `store.hpp`. Mã trả về của mọi
`sqlite3_prepare_v2`, `sqlite3_step`, `BEGIN`, `COMMIT` đều được kiểm; giao dịch dở thì `ROLLBACK`. Không đổi schema, không
đổi `busy_timeout` 75 ms. Tiêu chí xong: phần Store của `tests/store_busy_criteria_test.cpp` ở gốc.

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
`tests/client_prediction_criteria_test.cpp`.

## Contract thao tác treo (KiemTheMobile#250)

Cài `open_intents` (nối `intents` với `gameplay_intent_authority`, dòng không có quyền thì `lease_epoch = 0`) và
`release_intent` (`libs/gametypes/src/contract/store.hpp`). Không đổi schema: `intents.status` nhận thêm giá trị
`released`, dòng `intent_released` nằm trong bảng `audit` có sẵn, nên DB đang chạy dùng được ngay và bản worker cũ vẫn
đọc được. "Bot đã dừng" nghĩa là `desired` khác `online` và không có lease còn hạn; kiểm trong cùng giao dịch với lệnh
đổi status, để worker không nhận bot giữa chừng.

Tiêu chí xong: `tests/release_criteria_test.cpp` (`module_persistence_release_criteria`), chạy ở mọi lần build.

## Trí nhớ qua lần khởi động lại (contract KiemTheMobile#363)

`memory`, `put_memory` (`store.hpp`) lưu văn bản của bộ não; luật dùng ở `src/worker/AGENTS.md`, mục cùng tên. Kho không đọc nội dung.

- Bảng `bot_memory(bot_id, part, text, saved_ms)`, khóa chính `(bot_id, part)`, `bot_id` trỏ tới `bots` và xóa theo bot. Mỗi bot gắn cố định một nhân vật
  (`update_role`) nên khóa theo bot là đủ.
- Tạo bằng `CREATE TABLE IF NOT EXISTS`: kho cũ mở ra là dùng được, chưa nhớ gì. Worker bản cũ không biết bảng này nên lùi bản được; lúc lên lại, bot đọc bản đã lưu trước khi lùi.
- `put_memory` kiểm lease và ghi trong một giao dịch, như thao tác gameplay. Không ghi audit. Kho bận thì `StoreBusy`, chưa đổi gì.

Tiêu chí xong: `tests/memory_criteria_test.cpp` (`module_persistence_memory_criteria`).

## Chỉ mục việc đang chờ (KiemTheMobile#414)

`intents` chỉ thêm, không xóa: 8 bot chạy năm ngày được 1,84 triệu dòng. `start_gameplay_intent`, `unresolved_intents`, `open_intents`
hỏi theo `bot_id` và `status IN ('pending','indeterminate')`, nên phải có chỉ mục riêng phần `idx_intent_open`. Thiếu nó, mỗi câu mất
khoảng 150 ms và cả worker một luồng đứng chờ. Câu hỏi mới về việc đang chờ phải viết điều kiện y như vậy; `store_test` kiểm kế hoạch chạy.
