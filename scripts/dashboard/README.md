# Dashboard quản lý bot

Trang web để xem và điều khiển các bot đang chạy: manager, worker, trạng thái từng bot, log và các lượt chạy thử. Chỉ cần Python 3.10 trở lên trên Linux, không cài thêm thư viện.

Dashboard đọc file SQLite (chỉ đọc), log và `/proc`. Mọi lệnh cho bot đi qua API của `ktmbot-manager`. Tắt hay khởi động lại dashboard không ảnh hưởng tới bot.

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

## Cấu hình

| Khóa | Ý nghĩa |
|---|---|
| `listen` | Các địa chỉ `host:cổng` để mở trang |
| `extra_hosts` | Tên miền khác dùng để vào trang, nếu có |
| `idle_seconds` | Cảnh báo khi bot đang chơi mà không có hành động mới lâu hơn số giây này |
| `run_folders` | Thư mục chứa các lượt chạy thử, chỉ xem |
| `tasks_file`, `maps_file` | File `SystemTasks.xml` và `MapConfig.xml` để hiện tên nhiệm vụ, tên map (không bắt buộc) |
| `web_client_dir` | Thư mục bản web của ktmcli (`scripts/export_web.py`). Có thì dashboard phục vụ ở `/game/` và bật nút **Xem trong game** (không bắt buộc) |
| `content_origin` | URL dịch vụ content (không có CORS). Có thì dashboard chuyển `GET /content/<đường dẫn>` tới đó và trang xem đặt `window.ktmOrigin` |
| `web_globals` | Biến `window` thêm cho trang xem, nếu bản web cần (không bắt buộc) |
| `web_isolation` | `true` thì thêm COOP/COEP cho `/game/`. Bản export đơn luồng không cần, mặc định tắt |
| `clusters` | Mỗi cụm gồm một manager, một worker và một file dữ liệu |
| `worker_env` | Biến môi trường cho worker. Không đặt mật khẩu ở đây |

## Điều khiển

- **Tạm dừng, Rút, Dừng**: dashboard chờ bot làm xong bước hiện tại rồi mới gửi lệnh. Ngắt giữa chừng sẽ để lại thao tác chưa rõ kết quả, và bot đó không làm thêm được gì nữa.
- **Dừng ngay**: hiện ra trong lúc chờ, dùng khi bot bị kẹt. Có rủi ro nêu trên.
- **Tắt cụm**: cho từng bot dừng như trên, rồi tắt worker và manager. Lần bật sau, các bot đó tự chạy tiếp. Dashboard không bao giờ tắt cưỡng bức tiến trình.
- **Bật cụm**: không bật worker nếu có bot đang đặt "Chạy" mà còn thao tác chưa rõ kết quả, vì worker sẽ tắt ngay và kéo theo các bot khác. Hãy dừng bot được nêu tên rồi bật lại.

## Xem trong game (#228)

Chi tiết bot online có nút **Xem trong game**, mở tab mới `/watch-page/<bot>?cluster=<cụm>`. Trang này lấy vé xem mới (ngẫu nhiên, sống 60 giây, dùng một lần, gắn đúng một bot, chỉ cấp khi bot online), đặt `window.watchRoute` và `window.watchTicket` rồi nạp bản web ở `/game/`. Trình duyệt nối `GET /watch/<bot>` với subprotocol `["ktm-watch", <vé>]`; vé sai, hết hạn hoặc sai bot thì nhận 403.

Dashboard tìm hub của worker qua dòng `viewer-port=<cổng>` trong log worker, nối vào `127.0.0.1:<cổng>` (worker và dashboard phải chạy cùng máy), gửi `WATCH <bot>` rồi chuyển mỗi bản ghi `[u8 loại][u32 LE độ dài][nội dung]` thành một message WebSocket binary. Dữ liệu trình duyệt gửi lên bị bỏ, chỉ xử lý ping và close. Trình duyệt chậm (hàng đợi quá 2 MiB) thì bị đóng; hub đóng thì WebSocket đóng theo. Mã nguồn: `watch.py`.

## Trace từng bot

Trang chi tiết bot có công tắc **Bật trace**, có hiệu lực sau vài giây và không phải vào lại game.

- **Ghi liên tục**: mọi thứ bot làm từ lúc bật: gói tin gửi và nhận, thao tác, mục tiêu, sát thương, trạng thái.
- **Lúc bot lỗi**: khoảng 500 dòng ngay trước khi bot hoặc worker lỗi. Phần này luôn có, kể cả khi công tắc đang tắt.

Có thể lọc theo loại dòng hoặc chữ, và tải cả file về. Trang đọc file trong `<database>.trace`, hoặc thư mục đặt ở `KTM_BOT_TRACE_DIR` trong `worker_env`. Bản worker cũ chưa có trace sẽ từ chối công tắc.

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

## Giới hạn

- Bản worker cũ không ghi tên bot ở mọi dòng log. Khi chạy nhiều bot, trang chi tiết chỉ lọc được các dòng có tên hoặc role của bot đó; xem đủ ở "Log worker".
- Dashboard nhận ra tiến trình theo tên file chạy và đường dẫn dữ liệu, chỉ trong cùng tài khoản Linux.
- Mọi lệnh, kèm địa chỉ máy gửi, được ghi ra đầu ra chuẩn (`journalctl --user -u ktmbot-dashboard`).

## Kiểm thử

```
python3 tests/dashboard_test.py <đường dẫn ktmbot-manager> <đường dẫn ktmbot-worker>
```

CTest chạy cùng bộ test này với tên `dashboard`.
