# Module `src/gameplay/loot`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Nhặt đồ rơi của mình quanh bot khi an toàn, đối chiếu túi sau khi nhặt.

## Contract cung cấp

`make_looter(policy, ports)` trả `Looter`.

Khóa chính sách chung (giới hạn như `policy.txt` của đường cũ): `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`, `arrival_tolerance`, tùy chọn `max_completed`. Thiếu hoặc ngoài khoảng thì `tick` trả `failed` và `status().reason` nêu rõ.

Khóa: chung + tùy chọn `ground-loot` (luật nhặt đồ đã duyệt, kiểm SHA trong luật). Không có khóa này thì Looter nghỉ. Cài đặt `looter.cpp`.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/loot/*
- src/worker/loot_session.hpp
- src/gameplay/economy/observed.hpp (trước ở `inventory/`; phần đọc túi dùng chung đưa vào thư viện nếu cần)

## Build và test riêng

- Target `ktmbot_gameplay_loot` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_loot` chạy test trong `tests/` của module (gồm `module_gameplay_loot_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
