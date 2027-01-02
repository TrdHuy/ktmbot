# Module `src/session`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Một kết nối game của một bot: đăng nhập SDK, chọn role, vào thế giới (đúng một lần), nhịp tim, xung vị trí, đổi map trong phiên. Không bao giờ tự đăng nhập lại. Bọc ktmcore; không ra quyết định gameplay.

## Contract cung cấp

`make_connection_pool(max_auth)` trả `contracts::ConnectionPool`; `open(config)` trả `contracts::GameConnection` (`libs/gametypes/src/contract/connection.hpp`). Worker gắn `ConnectionHooks` để được báo nhận role, vào game, đổi map và phiên kết thúc (`on_ended` kèm `SessionEnd`).

## Thiên Võ Đường (contract KiemTheMobile#517)

Chưa cài đặt. Session giải mã 50155 thành `contracts::DojoState` và gắn vào `CoreStateView::dojo`. Gói mới thay hẳn gói cũ; phiên mới thì về `nullptr`. Gói đầu tiên tới trước gói 106 nên phải
nhận từ lúc đó, để nhịp đầu của bộ não đã biết mình ở trong chuỗi. Bảng gói 50050 thêm trường 6 `Radius`, 7 `Delay`; thiếu thì là 0. Gói 45000 thêm trường 9 `LentLevel`: số cấp đang mượn, không có là 0.
Giá trị lạ của trường 11 thì coi là `none` và ghi cảnh báo.

## Vị trí khi xông, khinh công

`WorldProjection` ghi ngay điểm đến của 45016 và 45020 cho đúng đối tượng trong gói (chính role, người khác, quái), vì ktmcore
không ghi vị trí cho 45016 (KiemTheMobile#279). Server dời nhân vật xông ngay lúc gửi gói (`KTSkillManager_Logic_Blink.cs`), nên bot
không nội suy trong thời gian hiệu ứng như client. Gói 112 lấy vị trí từ đây.

Người khác đi (107) thì ghi điểm đến, dừng (413) thì ghi chỗ dừng, vì ktmcore chỉ ghi vị trí cho quái. Thiếu phần này thì bot giữ mãi chỗ lúc mới thấy
người đó. Ca thật QA 175, 01/01/2027 19:08: năm bot đứng cùng chỗ hẹn Vượt ải mà ba bot chỉ đếm được 2 tới 3 người rồi tự tan đội (KiemTheMobile#395).

Server trả chỗ đứng của một con quái (211, khi Hunter hỏi) thì ghi vào World. ktmcore chỉ ghi cho quái đã qua hàng đợi dựng hình của client, bot không chạy
hàng đợi đó (KiemTheMobile#496).

## Người điều khiển bot (KiemTheMobile#294)

`GameConnection::relay`, `transfer_waiting`, `settle_control` (`connection.hpp`). Session không biết ai đang giữ quyền: worker chỉ gọi khi đúng
người. Session chịu trách nhiệm để gói của người không làm hỏng phiên:

- Đóng gói như gói của bot (ticks, checksum, XOR), nên gói của người và nhịp tim dùng chung một dòng ticks tăng dần.
- Gói 45002 (thanh kỹ năng) đã gửi, của bot lẫn của người, được ghi vào World thẻ 30, vì server không báo lại. Nhờ vậy bot nhận lại quyền
  thì xếp tiếp trên thanh người vừa đặt (KiemTheMobile#336).
- Lọc theo `control_packet_rule`. Nhịp tim 23, 106 và 124 sau khi đổi map vẫn do session gửi, kể cả lúc người điều khiển.
- Nhớ gói 162 cuối chưa được trả lời; 123 đã gửi, hoặc 123 server trả về, thì xóa.
- Nhớ giao dịch và gian hàng của người để `settle_control` hủy được. Thân là chữ, thiếu trường thì server đóng kết nối
  (GameServer c0f5a92, `KT_TCPHandler_Trade.cs:50-58`, `KT_TCPHandler_Stall.cs:49-55`):
  - 172 server gửi `<mã giao dịch>:<role a>:<role b>:<loại>`; loại 3 (Agree) là mở, 4 (Cancel) và 11 (Done) là hết. Hủy bằng
    `<role>:<role kia>:4:<mã giao dịch>`. Server không báo lại cho người vừa hủy.
  - 175 server gửi `<trạng thái>:<role>:<loại>`; trạng thái 0 với loại 1 (Request) là đã mở, loại 3 (Cancel) là đã đóng. Hủy bằng `<role>:3:0:`.
  - Lời mời giao dịch chưa ai nhận thì không hủy được trên server (hết hạn sau 50 giây). Người kia nhận lời sau khi đã trả bot thì session hủy ngay.
- Ghi vị trí của người vào World, để gói 112 thay thế và bộ não lúc nhận lại đều đúng chỗ.

Không kiểm nội dung của các lệnh khác. Như với client thật, lệnh có nội dung sai có thể làm server đóng kết nối; bot khi đó ở `disconnected`.
Lệnh mà server không có chỗ xử lý cũng làm server đóng kết nối, nên dải lệnh nội bộ 10000–30767 (có 14000, báo chuyển máy chủ) và 50200
bị chặn trong `control_packet_rule`.
Bản đồ liên máy chủ: 1141 bị chặn. Người đi qua cổng tới bản đồ loại đó thì server gửi lệnh chuyển máy chủ; session không theo, và client
không được mở kết nối khác.

## Worker đứng rồi chạy lại (KiemTheMobile#278)

- Mỗi lần poll đọc từng lượt 32 KB và xử lý hết lượt đó trước khi đọc tiếp, nên gói dồn trong lúc đứng không làm đầy
  `Dispatcher` (512 gói). Dồn quá một hàng đợi thì in `inbound-backlog=<bot> frames=<n> stalled-ms=<ms> queue-limit=<n>`.
- Không bỏ gói im lặng: phiên kết thúc khi còn gói đã đọc mà chưa xử lý thì in `inbound-dropped=<bot> frames=<n>
  reason=session-ended stalled-ms=<ms>`; socket đóng còn dữ liệu chưa đọc thì lý do có `unread-bytes=<n>`.
- Vượt giới hạn thật (gói phải giữ lại lúc đăng nhập): `bot_fault`, lý do có `waiting=`, `limit-frames=`, `stalled-ms=`.
- Hạn của một bước (`connect_timeout_ms`: đăng nhập, đổi map) rơi vào lúc worker đứng thì cho lại phần còn dư, một lần mỗi bước.

## Contract dùng

ktmcore; `src/contract/` (connection, common, protocol, state).

## Code chuyển về đây

Đã dời (giữ nguyên logic):

- src/client.hpp → `client.hpp`
- src/protocol/* → gốc module (`async_network.hpp`, `async_sdk.hpp`, `dispatcher.hpp`, `gameplay_catalog.hpp`,
  `session_monitor.hpp`, `wire_helpers.hpp`); trước đây ở `protocol/`
- src/state/* → gốc module (`world_projection.hpp`); trước đây ở `state/`
- tests/{session_monitor,world_projection,dispatcher,async_network}_test.cpp → `tests/`

- phần kết nối trong src/worker/async_bot.hpp (login, phase, backoff, region enter, transmit) → `connection_pool.cpp`
  cài `make_connection_pool`; đường cũ trong worker đã xóa ở PR ghép

Đóng socket game: không `close()` thẳng. `Pool` gửi FIN bằng `shutdown(SHUT_WR)`, đọc bỏ dữ liệu tới khi
server đóng (tối đa 2 giây) rồi mới `close()` (`socket_close.hpp`). `close()` lúc còn dữ liệu chưa đọc làm
Linux gửi TCP reset, server ghi `client_reset`.

`protocol/` và `state/` đã gộp vào gốc module (architecture §8 quy tắc 6): không có gì đáng khai báo contract
riêng, và ngoài session chỉ còn test gốc `tests/` và `app/poc/` include thẳng các header này (module khác
trong `src/` không include).

## Build và test riêng

- Target `ktmbot_session` (STATIC `connection_pool.cpp`, khai báo trong `CMakeLists.txt` của module).
- `ctest -R 'module_session|session_|world_projection|dispatcher|async_network'` chạy test trong `tests/`
  của module; `session_connection` kiểm vòng đời kết nối không cần server, `session_connection_role_frame` kiểm gói 104
  lúc bắt tay tới `on_frame` (để kênh xem bắt đầu phiên), `session_connection_stall` kiểm mục "Worker đứng rồi chạy lại", `session_socket_close` kiểm
  đóng socket ra FIN chứ không phải RST.

## Điều cấm

Không chứa luật chơi. Không đọc store. Không ghi mật khẩu/token ra log.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Contract luôn ở trong game (`contract/luon-trong-game`)

Owner chốt 24/12/2026: một `GameConnection` đăng nhập đúng một lần. Bảng dưới là mọi đường tới đăng nhập lại của
`connection_pool.cpp` hiện tại và cách thay.

| Chỗ (hiện tại) | Lý do | Sau |
|---|---|---|
| `suspend()` (`connection_pool.cpp:438-455`): `backoff`, `recoveries_`, `reconnect_budget`, `async-bot-retry=` | Mọi lỗi đều hẹn đăng nhập lại sau `retry_backoff_ms`, tới hết ngân sách thì `failed` | `end(SessionEnd)`: gọi `on_ended` một lần, hủy socket, pha `ended`, không hẹn gì. `poll()` ở `ended` không gọi `request_auth` |
| `reload()` (`:430-437`) | Worker xin nạp lại | Xóa |
| `tick()` online, `map_resync_required` mà `approve_region_entry` false (`:345-357`) | `suspend("server-map-transition-resync")` | Server đã gửi 123 thành công thì luôn `begin_region_entry`, gửi 106 (pha `connecting`, trạng thái `changing-map`), báo `on_map_change`. Như client `ServerMapConversion` (`PlayZone_Network.cs:599-614, 4210-4223`) |
| 106 trong `region_play` bị từ chối (`:152-157`) | Ném lỗi → `suspend` | Chỉ lỗi giao thức thật (106 không đúng role) mới `end(bot_fault)`; không có duyệt của gameplay |
| `region_sync` xong (`:336-339`) | Gọi `on_region_entered`, ai không `reload` thì `suspend("portal region sync lost authority")` | Về `online` trên cùng socket, cùng `auth_generation_`, rồi gọi `on_region_entered`. Không `suspend` |
| `region_sync` chưa thấy gói đồng bộ (KiemTheMobile#455) | Chờ tới hạn rồi kết thúc | Gửi lại 124 mỗi phần ba `connect_timeout_ms`, log `b1-portal-region=ENTER_RETRY`; hạn của bước giữ nguyên |
| Gửi 124 lỗi (`:330`), hàng đợi nhịp tim đầy (`:362`) | `suspend` | `end({bot_fault, ...})` |
| Thiếu ACK nhịp tim 60 s (`:363`), quá hạn bước đăng nhập (`:366`), lỗi socket / không nối được (`on_network`, SDK) | `suspend` → đăng nhập lại | `end({network, ...})` |
| Server đóng socket (EOF) | `suspend` | `end({server_closed, reason, server_code})`; `server_code` là mã của gói báo lỗi cuối server gửi trước khi đóng nếu có |
| SDK hoặc GameServer từ chối (`on_auth` lỗi, 100/101/102/104 sai) | `suspend` → thử lại | `end({login_rejected, ...})` |
| `owns_lease` false lúc phiên phải kết thúc | `operator_stop` | `cause` theo `ConnectionConfig::stop_cause` (`operator_stop` hoặc `lease_lost`); không đặt thì `operator_stop` (KiemTheMobile#261) |
| `close()` | `offline` | `end({operator_stop, "bot dừng"})` rồi `ended` |

`ConnectionConfig` không còn `reconnect_budget`, `retry_backoff_ms`; `ConnectionMetrics` không còn `reconnects`;
`ConnectionPhase` không còn `backoff`, `failed` (thay bằng `ended`). Log `gameplay-session-reload`, `async-bot-retry`,
`async-bot-quarantined` bỏ; session in `session-ended=<bot> cause=<tên> code=<mã> reason=<lý do>` một lần.

Tiêu chí xong: `tests/in_game_criteria_test.cpp` (CTest `session_in_game_criteria`, chạy luôn; PR cài đặt `feat/luon-trong-game` đã bỏ cờ `KTMBOT_IN_GAME_CRITERIA`):
SDK không nối được thì `ended` với `network` sau đúng một lượt đăng nhập, `on_ended` một lần, poll tiếp vài giây vẫn
một lượt; `close()` khi chưa vào game cho `operator_stop`; trace không chứa mật khẩu. Test bảo vệ
`tests/in_game_guard_test.py` không thấy `reload(`, `suspend(`, `reconnect_budget`, `backoff`.
