# Module `src/gameplay/social`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Tổ đội: tạo, mời, nhận lời, rời đội, chat theo luật. Sau này: đi theo đội trưởng, gia tộc, bang hội.

## Contract cung cấp

`make_party(policy, data)` trả `Capability` của tổ đội.

## Contract dùng

`src/gameplay/contract/ports.hpp`, `src/contract/game_io.hpp`, `src/contract/game_data.hpp`.

## Code chuyển về đây

- src/social/*
- src/worker/party_session.hpp

## Build và test riêng

- Target `ktmbot_gameplay_social` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_social` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
