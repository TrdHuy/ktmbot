# Module `src` (gốc)

Trạng thái: đang chuyển (refactor/module). Cổng `architecture_gate` ép quy tắc trên mọi module, không phụ thuộc trạng thái này.

## Làm gì

Gốc dựng các module con trực tiếp và nối chúng với nhau. Các chương trình ở `app/`
(`ktmbot-worker`, `ktmbot-manager`) chỉ gọi hai hàm trong `contract/app.hpp`.

## Cây module

```text
src/
  contract/        app.hpp: run_worker, run_manager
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

- `run_worker` (file lắp ráp `worker_app.cpp`): mở `persistence::open_store`, nạp `GameData` bằng `load_game_data` của
  `libs/gametypes` (`KTM_BOT_GAME_CONFIG`; lỗi nạp thì thoát với lý do), dựng `observability::make_trace_book`
  (`KTM_BOT_TRACE_DIR`, mặc định `<db>.trace`; `KTM_BOT_TRACE_MAX_MB`) và `session::make_connection_pool`
  (`KTM_BOT_MAX_AUTH`), mở thư mục config hành vi `open_behavior_files` (`KTM_BOT_BEHAVIOR_DIR`, mặc định
  `<db>.behavior`; schema hoặc default sai thì `worker-summary=FAIL reason=behavior-config ...`), rồi gọi
  `worker::run(WorkerPorts{..., behavior}, world)`. Có GameData thì `BrainFactory` gọi `gameplay::make_brain` (policy
  rỗng: mọi khóa hành vi tới qua `set_behavior_config`); không có thì bot chỉ giữ kết nối (bộ não rỗng, như đường cũ
  không có làn gameplay). Bật lối chơi cần `KTM_BOT_OBSERVE_GAMEPLAY=1`, host loopback, world `qa`; hoạt động nào
  chạy do config hành vi của bot (`activity_main_quest`, `activity_order`). Cờ QA của đường cũ (`KTM_BOT_QA_MOVE_DIR`, `KTM_BOT_QA_DROP_*`, `KTM_BOT_PARTY_DIR`,
  `KTM_BOT_TEST_DISCONNECT_AFTER_SECONDS`, `KTM_BOT_TRACE_LINES`) bị từ chối với lý do rõ.
- Log: mỗi dòng stdout/stderr kết thúc bằng ` at=<giờ>` và ` bot=<id>` khi đang gọi bộ não của bot đó
  (adapter bọc `Brain`), dòng đó cũng vào trace của bot; dashboard đọc hậu tố này.
- `run_manager`: mở `persistence` rồi gọi `manager::serve`.
- Kênh xem: `run_worker` dựng `viewer::make_feed_hub` (trừ khi `KTM_BOT_VIEWER=0`; lỗi mở hub thì in `viewer=OFF reason=...` và chạy tiếp), in `viewer-port=<n>`, rồi đưa adapter `FrameTap` → `FeedHub` vào worker.

## Contract cung cấp

`contract/app.hpp`: `run_worker`, `run_manager`.

Kiểu dùng chung đã dời sang thư viện (architecture §8, quy tắc 5 và 9):

- `libs/gametypes` (thư viện duy nhất, độc lập hoàn toàn): phiên, ý định, budget (`worker.hpp` cũ đổi tên `budget.hpp`), hành vi, hoạt động, `GameIo`/`Capability`/`Brain`, `GameData` và bộ đọc `load_game_data` (data-driven), `GameConnection`, `ConnectionPool`, `Store`, trace, năng lực gameplay `ports.hpp`.

File chuyển tiếp ở `contract/` và `src/contracts/` đã xóa; mọi module include thẳng `libs/<tên>/src/contract/`.

## Code chuyển về đây hoặc đi nơi khác

- `src/contracts/*` và kiểu dùng chung trong `src/contract/` đã chuyển sang `libs/` và đã xóa file cũ.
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
