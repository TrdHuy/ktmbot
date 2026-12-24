# Module `src/gameplay/movement`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Tìm đường trên lưới map, đi từng đoạn có xác nhận của server, qua cổng giữa các map, hủy và tự gỡ khi kẹt.

## Contract cung cấp

`make_mover(policy, data)` trả `Mover`.

Khóa chính sách chung (giới hạn như `policy.txt` của đường cũ): `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`, `arrival_tolerance`, tùy chọn `max_completed`. Thiếu hoặc ngoài khoảng thì `tick` trả `failed` và `status().reason` nêu rõ.

Khóa: chung + tùy chọn `movement-recovery` (nội dung file `movement-recovery.txt`, bật hành trình tự gỡ kẹt). Cài đặt `mover.cpp` (`GridMover`), log `main-step=QUEUED|CONFIRMED|RECONCILED`, `main-portal=PASS`. Cổng cùng socket: `region_entry` có giá trị khi đã nhận phản hồi map đúng cửa ra; `region_entered` ghi nhận rồi chờ đăng nhập lại để xác nhận.

## Chết giữa lúc đi và tránh map nguy hiểm

- Snapshot server báo role chết (thẻ 16 có mặt và `<= 0`) khi Mover còn mục tiêu hoặc ý định đang chờ: Mover đóng
  ý định bằng chính snapshot đó (`rejected`, hoặc `confirmed` nếu đã ở đích / cổng đã đưa sang map đích; phiên mới
  sau khi đóng socket thì đóng dạng đối chiếu), bỏ mục tiêu, trả `idle` với lý do `role died during movement;
  survival owns revival` và log `main-move=DEAD`. Không bao giờ `failed` vì chết, không để `indeterminate` chặn nhật
  ký: Survival cần nhật ký trống để gửi hồi sinh. Căn cứ server: role chết bị bỏ đường đi (`KPlayer_Events`,
  `KTPlayerStoryBoardEx.Remove`) và gói di chuyển của role chết bị bỏ qua (`KT_TCPHandler_Moving`).
- Chọn đường qua cổng (`choose_map_route` trong `map_route.hpp`): mỗi map trong tập tránh (trừ map đích) tốn hơn mọi
  đường không đi xuyên qua nó, nên đường chọn đi xuyên qua ít map tránh nhất rồi mới ít chặng nhất. Còn phải đi xuyên
  qua map tránh thì log `main-route=UNSAFE ... reason=...`; có đường vòng thì log `main-route=DETOUR`.
- Tập tránh hiện lấy từ quan sát server: map bot đã chết khi đi xuyên qua (không phải map đích), còn tránh khi cấp
  chưa vượt cấp lúc chết. Không có danh sách map tay, không có khóa chính sách mới.
- Chưa tránh theo cấp quái của map trong config: contract `GameData` chỉ có `spawns(monster)`, không liệt kê được quái
  theo map. Cần thêm truy vấn quái theo map ở contract (PR contract riêng) rồi mới đưa "quái thường cấp > cấp bot +
  biên" vào tập tránh. Probe `route_real_config` (config thật) cho thấy với cổng hiện có, bot cấp 12 không có đường
  nào từ 6 tới 38 tránh được hết map có quái thường cấp > 17.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/movement/*
- src/worker/movement_session.hpp
- src/worker/movement_policy.hpp
- src/worker/qa_move.hpp (chỉ dùng cho QA)

## Build và test riêng

- Target `ktmbot_gameplay_movement` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_movement` chạy test trong `tests/` của module (gồm `module_gameplay_movement_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
