# Module `src/gameplay/economy`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Mua bán ở NPC có giới hạn chi tiêu, đọc ví và túi, báo giá chế tạo. Chưa có giao dịch giữa người chơi.

## Contract cung cấp

`make_buyer(policy, data, ports)` trả `Buyer`.

## Contract dùng

`src/gameplay/contract/ports.hpp`, `src/contract/game_io.hpp`, `src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/economy/{transactions,core_commands,quest_purchase}.hpp
- src/gameplay/inventory/*
- src/gameplay/crafting/quotes.hpp

## Build và test riêng

- Target `ktmbot_gameplay_economy` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_economy` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
