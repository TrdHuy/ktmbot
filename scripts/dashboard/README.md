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

Trang chi tiết bot có mục **Hành vi**. Mỗi dòng cho biết giá trị đang áp dụng và nguồn của nó: mặc định, theo world hoặc nhóm, hay riêng bot này. Bấm **Lưu** để đặt riêng cho bot, **Về mặc định** để bỏ giá trị riêng. Worker đọc lại cấu hình mỗi giây, nên bot áp dụng ngay ở quyết định kế tiếp mà không phải vào lại game.

| Mục | Khóa | Mặc định |
|---|---|---|
| Tự mua thức ăn ở Tửu Lầu (Đại Lão Bạch) | `food_buy` | bật |
| Mua khi còn ít hơn (phần) | `food_min` | 2 |
| Số phần mỗi lần mua | `food_batch` | 5 |
| Trả bằng | `food_money` | `bound` (chỉ bạc khóa); `bound_then_silver` thì hết bạc khóa mới dùng bạc thường |
| Tự ăn khi hết buff thức ăn | `food_eat` | bật |
| Tự uống bình máu | `potion` | bật |
| Uống khi HP dưới (%) | `potion_hp` | để trống: theo cấu hình đã duyệt |
| Tự hồi sinh về thành | `revive` | bật |
| Số lần hồi sinh tối đa mỗi giờ | `revive_per_hour` | 6 |

Bot chỉ đi mua khi đang có nhiệm vụ săn quái và knowledge có `food-shop.txt`. Nếu không mua được, bot vẫn săn tiếp và ghi lý do vào log (`main-supply=SKIP`). Dashboard và manager đều kiểm tra giá trị, báo lỗi bằng tiếng Việt. Mọi thay đổi được ghi vào lịch sử ở cuối mục, kèm người sửa (`dashboard` hoặc `operator`). Lượt chạy chỉ xem thì không sửa được.

## Giới hạn

- Bản worker cũ không ghi tên bot ở mọi dòng log. Khi chạy nhiều bot, trang chi tiết chỉ lọc được các dòng có tên hoặc role của bot đó; xem đủ ở "Log worker".
- Dashboard nhận ra tiến trình theo tên file chạy và đường dẫn dữ liệu, chỉ trong cùng tài khoản Linux.
- Mọi lệnh, kèm địa chỉ máy gửi, được ghi ra đầu ra chuẩn (`journalctl --user -u ktmbot-dashboard`).

## Kiểm thử

```
python3 tests/dashboard_test.py <đường dẫn ktmbot-manager> <đường dẫn ktmbot-worker>
```

CTest chạy cùng bộ test này với tên `dashboard`.
