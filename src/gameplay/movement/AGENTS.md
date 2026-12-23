# Module `src/gameplay/movement`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Tìm đường trên lưới map, đi từng đoạn có xác nhận của server, qua cổng giữa các map, hủy và tự gỡ khi kẹt.

## Contract cung cấp

`make_mover(policy, data)` trả `Mover`.

## Contract dùng

`libs/capabilities/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/movement/*
- src/worker/movement_session.hpp
- src/worker/movement_policy.hpp
- src/worker/qa_move.hpp (chỉ dùng cho QA)

## Build và test riêng

- Target `ktmbot_gameplay_movement` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_movement` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
