# Module `src/gameplay/activities`

Trạng thái: đã chuyển

## Làm gì

Danh sách hoạt động game, điều kiện tham gia từ config server, và luật chọn hoạt động theo thứ tự ưu tiên của người vận hành. Các hoạt động ngoài chính tuyến là module con sau này.

## Contract cung cấp

`choose_activity(...)` thuần, không gửi gói. Cài đặt ở `choose_activity.cpp` (target `ktmbot_gameplay_activities`); worker và test gameplay link target này.

## Contract dùng

`libs/capabilities/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/activities/*
- src/gameplay/pvp/eligibility.hpp (đã dời sang `pvp_eligibility.hpp`)

## Build và test riêng

- Target `ktmbot_gameplay_activities` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_activities` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
