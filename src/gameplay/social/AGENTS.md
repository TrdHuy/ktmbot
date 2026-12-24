# Module `src/gameplay/social`

Trạng thái: đã chuyển

## Làm gì

Tổ đội: tạo, mời, nhận lời, rời đội, chat theo luật. Sau này: đi theo đội trưởng, gia tộc, bang hội.

## Contract cung cấp

`make_party(data, ports)` trả `Capability` của tổ đội.

Config hành vi (contract `config/README.md`): Capability override `set_behavior_config` và đọc ở mỗi nhịp
`party_mode` (`off`, `lead`, `join`) và `party_partner` (tên nhân vật đồng đội, tối đa một). `off` thì `tick` trả
`idle`, không gửi gì. `lead`/`join` mà `party_partner` rỗng, `Ports::rules_dir` rỗng hoặc luật trong đó sai thì `tick`
trả `failed`, `status().reason` nêu rõ. Chưa nhận config thì `tick` trả `failed`. Đổi `party_mode`/`party_partner` giữa
chừng chỉ có hiệu lực ở phiên tổ đội sau (lần `interrupted` kế tiếp), vì `PartySession` giữ đối tác của đội đang lập.

`Ports::rules_dir`: thư mục luật tổ đội của lượt chạy QA cô lập (`party.txt`, `chat.txt`, tùy chọn `party-leave.txt`),
là dữ liệu triển khai do nơi dựng truyền vào, không phải khóa hành vi. Bộ não chưa dựng tổ đội.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`,
`libs/gametypes/src/contract/behavior_config.hpp`.

## Code chuyển về đây

- src/social/* (đã dời)
- src/worker/party_session.hpp (đã dời; `PartySession` vẫn ở namespace `ktmbot::worker`)

## Build và test riêng

- Target `ktmbot_gameplay_social` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_social` chạy test trong `tests/` của module.
- `module_gameplay_social_party`: `make_party` với config dựng từ schema và mặc định thật (`tests/behavior_fixture.hpp`,
  chép từ module khác): chưa có config, `off`, thiếu `party_partner`, thiếu hay sai `rules_dir`, đủ thì lập phiên.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
