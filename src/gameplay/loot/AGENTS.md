# Module `src/gameplay/loot`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Nhặt đồ rơi của mình quanh bot khi an toàn, đối chiếu túi sau khi nhặt.

## Contract cung cấp

`make_looter(policy, ports)` trả `Looter`.

Khóa chính sách chung (giới hạn như `policy.txt` của đường cũ): `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`, `arrival_tolerance`, tùy chọn `max_completed`. Thiếu hoặc ngoài khoảng thì `tick` trả `failed` và `status().reason` nêu rõ.

Khóa: chung + giới hạn tùy chọn có mặc định (B4): `loot_radius` 1200, `loot_reply_ms` (= `reply_ms`), `loot_gap_ms` 500 (tối thiểu 500), `loot_max_requests` 1024 (trần số lần nhặt và số lần đi tới đồ rơi của một Looter). Không có `Ports::data` thì Looter nghỉ. Cài đặt `looter.cpp`: danh mục nhặt dựng dần từ các gói rơi của mình mà `GameData::item()` biết (trang bị khi genre 1–4, số chồng `stack`), nạp mọi `items()` vào danh mục vật phẩm của core để core giữ gói rơi. Túi đầy thì không nhặt: server đòi `IsHaveSpace(1)` kể cả khi chỉ cộng dồn (`GoodsPackManager.ProcessGetThing`).

## Nhặt đồ theo dữ liệu server (contract B4)

`Ports` thêm `data` (mặc định nullptr để brain hiện tại vẫn build). Bỏ khóa `ground-loot`: nhặt mọi vật phẩm rơi
của mình có `GameData::item()` (không còn ràng buộc map và mã vật phẩm duyệt tay); túi đầy thì chỉ nhặt món cộng
dồn được vào chồng chưa đầy (`ItemDef::stack`). Giới hạn chuyển sang `PolicyValues`: `loot_radius`, `loot_reply_ms`,
`loot_gap_ms` (mặc định 500 như `LastPickUpDropItemTicks`), `loot_max_requests`.
Tiêu chí xong: test cài đặt nhặt món không có trong luật cũ khi có `data`; `grep -rn "ground-loot" src/gameplay/loot` rỗng.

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
