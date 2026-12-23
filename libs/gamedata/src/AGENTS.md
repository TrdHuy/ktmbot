# Thư viện `libs/gamedata`

Trạng thái: đã chuyển (refactor/libs). Contract ở `src/contract/`, phần cài đặt (`load.cpp`, `xml.cpp`, `xml.hpp`) và test ở `src/`.

## Làm gì

Đọc config của chính server (`SystemTasks.xml`, map, NPC, cổng, quái, kỹ năng) thành `GameData` chỉ đọc. Đây là nguồn dữ liệu duy nhất cho luật chơi (architecture §7). Nạp mọi thứ có trong config, không lọc theo danh sách nào.

Dùng thư viện: gametypes

## Contract cung cấp

`libs/gametypes/src/contract/gamedata.hpp`: `ktmbot::gamedata::load_game_data(config_root, error)` trả `contracts::GameData` (kiểu ở `libs/gametypes`).

## Build và test riêng

- Target `ktmbot_lib_gamedata` (STATIC), chỉ `src/contract/` public, dùng OpenSSL (SHA-256) ở phần private.
- `ctest -R lib_gamedata`: `src/tests/contract_test.cpp` kiểm chữ ký hàm.
- `ctest -R gamedata_load`: test hành vi `src/tests/load_test.cpp` (config thu nhỏ, ca đổi mã quái "Gấu Bố", thiếu file bắt buộc).
- `ctest -R gamedata_real_config`: `src/tests/real_config_probe.cpp` đo trên config thật khi đặt `-DKTMBOT_SERVER_CONFIG=<thư mục resources/Config>`; không đặt thì bỏ qua (mã thoát 77).

## Điều cấm

- Không include gì trong `src/` hay `app/`; chỉ dùng `libs/gametypes`.
- Không chứa chính sách bot, không phụ thuộc file do script test sinh ra, không có danh sách quái, NPC, map, cổng duyệt tay.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
