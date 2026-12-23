# Module `src/gameplay/social`

Trạng thái: đã chuyển

## Làm gì

Tổ đội: tạo, mời, nhận lời, rời đội, chat theo luật. Sau này: đi theo đội trưởng, gia tộc, bang hội.

## Contract cung cấp

`make_party(policy, data)` trả `Capability` của tổ đội.

Khóa chính sách: `party.mode` (`lead` hoặc `join`), `party.partner` (tên nhân vật đồng đội), `party.resources_dir` (thư mục có `party.txt`, `chat.txt`, tùy chọn `party-leave.txt`). Thiếu hoặc sai khóa thì Capability trả `failed` và `status().reason` nêu rõ.

## Contract dùng

`libs/capabilities/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/social/* (đã dời)
- src/worker/party_session.hpp (đã dời; `PartySession` vẫn ở namespace `ktmbot::worker`)

## Build và test riêng

- Target `ktmbot_gameplay_social` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_social` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
