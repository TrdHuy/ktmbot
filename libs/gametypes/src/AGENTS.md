# Thư viện `libs/gametypes`

Trạng thái: đã chuyển (refactor/libs).

## Làm gì

Thư viện độc lập hoàn toàn (architecture §8 quy tắc 9), chứa mọi kiểu, interface và phần đọc dữ liệu game dùng chung cho nhiều module trong `src/`:

- dữ liệu game đọc từ config server (`GameData`, `QuestDef`, `MapInfo`, `Point`...) và bộ đọc `load_game_data`, nạp mọi thứ có trong config, không lọc theo danh sách nào (§7);
- gói tin, trạng thái quan sát, ngân sách gửi (`ProtocolRequest`, `ObservedStateView`, `WorkerBudget`);
- năng lực và bộ não (`Capability`, `Brain`, `GameIo`), hành vi và hoạt động (`Behavior`, `Activity`);
- interface dịch vụ nền (`GameConnection`, `ConnectionPool`, `Store`, `BotTracer`, `TraceBook`), do `session`, `persistence`, `observability` cài đặt;
- năng lực gameplay dùng chung (`Mover`, `Hunter`, `Buyer`, `Survival`, `Looter`, `Builder`, `Activity`), do các module con của `gameplay` cài đặt.

Các phần này gộp chung một thư viện vì chúng dùng kiểu của nhau, mà thư viện không được dùng thư viện khác.

## Contract cung cấp

`src/contract/`: `common`, `protocol`, `state`, `budget`, `behavior`, `activity`, `capability`, `game_io`, `game_data`, `gamedata` (`load_game_data`), `connection`, `store`, `trace`, `ports`. Namespace `ktmbot::contracts`, riêng `gamedata.hpp` là `ktmbot::gamedata` và `ports.hpp` là `ktmbot::gameplay`.

Include bằng đường tương đối tới `libs/gametypes/src/contract/<file>`.

## Build và test riêng

- Target `ktmbot_lib_gametypes` (STATIC, chỉ `src/contract/` public; `load.cpp`, `xml.cpp`, `xml.hpp` là phần cài đặt). Chỉ link ktmcore và OpenSSL.
- `ctest -R lib_gametypes`: test contract trong `src/tests/` (header biên dịch độc lập, chữ ký `load_game_data`).
- `ctest -R gamedata_load`: config thu nhỏ, ca đổi mã quái "Gấu Bố", thiếu file bắt buộc.
- `gamedata_real_config`: chạy với `-DKTMBOT_SERVER_CONFIG=<resources/Config>`; không đặt thì bỏ qua.

## Điều cấm

- Không include gì trong `src/`, `app/` hay thư viện khác trong `libs/`; CMake không link `ktmbot_lib_*` khác.
- Không chứa chính sách bot, không phụ thuộc file do script test sinh ra, không có danh sách quái, NPC, map, cổng duyệt tay.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
