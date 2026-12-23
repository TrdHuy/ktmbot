# Module `src/gameplay/quest`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Một routine tự làm chính tuyến theo dữ liệu: đọc danh sách nhiệm vụ từ GameData, nhận, làm mục tiêu theo TaskType bằng handler chung, trả và nhận thưởng. Không có code riêng cho từng nhiệm vụ; TaskType chưa hỗ trợ thì dừng và báo rõ.

## Contract cung cấp

`make_main_quest(policy, data, ports)` trả `Activity` có id `main_quest`; `supported(target)` cho test độ phủ.

## Contract dùng

`libs/capabilities/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/quest/*
- src/gameplay/npc/dialogue.hpp (đã dời sang `dialogue.hpp`)
- src/worker/main_quest.hpp
- src/worker/qa_quest.hpp (QA)

## Build và test riêng

- Target `ktmbot_gameplay_quest` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_quest` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
