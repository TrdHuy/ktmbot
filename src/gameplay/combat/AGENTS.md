# Module `src/gameplay/combat`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Chọn quái, đánh bằng kỹ năng có thời gian hồi, đếm số quái chết và vật phẩm rơi theo xác nhận của server.

## Contract cung cấp

`make_hunter(policy, data, ports)` trả `Hunter`.

## Contract dùng

`libs/capabilities/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/combat/{planner,hunt_cooldown,evidence,quest_hunt}.hpp

## Build và test riêng

- Target `ktmbot_gameplay_combat` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_combat` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
