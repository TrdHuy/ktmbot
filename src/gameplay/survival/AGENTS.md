# Module `src/gameplay/survival`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Sống sót, luôn ưu tiên: hồi sinh về thành và ngồi hồi, ăn thức ăn giữ hiệu ứng hồi máu, uống bình khi đánh, mua lại thức ăn ở Tửu Lầu khi thiếu.

## Contract cung cấp

`make_survival(policy, data, ports)` trả `Survival`.

Khóa chính sách chung (giới hạn như `policy.txt` của đường cũ): `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`, `arrival_tolerance`, tùy chọn `max_completed`. Thiếu hoặc ngoài khoảng thì `tick` trả `failed` và `status().reason` nêu rõ.

Khóa: chung + ngưỡng tùy chọn có mặc định (B4, thiếu thì dùng mặc định, có mà sai thì `failed`): `sit_hp_percent` 40, `sit_timeout_ms` 180000, `sit_entry_settle_ms` 1000, `revive_max` 16, `potion_hp_percent` 50, `potion_mp_percent` 0 (tắt), `potion_max_uses` 100, `potion_reply_ms` (= `reply_ms`), `item_click_ms` 500, `potion_stock` 5 (số bình mua lại khi hết; 0 là không mua). Cài đặt `survival.cpp`: hồi sinh/ngồi hồi, uống bình, ăn thức ăn và mua lại thức ăn qua Buyer (`PurchaseGoal.why` có `supply`, mỗi mẻ `Behavior::food_batch` món) chỉ khi `set_focus` báo đang săn TaskType 1/2 chưa đủ tiến độ, như đường cũ. Kiểm hồi phục so cả nhiệm vụ, tiến độ trong focus. Click vật phẩm theo `Ports::clicks`. Hồi sinh về thành ở map khác báo qua `region_entry`/`region_entered`.

## Hồi sinh, thuốc, thức ăn từ dữ liệu server (contract B4)

Bỏ khóa `hunt-recovery`, `combat-potions`, `hunt-food`, `food-shop`; dùng quy tắc thuần ở `contract/survival.hpp`.

- Hồi sinh: chết ở map nào thì gửi lựa chọn 1 (về thành) khi `revive_destinations(data, map)` khác rỗng, chờ vào
  một trong các map đích (báo qua `region_entry` như cũ). Rỗng thì chờ server tự xử lý (phụ bản, sự kiện) và báo
  `reason=revive handled by server for map type <type>`, không `failed`. Không dùng lựa chọn 2 (hồi tại chỗ cần
  buff hồi sinh). Ca chạy thật: bot cấp 12 chết ở map 38 (`MapType="fight"`) từng dừng với `main-recovery=BLOCKED
  reason=dead role outside reviewed town revival maps`; sau B4 về map 6 (NewbieVillages).
- Ngồi hồi: như cũ; `MapInfo::sit_heal_hp` chỉ để ghi log, không chặn. Ngưỡng ở khóa `sit_hp_percent` (mặc định 40),
  `sit_timeout_ms`, `sit_entry_settle_ms`.
- Bình: `consumables(data)` có `food == false`, `min_level <= cấp`, `usable_here(data, map, item)`; uống khi máu
  (nội lực) dưới `potion_hp_percent` (`potion_mp_percent`) và chưa có buff đó; mua lại qua Buyer
  (`PurchaseGoal{item, ...}` lấy currency từ `offers`). Giới hạn `potion_max_uses`, `potion_reply_ms`.
- Thức ăn: `consumables(data)` có `food == true`, `min_level <= cấp`, `usable_here`; ăn khi chưa có buff thức ăn nào
  trong `recovery_buffs(data)`; chọn món có `per_tick` lớn nhất trong túi, không có thì mua món rẻ nhất có bán
  (`food_stock` món, mặc định 5). Ca chạy thật: `food item/map/level permission not reviewed` không còn; ở map 38
  thức ăn 128 dùng được vì MapSetting map 38 không cấm.
- Click vật phẩm theo `Ports::clicks` (khoảng cách `item_click_ms`, mặc định 500, `KTGlobal.cs:305`).
- Tiêu chí xong của PR cài đặt:
  - `tests/b4_criteria_test.cpp` (`module_gameplay_survival_b4_criteria`) đạt, bỏ điều kiện `KTMBOT_B4_CRITERIA`.
  - Test cài đặt: chết ở map `fight` không có khóa `hunt-recovery` thì gửi lựa chọn 1 và báo `region_entry` tới map
    6; thiếu buff thức ăn thì mua 128 qua Buyer rồi dùng; map có `BanItems` chứa thuốc thì không uống.
  - `grep -rn "hunt-recovery\|combat-potions\|hunt-food\|food-shop" src/gameplay/survival` rỗng.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/worker/recovery_session.hpp
- src/worker/recovery_exposure.hpp (QA)
- src/worker/potion_session.hpp
- src/gameplay/combat/potions.hpp
- src/gameplay/economy/food.hpp
- src/gameplay/movement/recovery.hpp

## Build và test riêng

- Target `ktmbot_gameplay_survival` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_survival` chạy test trong `tests/` của module (gồm `module_gameplay_survival_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
