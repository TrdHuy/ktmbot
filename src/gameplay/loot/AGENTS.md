# Module `src/gameplay/loot`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Nhặt đồ rơi của mình quanh bot khi an toàn, đối chiếu túi sau khi nhặt.

## Contract cung cấp

`make_looter(policy, ports)` trả `Looter`.

Config hành vi (contract `config/README.md`): Looter override `set_behavior_config` và đọc khóa ở mỗi quyết định từ
bản mới nhất, không chép ra biến có giá trị mặc định. Khóa (kiểu, khoảng, giá trị ở `config/behavior.schema.json` và
`config/behavior.default.json`): `loot` (tắt thì không bắt đầu lần nhặt mới, việc dở vẫn làm xong), `loot_radius`,
`loot_gap_ms`, `loot_max_requests`, `loot_reply_ms`, `decision_ms`. Chưa nhận config thì `tick` trả `failed` với lý do
rõ; không có giá trị dự phòng. Tham số `policy` của `make_looter` không được đọc, còn tới PR contract cuối (bước 8).
Không có `Ports::data` thì Looter nghỉ. Cài đặt `looter.cpp`: danh mục nhặt dựng dần từ các gói rơi của mình mà `GameData::item()` biết (trang bị khi genre 1–4, số chồng `stack`), nạp mọi `items()` vào danh mục vật phẩm của core để core giữ gói rơi. Túi đầy thì không nhặt: server đòi `IsHaveSpace(1)` kể cả khi chỉ cộng dồn (`GoodsPackManager.ProcessGetThing`).

## Nhặt đồ theo dữ liệu server (contract B4)

`Ports` thêm `data` (mặc định nullptr để brain hiện tại vẫn build). Bỏ khóa `ground-loot`: nhặt mọi vật phẩm rơi
của mình có `GameData::item()` (không còn ràng buộc map và mã vật phẩm duyệt tay); túi đầy thì chỉ nhặt món cộng
dồn được vào chồng chưa đầy (`ItemDef::stack`). Giới hạn nhặt là khóa config hành vi ở trên (`loot_gap_ms` có
`minimum` 500 trong schema vì `LastPickUpDropItemTicks`).
Tiêu chí xong: test cài đặt nhặt món không có trong luật cũ khi có `data`; `grep -rn "ground-loot" src/gameplay/loot` rỗng.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`,
`libs/gametypes/src/contract/behavior_config.hpp`. Test dựng `BehaviorConfig` bằng `tests/behavior_fixture.hpp`
(đọc schema và mặc định của repo qua interface contract, không phụ thuộc phần cài đặt của `libs/gametypes`).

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
