# Module `src/manager`

Trạng thái: đã chuyển

## Làm gì

Admin HTTP API (Bearer token) cho dashboard: danh sách bot, desired state, cấu hình theo phạm vi, rollback, hành vi và hoạt động.

## Contract cung cấp

`handle_request` (thuần, để test) và `serve` (vòng HTTP).

## API config hành vi (contract config-hanh-vi)

`handle_request(store, behavior, request, secret)` và `serve(store, behavior, port, secret)` thêm API `/behavior*`
(bảng ở `config/README.md`, mục "API manager"). Manager là bên duy nhất ghi file ghi đè, qua `BehaviorFiles::write`;
mỗi lần ghi một dòng audit `behavior_set` qua `Store::audit` (subject `"<scope>:<tên>"`), lịch sử đọc bằng
`Store::audits`, rollback bằng `Store::audit_row`. Nhận thân request JSON (merge patch) cho `POST /behavior`. Sau khi
chuyển, `/config` và `/config-reset` từ chối khóa có trong schema (`behavior.schema().find`). Lệnh một lần
`behavior-migrate <botstore> <dir> [<knowledge_dir> <world>]` (`manager::behavior_migrate`, bảng tên khóa cũ và file
ngưỡng ở `behavior.migrate.json`, không viết trong code) chuyển khóa hành vi từ bảng `settings` (`Store::settings`)
và, nếu có, `policy.txt`/file ngưỡng sang file (mục "Chuyển đổi").

`behavior-migrate` còn xóa các khóa trong `overrides_drop` khỏi mọi file ghi đè (KiemTheMobile#298, luật ở `config/README.md`, mục "Tối đa bao lâu một con quái"). Tiêu chí xong: phần
`KTMBOT_KILL_TIME_CRITERIA` trong `tests/manager_http_test.py`.

## Bản config đang chạy (contract noi-luc-va-ban-dang-chay)

`GET /behavior/effective?id=<bot>` thêm trường `running` lấy từ `Store::running_behavior(bot)` (contract ở
`config/README.md`, mục "Bản đang chạy"): `{"sha","values","worker","applied_ms","checked_ms","file_ok","problems",
"matches"}`, `values` và `problems` chèn nguyên văn JSON worker ghi, `matches` là `running.sha == sha`. Không có dòng,
hoặc `BotRecord::status` không phải `starting`/`online`, thì `"running":null`. Các trường cũ giữ nguyên;
trả 200 cả khi file sai (như hiện nay). Store ném lỗi khi đọc thì `"running":null`, không làm hỏng request. Manager
không ghi bảng này. Tiêu chí xong: `tests/running_criteria_test.cpp` (`module_manager_running_criteria`) đạt, bỏ điều
kiện `KTMBOT_RUNNING_CONFIG_CRITERIA` cho test này.

## Contract dùng

`libs/gametypes/src/contract/store.hpp`, `libs/gametypes/src/contract/behavior_config.hpp`, `libs/gametypes/src/contract/activity.hpp`.

## Code chuyển về đây

- src/manager/server.cpp

## Build và test riêng

- Target `ktmbot_manager` (contract là public, phần cài đặt private).
- `ctest -R module_manager` chạy test trong `tests/` của module.

## Điều cấm

Không mở SQLite trực tiếp. Không in token ra log.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## API thao tác treo (KiemTheMobile#250)

| Request | Trả về |
|---|---|
| `GET /intents?id=<bot>` | 200 `{"id","stopped":bool,"intents":[{"intent","operation","status","at_ms","before","receipt"}]}`, cũ trước. `stopped` là `desired` khác `online` |
| `GET /intents/history?id=<bot>&limit=` | 200 `{"id","rows":[{"at_ms","action","detail"}]}`: các dòng audit `quarantined` và `intent_released` của bot, mới trước; `limit` từ 1 đến 200, mặc định 50. `detail` chèn nguyên văn JSON |
| `POST /intents/release?id=<bot>&intent=<mã>&actor=<ai>&note=<đã kiểm gì>` | 200 `{"released":"<mã>"}`; 409 khi bot chưa dừng; 422 khi thiếu hoặc sai `actor`, `note`; 404 khi không có ý định treo đó |

Bot không có trong kho thì 404 cho cả ba. Manager chỉ gọi `Store::open_intents`, `Store::release_intent`,
`Store::audits`; không tự đóng ý định bằng đường khác.

Tiêu chí xong: `tests/release_criteria_test.cpp` (`module_manager_release_criteria`), chạy ở mọi lần build.

## Kho bận (KiemTheMobile#275)

`Store` ném `StoreBusy` khi tiến trình khác đang giữ khóa (`store.hpp`). Áp dụng cho mọi request:

- Manager tự làm lại, chỉ khi lệnh chưa ghi gì, tối đa 1 giây.
- Vẫn bận thì trả `503 {"error":"kho đang bận, thử lại"}`: lệnh chưa ghi gì, gửi lại nguyên lệnh được. Mã 503 chỉ dùng cho
  trường hợp này.
- `POST /behavior` và `/behavior/rollback` đã đổi file mà dòng lịch sử vẫn chưa ghi được thì không trả 503, vì gửi lại sẽ bị
  coi là sửa trên bản cũ: trả 400 với lý do nói rõ file đã lưu.
- Dashboard gặp 503 thì hiện nguyên văn "Kho đang bận, thử lại", không ghép "Manager từ chối:".

Tiêu chí xong: `tests/busy_criteria_test.cpp` (`module_manager_busy_criteria`), chạy ở mọi lần build, và
ca 503 trong `tests/dashboard_test.py` ở gốc.
