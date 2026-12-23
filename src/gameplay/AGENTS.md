# Module `src/gameplay`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Bộ não của một bot. Dựng các module con, nối chúng qua `contract/ports.hpp`, và quyết định mỗi nhịp: sống sót luôn trước, sau đó hoạt động đứng đầu danh sách đang bật và sẵn sàng; chỉ đổi hoạt động khi hoạt động cũ không bận.

## Contract cung cấp

`make_brain(config, data)` trả `contracts::Brain`; `contract/ports.hpp` là giao diện chung giữa các con.

Cài đặt ở `brain.cpp` (target `ktmbot_gameplay`): dựng Mover, Buyer, Hunter, Builder, Survival, Looter rồi `main_quest`, nối bằng `ports.hpp`. Mỗi nhịp: Survival trước (trừ khi con khác đang chờ server), rồi Looter, rồi hoạt động được `activities::choose_activity` chọn lại mỗi giây (log `activity=<id|none>`). `observe`/`interrupted` chuyển cho mọi con. `scene_pulse_allowed()` sai khi Mover hoặc Survival đang bận.

Khóa chính sách thêm của bộ não: `resources_dir` (thư mục `KTM_BOT_MAIN_QUEST_DIR` của đường cũ: đọc `policy.txt` thành các khóa giới hạn, đọc các file `<khóa>.txt` thành nội dung khóa cùng tên và kiểm `.sha256` như `QuestResources::load`) và `tasks_xml` (đường dẫn `SystemTasks.xml`, nạp thành khóa `SystemTasks.xml`). Khóa đã có trong `policy` thì giữ nguyên. Lỗi nạp thì `make_brain` trả bộ não luôn `failed` với lý do rõ. `config.effective` dựng `Behavior` và danh sách hoạt động; không bật hoạt động nào thì chạy `main_quest`.

Chưa làm được do contract (xem PR bước 4): GameData thiếu thưởng, `max_level`, giới tính, phái, nhiệm vụ trước, vị trí mục tiêu và vật phẩm mục tiêu của TaskType 3/4/5; Brain không có móc vào vùng (region entry) nên cổng được xác nhận qua lần đăng nhập mới.

## Contract dùng

`src/contract/` (game_io, game_data, behavior, activity) và contract của các con trực tiếp.

## Code chuyển về đây

- phần quyết định trong src/worker/async_bot.hpp (chọn hoạt động mỗi giây)
- các file con liệt kê trong AGENTS.md của từng con

## Build và test riêng

- Target `ktmbot_gameplay` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay` chạy test trong `tests/` của module.

## Điều cấm

Không gửi gói trực tiếp; chỉ con gửi qua `GameIo::send`. Không include phần cài đặt của con.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
