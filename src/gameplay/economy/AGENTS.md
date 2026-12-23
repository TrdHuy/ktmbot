# Module `src/gameplay/economy`

Trạng thái: đã chuyển

## Làm gì

Mua bán ở NPC có giới hạn chi tiêu, đọc ví và túi, báo giá chế tạo. Chưa có giao dịch giữa người chơi.

## Contract cung cấp

`make_buyer(policy, data, ports)` trả `Buyer`.

Hiện `make_buyer` trả `Buyer` báo `chưa nối` (`tick` trả `failed`, `status().reason == "chưa nối"`, `buy` trả false): logic mua đang nằm trong `src/worker/main_quest.hpp`, tách ra sẽ đổi hành vi. Các khối đã dời vào module: `transactions`, `core_commands`, `quest_purchase`, `food`, `inventory/observed`, `crafting/quotes`.

## Contract dùng

`libs/capabilities/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/economy/{transactions,core_commands,quest_purchase}.hpp (đã ở đây)
- src/gameplay/inventory/* (đã dời sang `inventory/`)
- src/gameplay/crafting/quotes.hpp (đã dời sang `crafting/quotes.hpp`)

## Build và test riêng

- Target `ktmbot_gameplay_economy` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_economy` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
