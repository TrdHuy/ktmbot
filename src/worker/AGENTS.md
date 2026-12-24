# Module `src/worker`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Tiến trình worker: nhận bot từ store, giữ lease, mỗi bot một kết nối và một bộ não; ghi nhật ký ý định trước khi gửi; đọc lại cấu hình hành vi/hoạt động mỗi giây.

## Contract cung cấp

`run(ports, world)` chạy vòng worker; `WorkerPorts` là những gì gốc phải đưa vào.

Port bên nhận khung `FrameTap`/`FrameSink` (§8 quy tắc 8): worker đưa mọi khung của bot và lý do đóng kết nối ra port này, gọi `poll()` mỗi vòng lặp. Worker không biết ai nhận (gốc cắm kênh xem vào).


## Contract dùng

`src/contract/` (store, connection, game_io, trace, game_data). Quái, NPC, map, cổng, đòn đánh thường lấy từ `contracts::GameData` gốc đưa vào; không đọc `quest-hunt.txt`, `npcs.txt`, `maps.txt`, `portals.txt` sinh sẵn.

## Code chuyển về đây

- Vòng worker cũ (`daemon.cpp`, phần điều phối của `async_bot.hpp`) đã thay bằng `run.cpp`; các file cũ của
  worker đã xóa. Luật chơi của đường cũ nằm trong `src/gameplay`, phần kết nối nằm trong `src/session`.
- app/poc/pool.cpp (POC, nếu giữ)

Dòng log worker in (dashboard và script QA đọc): `worker-ready=PASS worker=<id> core-api=<n> max_sessions=<n> io_threads=1`,
`worker-heartbeat=OK active= online= pending-auth=`, `activity=<id|none> bot=<id>`, `bot-session=...` (mục "Nhật ký vòng đời phiên"),
`bot-stopped=<id>`, `worker-fenced=<id>`, `brain-failed=<id> reason=`, `worker-bot=<id> ...`, `worker-summary=PASS|FAIL`,
`behavior-config=APPLIED bot=<id> sha=<sha>`, `behavior-config=INVALID bot=<id> origin=<nguồn> key=<khóa> reason=<lý do>`.

## Config hành vi (contract config-hanh-vi)

`WorkerPorts::behavior` (`contracts::BehaviorFiles*`). Worker không đọc khóa hành vi từ bảng settings (bước 8 đã
xóa `Behavior::from`/`enabled_activities` khỏi đường worker):

- nạp `load(bot)` trước khi xin lease; lỗi thì không chạy bot (`mark_status(bot, "config_invalid")`), log
  `behavior-config=INVALID bot=<id> origin=<nguồn> key=<khóa> reason=<lý do>` cho từng lỗi;
- hợp lệ thì `brain->set_behavior_config(config)` trước nhịp đầu, log `behavior-config=APPLIED bot=<id> sha=<sha>`;
- mỗi giây so `stamp(bot)`, đổi thì nạp lại: hợp lệ và khác `sha` thì áp ngay (trace `config-reloaded`); sai thì giữ
  bản đang chạy, log `INVALID` (trace `config-invalid`); sửa lại đúng bản đang chạy thì log `APPLIED`, không gọi lại bộ
  não;
- bot bị từ chối không nạp lại mỗi vòng: chỉ nạp lại khi `stamp` đổi (hay bot thôi `desired=online` rồi bật lại), nên
  mỗi lỗi chỉ log một lần;
- `hard_deny` của world (bảng settings) thắng mọi lớp file: token `X` tắt `activity_X` (nguồn `world:<w>`) ở bản đưa
  cho bộ não và bản ghi `put_running_behavior`; đặt hay gỡ lúc chạy áp trong ≤ 2 s (trace `hard-deny`), `sha` giữ của
  bản file;
- bảng settings vẫn đọc mỗi giây cho khóa vận hành (`trace`, `max_online`...).

`nullptr`: không có config hành vi, bộ não không nhận `set_behavior_config` (module con dừng với lý do "chưa nhận
config"); chỉ dùng cho test không chơi gameplay. Gốc `worker_app.cpp` luôn đưa `BehaviorFiles`.

Gốc `worker_app.cpp` mở `open_behavior_files(KTM_BOT_BEHAVIOR_DIR hoặc <botstore>.behavior)`, in
`behavior-files=PASS dir=<dir> keys=<n> schema_sha=<sha>`; lỗi thì in từng `behavior-config=INVALID origin= key= reason=`
rồi `worker-summary=FAIL reason=behavior-config <lý do>`. Tiêu chí xong ở `config/README.md`.
- `ctest -R module_worker_run`: `behavior_invalid_blocks_lease` (config sai thì không xin lease, `config_invalid`, log
  `INVALID` một lần; sửa file thì nhận bot, config có trước nhịp đầu) và `behavior_reload` (đổi file áp trong ≤ 2 s,
  không vào lại game; file sai giữ bản cũ).

## Bản config đang chạy (contract noi-luc-va-ban-dang-chay)

Contract chính ở `config/README.md`, mục "Bản đang chạy". Ca chạy thật (PR #81, ca 3b): file bot sai thì dashboard hiện
"chưa rõ" ở mọi ô dù bot vẫn chạy bản đúng gần nhất, vì chỉ log worker biết bản đó.

- Áp bản đầu (trước nhịp đầu) và mỗi lần `behavior-config=APPLIED`: `store.put_running_behavior({bot, worker_id, sha,
  config->json(), applied_ms, checked_ms, true, "[]"})`.
- Nạp lại bị `INVALID` khi bot đang chạy: ghi lại dòng với `sha`, `values`, `applied_ms` của bản đang giữ,
  `file_ok = false`, `problems` là mảng JSON `[{"origin","key","reason"}]` của lần nạp đó. Sửa lại đúng bản đang chạy:
  ghi `file_ok = true`, `problems = "[]"`, giữ `applied_ms`.
- Thôi chạy bot (mọi chỗ đang `mark_status` `offline` hoặc `quarantined`, mất lease, dừng sạch):
  `store.clear_running_behavior(bot, worker_id)`.
- Bot bị từ chối trước lease (`config_invalid`) không ghi gì. Store ném lỗi khi ghi thì không dừng bot: log
  `behavior-running=FAIL bot=<id> reason=<lý do>` một lần cho tới lần ghi thành công kế tiếp.
- Tiêu chí xong của PR cài đặt: ca `behavior_running_reported` trong `tests/run_test.cpp` đạt (CTest
  `module_worker_running_criteria`); bỏ điều kiện `KTMBOT_RUNNING_CONFIG_CRITERIA` để ca này chạy trong
  `module_worker_run`.

## Build và test riêng

- Target `ktmbot_worker` (`CMakeLists.txt` của module, cài đặt `run.cpp`; contract là public, phần cài đặt private). `run.cpp` chỉ include contract của worker và `libs/gametypes`.
- `ctest -R module_worker` chạy test trong `tests/` của module (`module_worker_run`: vòng `run()` với Store, ConnectionPool, Brain, TraceBook, FrameTap giả).

## Điều cấm

Không chứa luật chơi: mọi quyết định gameplay đi qua `contracts::Brain`. Không include session/, gameplay/, persistence/, viewer/ trực tiếp. Không có hàm `main`.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Contract luôn ở trong game (`contract/luon-trong-game`)

Owner chốt 24/12/2026: bot luôn ở trong game như client thật; worker KHÔNG BAO GIỜ tự đăng nhập lại. Chỉ vào lại game
khi người vận hành tắt rồi bật bot trên dashboard (`desired` thôi `online` thì `admit` dừng và xóa bot; bật lại thì
`start_bot` dựng Brain và kết nối mới).

| Chỗ (hiện tại) | Lý do | Sau |
|---|---|---|
| `on_region_entered` (`run.cpp:339-351`): `reload("bot vào lại phiên")` sau mỗi lần đổi map | "để server xác nhận vị trí ở map mới" | Gọi `brain->region_entered(io)`, ghi `bot-session=map-change`, giữ phiên. Map và tọa độ có sẵn từ 123 |
| `on_region_entered`: brain trả false → `suspend("main quest portal region lost authority")` (`:342-344`) | Bộ não không chờ lần đổi map này | Giữ phiên; log `cause=server`; bộ não tự lập lại kế hoạch |
| `approve_region_entry` (`:325-334`) | Duyệt chuyển vùng; từ chối thì session `suspend` | Thay bằng `on_map_change` chỉ để báo; worker không duyệt |
| `TickResult::reload` (`:597-601`) | Bộ não xin nạp lại | Xóa nhánh; enum không còn giá trị |
| `reload_requested` (`Bot`, `on_disconnect` `:353-366`) | Phân biệt "vào lại phiên" với mất mạng | Xóa; `on_ended` luôn gọi `interrupted` + `socket_closed` |
| `suspend(...)` ở `poll`/`tick` (`:563`, `:591`, `:614`) | Lỗi → session đăng nhập lại | `connection->end({bot_fault, lý do})` (mất lease thì `operator_stop`) |
| `report()`: `backoff` → `recovering`, `failed` → `quarantined` | | `ended` với cause khác `operator_stop` → `mark_status("disconnected")`, `clear_running`; bot ở lại trong `active_` (giữ lease) tới khi người vận hành tắt |
| `cfg.reconnect_budget`, `cfg.retry_backoff_ms` (`:303-304`) | Ngân sách đăng nhập lại | Không đọc nữa |

### Nhật ký vòng đời phiên

Mỗi sự kiện một dòng stdout (worker.log) và một dòng trace `phase` cùng nội dung, khóa cố định, giá trị không có dấu
cách trừ `reason="..."` ở cuối dòng (không bao giờ chứa mật khẩu, token):

| Sự kiện | Dòng |
|---|---|
| Bắt đầu đăng nhập (`start_bot`) | `bot-session=login-start bot=<id> world=<w> account=<tài khoản> cause=operator_start` |
| Vào game (`on_online`) | `bot-session=login-ok bot= role= map= x= y= level= generation=` (map, tọa độ, cấp từ `view()`) |
| Đăng nhập lỗi (`on_ended` trước `on_online`) | `bot-session=login-failed bot= cause=<network\|server_closed\|login_rejected\|bot_fault\|operator_stop> code= reason="..."` |
| Đăng xuất (`on_ended` sau `on_online`) | `bot-session=logout bot= role= cause=<operator_stop\|network\|server_closed\|bot_fault> code= map= x= y= online-ms= reason="..."` |
| Đổi map (`on_region_entered`) | `bot-session=map-change bot= role= from= to= x= y= cause=<portal\|travel\|revive\|server> generation=` |

`cause` của đăng xuất: `operator_stop` khi người vận hành tắt trên dashboard (hoặc mất lease, worker thoát),
`network` khi mất mạng, `server_closed` khi server đóng/đá ra (kèm `code` nếu server gửi mã), `bot_fault` khi lỗi
trong bot. `cause` của đổi map lấy từ `brain->region_entry()->cause` lúc `on_map_change`; không có thì `server`.
FrameSink nhận `"bot dừng"` với `operator_stop`, `"bot mất kết nối"` với mọi cause khác.

Tiêu chí xong: `tests/in_game_criteria_test.cpp` (CTest `module_worker_in_game_criteria`, chạy luôn; PR cài đặt `feat/luon-trong-game` đã bỏ cờ `KTMBOT_IN_GAME_CRITERIA`): đổi map không mở kết nối mới và không gọi `reload`/`suspend`; mất mạng thì `disconnected`,
không mở kết nối mới cho tới khi tắt rồi bật; đủ năm loại dòng `bot-session=` đúng khóa.
