# Thư viện `libs/gamedata`

Trạng thái: contract đã dời (refactor/libs). Phần cài đặt còn ở `src/gamedata/`, dời về `libs/gamedata/src/` ở PR cài đặt.

## Làm gì

Đọc config của chính server (`SystemTasks.xml`, map, NPC, cổng, quái, kỹ năng) thành `GameData` chỉ đọc. Đây là nguồn dữ liệu duy nhất cho luật chơi (architecture §7). Nạp mọi thứ có trong config, không lọc theo danh sách nào.

Dùng thư viện: gametypes

## Contract cung cấp

`src/contract/gamedata.hpp`: `ktmbot::gamedata::load_game_data(config_root, error)` trả `contracts::GameData` (kiểu ở `libs/gametypes`).

## Build và test riêng

- Target `ktmbot_lib_gamedata_contract` (INTERFACE). Khi phần cài đặt dời về: target `ktmbot_lib_gamedata`, chỉ `src/contract/` public.
- `ctest -R lib_gamedata`: `src/tests/contract_test.cpp` kiểm chữ ký hàm.
- Test hành vi `gamedata_load` (config thu nhỏ, ca "Gấu Bố", thiếu file) dời theo phần cài đặt.

## Điều cấm

- Không include gì trong `src/` hay `app/`; chỉ dùng `libs/gametypes`.
- Không chứa chính sách bot, không phụ thuộc file do script test sinh ra, không có danh sách quái, NPC, map, cổng duyệt tay.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
