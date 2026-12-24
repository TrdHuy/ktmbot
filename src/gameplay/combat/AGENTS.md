# Module `src/gameplay/combat`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Chọn quái, đánh bằng kỹ năng có thời gian hồi, đếm số quái chết và vật phẩm rơi theo xác nhận của server.

## Contract cung cấp

`make_hunter(policy, data, ports)` trả `Hunter`.

Khóa chính sách chung (giới hạn như `policy.txt` của đường cũ): `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`, `arrival_tolerance`, tùy chọn `max_completed`. Thiếu hoặc ngoài khoảng thì `tick` trả `failed` và `status().reason` nêu rõ.

Khóa: chung + tùy chọn `hunt-policy` (giới hạn lần bị từ chối). Cài đặt `hunter.cpp` (`BasicHunter`): quái, vùng xuất hiện, đòn đánh thường lấy từ GameData; quái ở map khác thì nhờ Mover đi tới; log `main-hunt=HIT`; vết `hit`, `cast`, `hunt` qua `GameIo::trace`. `HuntGoal.why` là mã nhiệm vụ.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/combat/{planner,hunt_cooldown,evidence,quest_hunt}.hpp

## Build và test riêng

- Target `ktmbot_gameplay_combat` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_combat` chạy test trong `tests/` của module (gồm `module_gameplay_combat_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
