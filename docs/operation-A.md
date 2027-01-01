# Kiếm Thế Bot — Runbook nền tảng A1/A2/A3

> **Tài liệu vận hành bổ sung**, không sửa, thay thế hoặc diễn giải lại các quyết định đã khóa trong `docs/architecture.md`. Mọi thay đổi kiến trúc phải được Owner duyệt trước.

## 1. Mục tiêu

- `ktmbot-manager`: quản trị cấu hình, định danh bot, desired state và lease, chạy độc lập (SQLite WAL + API HTTP loopback có bearer token).
- `ktmbot-worker`: một tiến trình một vòng xử lý I/O, nhiều phiên KPlayer; SDK HTTP async dùng `curl_multi`, TCP nonblocking + `poll`, dựa trên **ktmcore/master**; mỗi role có trạng thái, heartbeat và retry riêng.
- `GameServer`: nguồn sự thật duy nhất của cấp/đồ/tài sản/nhiệm vụ. BotStore không sửa GameDB để chơi. Bot mới bắt đầu cấp 1; quay lại đúng role sau khi worker/server restart.

## 2. Build Linux

```bash
git submodule update --init --recursive    # nếu repo có submodule
# Hoặc checkout ktmcore latest ở thư mục độc lập
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DKTMCORE_SOURCE_DIR=/abs/path/ktmcore
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

Yêu cầu C++20, CMake, Ninja, libcurl, OpenSSL, zlib, SQLite3, Python3 cho test API. Không cần Godot/Unity/GPU. Build kiểm thử A chạy trên ChatGPT workspace và GitHub Actions; ghi rõ SHA của `ktmcore` đã lấy.

## 3. Cấu hình QA chạy được trên workspace ChatGPT

Chỉ dùng **QA world cô lập** và tài khoản thử nghiệm. Gói Portable Linux QA cần nhiều RAM cho 195 map; ở workspace giới hạn 4 GiB có thể dùng bản artifact tạm lọc **map 6** bằng script có backup, không sửa config production:

```bash
python3 scripts/qa_map6.py /path/to/extracted/kiemthe-qa
# chạy với user thường, không chạy postgres bằng root
DOTNET_GCHeapHardLimit=0x58000000 DOTNET_gcServer=0 MALLOC_ARENA_MAX=2 \
  python3 kt-qa serve --data-dir /path/to/qa-state
```

Đóng QA phải dừng toàn bộ tiến trình của lượt và phục hồi `MapConfig.xml` từ backup (số map phải là **195**). Khi test full-map/di chuyển liên map phải dùng host đủ RAM hoặc GitHub Actions; không lấy QA map6 để chứng minh full gameplay.

## 4. Chạy Manager & Worker

Không commit, in ra console hoặc ghi vào log password/token. Cung cấp bí mật bằng môi trường bảo vệ ở runtime:

```bash
export KTM_ADMIN_TOKEN="<token-an-toan-dai-it-nhat-16-ky-tu>"
./build/ktmbot-manager /private/path/bots.sqlite 38779

# Terminal khác, dùng cùng BotStore, QA password chỉ cho tài khoản thử nghiệm:
export KTM_BOT_PASSWORD="<qa-password>"
KTM_BOT_MAX_AUTH=4 KTM_BOT_MAX_SESSIONS=32 KTM_BOT_RUN_SECONDS=0 \
  ./build/ktmbot-worker /private/path/bots.sqlite qa
```

Manager chỉ nghe `127.0.0.1`, mọi endpoint (kể cả health) cần `Authorization: Bearer $KTM_ADMIN_TOKEN`. SQLite file cần quyền đọc ghi của worker; đặt trong thư mục private. Nếu triển khai nhiều máy, SQLite filesystem chia sẻ có thể không bảo đảm WAL/locking; dùng cơ chế storage/lease phân tán phù hợp và nghiệm thu riêng trước khi gọi là HA production.

## 5. API quản trị

```bash
# Tạo bot, không cấp sẵn EXP/cấp/đồ; account tạo bằng GameServer khi start.
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" -X POST \
 'http://127.0.0.1:38779/bot?id=bot001&account=ktmqa001&world=qa&group=helpers&profile=eco'
# Desired state
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" -X POST 'http://127.0.0.1:38779/start?id=bot001'
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" 'http://127.0.0.1:38779/bots'
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" 'http://127.0.0.1:38779/effective?id=bot001'
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" -X POST 'http://127.0.0.1:38779/pause?id=bot001'
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" -X POST 'http://127.0.0.1:38779/resume?id=bot001'
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" -X POST 'http://127.0.0.1:38779/drain?id=bot001'
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" -X POST 'http://127.0.0.1:38779/stop?id=bot001'
# Policy: validated & auditable revision, precedence world → profile → group → bot
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" -X POST \
 'http://127.0.0.1:38779/config?scope=world&subject=qa&key=max_online&value=50'
curl -H "Authorization: Bearer $KTM_ADMIN_TOKEN" -X POST \
 'http://127.0.0.1:38779/config?scope=world&subject=qa&key=hard_deny&value=pvp%2Ctrading'
```

API dùng URL-encoded query trên loopback, **không nhận secret trong query**. Lệnh rollback `POST /rollback?revision=<n>`; `/health`, `/metrics`, `/bot?id=...` dùng cùng xác thực. `desired=draining`: worker cho bot làm xong thao tác đang chờ kết quả, không mở thao tác mới, rồi đóng session và trả lease (`src/worker/AGENTS.md`, mục "Dừng khi xong việc").

## 6. Kết quả và đảm bảo tính đúng đắn

- Worker dùng lease `bot_id + owner + epoch + expires`, renew định kỳ; sau khi ngắt/crash và lease hết hạn, worker khác nhận epoch lớn hơn. Worker cũ thức lại phải tự fence và đóng socket khi không còn quyền. Còn quyền nghĩa là `worker` và `epoch` trong Store vẫn là của nó và lease chưa bị trả: khi đó worker gia hạn rồi giữ phiên, không đăng xuất, dù đã quá hạn (KiemTheMobile#261). Mỗi bước điều phối kiểm tra lease trước khi xử lý; **không** dùng lease để bỏ qua quy tắc session của GameServer.
- Socket TCP `O_NONBLOCK`; SDK HTTP dùng curl-multi đồng thời; auth jobs có `KTM_BOT_MAX_AUTH` limit. Timer heartbeat khác bot tiếp tục được xử lý khi một yêu cầu SDK chậm.
- Mọi packet được giao cho bounded `Dispatcher`, không bị bỏ lặng khi khác command đang chờ. Những command chưa có schema chỉ được ghi nhận `unknown`; không suy diễn thành gameplay state. State đầu vào từ role snapshot 104, các update đã hiểu từ `ktmcore::session::World` (EXP/vitals/di chuyển/quest/inventory/team/map). Map transfer đã biết sẽ yêu cầu resync với server; bài chuyển map đầy đủ cần QA map khác map6.
- Lost ACK của action có side effect: `RequestTracker` đưa trạng thái `indeterminate`; BotStore journal cho phép lưu `pending → indeterminate → confirmed/rejected`. **Không gửi lại tự động** trước khi server xác nhận. Khi triển khai gameplay B phải nối thực tế từng thao tác vào ledger, không tuyên bố có exactly-once chỉ nhờ unit test.
- Log gồm Role ID, trạng thái, số packet, heartbeat, dòng vòng đời phiên `bot-session=` nhưng không có password, token SDK.
- Phần đã xây là **hạ tầng A**; chưa có bot tự nhiệm vụ/farm/build đồ/party. Những tính năng thuộc B/C/D cần evidence riêng, và benchmark bot idle không chứng minh capacity khi gameplay active.

## 7. Kiểm thử lỗi

- `ctest`: store identity/lease/config/intent; HTTP token validation + config override; dispatcher/correlation; network nonblocking; typed world projection; heartbeat.
- E2E QA: tối thiểu 5 bot cùng process; thử SDK login song song; role 1..N khác nhau, heartbeat ACK, server state; thử forced socket drop rồi resume cùng role.
- Multiworker: cùng BotStore, chỉ một owner mỗi bot; kill worker đang giữ lease, worker khác tiếp quản; SIGSTOP owner quá hạn lease cho worker khác tiếp quản, sau đó SIGCONT để xác nhận tự fence; lặp lại khi không có worker khác để xác nhận bot vẫn ở trong game với `epoch` cũ. Lưu epoch và role ID trước/sau.
- Đo RAM/CPU BotWorker và GameServer riêng, không suy ra hàng trăm bot từ vài bot idle.

## Log và trace của worker

Mỗi dòng log của worker kết thúc bằng ` at=<giờ>` và ` bot=<tên bot>` khi dòng đó thuộc về một bot.

Mỗi bot luôn giữ các dòng trace mới nhất trong bộ nhớ và chỉ ghi ra `<bot>.fault.log` khi bot hoặc worker lỗi. Muốn ghi liên tục ra `<bot>.trace.log` thì bật công tắc, có hiệu lực sau khoảng 2 giây và không phải đăng nhập lại:

```
POST /config?scope=bot&subject=<bot>&key=trace&value=enabled
POST /config?scope=bot&subject=<bot>&key=trace&value=disabled
```

| Loại dòng | Nội dung |
|---|---|
| `phase` | Bước đăng nhập, vào game, kết nối lại |
| `send`, `recv` | Số hiệu và kích thước gói tin, không có nội dung |
| `intent` | Thao tác bắt đầu, kết thúc, thời gian còn lại và kết quả |
| `state` | Map, vị trí, máu, nội lực, cấp khi thay đổi |
| `dialog` | ID hộp thoại NPC server mở và ID bot gửi lại khi chọn |
| `hunt`, `cast`, `hit` | Mục tiêu được chọn, phản hồi đòn đánh, sát thương liên quan |
| `log` | Các dòng log của bot |

| Biến môi trường | Mặc định | Ý nghĩa |
|---|---|---|
| `KTM_BOT_TRACE_DIR` | `<botstore>.trace` | Thư mục trace, quyền `0700` |
| `KTM_BOT_TRACE_LINES` | `500` | Số dòng giữ trong bộ nhớ cho mỗi bot; `0` là tắt |
| `KTM_BOT_TRACE_MAX_MB` | `16` | Dung lượng tối đa trên đĩa cho mỗi bot |
| `KTM_BOT_JOURNAL_DIR` | `<botstore>.journal` | Thư mục nhật ký từng bot (luôn ghi), quyền `0700`. Giữ bao lâu và bao nhiêu do khóa `journal_keep_days`, `journal_max_mb` của config hành vi |
| `KTM_BOT_LATENCY_FILE` | không đặt | File JSONL đo độ trễ thao tác cho benchmark; không đặt là tắt. Mỗi worker một file. Cách đọc ở `src/worker/AGENTS.md`, "Đo độ trễ" |
| `KTM_BOT_LATENCY_MAX_MB` | `256` | Dung lượng tối đa của file đo và file cũ `.1` cộng lại; đầy thì bỏ phần cũ nhất |

Tiến trình bị `SIGKILL` hoặc crash thì phần đang ở trong bộ nhớ bị mất.
