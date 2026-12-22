# Module `src/gamedata`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Đọc config của chính server (SystemTasks.xml, map, NPC, cổng, quái, cửa hàng) thành `contracts::GameData` chỉ đọc. Đây là nguồn dữ liệu duy nhất cho luật chơi (architecture §7).

## Contract cung cấp

`load_game_data(dir, error)` trả `contracts::GameData` (`src/contract/game_data.hpp`).

## Contract dùng

`src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/quest/catalog.hpp (phần đọc XML)
- phần nạp file trong `QuestResources::load` của src/worker/main_quest.hpp
- các parser Python tests/quest_*_source.py được chuyển sang C++ dần ở B2

## Build và test riêng

- Target `ktmbot_gamedata` (contract là public, phần cài đặt private).
- `ctest -R module_gamedata` chạy test trong `tests/` của module.

## Điều cấm

Không chứa chính sách của bot (ngưỡng máu, số thức ăn...). Không phụ thuộc file do script test sinh ra; trong đợt refactor còn đọc các file đã duyệt cũ, ghi rõ trong code và bỏ ở B2.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
