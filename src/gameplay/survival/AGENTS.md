# Module `src/gameplay/survival`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Sống sót, luôn ưu tiên: hồi sinh về thành và ngồi hồi, ăn thức ăn giữ hiệu ứng hồi máu, uống bình khi đánh, mua lại thức ăn ở Tửu Lầu khi thiếu.

## Contract cung cấp

`make_survival(policy, data, ports)` trả `Survival`.

Khóa chính sách chung (giới hạn như `policy.txt` của đường cũ): `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`, `arrival_tolerance`, tùy chọn `max_completed`. Thiếu hoặc ngoài khoảng thì `tick` trả `failed` và `status().reason` nêu rõ.

Khóa: chung + tùy chọn `hunt-recovery`, `combat-potions`, `hunt-food`, `food-shop` (nội dung file cùng tên). Cài đặt `survival.cpp`: hồi sinh/ngồi hồi, uống bình, ăn thức ăn và mua lại thức ăn qua Buyer (`PurchaseGoal.why` có `supply`) chỉ khi `set_focus` báo đang săn TaskType 1/2 chưa đủ tiến độ, như đường cũ. Kiểm hồi phục so cả nhiệm vụ, tiến độ trong focus. Click vật phẩm theo `Ports::clicks`. Hồi sinh về thành ở map khác báo qua `region_entry`/`region_entered`.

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
