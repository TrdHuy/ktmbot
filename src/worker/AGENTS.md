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
`bot-draining=<id>`, `bot-stopped=<id>`, `bot-control=<trạng thái> bot=<id>` (mục "Người điều khiển bot"), `worker-fenced=<id>`, `brain-failed=<id> reason=`, `worker-bot=<id> ...`, `worker-summary=PASS|FAIL`,
`behavior-config=APPLIED bot=<id> sha=<sha>`, `behavior-config=INVALID bot=<id> origin=<nguồn> key=<khóa> reason=<lý do>`.

## Dừng khi xong việc (KiemTheMobile#280)

- `desired=offline` hoặc `paused`: worker đóng phiên ngay ở lần `admit` kế tiếp, thao tác đang chờ thành `indeterminate`.
- `desired=draining`: worker chờ tới khi kho không còn thao tác chưa rõ kết quả và mọi kết quả đã vào kho, rồi mới đóng
  phiên. Trong lúc chờ bot vẫn đọc gói và nhịp tim vẫn chạy, nhưng không ý định mới nào được mở: Store từ chối vì bot
  không còn `online`, và `start` ném `StoreBusy` để bộ não hiểu là "chưa làm lúc này", không phải lỗi. Bot bị cách ly
  hoặc đã ra ngoài game thì đóng ngay.
- Chỉ worker biết chắc lúc nào giữa hai thao tác, nên bên ngoài không đoán khoảng nghỉ: dashboard gửi `/drain`, chờ
  lease được trả, rồi mới ghi trạng thái cuối (`/pause`, `/stop`).
- Worker không tự bỏ chờ. Bot kẹt thì người vận hành bấm **Dừng ngay** (`/stop`).
- Log `bot-draining=<id>` khi phải chờ, `bot-stopped=<id>` khi đã đóng phiên.

## Người điều khiển bot (KiemTheMobile#294)

Người xem trên web lái nhân vật trên chính phiên của bot, rồi trả lại. Không đăng nhập lại, không đổi `desired`. Kiểu và mã:
`libs/gametypes/src/contract/control.hpp`. Đường đi của một gói:

`trình duyệt → dashboard (đổi vé) → hub viewer (loopback) → FrameSink::take_control_requests → worker → GameConnection::relay → GameServer`

Chiều về không đổi: mọi khung server vẫn qua session, bộ não (`observe`) và kênh xem.

### Máy trạng thái

Chỉ worker đổi trạng thái, vì chỉ worker biết lúc nào giữa hai thao tác. Mỗi bot một trạng thái; bot khác không bị ảnh hưởng.

| Trạng thái | Worker làm gì | Ra khỏi trạng thái |
|---|---|---|
| `bot` | Như hôm nay | Nhận `take`: đủ điều kiện nhận thì sang `yielding`, không thì báo mã từ chối |
| `yielding` | Gọi `brain->yield_control(true)`. `StartIntent` ném `StoreBusy("đang nhường người điều khiển")`, vẫn tick và vẫn đóng thao tác dở. Đây là cách chờ của `desired=draining` (#280), nhưng `desired` không đổi | Bot nghỉ và không có gói 162 đang chờ: `human`. Quá `control_yield_ms`, `give_back` hoặc `lost`: gọi `yield_control(false)`, về `bot` |
| `human` | Không gọi `tick` của bộ não, vẫn gọi `observe`, `region_entered` và `set_behavior_config`. Mỗi `packet` đúng key đi qua `relay`. Session tự gửi 23, 106, 124 | `give_back`, hết `control_link_grace_ms`, hết `control_idle_ms`: `returning` |
| `returning` | Bỏ mọi gói của người. Gọi `settle_control` mỗi vòng. Trả true thì `yield_control(false)`, `control_returned(io)` rồi tick lại | `bot` |

"Bot nghỉ" là `at_rest` của #280 cộng với pha `online`: mọi kết quả đã vào kho và `Store::unresolved_intents` rỗng.

Điều kiện nhận `take`, xét theo thứ tự:

| Tình huống | Kết quả |
|---|---|
| Đã có người giữ, key khác | `taken` (cả lúc người đó đang mất kết nối) |
| Đã có người giữ, đúng key | Nối lại: giữ nguyên trạng thái, `linked = true` |
| `desired` khác `online` | `stopping` |
| Phiên không `online` | `not_in_game`. Đang đổi map thì vẫn nhận, chờ trong `yielding` |
| `returning` | `busy` |
| Còn thao tác treo từ trước (bot bị cách ly và `unresolved_intents` không rỗng) | `quarantined`. Người chơi sẽ làm đổi túi, tiền, nhiệm vụ, nên sau đó không đối chiếu được thao tác treo nữa |
| Bot bị cách ly mà không còn thao tác treo | Nhận ngay. Trả lại thì bot vẫn cách ly và đứng yên như trước |

**Hết giờ chờ mà còn thao tác dở thì từ chối, không cắt ngang.** Mã `busy`, bot chơi tiếp. Lý do: cắt ngang để lại thao tác chưa rõ
kết quả, người chơi lại làm đổi đúng những số liệu dùng để đối chiếu, nên bot sẽ bị cách ly sau khi nhận lại. Đi bộ và ngồi hồi có
thể dài hơn 15 giây nên `yield_control(true)` phải dừng hai việc này. Các thao tác khác đều có hạn chờ server `reply_ms` (15 giây).

### Trong lúc người điều khiển

- Không ghi ý định nào vào `Store` cho thao tác của người: họ là người quyết định, bot không phải đối chiếu. `take_control_requests`
  cũng không đổi `Store`, nên kho bận không làm chậm người chơi.
- Trước mỗi gói gửi, worker kiểm lease như với gói của bot (mục "Giữ lease khi worker bị đứng").
- `relay` trả mã khác `none`: báo `ControlNotice{packet = true}`, tối đa một lần mỗi giây cho mỗi mã. Không ngắt người chơi.
- Vị trí 112: client gửi mỗi 800 ms nên worker không gọi `tick_scene`. Khi `linked = false`, và từ lúc giao hoặc nối lại tới gói đầu tiên của
  người (client có thể còn đang tải map), worker gọi `tick_scene` như lúc bot rảnh, để server không coi nhân vật là treo.
- Gói 162 (server tự chuyển map): client của người trả lời bằng 123. Quá 5 giây chưa ai trả lời, hoặc `linked = false`, thì worker gọi
  `settle_control` một lần để session trả lời thay; trạng thái vẫn là `human`.
- `lost`: `linked = false`, gọi `settle_control` để nhân vật đứng lại (giao dịch, gian hàng đang mở bị hủy), giữ chỗ `control_link_grace_ms`. Nối lại đúng key thì tiếp tục
  ngay lúc nhận TAKE, không chờ client tải xong. Khung của người khác và của bot vẫn đúng thứ tự: worker báo `control_notice` sau mọi `frame()` của
  những gì xảy ra trước đó.
- Hạn không thao tác tính từ gói cuối đã gửi thành công mà `control_packet_is_automatic` là false. `control_idle_ms` chạy cả khi mất
  kết nối; hạn nào tới trước thì theo hạn đó.

### Lúc trả lại

| Nhân vật đang | Xử lý |
|---|---|
| Đi dở | `settle_control` gửi 413 tại vị trí cuối của người. Server thấy lệch thì kéo về bằng 161, World theo server |
| Mở hội thoại, cửa hàng, túi | Không gửi gì: server không giữ khóa nào. Bộ não bỏ hội thoại cũ và tự bấm NPC lại khi cần |
| Giao dịch, bày hàng | `settle_control` hủy cả hai rồi mới trả |
| Đã chết | Trả ngay. Bộ não đã thấy 50010 qua `observe` nên hồi sinh như thường |
| Đang chuyển map | Chờ session vào xong map mới (`online`) rồi mới trả; quá hạn thì phiên kết thúc như hôm nay |
| Đã đổi nhiệm vụ, đồ, tiền, đội, ngựa, chế độ PK | Bộ não đọc lại từ World, không so với số liệu cũ. Không trả các thứ đó về như trước |

### Khi có việc khác xen vào

| Việc | Kết quả |
|---|---|
| Người vận hành `draining`, `paused`, `offline`, hoặc worker thoát | Kết thúc lượt với `stopped`, bỏ `returning`, rồi dừng bot theo luật hiện có. Không còn thao tác của bot nên `draining` đóng phiên ngay |
| `draining` trong lúc `yielding` | Từ chối người xin với `stopping`, bot tiếp tục chờ dừng |
| Mất lease | `stopped`. Không gửi thêm gói nào |
| Kho bận, chưa biết còn lease không | Bỏ gói, báo `busy`; giữ trạng thái |
| Server đóng phiên, mất mạng | `session_ended`, rồi `on_ended` như hôm nay. Bot ở `disconnected`, chờ người vận hành bật lại |
| Bộ não ném lỗi trong `observe` lúc `human` | Cách ly như thường; người vẫn điều khiển tiếp |

### Nhật ký và trạng thái

Mỗi lần đổi trạng thái một dòng stdout và một dòng nhật ký loại `session` (`kJournalPrefixes`). Không ghi key, vé hay thân gói:

| Lúc | Dòng |
|---|---|
| Nhận yêu cầu | `bot-control=yielding bot=<id> by=<ip>` |
| Từ chối | `bot-control=refused bot=<id> by=<ip> code=<mã> waiting=<capability đang dở\|none>` |
| Giao cho người | `bot-control=human bot=<id> by=<ip> waited-ms=<ms>` |
| Mất kết nối, nối lại | `bot-control=link-lost bot=<id> by=<ip>`, `bot-control=link-back bot=<id> by=<ip>` |
| Bắt đầu trả | `bot-control=returning bot=<id> by=<ip> code=<mã>` |
| Bot chơi lại, hoặc lượt kết thúc vì phiên hết | `bot-control=bot bot=<id> by=<ip> code=<mã> held-ms=<ms> packets=<gói đã gửi> dropped=<gói bị bỏ> map=<map>` |

`status` trong `Store` vẫn là `online`. Dashboard đọc các dòng này (`scripts/dashboard/README.md`). Trace gói tin ghi gói của người như
gói của bot, vì chúng đi qua `on_sent`.

### Tiêu chí xong

Các test dưới đây chạy ở mọi lần build:

- `module_worker_control_criteria` (`tests/control_criteria_test.cpp`): máy trạng thái, từ chối, mất kết nối, hết hạn, dừng bot;
- `session_control_criteria`: `relay`, `settle_control` trên kết nối thật với server giả;
- `viewer_control_criteria`: giao thức hub, client cũ, không vẽ hai lần;
- `gameplay_control_criteria` (`tests/gameplay/control_criteria.cpp`): bộ não thật dừng khi nhường, lập lại kế hoạch từ chỗ mới;
- `dashboard_control_criteria` (`tests/watch_control_test.py`): vé, `Origin`, chỉ xem thì không gửi được;
- `control_end_to_end` (`tests/control_end_to_end_test.py`): client dòng lệnh, dashboard, worker thật, server game giả đọc từng byte. Người chỉ
  xem không làm gói nào tới server; người có quyền đi, đánh, nói chuyện, mua, đổi map rồi trả trên cùng một phiên;
- `scoped_brain` kiểm thêm `yield_control`, `control_returned` được lớp bọc chuyển tiếp.

`gameplay_control_criteria` có thêm: người đổi nhiệm vụ, túi, tiền rồi trả thì quyết định đầu tiên giống một bộ não mới; chết trong lúc người
điều khiển rồi trả thì bot hồi sinh. `tests/watch_test.py`: dữ liệu rác từ trình duyệt đóng kết nối với mã 1002.

Thử tay không cần client đồ họa: `scripts/control_client.py` (`scripts/dashboard/README.md`, mục "Client dòng lệnh").

Ca chơi thật trên server QA (người nghiệm thu làm): điều khiển lúc bot đang đi, đang đánh, đang ở cửa hàng; đi, đánh, nói chuyện NPC, mua đồ,
qua cổng, chết và hồi sinh; đóng tab 40 giây; trả lại ở map khác. Người xem thứ hai thấy đúng suốt. Kiểm log server không có lần đăng nhập
mới và không có `Disconnect!`.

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

## Nhật ký (contract nhat-ky-bot)

Mục đích: mỗi bot có một nhật ký đầy đủ để debug. Nhật ký luôn ghi, không phụ thuộc công tắc trace. Dashboard xem nó ở
trang của bot. Contract dòng nằm trong `libs/gametypes/src/contract/journal.hpp`; cách ghi file nằm trong
`src/observability/AGENTS.md`.

Ai ghi gì:

| Loại | Ai ghi | Khi nào | Nội dung |
|---|---|---|---|
| `session` | `run.cpp`, ở hook kết nối và `stop` | bắt đầu đăng nhập (`start_bot`), vào game, đăng nhập lỗi, ra khỏi game, đổi map | sự kiện `bot-session`; nội dung như dòng `bot-session=` của contract luon-trong-game (#107), xem dưới |
| mọi loại theo `classify_journal_line` | gốc `worker_app.cpp` (`LogStamp`) | mỗi dòng stdout ghi trong phạm vi một bot (cùng chỗ trace ghi loại `log`), trừ dòng `journal_line_owned_by_worker` | sự kiện là phần trước `=` đầu, nội dung là phần sau |
| mọi loại theo `classify_journal_line` | `run.cpp` | dòng worker tự in ngoài phạm vi bot (xem dưới) | như trên |
| `intent` | `run.cpp`, `bind_io` | sau `store.start_gameplay_intent` | sự kiện là `capability_id`; `id=<intent_id> admitted=0\|1 allowed-ms=<n> before="<tối đa 512 byte>"` |
| `result` | `run.cpp`, `bind_io` | sau `store.finish_gameplay_intent` | sự kiện là `capability_id`; `id= phase=<pha> evidence=server\|client-prediction reconciled=0\|1 saved=0\|1 result="<receipt, tối đa 512 byte>"` |
| `error` | `run.cpp` | các chỗ hiện chỉ gọi `suspend` hoặc `tracer->fault` mà không in dòng nào: ngoại lệ ở poll, tick, `observe`, `stop`, và Store ném lỗi khi ghi ý định | sự kiện `worker-error`; `where=<poll\|tick\|stop\|store> reason="<lý do>"` |
| `config` | `run.cpp` | áp bản config đầu và mỗi lần `limits` đổi | sự kiện `journal-limits`; `keep_days=<n> max_mb=<n> sha=<sha config>` |

Nội dung dòng `session`:

- Hook kết nối chạy trong `poll`, ngoài phạm vi bot của gốc, nên worker ghi thẳng. Dòng stdout `bot-session=`,
  `session-ended=` thì gốc bỏ qua.
- Nội dung tối thiểu là `<login-start|login-ok|login-failed|logout|map-change> bot=<id>`, thêm các trường:
  - `login-start`: `world= cause=operator_start`;
  - `login-ok` (lần đầu thấy kết nối `online` ở thế hệ đó; sau #107 là hook `on_online`): `role= map= x= y= level=
    generation=`;
  - `login-failed`, `logout`: `role= generation= cause= code= reason="..."`. Worker tự đóng kết nối (`stop`: tắt bot,
    worker dừng) cũng ghi `logout`, với `cause=operator_stop` và `reason` của `stop`; mất lease thì `cause=lease_lost`. Mỗi phiên chỉ có một
    dòng `logout` hoặc `login-failed`;
  - `map-change`: `from= to= x= y= cause= generation=`.
- Trước khi #107 vào, `cause` là `unknown` ở các chỗ chưa có `SessionEnd`, `code` là `0`, và trường nào chưa đọc được
  thì bỏ.
- Sau #107 thì nội dung trùng từng chữ với dòng `bot-session=` (bỏ phần `bot-session=`).

Dòng log vào nhật ký theo một trong hai đường, mỗi dòng đúng một lần:

- Gameplay in trong phạm vi bot (mọi dòng `main-*`, `b*-`...): gốc chép qua `LogStamp`.
- Worker in ngoài phạm vi bot (vòng lặp, `tick` sau khi bộ não trả về, hook): worker in ra log như cũ, rồi ghi vào
  nhật ký của bot theo `classify_journal_line`. Gồm `behavior-config=APPLIED|INVALID` (cả bot bị từ chối trước lease),
  `behavior-running=FAIL`, `brain-failed=`, `worker-fenced=` (loại `error` theo `kJournalPrefixes`), `bot-stopped=`,
  `activity=` và `main-portal-region=`.

Giới hạn giữ nhật ký:

- `journal.limits({journal_keep_days, journal_max_mb * 1 MiB})` đọc từ `BehaviorConfig` của bot.
- Worker gọi trước dòng đầu của bot (lúc áp bản config đầu, trước khi nhận lease) và mỗi lần
  `behavior-config=APPLIED` làm đổi một trong hai khóa.
- Không có giá trị dự phòng. `behavior == nullptr`, hoặc schema không có hai khóa này (chỉ xảy ra với schema thu nhỏ
  của test), thì không gọi `limits`.

Bí mật:

- Trước dòng đầu, worker gọi `journal.hide()` với `ConnectionConfig::password` của bot (lúc dựng kết nối).
- Session không ghi vào nhật ký.
- Worker không truyền token hay thân gói tin vào `record`.

Root `worker_app.cpp`:

- Gốc mở `observability::make_journal_book({KTM_BOT_JOURNAL_DIR})`; không đặt thì dùng `<botstore.sqlite>.journal`.
- Gốc đưa sổ vào `WorkerPorts::journal` và gắn nhật ký của bot vào `BotScope` cùng tracer.
- Worker gọi `journal->flush_all()` mỗi giây trong vòng lặp và khi dừng (gốc không có vòng lặp riêng).

Tiêu chí xong của PR cài đặt:

- `tests/journal_criteria_test.cpp` (CTest `module_worker_journal_criteria`, chạy ở mọi lần build) đạt với
  `JournalBook` giả. Test kiểm:
  - có `session` `login-start` và `login-ok`, mỗi loại đúng một dòng, sau dòng giới hạn;
  - có `intent` và `result` đúng id;
  - có `config journal-limits` trước dòng đầu khác;
  - `limits` đổi khi config đổi;
  - có `error` khi bộ não ném;
  - `hide` được gọi với mật khẩu trước mọi `record`, và mật khẩu không xuất hiện trong text.
- PR cài đặt `feat/nhat-ky-bot` đã bỏ cờ `KTMBOT_JOURNAL_CRITERIA`.

## Đo độ trễ (KiemTheMobile#452)

Mặc định tắt. Đặt `KTM_BOT_LATENCY_FILE=<file>` thì worker ghi mỗi ý định kết thúc một dòng JSONL (`latency.hpp`):

`{"ts_ms":<giờ hệ thống>,"bot":"b1","op":"economy.buy","result":"confirmed","latency_ms":41.207}`

`latency_ms` đo bằng đồng hồ monotonic, từ lúc gửi gói đầu tiên của ý định tới lúc bộ não đóng nó; gồm cả thời gian chờ vòng
worker. Là `null` khi ý định đóng mà chưa gửi gói nào.

| `result` | Nghĩa |
|---|---|
| `confirmed` | Server xác nhận. Có thêm `"evidence":"client-prediction"` thì **không phải** server xác nhận: đó là thời gian đi bộ dự tính của `b1.move`, phải bỏ khỏi số đo độ trễ server |
| `rejected` | Đóng là không thành khi còn trong hạn chờ |
| `superseded` | Chặng đi bị thay bằng chặng mới |
| `timeout` | Tới hạn chờ mà chưa thành. Sau đó bộ não đối chiếu lại với trạng thái server thì không ghi thêm dòng |
| `disconnect` | Phiên kết thúc khi ý định đang mở; `cause` là lý do |

Mỗi lần đang trong game mà phiên kết thúc ngoài ý người vận hành có thêm dòng `"op":"session","result":"disconnect"` với
`cause` của `session_end_cause_name` (`network`, `server_closed`...). Người vận hành tắt bot hoặc mất lease thì không ghi: đó
không phải lỗi, và ý định đang mở chưa có kết quả.

Một luồng riêng ghi đĩa; vòng worker chỉ nối chữ vào bộ nhớ (tối đa 4 MiB, đầy thì bỏ dòng mới). Lúc dừng in
`latency-file=CLOSED lines=<n> dropped=<n>`; `dropped` khác 0 thì số đo thiếu. Trần cỡ: `KTM_BOT_LATENCY_MAX_MB`.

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
| `suspend(...)` ở `poll`/`tick` (`:563`, `:591`, `:614`) | Lỗi → session đăng nhập lại | `connection->end({bot_fault, lý do})` (mất lease thì `lease_lost`) |
| `report()`: `backoff` → `recovering`, `failed` → `quarantined` | | `ended` với cause khác `operator_stop`, `lease_lost` → `mark_status("disconnected")`, `clear_running`; bot ở lại trong `active_` (giữ lease) tới khi người vận hành tắt |
| `cfg.reconnect_budget`, `cfg.retry_backoff_ms` (`:303-304`) | Ngân sách đăng nhập lại | Không đọc nữa |

### Nhật ký vòng đời phiên

Mỗi sự kiện một dòng stdout (worker.log) và một dòng trace `phase` cùng nội dung, khóa cố định, giá trị không có dấu
cách trừ `reason="..."` ở cuối dòng (không bao giờ chứa mật khẩu, token):

| Sự kiện | Dòng |
|---|---|
| Bắt đầu đăng nhập (`start_bot`) | `bot-session=login-start bot=<id> world=<w> account=<tài khoản> cause=operator_start` |
| Vào game (`on_online`) | `bot-session=login-ok bot= role= map= x= y= level= generation=` (map, tọa độ, cấp từ `view()`) |
| Đăng nhập lỗi (`on_ended` trước `on_online`) | `bot-session=login-failed bot= cause=<network\|server_closed\|login_rejected\|bot_fault\|operator_stop\|lease_lost> code= reason="..."` |
| Đăng xuất (`on_ended` sau `on_online`) | `bot-session=logout bot= role= cause=<operator_stop\|network\|server_closed\|bot_fault\|lease_lost> code= map= x= y= online-ms= reason="..."` |
| Đổi map (`on_region_entered`) | `bot-session=map-change bot= role= from= to= x= y= cause=<portal\|travel\|revive\|server> generation=` |

`cause` của đăng xuất: `operator_stop` khi người vận hành tắt trên dashboard hoặc worker thoát,
`lease_lost` khi worker khác đã nhận bot,
`network` khi mất mạng, `server_closed` khi server đóng/đá ra (kèm `code` nếu server gửi mã), `bot_fault` khi lỗi
trong bot. `cause` của đổi map lấy từ `brain->region_entry()->cause` lúc `on_map_change`; không có thì `server`.
FrameSink nhận `"bot dừng"` với `operator_stop`, `lease_lost`, `"bot mất kết nối"` với mọi cause khác.

Tiêu chí xong: `tests/in_game_criteria_test.cpp` (CTest `module_worker_in_game_criteria`, chạy luôn; PR cài đặt `feat/luon-trong-game` đã bỏ cờ `KTMBOT_IN_GAME_CRITERIA`): đổi map không mở kết nối mới và không gọi `reload`/`suspend`; mất mạng thì `disconnected`,
không mở kết nối mới cho tới khi tắt rồi bật; đủ năm loại dòng `bot-session=` đúng khóa.

## Giữ lease khi worker bị đứng (KiemTheMobile#261)

Máy đứng lâu hơn `KTM_BOT_LEASE_TTL_MS` thì lease quá hạn, nhưng khi chưa worker nào nhận bot thì worker vẫn còn quyền
(`Store::renew` trong `store.hpp`). Luật:

- Trước mọi việc cần quyền (gửi gói, xử lý gói nhận, mở hoặc đóng ý định, xung vị trí, ghi trạng thái), worker kiểm
  `Store::holds`. `false` thì gọi `Store::renew` đúng cặp `worker`, `epoch` đang giữ:
  - `true`: chơi tiếp trên cùng phiên, cùng kết nối, cùng `epoch`; ghi `lease-kept=<bot> epoch=<n> stalled-ms=<ms>`;
  - `false`: worker khác đã nhận. Không gửi thêm gói nào, ghi `worker-fenced=<bot>`, kết thúc phiên với `lease_lost`,
    không ghi trạng thái của bot, không trả lease của worker mới.
- Người vận hành đã tắt bot (`desired` khác `online`) trong lúc đứng: dừng như thường, `cause=operator_stop`.
- Server đã đóng kết nối trong lúc đứng: `cause` là `server_closed` hoặc `network`, trạng thái `disconnected`, chờ người
  vận hành tắt rồi bật; không tự đăng nhập lại.
- `ConnectionConfig::stop_cause` cho session biết `owns_lease` trả false vì người vận hành tắt hay vì mất lease.

Tiêu chí xong: `tests/lease_stall_criteria_test.cpp` ở gốc (CTest `lease_stall_criteria`, worker với Store SQLite thật và
kết nối giả), chạy ở mọi lần build. Bộ não báo `failed`, hoặc còn ý định treo không chứng minh được, đúng lúc worker khác đã nhận
bot thì worker cũ cũng theo nhánh `false` ở trên: không ghi `quarantined`, không ghi audit.

## Kho bận (KiemTheMobile#275)

`Store` ném `StoreBusy` khi tiến trình khác đang giữ khóa (`store.hpp`). Worker không dừng, không bot nào ra khỏi game hay
bị cách ly vì `StoreBusy`; việc dở làm lại ở nhịp sau. Luật từng chỗ:

- **Danh sách bot, nhận bot mới (`admit`)**: bỏ phần còn lại của lượt này. Bot đã xin được lease thì giữ nguyên, không trả
  lease vì ghi trạng thái bị bận; trạng thái ghi lại sau.
- **Dừng một bot**: đóng phiên ngay; trả lease và ghi `offline` còn thiếu thì làm lại tới khi xong, trước khi nhận lại bot.
- **Quyền giữ bot (`owns`, gia hạn)**: không đọc hoặc gia hạn được thì **chưa biết**, khác với mất quyền. Lease worker đã ghi
  hoặc gia hạn thành công mà chưa hết hạn (theo giờ hệ thống) thì vẫn còn quyền, vì không ai nhận được bot trước hạn đó.
  Đã hết hạn mà chưa biết: giữ kết nối, không gửi gói nào (kể cả nhịp tim), không gọi bộ não, không ghi trạng thái, không
  `worker-fenced`; nhịp sau kiểm lại. Server đóng kết nối trong lúc này thì theo luồng mất kết nối như thường.
- **Bộ não mở thao tác**: `StartIntent` ném `StoreBusy`, worker bỏ nhịp này của bộ não, không gửi gói.
- **Bộ não đóng thao tác**: worker giữ kết quả, trả true, lưu lại ở nhịp sau. Còn kết quả chưa lưu thì không gọi `tick` của
  bộ não. Worker thoát trước khi lưu được thì ý định còn treo và theo mục "Contract thao tác treo".
- **Cấu hình, báo cáo định kỳ, cách ly**: giữ giá trị đang dùng, làm lại lượt sau.
- **Worker thoát**: đóng mọi phiên trước, rồi làm lại việc trả lease và ghi `offline` tối đa 2 giây. Vẫn bận thì thoát và ghi
  `worker-exit=INCOMPLETE bot=<id> reason=kho bận`; lease tự hết hạn, kết quả chưa lưu theo mục "Contract thao tác treo".
- **Nhật ký**: mỗi đợt bận ghi đúng một dòng `store-busy=WAIT where=<việc> reason=<lý do>` lúc bắt đầu và một dòng
  `store-busy=OK waited-ms=<ms>` khi kho dùng lại được, cho cả worker, không theo từng bot.

Lỗi khác `StoreBusy` (kho hỏng, sai schema, đọc lỗi) vẫn dừng worker với `worker-summary=FAIL reason=<lý do>` như hiện nay ở
các chỗ hiện đang dừng.

Tiêu chí xong: `tests/store_busy_criteria_test.cpp` ở gốc (CTest `store_busy_criteria`, Store SQLite thật, một kết nối khác
giữ khóa ghi ở từng chỗ), chạy ở mọi lần build.

## Contract thao tác treo (KiemTheMobile#250)

Khi bot đã online, trước `tick` đầu tiên của bộ não, worker gọi `Brain::judge_intent` cho từng `Store::open_intents`:

- `confirmed`, `rejected`: đóng bằng `finish_gameplay_intent(..., reconciled = true)`, receipt bắt đầu bằng
  `server state after relogin;` rồi tới `evidence`. Log `intent-reconciled=CLOSED id= kind= was= result=confirmed|rejected
  map= x= y= <evidence> replay=0 bot=`.
- `indeterminate`: giữ nguyên, log `intent-reconciled=KEPT` cùng các trường, `result=unproven`. Còn ít nhất một ý định bị giữ thì bộ não
  không được `tick`: bot đứng trong game ở trạng thái `quarantined`, chờ người vận hành.
- Worker không gửi gói nào của thao tác cũ, không tự đăng nhập lại. Store lỗi thì nhịp sau thử lại; bot khác không bị
  ảnh hưởng.

Mỗi lần bot chuyển sang `quarantined` (bộ não dừng, hoặc ý định bị giữ), worker ghi một dòng audit action `quarantined`,
subject là id bot, detail JSON `{"reason","worker","intents":["<mã>",...]}`. Lý do cách ly vì vậy còn lại sau khi bot được
dừng, gỡ và bật lại. Ghi audit lỗi thì chỉ ghi nhật ký, không dừng bot hay worker.

Gỡ cách ly là: người vận hành dừng bot, gỡ từng ý định còn treo (`Store::release_intent`), rồi bật lại. Bot bị cách ly mà
không còn ý định treo thì dừng rồi bật lại là đủ, như hiện nay.

Tiêu chí xong: `tests/reconcile_criteria_test.cpp` ở gốc (CTest `reconcile_criteria`, worker với Store SQLite thật), chạy ở mọi lần build.

## Bật lại sau khi mất kết nối (KiemTheMobile#250)

- Mover đóng bước đi dở là `indeterminate` khi phiên kết thúc, và Store từ chối mọi ý định mới khi còn ý định treo. Bước
  đi, như mọi loại khác, được đối chiếu theo mục "Contract thao tác treo" (`settle_open_intents` trong `run.cpp`).
- Kho lỗi đúng lúc phiên kết thúc: worker ghi `worker-error where=session-end` vào nhật ký của bot và chạy tiếp; ý định còn
  treo thì lần bật lại sau đối chiếu.
- Test: `tests/resume_after_disconnect_test.cpp` ở gốc (CTest `resume_after_disconnect`), Mover và bộ não thật.

## Trí nhớ qua lần khởi động lại (contract KiemTheMobile#363)

Bộ não có vài điều phải nhớ qua lần khởi động lại (`src/gameplay/quest/AGENTS.md`, mục cùng tên). Worker chuyển giữa bộ não và kho, không hiểu nội dung:
`Brain::memory`, `Brain::recall` (`game_io.hpp`), `Store::memory`, `Store::put_memory` (`store.hpp`).

- **Đọc:** một lần mỗi lần bật bot, khi đã online, sau khi đối chiếu thao tác treo và trước `tick` đầu tiên. Chưa lưu gì thì vẫn gọi `recall` với bản rỗng.
- **Chưa đọc được thì chưa chơi:** kho bận hay đọc lỗi thì bot đứng trong game, chưa `tick`, nhịp sau đọc lại. Chưa đọc xong thì không bao giờ ghi, để không đè bản cũ
  bằng bản rỗng.
- **Ghi:** mỗi giây so `memory()` với bản đã lưu, chỉ ghi phần đã đổi; phần không còn thì ghi rỗng để xóa. Không đổi thì không chạm kho.
- **Lúc dừng bot:** ghi lần cuối trước khi trả lease. Kho bận thì bỏ qua, không chờ. Tiến trình chết đột ngột thì mất nhiều nhất khoảng một giây cuối.
- **Ghi không được:** bot vẫn chơi, lần sau ghi lại. Mất lease thì không ghi.
- **Log:** kho bận theo mục "Kho bận". Lỗi khác: một dòng `brain-memory=FAIL bot=<id> reason=<lý do>` cho mỗi đợt lỗi, tới lần đọc hay ghi được kế tiếp.
- Người đang điều khiển thì bộ não trả bản lúc giao, nên worker không cần luật riêng.

Tiêu chí xong: phần cùng tên trong `tests/store_busy_criteria_test.cpp` ở gốc.
