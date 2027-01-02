# Dashboard quản lý bot

Trang web để xem và điều khiển các bot đang chạy: manager, worker, trạng thái từng bot, log và các lượt chạy thử. Chỉ cần Python 3.10 trở lên trên Linux, không cài thêm thư viện.

Dashboard đọc file SQLite (chỉ đọc), log và `/proc`. Mọi lệnh cho bot đi qua API của `ktmbot-manager`. Tắt hay khởi động lại dashboard không ảnh hưởng tới bot.

Cột Map (và `map` trong `/api/state`) là map mới nhất trong log worker: `async-bot-online`, `bot-session=login-ok`, `map-change` và `logout`. Sau khi khởi động lại, dashboard chỉ đọc 4 MiB cuối log; bot nào không có dòng map trong đó thì được tìm ngược một lần ở phần trước. Log không có thì lấy map trong biên nhận server.

Bot đang chơi mà chính tuyến đứng yên thì cột Trạng thái (và `blocked` trong `/api/state`) ghi "Đang bị chặn", lý do và từ lúc nào. Lý do lấy từ dòng `main-quest=BLOCKED` và `main-hunt=UNREACHABLE` của bot đó trong log worker; dòng `main-step` kế tiếp thì xóa. Hoạt động ngày tự tạm thôi (dòng `army=PAUSE`) cũng ghi ở đây, ví dụ "Tạm thôi Nghĩa Quân: …", kể cả khi chính tuyến đã hết việc. Lý do có trong bảng `WAITING` của `behavior.py` thì hiện câu tiếng Việt ngay, và giữ tới khi bot làm được bước khác. Lý do chưa có câu dịch thì hiện nguyên văn, nhưng chỉ khi kéo dài quá 60 giây (`RAW_AFTER`). Riêng ca thiếu ô nhận thưởng (số ô còn, cần; kèm đang đi bán hay vì sao không bán được, từ dòng `main-outfit=BAG-FULL`).

Bãi quái trống mà bot đang đi tìm quái đi lạc thì cột Trạng thái (và `searching` trong `/api/state`) ghi tên và mã quái, chỗ đang tới, map và đã tìm từ lúc nào, lấy từ dòng `main-hunt=SEARCH`. Bot thấy quái hoặc làm việc khác thì xóa.

Bot chưa có ngựa vì thiếu bạc thường thì dưới trạng thái (và `mount` trong `/api/state`) ghi còn thiếu bao nhiêu và đang chờ gì. Lấy từ dòng `main-mount=NEED` mới nhất trong log worker; `main-mount=READY` thì xóa.

**Farm và luyện nghề** (contract KiemTheMobile#331). Dưới trạng thái của mỗi bot, và `train`, `craft` trong `/api/state`, `null` khi chưa có dòng log:

- "Farm Tinh Anh: <tên map>, quái cấp 15, bãi 42. Bình hôm nay 3/10." Hoặc "Farm quái cấp 55 lấy kinh nghiệm: <tên map>, bãi 1." Lấy từ `train=SPOT`, `train=STATE` mới nhất;
  mất khi bot chuyển hoạt động.
- "Tinh lực 120, hoạt lực 85. Vũ khí 10, Phòng cụ 10, Trang sức 9, Khoáng 12, Da 10." Lấy từ `craft=POINTS`. Tên nghề lấy từ `LifeSkill.xml`.
- "Chờ điểm", "Thiếu bạc thường", "Túi đầy" từ `craft=WAIT`.

**Nhận quà hằng ngày** (contract KiemTheMobile#386). Dưới trạng thái của mỗi bot, và `gifts` trong `/api/state` (danh sách rỗng khi chưa có dòng log), một câu cho mỗi trang quà, lấy từ dòng
`gift=STATE` mới nhất của trang đó: "Quà online 2/4, chờ thêm 9 phút", "Quà đăng nhập 1/7: chờ túi có đủ ô trống (còn 6 ô, cần 10)", "Quà thăng cấp 7/7: đã nhận hết". Bot vào game lại thì đọc lại từ đầu.

**Hoạt động có công tắc riêng** (KiemTheMobile#386): Tiêu Dao Cốc, Du Long Các, Tống Kim, Thi đấu môn phái, Bí Cảnh, Bạch Hổ Đường. Dưới trạng thái của mỗi bot, và `activities` trong `/api/state`
(mỗi phần tử có `id`, `name`, `state`, `text`; danh sách rỗng khi bot không ở trong game):

- `doing`, "Thi đấu môn phái: đang tham gia." Lấy từ dòng `activity=` và các dòng `SEEK`, `SQUAD`, `REGISTER`, `ENTER` của hoạt động.
- `waiting`, "Thi đấu môn phái: đã xong kỳ hôm nay." Lý do lấy từ dòng `SKIP`, `WAIT`, `REFUSED`, `DISBAND`, `FAIL` mới nhất. Mất khi bot bắt đầu làm hoạt động đó hoặc vào game lại.
- `ready`, "Đang bật, chưa tới lượt: Tống Kim." Công tắc đang bật và worker không báo vướng gì: chờ giờ hẹn, hoặc việc ưu tiên hơn chưa xong.
- `off`, "Đang tắt: Du Long Các, Bí Cảnh."

Bật hay tắt lấy từ config mà worker báo đã nạp (`behavior_running`); worker chưa có khóa `activity_<id>` thì không hiện hoạt động đó. Bảng bot ghi tối đa hai lý do, trang của bot ghi đủ. Worker chỉ ghi
lý do khi nó đổi, nên lúc khởi động dashboard đọc ngược log tới lần `worker-ready=` gần nhất. Worker không ghi gì lúc hết vướng: điều kiện vừa đủ mà bot còn bận việc khác thì lý do cũ còn hiện tới khi bot bắt đầu đi.
Thêm hoạt động mới thì thêm một dòng vào `ACTIVITIES` trong `behavior.py`.

## Cài đặt

1. Tạo một thư mục riêng ngoài repo, chép `config.example.json` vào đó thành `config.json` và sửa đường dẫn. Đường dẫn tương đối tính từ thư mục chứa `config.json`.
2. Tạo `secret.env` với quyền `0600`:

   ```
   KTM_ADMIN_TOKEN=<chuỗi ngẫu nhiên, ít nhất 16 ký tự>
   KTM_BOT_PASSWORD=<mật khẩu tài khoản bot>
   ```

3. Chạy: `python3 server.py --config /đường/dẫn/config.json`

Để tự chạy cùng máy, sửa đường dẫn trong `ktmbot-dashboard.service`, chép vào `~/.config/systemd/user/` rồi chạy `systemctl --user enable --now ktmbot-dashboard`.

Trang dùng HTTP và **không có đăng nhập**: ai vào được địa chỉ trong `listen` đều xem và điều khiển được bot. Chỉ mở ở `127.0.0.1` hoặc mạng riêng đã mã hóa như Tailscale, không mở ra Internet.

Trang xem bot live cần *secure context*: ngoài `127.0.0.1` trình duyệt chỉ cho chạy qua HTTPS. Trên LAN, dùng `https://host:cổng` trong `listen` với chứng chỉ (tự ký thì mỗi máy xác nhận một lần); sau proxy HTTPS (vd. `tailscale serve`) thì proxy phải gửi `X-Forwarded-Proto: https`.

## Cấu hình

| Khóa | Ý nghĩa |
|---|---|
| `listen` | Các địa chỉ `host:cổng` để mở trang; viết `https://host:cổng` để mở bằng HTTPS (cần `tls_cert`, `tls_key`) |
| `tls_cert`, `tls_key` | Đường dẫn chứng chỉ và khóa (PEM, tính từ thư mục config) cho các địa chỉ `https://` |
| `extra_hosts` | Tên miền khác dùng để vào trang, nếu có |
| `idle_seconds` | Cảnh báo khi bot đang chơi mà không có thao tác chơi nào lâu hơn số giây này, mặc định 300. Ăn, uống bình và nhận quà hằng ngày không tính là chơi. Biết lý do bị chặn thì cảnh báo ghi luôn lý do và từ lúc nào |
| `run_folders` | Thư mục chứa các lượt chạy thử, chỉ xem |
| `tasks_file`, `maps_file` | File `SystemTasks.xml` và `MapConfig.xml` để hiện tên nhiệm vụ, tên map (không bắt buộc) |
| `combat_skills_file` | File `SkillData.xml` để hiện tên chiêu trong bảng kỹ năng (không bắt buộc; thiếu thì hiện mã) |
| `factions_file` | File `Faction.xml` để hiện tên phái, nhánh trong bảng kỹ năng (không bắt buộc; thiếu thì hiện mã) |
| `skills_file` | File `LifeSkill.xml` để hiện tên nghề (không bắt buộc; thiếu thì hiện mã nghề) |
| `web_client_dir` | Thư mục bản web của ktmcli (`scripts/export_web.py`). Có thì dashboard phục vụ ở `/game/` và bật nút **Xem trong game** (không bắt buộc) |
| `content_origin` | URL dịch vụ content (không có CORS). Có thì dashboard chuyển `GET /content/<đường dẫn>` tới đó và trang xem đặt `window.ktmOrigin` |
| `web_globals` | Biến `window` thêm cho trang xem, nếu bản web cần (không bắt buộc) |
| `web_isolation` | `true` thì thêm COOP/COEP cho `/game/`. Bản export đơn luồng không cần, mặc định tắt |
| `client_releases` | Kho bản client nội bộ cho trang `/client`, xem mục "Trang tải bản client" (không bắt buộc) |
| `agents` | Trang `/agents`: phiên Claude, PR chờ duyệt, ticket, bảng tin, xem mục "Trang agent" (không bắt buộc) |
| `clusters` | Mỗi cụm gồm một manager, một worker và một file dữ liệu |
| `worker_env` | Biến môi trường cho worker. Không đặt mật khẩu ở đây |

## Điều khiển

- **Tạm dừng, Rút, Dừng**: worker cho bot làm xong bước hiện tại, không mở bước mới, rồi mới cho bot ra khỏi game. Ngắt giữa chừng sẽ để lại thao tác chưa rõ kết quả. Bot đã mất kết nối hoặc bị cách ly thì không còn bước nào để chờ, bot dừng ngay. Quá 180 giây chưa xong thì dashboard báo; bot vẫn sẽ dừng khi xong bước đó.
- **Dừng ngay**: hiện ra trong lúc chờ, dùng khi bot bị kẹt. Có rủi ro nêu trên.
- **Tắt cụm**: cho từng bot dừng như trên, rồi tắt worker và manager. Lần bật sau, các bot đó tự chạy tiếp. Dashboard không bao giờ tắt cưỡng bức tiến trình.
- **Chạy, Chạy tiếp, Bật cụm** không bị chặn vì thao tác treo: xem mục "Thao tác treo và gỡ cách ly".

## Thao tác treo và gỡ cách ly (KiemTheMobile#250)

- **Chạy** không còn bị chặn vì thao tác treo. Bot vào game, worker đối chiếu với trạng thái server gửi. Đối chiếu được thì
  bot chơi tiếp. Không được thì bot đứng yên trong game, trạng thái "Bị cách ly".
- Trang chi tiết bot có mục **Thao tác treo** khi còn ít nhất một thao tác: tên thao tác, mã, từ lúc nào, trạng thái trước
  khi làm, vì sao chưa kết luận được, và việc cần làm theo loại (kiểm túi, bạc hay nhiệm vụ nào).
- Nút **Xác nhận gỡ** ở từng thao tác, chỉ bấm được khi bot đã dừng. Người vận hành phải nhập tên và ghi chú đã kiểm gì.
  Dashboard gửi `actor` là `<tên>@<IP của trình duyệt>`, vì dashboard không có tài khoản.
- Mục **Lịch sử cách ly và gỡ**: các dòng `quarantined` và `intent_released`, có giờ, lý do, ai gỡ và ghi chú.
- API: `GET /api/intents?cluster=&id=` trả `{"stopped","intents","rows"}` gộp hai request `GET` của manager;
  `POST /api/intent-release` với `{"cluster","id","intent","actor","note"}`, có form token như mọi lệnh khác.

## Xem trong game (#228)

Chi tiết bot online có nút **Xem trong game**, mở tab mới `/watch-page/<bot>?cluster=<cụm>`. Trang này lấy vé xem mới (ngẫu nhiên, sống 60 giây, dùng một lần, gắn đúng một bot, chỉ cấp khi bot online), đặt `window.watchRoute` và `window.watchTicket` rồi nạp bản web ở `/game/`. Trình duyệt nối `GET /watch/<bot>` với subprotocol `["ktm-watch", <vé>]`; vé sai, hết hạn hoặc sai bot thì nhận 403.

Dashboard tìm hub của worker qua dòng `viewer-port=<cổng>` trong log worker, nối vào `127.0.0.1:<cổng>` (worker và dashboard phải chạy cùng máy), gửi `WATCH <bot>` rồi chuyển mỗi bản ghi `[u8 loại][u32 LE độ dài][nội dung]` thành một message WebSocket binary. Khi chỉ xem, dữ liệu trình duyệt gửi lên không tới worker (mục dưới nói về lúc điều khiển). Trình duyệt chậm (hàng đợi quá 6 MiB: ảnh chụp 4 MiB cộng 2 MiB live) thì bị đóng; hub đóng thì WebSocket đóng theo. Mã nguồn: `watch.py`.

## Trang xem tự lên bản client mới (KiemTheMobile#375)

`tu-len-web.sh` (gọi `tu_len_web.py`) do user timer `ktmbot-web-client.timer` chạy khoảng 10 phút một lần:

1. So `origin/master` của ktmcli với commit trong `BUILD.txt` của `web_client_dir`. Giống thì thôi.
2. Build đúng commit đó ở worktree cố định (`build_tree`, giữ `out/` làm bộ đệm). Lệnh build đi qua `heavy`, tức hàng đợi
   việc nặng của máy. Ổ đĩa phải còn trống từ 20 GB.
3. `thu_vao_game.py` mở trang xem một bot trên Chrome của máy Windows. Chỉ tab đó nhận bản mới. Đạt khi client in
   `MAP_PRESENTED` rồi còn xem được thêm 10 giây.
4. Đạt thì đặt tên `web-<8 ký tự commit>` và chỉ sửa dòng `web_client_dir`. Dashboard tự đọc lại dòng này, không khởi động
   lại, nên bot và người đang xem không bị ngắt. Script kiểm mã bản và `index.pck` đang phục vụ, sai thì tự lùi.
5. Giữ bản đang chạy và 2 bản trước. Chỉ xóa thư mục có file `.tu-len-web` do script tạo.

Người đang mở trang vẫn dùng bản cũ và thấy nhãn "đã lên bản …, tải lại trang". Ai đang tải trang đúng lúc đổi bản có thể nhận
lẫn file của hai bản và phải tải lại.

Commit build hỏng hoặc không vào được game được thử tối đa 2 lần. Máy bận, Windows tắt hay đang có lượt quay bot thì hoãn,
không tính là hỏng. Trạng thái nằm ở `web-client-status.json` cạnh file cấu hình. Trang chủ và trang xem hiện mã bản
đang dùng, kèm "đang chờ bản mới" hoặc lỗi (`GET /api/web-client`).

Cài: tạo `tu-len-web.json` từ `tu-len-web.example.json`, sửa đường dẫn trong hai file unit rồi chép vào
`~/.config/systemd/user/`, sau đó `systemctl --user enable --now ktmbot-web-client.timer`.

- Xem log: `journalctl --user -u ktmbot-web-client`
- Tắt: `systemctl --user disable --now ktmbot-web-client.timer`
- Lùi về bản trước (và không tự lên lại bản vừa bỏ): `tu-len-web.sh <cấu hình> --lui`
- Thử lại commit đã ghi là hỏng: `tu-len-web.sh <cấu hình> --thu-lai`

## Video các lượt quay bot (KiemTheMobile#366)

Khóa `visual_runs` trỏ tới thư mục kết quả (`output`) của skill `bot-visual-check`. Có khóa này thì trang chủ hiện nút
**Video bot**, mở `/videos`: danh sách lượt quay, video từng bot và từng bảng, kèm `bao-cao.md` của lượt nếu có.
Nút **Chép link tới giây này** cho địa chỉ dạng `/videos#<lượt>/<bot>/<giây>`. Dashboard chỉ đọc; skill tự xóa video quá 7 ngày.

## Điều khiển bot từ trang xem (KiemTheMobile#294)

Trang xem mặc định chỉ xem. Người xem bấm **Điều khiển** trong game thì chơi trên chính phiên của bot; bấm **Trả lại cho bot** thì bot chơi
tiếp. Bot không đăng nhập lại. Luật lúc nào được nhận, lúc nào tự trả: `src/worker/AGENTS.md`. Giao thức với client:
`src/viewer/AGENTS.md`, mục "Giao thức cho client". Phần dưới đây là việc của dashboard.

**Ai được điều khiển.** Dashboard không có tài khoản: ai mở được dashboard đều bấm được, như mọi lệnh khác ở đây (dừng bot, đổi config). Vé điều
khiển không phải lớp phân quyền theo người. Nó bảo đảm ba điều: chỉ xem thì không gửi được gì, trang web lạ không điều khiển được bot qua
trình duyệt của người vận hành, và mỗi lúc chỉ một người lái.

**Vé.** `POST /api/control-ticket` với `{"cluster","bot","key"}`; `key` chỉ có khi nối lại. Trả
`{"ticket","key","watch_ticket","expires_in":60}`.

- Vé điều khiển nằm trong kho riêng, tách khỏi vé xem: vé xem gửi trong TAKE, hay vé điều khiển dùng để mở `/watch/`, đều bị từ chối và bị hủy.
- Vé ngẫu nhiên (`secrets.token_urlsafe(32)`), dùng một lần, sống 60 giây, gắn đúng một cụm, một bot và một `key`.
- `key` là khóa của lượt điều khiển, dashboard sinh cùng cách. Có `key` trong request thì phải đúng dạng 43 ký tự `[A-Za-z0-9_-]`. Worker so
  khóa để biết người nối lại có phải người đang giữ không. Không ghi vé hay khóa ra log.
- Chỉ cấp khi bot online và worker mở kênh xem, như vé xem.

**Chống trang lạ.** Ngoài các luật chung của mọi `POST` (`Host` trong danh sách, `Content-Type`, form token):

- `/api/control-ticket` bắt buộc có `Origin` và trùng `Host`. Các lệnh khác cho phép thiếu `Origin`, lệnh này thì không.
- `/watch/<bot>` vẫn cho phép thiếu `Origin` để xem. TAKE trên kết nối mở mà không có `Origin`, hoặc khác `Host`, nhận `invalid_ticket`.
- Trang xem giữ `frame-ancestors 'none'`, nên trang lạ không nhúng được để lừa bấm nút.

**Cầu WebSocket** (`watch.py`, `bridge`). Trước đây mọi dữ liệu trình duyệt gửi lên bị bỏ. Nay:

- Mỗi message nhị phân phải là đúng một bản ghi loại 16–19. Message chữ, message bị cắt nhiều khung, độ dài không khớp, loại khác, hoặc PACKET
  dài hơn 16384 byte: đóng với mã 1002.
- HELLO, PACKET, RETURN chuyển nguyên cho hub. PACKET trước khi có TAKE thành công của chính kết nối này thì bỏ, không chuyển.
- TAKE: đổi vé lấy `key`, rồi gửi hub `<KTM_BOT_CONTROL_KEY>\n<key>\n<by>`; `by` là `address()`. Vé sai thì dashboard tự trả bản ghi loại 4 với
  `event = state`, `state = bot`, `mine = false`, `code = invalid_ticket`; kênh xem vẫn mở. Không bao giờ chuyển nội dung TAKE của trình duyệt cho hub.
- Hàng đợi tới hub quá 1 MiB thì đóng kết nối: worker đang không đọc.

**Khóa với worker.** Hub nghe ở loopback và không có đăng nhập, nên tiến trình khác trên cùng máy cũng nối được. Dashboard đặt
`KTM_BOT_CONTROL_KEY` cho worker lúc bật, bằng HMAC-SHA256 (dạng hex) của chuỗi `ktm-control:<mã cụm>` với khóa `KTM_ADMIN_TOKEN`. Tính lại được
nên dashboard khởi động lại không phải khởi động lại worker. Worker cũ, hoặc worker bật tay thiếu biến này, trả `disabled`.

**Trang host.** `/watch-page/<bot>` đặt thêm `window.watchControl` bằng script có nonce:

- `request()`: đọc `/api/session` lấy form token, gọi `/api/control-ticket` kèm `key` đang nhớ, đặt `state` thành `"pending"` rồi `"ready"` hoặc
  `"error"`. Đang `"pending"` thì gọi lại không có tác dụng.
- Trường đọc được: `state`, `ticket`, `watchTicket`, `error` (câu tiếng Việt từ API). `key` nhớ trong biến của trang, không lưu vào máy: tải lại
  trang là mất chỗ, phải chờ hết hạn giữ chỗ.

**Client dòng lệnh.** `scripts/control_client.py` nói đúng giao thức trên qua dashboard, để thử khi chưa có client đồ họa:

```sh
python3 scripts/control_client.py http://127.0.0.1:9196 <cụm> <bot>
python3 scripts/control_client.py http://127.0.0.1:9196 <cụm> <bot> --run "take; near; talk; return"
```

Có `take`, `return`, `near`, `move`, `attack`, `talk`, `say`, `buy`, `raw`, `drop` (giả mất mạng); gõ `help` để xem hết. Đi theo đường thẳng, không
tránh vật cản. Thoát kiểu nào cũng trả nhân vật; bị kill thì worker tự trả sau `link_grace_ms`. Chạy lại chương trình là một lượt mới vì khóa
chỉ nằm trong bộ nhớ. `--insecure` dùng cho dashboard https có chứng chỉ tự ký.

**Hiện trên dashboard.** Đọc các dòng `bot-control=` trong log worker (`collector.py`), như các dòng `bot-session=`. Mỗi bot trong
`/api/state` và `/api/bot` có thêm hai trường, `null` khi không có:

- `control`: `{"state","by","since","linked"}`, `state` là `yielding`, `human` hoặc `returning`;
- `control_last`: `{"code","text","at"}` của lượt gần nhất đã kết thúc hoặc bị từ chối, `text` là câu trong `kControlTexts`.

Giao diện:

- Danh sách bot và trang chi tiết: nhãn "Người đang điều khiển" kèm IP và từ lúc nào; đang chờ bot nhường thì "Đang nhường"; mất kết nối thì
  "Người điều khiển mất kết nối".
- Trang chi tiết: lượt gần nhất kết thúc lúc nào, vì sao (câu trong `kControlTexts`).
- **Tạm dừng**, **Rút**, **Dừng** lúc có người điều khiển: hỏi lại "Có người đang điều khiển bot này. Dừng sẽ ngắt người đó." rồi mới gửi.
- Bot khởi động lại, hoặc có dòng `bot-session=logout`, `bot-stopped=`: xóa nhãn.

Ghi đầu ra chuẩn cho mỗi lần cấp vé, TAKE và kết thúc: bot, IP, kết quả.

## Trang tải bản client (KiemTheMobile#312)

Trang `/client` (nút **Bản client** trên trang chính) cho tester tải APK nội bộ về cài. Trang chỉ để xem và tải: đăng, ngừng dùng và ghim đều bằng lệnh trên máy chạy dashboard. Ai mở được trang này cũng mở được trang điều khiển bot.

Cấu hình khóa `client_releases`, rồi khởi động lại dashboard. Không có khóa này thì nút ẩn và trang báo "Chưa cấu hình".

| Khóa con | Ý nghĩa |
|---|---|
| `dir` | Thư mục kho, tính từ thư mục config. Lệnh đăng tự tạo |
| `package` | Tên gói bắt buộc của APK |
| `signer_sha256` | SHA-256 của chứng chỉ ký, 64 ký tự hex. APK phải ký bằng đúng chứng chỉ này |
| `build_tools` | Thư mục build-tools của Android SDK, có `aapt` và `apksigner` (cần Java) |
| `keep` | Số bản gần nhất được giữ, mặc định 20 |

Đăng một bản:

```sh
python3 scripts/dashboard/client_release.py --config /đường/dẫn/config.json publish \
  --apk Wayfarer-Android.apk --commit <SHA 40 ký tự> --server "test 175" \
  --notes-file can-thu.txt --ticket 312 313
```

Ghi chú ngắn thì dùng `--notes "..."`. Trang thấy bản mới ngay, không cần khởi động lại. Lệnh từ chối, in lý do và trả mã khác 0 khi APK sai tên gói, sai chữ ký, `versionCode` không cao hơn mọi bản từng đăng (kể cả bản đã dọn), hoặc thiếu commit, ghi chú, server.

Các lệnh khác, `<mã>` là `versionCode`:

```sh
client_release.py --config … list
client_release.py --config … withdraw <mã> --reason "Văng khi vào map"
client_release.py --config … restore <mã>
client_release.py --config … pin <mã>
client_release.py --config … unpin <mã>
```

- Bản ngừng dùng vẫn hiện trên trang kèm lý do, nhưng tải thì nhận 410. Bản mới nhất còn dùng được luôn ở trên cùng.
- Mỗi lần đăng xong, lệnh dọn các bản nằm ngoài `keep` bản gần nhất, trừ bản đã ghim. Thư mục có file lạ thì bỏ qua và báo.
- Mỗi bản là thư mục `<mã>/` gồm `client.apk` và `release.json`. `highest.json` nhớ mã cao nhất, đừng xóa.
- API: `GET /api/client-releases` trả danh sách và mã QR theo địa chỉ đang mở. `GET` hoặc `HEAD /client/apk/<mã>` tải APK, có `ETag` (SHA-256) và `Range` một khoảng để trình duyệt tải tiếp.

## Trace từng bot

Trang chi tiết bot có công tắc **Bật trace**, có hiệu lực sau vài giây và không phải vào lại game.

- **Ghi liên tục**: mọi thứ bot làm từ lúc bật: gói tin gửi và nhận, thao tác, mục tiêu, sát thương, trạng thái.
- **Lúc bot lỗi**: khoảng 500 dòng ngay trước khi bot hoặc worker lỗi. Phần này luôn có, kể cả khi công tắc đang tắt.

Có thể lọc theo loại dòng hoặc chữ, và tải cả file về. Trang đọc file trong `<database>.trace`, hoặc thư mục đặt ở `KTM_BOT_TRACE_DIR` trong `worker_env`. Bản worker cũ chưa có trace sẽ từ chối công tắc.

## Nhật ký từng bot (contract `contract/nhat-ky-bot`)

Trace dùng để soi kỹ một lúc (có gói tin, phải bật). Nhật ký thì luôn có, để anh xem lại bot đã làm gì. Định dạng dòng
nằm trong `libs/gametypes/src/contract/journal.hpp`. Cách xếp file nằm trong `src/observability/AGENTS.md`, mục "Nhật
ký".

Thư mục:

- Mặc định là `<database>.journal/<bot_id>/`, hoặc thư mục `KTM_BOT_JOURNAL_DIR` trong `worker_env` (đọc giống trace).
- Lượt chạy chỉ xem đọc `<run>/bots.sqlite.journal/`.

Đọc (`collector.py`, lớp `Source`):

- `journal(bot_id, kinds=None, q='', since=None, until=None, limit=1000)` trả
  `{"lines":[{"at":<ms>,"kind":"…","event":"…","text":"…"}],"cut":bool,"usage":{"files":n,"bytes":n,"oldest":<ms|null>,"keep_days":<n|null>,"max_mb":<n|null>}}`.
  - `lines` là các dòng mới nhất khớp bộ lọc, cũ trước mới sau, tối đa `limit` (trần 5000).
  - `kinds` là tập con của tên trong `journal_kind_name`.
  - `q` lọc chữ, không phân biệt hoa thường, trên `event` và `text`.
  - `since`, `until` là ms epoch, đã tính cả hai đầu.
  - `cut` là `true` khi còn dòng khớp cũ hơn mà chưa trả.
  - Dòng không đọc được định dạng thì trả với `kind` là `decision`, `event` là `log`, `at` lấy từ dòng trước.
  - `keep_days`, `max_mb` lấy từ dòng `config journal-limits` mới nhất trong nhật ký, tức bản worker đang áp. Chưa
    có dòng đó thì là `null`. Dashboard không viết tên khóa hành vi trong code (`tests/dashboard_test.py`).
- `journal_file(bot_id, kinds=None, q='', since=None, until=None)` trả `(tên file, bytes)` với các dòng khớp, cũ trước.
  - Tên file là `<bot_id>-journal-<YYYYMMDD-HHMM từ>-<YYYYMMDD-HHMM tới>.log`.
  - Trần dung lượng là `TRACE_DOWNLOAD`.
- Bot không thuộc store, id sai mẫu hoặc tên chứa `/`, `..` thì trả `None`. Đường dẫn file không bao giờ lấy thẳng
  từ request.
- Mọi bytes trả ra (xem và tải) đều thay các bí mật của cluster (`secrets`, giống trace) bằng `***`. Đây là bước che thứ
  hai, sau bước che của worker.

API (`server.py`):

- `GET /api/journal?cluster=|run=&id=&kinds=session,error&q=&since=&until=&limit=` trả kết quả `journal()`. Tham số sai
  thì báo lỗi "Tham số nhật ký không hợp lệ".
- `GET /api/journal-file?...` (cùng tham số, không có `limit`) tải về bằng `Content-Disposition: attachment`, dạng
  `text/plain; charset=utf-8`. Không có dòng nào thì báo "Chưa có nhật ký để tải".

Giao diện, ở trang chi tiết bot:

- Mục **Nhật ký** nằm ngay dưới tình trạng bot, trên mục Trace.
- Dòng đầu: "Giữ <keep_days> ngày, tối đa <max_mb> MB · đang dùng <dung lượng> · từ <ngày cũ nhất>", lấy từ `usage`.
- Bộ lọc:
  - nút bật tắt theo loại: Phiên, Quyết định, Ý định, Kết quả, Lỗi, Config (mặc định bật hết);
  - khoảng thời gian: 1 giờ, Hôm nay, 7 ngày, Tất cả, hoặc Từ–Tới (`datetime-local`);
  - ô tìm chữ;
  - nút **Tải về** tải đúng bộ lọc đang chọn.
- Danh sách mới nhất ở dưới, mỗi dòng `HH:MM:SS.mmm  <nhãn loại>  <sự kiện>  <nội dung>`. Dòng `error` tô đỏ, dòng
  `session` đậm.
- Đang xem cuối danh sách thì tự tải thêm dòng mới mỗi 3 s. Có `cut` thì có nút "Xem cũ hơn" (gọi lại với `until` là
  dòng cũ nhất đang có).
- Lượt chạy chỉ xem có cùng mục, chỉ đọc.

Tiêu chí xong của PR cài đặt:

- `tests/dashboard_journal_test.py` (CTest `dashboard_journal_criteria`, chạy ở mọi lần build) đạt. Test kiểm:
  - lọc theo loại, chữ, thời gian và `limit`/`cut`;
  - đọc qua nhiều file và nhiều ngày;
  - che bí mật cả khi xem lẫn khi tải;
  - từ chối id lạ hoặc đường dẫn lạ;
  - đủ route API và mục giao diện.
- Ảnh chụp mục Nhật ký trong PR cài đặt.
- PR cài đặt `feat/nhat-ky-bot` đã bỏ cờ `KTMBOT_JOURNAL_CRITERIA`.

## Hành vi từng bot

Trang chi tiết bot có mục **Cấu hình hành vi**, sinh từ schema lấy qua manager (`GET /behavior/schema`): mỗi khóa của
`config/behavior.schema.json` là một dòng, nhóm theo `x-groups`, khóa kỹ thuật nằm trong mục gập **Nâng cao**. Thêm khóa
vào schema là khóa hiện trên form, không sửa Python hay JS. Mỗi dòng cho biết giá trị đang áp dụng và nguồn: mặc định,
theo world, theo nhóm hay riêng bot này; rê chuột lên tên để đọc mô tả.

- **Sửa cho**: riêng bot này, nhóm hoặc world của bot. **Lưu** gửi merge patch `{khóa: giá trị}` tới manager, **Về mặc
  định** gửi `{khóa: null}` (bỏ giá trị đặt ở lớp đó). Worker đọc lại file mỗi giây và áp ở quyết định kế tiếp, không
  phải vào lại game.
- Dashboard kiểm trước bằng cùng luật với manager (`behavior.py`, chép từ `tests/behavior_schema_test.py`), manager kiểm
  lại cả bản hợp nhất (`x-checks`). Sai thì hiện lý do tiếng Việt cạnh đúng ô (422). Có người vừa sửa file thì báo "Có
  người vừa sửa, tải lại" (409).
- File ghi đè sai (sửa tay trên máy) thì mục tô đỏ, liệt kê nguồn, khóa và lý do.
- **Lịch sử thay đổi**: lấy từ `GET /behavior/history`, mỗi dòng có người sửa, patch, SHA trước và sau; **Khôi phục**
  ghi lại nội dung file trước lần sửa đó.
- `behavior.default.json` chỉ xem, đổi qua PR có owner duyệt. Khóa có `x-suggest: "map_types"` gợi ý các `MapType` đọc
  từ `maps_file`.
- Lượt chạy chỉ xem không có manager nên không hiện mục này.

## Hành vi từng bot (config JSON, contract `contract/config-hanh-vi`)

Contract cho bản dashboard sau khi chuyển (chi tiết và tiêu chí xong ở `config/README.md`). Mục "Hành vi từng bot" ở trên
mô tả bản đã cài theo contract này.

- Không có danh sách khóa, nhãn, khoảng hay giá trị mặc định trong Python hoặc JS. Dashboard lấy schema qua manager
  (`GET /behavior/schema`) và sinh form:
  - nhóm theo `x-groups` đúng thứ tự; khóa `x-kind: technical` nằm trong mục gập "Nâng cao";
  - `boolean` là công tắc; `integer`/`number` là ô số có `minimum`, `maximum`, `x-unit`; `string` có `enum` là ô chọn
    với nhãn `x-enum-labels`; `array` có `x-ordered` là danh sách kéo thả hoặc nút lên/xuống, không có thì là ô chọn
    nhiều; `x-suggest: "map_types"` gợi ý `MapType` đọc từ `maps_file`;
  - khóa có `x-unit` là `ms` thì cạnh ô nhập hiện luôn số dễ đọc, đổi theo khi gõ: `120000` là "2 phút", `10000` là "10 giây", `500` là "0,5 giây" (KiemTheMobile#298);
  - mỗi dòng hiện `x-label`, `description` khi rê chuột, giá trị hiệu lực và nguồn (mặc định, world, nhóm, riêng bot).
- Đọc: `GET /api/bot` trả thêm `behavior = {"schema_sha", "values": {khóa: {value, origin}}, "file": {...},
  "file_sha", "problems": [...]}` (từ `GET /behavior/effective` và `GET /behavior?scope=bot`).
- Ghi: `POST /api/bot-behavior` với `{"cluster", "bot", "patch": {khóa: giá trị hoặc null}, "base": file_sha}`.
  Dashboard kiểm trước bằng cùng luật (`validate_layer` trong `tests/behavior_schema_test.py`, chép vào
  `scripts/dashboard`), rồi chuyển nguyên patch tới `POST /behavior?scope=bot&subject=<bot>&base=<sha>&actor=dashboard`.
  "Về mặc định" là patch `{khóa: null}`. 409 thì báo "Có người vừa sửa, tải lại" và tải lại; 422 thì hiện lý do tiếng
  Việt cạnh đúng ô.
- Sửa theo world hoặc nhóm: cùng form, `scope=world|group`. `behavior.default.json` chỉ xem, có ghi chú "đổi qua PR".
- Bot có `config_problems` (worker báo file sai) thì mục Hành vi tô đỏ, liệt kê `origin`, `key`, `reason`.
- Bản đang chạy (contract `contract/noi-luc-va-ban-dang-chay`, chi tiết ở `config/README.md` mục "Bản đang chạy"):
  `GET /api/bot` trả thêm `behavior.running` (trường `running` của `GET /behavior/effective`, có thể `null`).
  `behavior.form(state)` trả thêm `running` (nguyên văn hoặc `None`) và `warning` (chuỗi, rỗng khi không có gì để báo):
  - file sai và có `running`: mỗi dòng lấy `value`, `origin` từ `running.values` thay vì để "chưa rõ"; `warning` là
    "File config đang sai, bot vẫn chạy bản áp lúc <giờ applied_ms> (sha <8 ký tự đầu>). Sửa các ô báo đỏ rồi bấm Lưu.";
    khung cảnh báo đỏ ở đầu mục Hành vi, ô vẫn sửa được;
  - file sai và `running` là `null`: giữ "chưa rõ"; trạng thái bot `config_invalid` thì thêm dòng "Bot chưa chạy được
    vì file config sai";
  - file đúng mà `running.matches` là `false` quá 5 s (JS so `checked_ms`): dòng vàng "Bot chưa nhận bản mới (đang
    chạy sha <8 ký tự>)";
  - tiêu chí xong: ca `test_invalid_file_shows_running_values` của `tests/dashboard_test.py` (chạy khi CMake bật
    `KTMBOT_RUNNING_CONFIG_CRITERIA`; PR cài đặt bỏ điều kiện) và ảnh chụp form ở ca file sai.
- Lịch sử: `GET /behavior/history`, mỗi dòng có người sửa, patch, SHA trước/sau, nút "Khôi phục" gọi
  `/behavior/rollback`.
- Lượt chạy chỉ xem: hiện giá trị, không sửa (như hiện nay).

## Bảng kỹ năng (contract KiemTheMobile#340)

Mục "Kỹ năng" trong chi tiết bot, thay cho form tự sinh của nhóm `ky_nang`.

- Dữ liệu: dòng `skills=STATE` của worker (`GET /api/bot` trả thêm `skills`), tên chiêu từ `combat_skills_file` (`SkillData.xml`). Thiếu file thì
  hiện mã. Không có danh sách chiêu trong Python hay JS.
- Mỗi chiêu một dòng: tên, cấp yêu cầu, cấp đã học / tối đa hiện tại, sát thương trung bình mỗi đòn, trạng thái, công tắc dùng, ô "Cộng tới
  cấp". Chiêu tấn công có nút lên/xuống. Chiêu bị động chỉ có ô "Cộng tới cấp".
- Thanh kỹ năng là mười ô, mỗi ô chọn "Tự xếp" hoặc một chiêu đã học.
- Sửa xong bấm Lưu, gửi một lần qua `POST /api/bot-behavior` với bốn khóa `skill_*`. Lịch sử, hoàn tác và chống ghi đè lẫn nhau như các khóa khác.
- "Để bot tự chọn" xóa cả bốn khóa của bot (`null`).
- Bot chưa vào phái hoặc chưa online lần nào thì ghi rõ chưa có dữ liệu.
- Code: `skills.py` đọc dòng log, `SkillData.xml` và giữ tên bốn khóa; `static/skills.js` vẽ bảng. Bot đã thoát thì hiện số liệu cuối, kèm giờ.
- Khóa không sửa thì gửi lại đúng giá trị riêng đang có của bot (`null` nếu không có), để không đè cài đặt của nhóm hoặc world.
- Form tự sinh của nhóm `ky_nang` chỉ còn khi sửa cho nhóm hoặc world.

## Giới hạn

- Bản worker cũ không ghi tên bot ở mọi dòng log. Khi chạy nhiều bot, trang chi tiết chỉ lọc được các dòng có tên hoặc role của bot đó; xem đủ ở "Log worker".
- Dashboard nhận ra tiến trình theo tên file chạy và đường dẫn dữ liệu, chỉ trong cùng tài khoản Linux.
- Mọi lệnh, kèm địa chỉ máy gửi, được ghi ra đầu ra chuẩn (`journalctl --user -u ktmbot-dashboard`).

## Kiểm thử

```
python3 tests/dashboard_test.py <đường dẫn ktmbot-manager> <đường dẫn ktmbot-worker>
```

CTest chạy cùng bộ test này với tên `dashboard`. Trang tải bản client có test riêng, không cần Android SDK: `python3 tests/client_release_test.py` (CTest: `client_release`). Tự lên bản client: `python3 tests/web_client_test.py` (CTest: `web_client`).

## Quái quá sức (contract KiemTheMobile#298)

- Bot để lại một con quái thì cột Trạng thái hiện nguyên câu trong `status().reason` của hoạt động: tên quái, thời gian dự kiến, mốc, còn thiếu bao nhiêu sát thương, đã nâng gì.
- Chi tiết lấy từ dòng `main-power=SHELVE` gần nhất, giữ tới khi có `RETRY` hoặc `CLEAR` của cùng nhiệm vụ. Định dạng ở `src/gameplay/quest/AGENTS.md`, mục "Quái quá sức".
- `why=defeat` là bot đã chết khi đánh con đó (KiemTheMobile#308): hiện "đã hạ bot" thay cho thời gian. `main-recovery=REST` hiện là đang nghỉ ở thành và còn bao lâu.
- `activity=train` hiện là "Đang train" (hoạt động train có contract riêng).
- `activity=none reason=too-strong` là bot không còn việc nào khác, kể cả train, và đang đứng ở thành: tô vàng, vì cần người vận hành quyết. Không báo là bot treo.
- Tiêu chí xong: PR cài đặt thêm ca đọc các dòng trên vào `tests/dashboard_test.py`.

## Đội hạ trùm chính tuyến (contract KiemTheMobile#318)

- Cột Trạng thái hiện nguyên câu trong `status().reason`: đang tìm đội cho trùm nào, đã có mấy người, cần mấy, còn gom bao lâu; đang đi cùng đội của ai; đã giúp bao lâu.
- Chi tiết lấy từ dòng `main-party=` gần nhất, định dạng ở `src/gameplay/quest/AGENTS.md`, mục "Tự tổ đội hạ trùm chính tuyến". Bỏ khi có `DISBAND`.
- `main-party=LOSE` không tô đỏ: bot tự chờ đội mạnh hơn, không cần người vận hành.
- Hai khóa `boss_party`, `boss_party_help_ms` tự hiện trên form nhờ schema.
- Tiêu chí xong: PR cài đặt thêm ca đọc các dòng trên vào `tests/dashboard_test.py`.

## Trang agent

`/agents` cho Owner xem việc đang chờ mình, từng phiên Claude Code đang làm gì, ticket, bảng tin chung và rule chung (KiemTheMobile#415). Thiếu mục `agents` trong config thì trang tắt. Việc gom dữ liệu chạy ở luồng riêng; lỗi ở đây chỉ ghi vào log của service, không ảnh hưởng trang bot.

**Dữ liệu**

- Phiên: `sessions/*.json` và `jobs/*/state.json` trong `claude_dir`, đọc lại mỗi 10 giây, chỉ lấy phiên có thư mục làm việc trong `project_dir`. Không đọc file khóa; đường dẫn máy bị bỏ khỏi chữ hiện lên trang.
- PR và ticket: lệnh `gh` đã đăng nhập trên máy, mỗi 2 phút. GitHub lỗi thì giữ số liệu cũ, kể cả sau khi khởi động lại, và ghi rõ trên trang.
- Ticket của PR: số `<tên tickets_repo>#N` hoặc link ticket trong tiêu đề, không có thì trong mô tả.
- Phiên của PR: link PR mà Claude Code ghi cho phiên. Không có thì tra lệnh `gh pr create` trong `transcripts_dir`. PR có nhánh bắt đầu bằng `generated.branch_prefix` thì lần về PR nguồn ở `generated.source_repo`. Không xác định được thì ghi "chưa rõ".
- PR thuộc `self_merge_repos` mà không đụng `contract/` hay `docs/architecture.md` thì agent tự merge, không nằm trong phần chờ Owner.
- Rule: các mục `##` của `rule_files` và ghi nhớ `type: feedback` trong `memory_dir`. Trang chỉ hiện tên, mô tả và giờ sửa.

**Quyền của Owner**

Đăng thông báo, trả lời agent và đăng ký nhận báo chỉ làm được theo một trong hai đường:

- Máy trong `owner_networks` mở thẳng dashboard bằng HTTPS, trừ chính máy chạy dashboard. Trang không có đăng nhập, nên mọi máy trong mạng đó đều được coi là Owner; bỏ khóa này thì LAN chỉ còn để xem.
- Thiết bị Tailscale, khi đủ các điều kiện: request do `tailscaled` chuyển tới qua `tailscale serve`, tài khoản Tailscale đúng `owner_login`, và không xuất phát từ chính máy chạy dashboard.

Địa chỉ khác chỉ để xem, trang hiện link `owner_url`. Vì vậy tiến trình trên máy này không giả danh Owner qua trang được. Tiến trình cùng tài khoản Linux vẫn sửa được thẳng file dữ liệu, dashboard không ngăn được điều đó.

Approve do trình duyệt gọi thẳng `api.github.com` với `commit_id` của bản đang hiện. Token nằm trong bộ nhớ của trình duyệt theo địa chỉ trang, không gửi về dashboard. Mã JavaScript do dashboard phục vụ vẫn đọc được token, nên chỉ dùng fine-grained token có quyền Pull requests.

**Hook và lệnh cho agent**

Thêm vào `.claude/settings.local.json` của dự án, cho hai sự kiện `SessionStart` và `UserPromptSubmit`:

```json
{"hooks": {"UserPromptSubmit": [{"hooks": [{"type": "command", "timeout": 5,
  "command": "python3 -I /đường/dẫn/scripts/dashboard/board.py --config /đường/dẫn/config.json hook || true"}]}]}}
```

Mỗi thông báo được đưa vào một phiên đúng một lần, ở đầu lượt kế tiếp. Hook lỗi thì phiên vẫn chạy bình thường; phải giữ `|| true`, vì thiếu file script thì Python thoát mã 2 và Claude Code sẽ chặn lượt của phiên. Agent dùng `board.py --config … post "nội dung" --hours 4`, `end <số>`, `read`, `rules --list` và `rules "việc đang làm" <mã rule>...`. Tin luôn mang tên phiên đang chạy lệnh.

**Báo cáo của agent và bảng tổng hợp (KiemTheMobile#423)**

Xong việc hoặc mở PR, agent nộp báo cáo; nộp lại cho cùng PR thì thay bản cũ:

```bash
python3 -I board.py --config <config.json> report --pr ktmbot#262 --ticket 389 \
  --done "Contract cho bot đi Du Long Các" --checked "Test contract đạt" \
  --need review --ask "Duyệt luật: chỉ dùng Chiến Thư sẵn có" \
  --blocks "ktmbot#266: phần triển khai" --after ktmbot#260 --ci-note "vì sao CI đỏ"
```

- `--need`: `review` (duyệt), `answer` (trả lời), `wait` (khoan merge), `none` (không cần). PR đổi contract của `self_merge_repos` luôn cần Owner duyệt, dù báo cáo ghi `none`.
- `--blocks` lặp lại được; không chặn việc gì thì ghi `--blocks-none`. Tham chiếu viết `repo#số`, `#số` là ticket repo tổng. Việc không có PR thì bỏ `--pr`.
- Lệnh hỏi GitHub qua `gh`: thiếu mục, PR không có thật hoặc đã đóng thì từ chối kèm lý do.
- `review.py` ghép báo cáo với GitHub. PR còn mở hay không, CI, và thứ tự xếp chồng (nhánh gốc) lấy từ GitHub; báo cáo khác thì trang ghi cảnh báo. Merge một PR thì việc nó chặn tự được gỡ.
- Hook `UserPromptSubmit` nhắc phiên có PR chưa báo cáo hoặc báo cáo cũ. Hook `Stop` (cùng lệnh, giữ `|| true`) cho phiên làm thêm một lượt để nộp, mỗi PR một lần trong 6 giờ. PR nháp không bị nhắc.

**Agent biết PR đã được approve**

Owner approve trên trang hay trên GitHub đều được: lượt lấy GitHub kế tiếp (2 phút) thấy approve đúng commit mới nhất thì xếp một tin tự động cho phiên mở PR. Phiên đang nghỉ được gọi dậy một lần cho mọi PR: khi `approve_quiet_seconds` giây (mặc định 300) không có approve mới, chậm nhất là `approve_max_seconds` giây (mặc định 900) từ PR đầu, vì mỗi lần gọi dậy agent phải đọc lại cả cuộc chat (KiemTheMobile#512). Owner nhắn phiên trong lúc đó thì tin approve đi kèm luôn. Phiên đang bận nhận ở lượt kế tiếp, phiên đang hỏi Owner thì chờ Owner trả lời xong. Trang ghi "Anh đã approve" kèm việc agent đã được báo chưa. Đẩy commit mới sau approve thì PR quay lại bảng với chữ "Duyệt lại".

**Trả lời agent**

Đặt `claude` trỏ tới lệnh Claude Code thì Owner trả lời được câu hỏi và nhắn riêng cho từng phiên chạy nền (KiemTheMobile#418). Điều kiện về thiết bị giống phần đăng thông báo. Câu trả lời có hiệu lực như Owner gõ vào phiên.

- Phiên đã dừng: dashboard chạy `claude --bg --resume <mã phiên>` kèm câu trả lời; phiên giữ lịch sử, model và quyền đã lưu.
- Phiên vừa hỏi xong mà tiến trình còn mở, không có việc nền: dashboard chạy `claude stop`, chờ tắt hẳn rồi mở lại như trên.
- Phiên đang chạy hoặc còn việc nền: câu trả lời nằm trong hàng đợi, hook `UserPromptSubmit` đưa vào lượt kế tiếp. Phiên dừng trước thì dashboard mở lại để giao.
- Mỗi câu chỉ giao một lần. Lỗi thì trang ghi lý do và có nút **Gửi lại**; dashboard không tự gửi lại khi chưa chắc phiên đã nhận chưa.
- Câu hỏi đã đổi so với lúc Owner nhìn thấy thì dashboard không nhận câu trả lời. Chỉ Owner thấy nội dung đã gửi.

Các điều phải giữ khi sửa cách mở lại phiên nằm ở đầu `wake.py`.

**Báo về điện thoại**

Cần một khóa P-256 riêng, chỉ dùng cho Web Push; đổi khóa thì mọi thiết bị phải bật lại:

```
openssl ecparam -name prime256v1 -genkey -noout -out push-key.pem && chmod 600 push-key.pem
```

Đặt đường dẫn vào `push_key`. Tín hiệu gửi qua dịch vụ push của trình duyệt không có nội dung; điện thoại nhận xong tự hỏi dashboard qua Tailscale. Thiếu khóa thì chỉ phần này tắt.
