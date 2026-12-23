# Module `src/gameplay/economy`

Trạng thái: đã chuyển

## Làm gì

Mua bán ở NPC có giới hạn chi tiêu, đọc ví và túi, báo giá chế tạo. Chưa có giao dịch giữa người chơi.

## Contract cung cấp

`make_buyer(policy, data, ports)` trả `Buyer`.

Cài đặt `buyer.cpp` (`ShopBuyer`): chỉ mua theo luật đã duyệt trong khóa `quest-shop` và `food-shop` (nội dung file cùng tên), đi tới NPC qua Mover, mở hội thoại, chọn cửa hàng, mua bằng `quest_purchase`; log `main-supply=BOUGHT`. Khóa chung: `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`, `arrival_tolerance`. Logic cũ trong `src/worker/main_quest.hpp` vẫn giữ cho đường cũ.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/economy/{transactions,core_commands,quest_purchase}.hpp (đã ở đây)
- src/gameplay/inventory/* (đã dời sang `observed.hpp`)
- src/gameplay/crafting/quotes.hpp (đã dời sang `quotes.hpp`)

## Build và test riêng

- Target `ktmbot_gameplay_economy` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_economy` chạy test trong `tests/` của module (gồm `module_gameplay_economy_impl`).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
