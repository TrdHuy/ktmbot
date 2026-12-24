# Module `src/gameplay`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Bộ não của một bot. Dựng các module con, nối chúng qua `contract/ports.hpp`, và quyết định mỗi nhịp: sống sót luôn trước, sau đó hoạt động đứng đầu danh sách đang bật và sẵn sàng; chỉ đổi hoạt động khi hoạt động cũ không bận.

## Contract cung cấp

`make_brain(config, data)` trả `contracts::Brain`; `contract/ports.hpp` là giao diện chung giữa các con.

Cài đặt ở `brain.cpp` (target `ktmbot_gameplay`): dựng Mover, Buyer, Hunter, Builder, Survival, Looter rồi `main_quest`, nối bằng `ports.hpp`. Mỗi nhịp: Survival trước (trừ khi con khác đang chờ server), rồi Looter, rồi hoạt động được `activities::choose_activity` chọn lại mỗi giây (log `activity=<id|none>`). `observe`/`interrupted` chuyển cho mọi con. `scene_pulse_allowed()` sai khi Mover hoặc Survival đang bận.

Khóa chính sách thêm của bộ não: `resources_dir` (thư mục `KTM_BOT_MAIN_QUEST_DIR` của đường cũ: đọc `policy.txt` thành các khóa giới hạn, cộng các file nhỏ `npc-probe.txt`, `hunt-policy.txt`, `movement-recovery.txt`; từ B4 không còn file luật lối chơi ghim SHA, xem mục B4 bên dưới) và `item_click_ms`. Nhiệm vụ không đọc từ file: mọi trường tra `GameData::quest()` lúc chạy. Khóa đã có trong `policy` thì giữ nguyên. Lỗi nạp thì `make_brain` trả bộ não luôn `failed` với lý do rõ. `config.effective` dựng `Behavior` và danh sách hoạt động; không bật hoạt động nào thì chạy `main_quest`.

Vòng đời phiên: `role_loaded` đặt lại khóa click sau khi server ghi lại túi; `region_entry`/`region_entered` gom Survival (hồi sinh về thành) trước, rồi Mover (cổng), như `MainQuest::region_entry` cũ; `socket_closed` chuyển `interrupted` cho mọi con.

Builder (contract B3): dựng bằng `build::make_builder(policy, data, {*mover, &clicks, {}})`, tức là đưa cả
`ClickClock` chung (vào phái bằng vật phẩm là một lần click) và để `pick` trống (nguồn ngẫu nhiên hệ thống).
Builder vẫn được tick đầu mỗi nhịp để cộng điểm khi rảnh; khi `builder->status().busy` (giữa hội thoại vào phái hoặc
chờ server xác nhận) thì `busy_except` tính cả builder như các con khác, để sống sót và nhặt đồ không chen hội thoại.
Builder đang rảnh mà sống sót hoặc nhặt đồ đang dở thì bỏ tick builder ở nhịp đó, để hai bên không cùng điều khiển
`Mover`. Chỉ bộ não tick builder (quest không tick); builder trả `failed` thì bộ não dừng với lý do của builder,
`reload` thì chuyển cho worker.

Bộ não giữ một `ClickClock` chung (khoảng cách = khóa `item_click_ms`, mặc định 500, cộng 500 ms sau gói 237 ghi lại túi) và đưa vào `Ports` của quest và survival. Mỗi nhịp đưa `main_quest->focus()` vào `Survival::set_focus`.

Contract B4 (kinh tế, bỏ file luật ghim SHA):

- `resources_dir` chỉ còn đọc `policy.txt` (khóa giới hạn); bỏ nạp và kiểm `.sha256` của `quest-shop`, `food-shop`,
  `item-use`, `combat-potions`, `hunt-food`, `hunt-recovery`, `ground-loot`. File cũ còn trong thư mục thì bỏ qua.
- `ClickClock` chung: khoảng cách là khóa `item_click_ms` (mặc định 500, `KTGlobal.ItemClickDelay`), không còn lấy
  từ `combat-potions`.
- Dựng thêm `economy::make_outfitter(policy, data, {*mover, *buyer, &clicks})` và
  `economy::make_crafter(policy, data, {*buyer})`; đưa `crafter` vào `quest::Ports`, `data` vào `loot::Ports`;
  `outfitter->set_behavior(behavior)`.
- Outfitter chạy sau Survival và Looter, trước hoạt động, chỉ khi `wants_turn` và hoạt động hiện tại không bận; khi
  `outfitter->status().busy` thì `busy_except` tính cả Outfitter.
- Cài đặt: `brain_impl.hpp` (không phải contract) tách `brain_detail::make_brain(config, data, children)` để
  `tests/brain_test.cpp` thay Outfitter, Crafter bằng bản giả; `make_brain` truyền `economy::make_outfitter`,
  `economy::make_crafter`. Trong lúc PR economy B4 chưa vào, `economy/b4_pending.cpp` là bản tạm (Outfitter không xin
  lượt, Crafter từ chối "chưa có Crafter"); ghép PR economy thì xóa file đó.
- Tiêu chí xong: test brain với `resources_dir` chỉ có `policy.txt` vẫn dựng đủ con, không `failed`;
  `grep -rn "config_sha\|\.sha256" src/gameplay` chỉ còn ở test cũ đã ghi rõ.

Contract config hành vi (`config/README.md`):

- Bộ não override `set_behavior_config` và chuyển bản mới cho mọi con (Mover, Buyer, Hunter, Builder, Survival, Looter,
  Outfitter, Crafter, hoạt động). Danh sách hoạt động lấy từ `activity_order` và `activity_main_quest`; nhịp chọn
  hoạt động từ `activity_check_ms`; khoảng click từ `item_click_ms`.
- Bỏ `expand()` và khóa `resources_dir`: `policy.txt`, `hunt-policy.txt`, `npc-probe.txt`, `movement-recovery.txt`
  thành khóa của schema (bảng "Kiểm kê"). Khóa của từng module con ghi trong AGENTS của con chỉ còn là tham chiếu tới
  schema, không ghi giá trị mặc định.
- Tiêu chí xong: `python3 tests/behavior_hardcode_test.py . src/gameplay` và từng module con PASS.

Còn khác đường cũ: Mover port không có móc `role_loaded` nên đối chiếu hành trình dở chạy ở nhịp đầu của phiên mới (lỗi lộ ra ở nhịp đó, không chặn vào thế giới); `interrupted` không mang `now_ms` nên Mover dùng nhịp gần nhất.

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
