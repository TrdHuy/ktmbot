# Thư viện `libs/gametypes`

Trạng thái: contract đã dời (refactor/libs). Module trong `src/` còn include qua file chuyển tiếp `src/contract/*.hpp`.

## Làm gì

Kiểu dữ liệu và interface dùng chung cho nhiều module (architecture §8 quy tắc 5, 9): dữ liệu game đọc từ config server (`GameData`, `QuestDef`, `MapInfo`, `Point`...), mô tả gói tin và kết quả (`ProtocolRequest`, `ProtocolOutcome`), trạng thái quan sát (`ObservedStateView`), năng lực và bộ não (`Capability`, `Brain`, `GameIo`), hành vi và hoạt động của bot (`Behavior`, `Activity`), ngân sách gửi (`WorkerBudget`).

Thư viện chỉ có contract, không có phần cài đặt.

## Contract cung cấp

`src/contract/`: `common.hpp`, `protocol.hpp`, `state.hpp`, `budget.hpp`, `behavior.hpp`, `activity.hpp`, `capability.hpp`, `game_io.hpp`, `game_data.hpp`. Namespace giữ là `ktmbot::contracts`.

Include bằng đường tương đối tới `libs/gametypes/src/contract/<file>`.

## Dùng thư viện

Không dùng thư viện nào khác; chỉ ktmcore và thư viện chuẩn.

## Build và test riêng

- Target `ktmbot_lib_gametypes` (INTERFACE, chỉ `src/contract/` public).
- `ctest -R lib_gametypes`: `src/tests/contract_test.cpp`, mọi header biên dịch độc lập và giữ đúng giá trị đã chốt.

## Điều cấm

- Không include gì trong `src/` hay `app/` của dự án.
- Không có logic chơi game, chính sách bot hay danh sách thực thể game duyệt tay.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
