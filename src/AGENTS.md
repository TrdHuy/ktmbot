# Module `src` (gốc)

Trạng thái: đang chuyển (refactor/module). Cổng `architecture_gate` ép quy tắc trên mọi module, không phụ thuộc trạng thái này.

## Làm gì

Gốc dựng các module con trực tiếp và nối chúng với nhau. Các chương trình ở `app/`
(`ktmbot-worker`, `ktmbot-manager`) chỉ gọi hai hàm trong `contract/app.hpp`.

## Cây module

```text
src/
  contract/        app.hpp: run_worker, run_manager. Các file còn lại chỉ chuyển tiếp tới libs/
  session/         một kết nối game của một bot (bọc ktmcore)
  persistence/     kho SQLite: bot, lease, cấu hình, nhật ký ý định
  observability/   trace theo từng bot
  manager/         admin HTTP API cho dashboard
  worker/          tiến trình worker: lease, kết nối, gọi bộ não mỗi nhịp
  viewer/          kênh xem live cho client Godot chế độ khán giả (#228)
  gameplay/        bộ não: sống sót trước, rồi hoạt động theo thứ tự ưu tiên
    contract/      ports.hpp: Mover, Hunter, Buyer, Survival, Looter, Builder, Activity
    movement/      đi, tìm đường, qua cổng
    survival/      hồi sinh, ăn, uống bình, mua lại thức ăn
    combat/        đánh quái
    loot/          nhặt đồ
    economy/       mua bán ở NPC, ví, túi, báo giá chế tạo
    build/         điểm tiềm năng, phái, nhánh, kỹ năng
    social/        tổ đội
    quest/         một routine chính tuyến theo dữ liệu
    activities/    danh sách hoạt động và luật chọn theo ưu tiên
```

Gốc nối như sau:

- `run_worker`: mở `persistence`, nạp `libs/gamedata`, dựng `observability`. Sau đó đưa
  pool kết nối `session::make_connection_pool` và `gameplay::make_brain` vào `worker::run` qua `WorkerPorts`.
- `run_manager`: mở `persistence` rồi gọi `manager::serve`.
- Kênh xem (file lắp ráp `worker_app.cpp`): `run_worker` dựng `viewer::make_feed_hub` (trừ khi `KTM_BOT_VIEWER=0`; lỗi mở hub thì in `viewer=OFF reason=...` và chạy tiếp), in `viewer-port=<n>`, rồi đưa adapter `FrameTap` → `FeedHub` vào worker. Chỉ file này thấy cả `worker/contract` và `viewer/contract`.
- Tạm thời tới khi `worker::run` xong: `run_worker` nạp `gamedata::load_game_data` từ thư mục config server (`KTM_BOT_GAME_CONFIG`; lỗi nạp thì thoát với lý do) rồi gọi `worker::run_daemon(args, frames, data)`; chương trình `app/ktmbot-worker.cpp` chỉ gọi `run_worker`.

## Contract cung cấp

`contract/app.hpp`: `run_worker`, `run_manager`.

Kiểu dùng chung đã dời sang thư viện (architecture §8, quy tắc 5 và 9):

- `libs/gametypes`: phiên, ý định, budget (`worker.hpp` cũ đổi tên `budget.hpp`), hành vi, hoạt động, `GameIo`/`Capability`/`Brain`, `GameData`.
- `libs/services`: `GameConnection`, `ConnectionPool`, `Store`, trace.
- `libs/gamedata`: `load_game_data`, đọc config server thành `GameData` (data-driven). Cả contract lẫn phần cài đặt nằm ở thư viện này.

Các file cùng tên trong `contract/` và `src/contracts/` chỉ còn chuyển tiếp tạm. Mỗi module đổi include sang đường `libs/.../src/contract/` rồi xóa dòng tương ứng trong `tests/architecture_baseline.txt`. Hết người include thì xóa file chuyển tiếp.

## Code chuyển về đây hoặc đi nơi khác

- `src/contracts/*` và kiểu dùng chung trong `src/contract/` đã chuyển sang `libs/`. File cũ chỉ còn chuyển tiếp; xóa khi hết người include.
- `src/main.cpp`, `src/pool.cpp`: chương trình POC đăng nhập, đã dời sang `app/poc/` (giữ target `ktmbot-login-poc`, `ktmbot-pool-poc`).
- `src/gameplay/{npc,inventory,crafting,progression,skills,pvp}`: gộp vào module con ghi trong `AGENTS.md` của con.
- `src/protocol`, `src/state`: đã dời vào `session/`. `src/social`: chuyển vào `gameplay/social`.

## Build và test riêng

- Mỗi module có target `ktmbot_<đường_dẫn>_contract` và test `module_<đường_dẫn>`.
- `architecture_gate` kiểm toàn bộ quy tắc §8 trên `src/` và `libs/` (docs/architecture.md §8.1). Vi phạm cũ nằm trong `tests/architecture_baseline.txt`: sửa xong vi phạm nào thì xóa đúng dòng đó, không thêm dòng mới.
- Test liên module và test với server thật vẫn nằm ở `tests/` gốc.

## Điều cấm

- Không đặt luật chơi ở gốc.
- Không gọi phần cài đặt của module con.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
