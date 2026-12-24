# Module `src/gameplay/quest`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Một routine tự làm chính tuyến theo dữ liệu: đọc danh sách nhiệm vụ từ GameData, nhận, làm mục tiêu theo TaskType bằng handler chung, trả và nhận thưởng. Không có code riêng cho từng nhiệm vụ; TaskType chưa hỗ trợ thì dừng và báo rõ.

## Contract cung cấp

`make_main_quest(data, ports)` trả `Activity` có id `main_quest`; `supported(target)` cho test độ phủ. Nhiệm vụ thu thập giao `Ports::gatherer` (contract hái vật).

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

### Nhiệm vụ thu thập (TaskType 7, contract hái vật)

Ca chạy thật: bot dừng ở chính tuyến 199 "Địa Căn Thảo 2/2" (`TargetType="7" TargetNPC="1552" TargetMapCode="55"
PropsName="2504" TargetNum="5"`, `SystemTasks.xml:103`) vì `supported_main_target(7)` sai. Chính tuyến hiện có 16
nhiệm vụ loại này (199, 272–275, 321, 393, 394, 413, 432, 436, 467, 471, 475, 479, 533); danh sách chỉ để đối chiếu,
code tra `QuestDef` lúc chạy. `supported(QuestTarget::collect)` trả true. Handler chung, không riêng nhiệm vụ nào:

- Nhận và trả qua hội thoại như mọi nhiệm vụ. `Ports::gatherer` nullptr thì khi đang làm mà chưa đủ tiến độ:
  `main-quest=BLOCKED reason=chưa có Gatherer`.
- Cần đúng một vật phẩm mục tiêu (`target_items` một món, như mua và chế); khác thì
  `BLOCKED reason=collect task needs exactly one target item`.
- Đang làm, chưa đủ tiến độ: giao `gatherer->gather({target_map > 0 ? target_map : 0, target_id, item, target_count,
  "nhiệm vụ <id>"})`. false thì `BLOCKED reason=gather refused: <gatherer.status().reason>`. Trong lúc Gatherer làm,
  quest tick Gatherer mỗi nhịp (như Hunter, Crafter), không tự gửi gói, không gọi Mover. Gatherer `failed` thì quest
  `failed` với lý do `gather: <lý do>`; `reload` chuyển lên. Gatherer `done` hoặc `idle` thì chờ server báo tiến độ
  (server đặt tiến độ bằng số món trong túi 200 ms sau khi hái xong, `ProcessTask.cs:856-893`); vẫn chưa đủ mà
  Gatherer rảnh thì giao lại ở quyết định sau.
- Đủ tiến độ (`progress >= target_count`): `gatherer->stop()`, về `finish_npc` trả như nhiệm vụ 2, 5: trước khi trả kiểm
  túi có đủ `target_count` món (server xóa đúng số đó khi trả, `ProcessTask.cs:1626-1640`), và `rewards_observed` tính
  cả phần bị xóa.
- Tắt hoạt động (`set_active(false)`) thì `gatherer->stop()`. `focus()` báo nhiệm vụ thu thập như mọi nhiệm vụ.
- Tiêu chí xong: `tests/gather_criteria_test.cpp` (CTest `module_gameplay_quest_gather`, bật bằng
  `-DKTMBOT_GATHER_CRITERIA=ON`; PR cài đặt bỏ cờ): Gatherer giả nhận đúng mục tiêu của nhiệm vụ 199 một lần, quest
  không gửi gói khi chờ, đủ tiến độ thì dừng Gatherer và về NPC trả, thiếu Gatherer hoặc Gatherer từ chối thì chặn rõ;
  `main_quest_test.cpp` kiểm thêm `supported(collect)`.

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
