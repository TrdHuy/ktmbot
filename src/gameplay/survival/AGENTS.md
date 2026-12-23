# Module `src/gameplay/survival`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Sống sót, luôn ưu tiên: hồi sinh về thành và ngồi hồi, ăn thức ăn giữ hiệu ứng hồi máu, uống bình khi đánh, mua lại thức ăn ở Tửu Lầu khi thiếu.

## Contract cung cấp

`make_survival(policy, data, ports)` trả `Survival`.

## Contract dùng

`libs/capabilities/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/worker/recovery_session.hpp
- src/worker/recovery_exposure.hpp (QA)
- src/worker/potion_session.hpp
- src/gameplay/combat/potions.hpp
- src/gameplay/economy/food.hpp
- src/gameplay/movement/recovery.hpp

## Build và test riêng

- Target `ktmbot_gameplay_survival` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_survival` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
