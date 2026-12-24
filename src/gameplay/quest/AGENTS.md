# Module `src/gameplay/quest`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Một routine tự làm chính tuyến theo dữ liệu: đọc danh sách nhiệm vụ từ GameData, nhận, làm mục tiêu theo TaskType bằng handler chung, trả và nhận thưởng. Không có code riêng cho từng nhiệm vụ; TaskType chưa hỗ trợ thì dừng và báo rõ.

## Contract cung cấp

`make_main_quest(data, ports)` trả `Activity` có id `main_quest`; `supported(target)` cho test độ phủ.

Config hành vi (contract `config/README.md`): quest override `set_behavior_config` và đọc khóa ở mỗi quyết định từ
bản mới nhất; kiểu, khoảng, giá trị ở `config/behavior.schema.json` và `config/behavior.default.json`, không có giá trị
mặc định trong code. Khóa: `quest_max_completed` (0 là không giới hạn), `npc_probe_attempts` (0 là không dò),
`npc_probe_radius`, `decision_ms`, `reply_ms`, `arrival_tolerance`. Vào phái giao Builder `join_faction({0, 0})`: phái
và nhánh do Builder đọc từ `build_faction`, `build_branch` (AGENTS build). Bật tắt hoạt động (`activity_main_quest`) do
bộ não đọc rồi gọi `set_active`. Chưa nhận config thì `tick` trả `failed` với lý do rõ. Test dựng `BehaviorConfig` bằng
`tests/behavior_fixture.hpp`.

Dùng vật phẩm theo dịch vụ `consume` của GameData, chế đồ qua `Ports::crafter` (B4). Danh sách nhiệm vụ dựng từ `GameData::main_line()`/`quest()`: điều kiện (`max_level`, `sex`, `faction`, `prev`), vật phẩm mục tiêu (`target_items`), vị trí (`target_pos`), câu đố (`question`) và thưởng (`reward`) đều từ `QuestDef`. Trước khi trả kiểm túi đủ chỗ (`reward_capacity`); trả xong chỉ xác nhận khi exp, bạc, bạc khóa, vật phẩm về đúng `reward` (`rewards_observed`). Click vật phẩm theo `Ports::clicks`. `focus()` báo nhiệm vụ đang làm cho sống sót. Vết `dialog` qua `GameIo::trace`. Cài đặt `main_quest.cpp`; log `main-step=`, `main-task=`, `main-quest=BLOCKED reason=`, `main-quest=PASS`.

### Nhiệm vụ vào phái (TaskType 9, contract B3)

`supported(QuestTarget::join_faction)` trả true. Handler chung, không riêng nhiệm vụ 136:

- `Ports::builder.faction() != 0`: không gọi builder; server tự tính tiến độ khi nhận (`TaskManager.cs:398`,
  `Task/GiaNhapMonPhai.lua`) hoặc khi đổi phái (`KPlayer_Events.cs:1066`), chờ tiến độ rồi trả như mọi nhiệm vụ.
- Chưa có phái: gọi `builder.join_faction({0, 0, "nhiệm vụ <id>"})` một lần (phái ngẫu nhiên theo giới tính, Builder
  tự chọn); false thì `main-quest=BLOCKED reason=<builder.status().reason>`. Trong lúc builder làm, quest không gửi
  gói và không mở hội thoại; `focus()` vẫn báo nhiệm vụ.
- Builder `done` và server báo tiến độ đủ thì trả ở `finish_npc` như thường. Builder `failed` thì quest dừng với lý do
  của builder.
- Tiêu chí xong: `tests/main_quest_test.cpp` đổi kiểm `supported(join_faction)` thành true, thêm ca builder giả nhận
  việc rồi báo phái, quest trả nhiệm vụ không gửi gói nào trong lúc chờ.

### Mua, dùng vật phẩm, chế đồ (contract B4)

- Bỏ khóa `item-use`: vật phẩm mục tiêu có script thì dùng qua dịch vụ `services(consume)` có `item` đó (lựa chọn
  `selections`), click theo `Ports::clicks`. Không có dịch vụ thì `BLOCKED reason=no consume service for item <id>`.
- Mua vật phẩm nhiệm vụ: `PurchaseGoal{item}` qua Buyer; nếu `QuestDef` có NPC đích thì điền `npc` để Buyer lọc
  `offers`.
- Nhiệm vụ chế (TaskType 10, chính tuyến 144–157): `supported(QuestTarget::crafting)` true; gọi
  `crafter->craft({target_item, target_count, "nhiệm vụ <id>"})`, chờ `count_in_bag` đủ rồi trả. `Ports::crafter`
  nullptr thì `BLOCKED reason=chưa có Crafter`.
- Tiêu chí xong: test quest có Crafter giả: nhiệm vụ chế gọi `craft` đúng vật phẩm và số lượng, trả khi túi đủ;
  `grep -rn "item-use" src/gameplay/quest` rỗng.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/quest/*
- src/gameplay/npc/dialogue.hpp (đã dời sang `dialogue.hpp`)
- src/worker/main_quest.hpp
- src/worker/qa_quest.hpp (QA)

## Build và test riêng

- Target `ktmbot_gameplay_quest` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_quest` chạy test trong `tests/` của module (gồm `module_gameplay_quest_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Contract luôn ở trong game (`contract/luon-trong-game`)

Đủ `quest_max_completed` nhiệm vụ: trước đây MainQuest trả `reload` để kiểm nhiệm vụ cuối đã lưu ở phiên mới. Nay
`done` ngay trong phiên bằng bằng chứng server của lần trả nhiệm vụ (gói nhiệm vụ xong, exp/bạc/vật phẩm), log
`main-quest=PASS count= last= level= xp= role= generation=` với thế hệ kết nối hiện tại. Kiểm đã lưu xuống GameDB là
việc của QA oracle (`tests/gamedb_oracle.py`), không phải của bot. MainQuest không chuyển `reload` của module con.
