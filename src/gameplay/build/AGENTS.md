# Module `src/gameplay/build`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Phát triển nhân vật: vào phái, chọn nhánh, cộng điểm tiềm năng và điểm kỹ năng. Mọi phái, nhánh, trọng số, kỹ năng và
dịch vụ vào phái tra `GameData` lúc chạy (`factions()`, `skill()`, `services(join_faction)`); không có bảng phái,
NPC hay vật phẩm viết tay, không ghim SHA (architecture §7). Server đổi phái, NPC Chưởng Môn hay Túi Tân Thủ thì nạp
lại config là bot chạy theo.

## Contract cung cấp

`contract/build.hpp`:

- `make_builder(policy, data, ports)` trả `Builder` (`libs/gametypes/src/contract/ports.hpp`).
  `Ports{mover, clicks, pick}`: `clicks` là `ClickClock` chung của bộ não (null thì không dùng dịch vụ vật phẩm),
  `pick` là nguồn ngẫu nhiên (trống thì dùng nguồn của hệ thống).
- Khóa chính sách: `decision_ms` (500–60000, cũng là khoảng cách giữa hai lần trả lời hội thoại vì server bỏ click
  cách nhau dưới `DialogClickDelay` 500 ms) và `reply_ms` (1000–60000). Sai thì `tick` trả `failed`, `join_faction` false.
- Ba quy tắc thuần, không gửi gói, để test độc lập: `eligible_factions`, `split_potential`, `plan_skill_points`
  (định nghĩa chính xác ở comment trong `build.hpp`).

## Quy tắc (contract B3)

Dẫn chứng server ở cuối file. "Server báo" nghĩa là đọc từ `World` của ktmcore qua `io.view`, không suy từ cấp.

### Vào phái

1. `join_faction(goal)` trả false, ghi lý do, nếu: `faction() != 0`; đang có việc dở; `goal.faction > 0` mà phái đó
   không có trong `eligible_factions`; hoặc `eligible_factions` rỗng (lý do nêu giới tính và số phái đã xét).
2. `goal.faction = 0`: chọn đều một phái trong `eligible_factions(data, sex, bag_items)` bằng `pick(n)`.
   `sex` là `RoleData.RoleSex` (trường 3 của role), `bag_items` là mã vật phẩm trong túi server báo.
3. Chọn dịch vụ cho phái đó: ưu tiên dịch vụ vật phẩm có trong túi (không phải đi), rồi dịch vụ NPC; nhiều NPC thì
   để `Mover` đi (Mover tự chọn đường ít chặng). Bỏ dịch vụ có `min_level` lớn hơn cấp hiện tại. Thiếu ô trống
   (`free_slots`) thì trả lý do `túi cần N ô trống`, không tự vứt đồ.
4. Gửi đúng chuỗi gói, mỗi gói ghi ý định trước qua `io.start` (capability `build.join_faction`, có side effect):
   - vật phẩm: chờ `clicks->ready`, dùng vật phẩm (160, `Outgoing::use`), `clicks->note`; chờ hộp thoại vật phẩm
     (50030); trả lời từng lựa chọn trong `selections` rồi `faction_selection_base + phái` bằng
     `World::dialog_reply` (50031), mỗi lần chờ hộp thoại mới mở;
   - NPC: `Mover::go` tới `NpcSpot` của NPC trên `map` (sai số dưới 400 đơn vị, server từ chối xa hơn), bấm NPC
     (50004, `PlayAction::talk`), chờ hộp thoại NPC (50005), trả lời `selections` bằng `World::dialog_reply` (50006).
5. Xác nhận: gói 50003 (`RoleFactionChanged`) của đúng role có `FactionID` khác 0, hoặc role của phiên mới (104)
   có trường 4 khác 0. Khi đó `tick` trả `done`, `faction()` trả phái mới, ghi `io.finish` confirmed.
   Hộp thoại trả về mà không có 50003 trong `reply_ms` thì `failed` với lý do có nội dung hộp thoại.
6. Mất kết nối giữa chừng: `interrupted` đóng ý định là indeterminate, không gửi lại. Phiên sau đọc trường 4 của role:
   đã có phái thì xong, chưa có thì làm lại từ bước 2.

### Chọn nhánh

Server không lưu nhánh cho người chơi (`KPlayerFaction` bỏ qua `routeID`), nên nhánh do bot giữ ổn định:
`goal.branch > 0` thì theo đó; nếu không, kỹ năng chỉ thuộc một nhánh mà server báo đã có cấp cộng > 0 thì theo nhánh
đó; nếu chưa có, chọn `routes[role_id % routes.size()]` (mỗi bot một nhánh, giống nhau qua các lần khởi động).

### Cộng điểm tiềm năng

Chỉ khi đã vào phái và biết nhánh. Điểm còn lại đọc từ báo cáo thuộc tính của server (50001, trường 1 của
`RoleAttributes`), không suy từ cấp. Có điểm thì gửi một gói 516 (`Outgoing::allocate`) với
`split_potential(nhánh, còn lại)`, đổi sang thứ tự của `CSPropAddPoint` (Sức mạnh, Nội công, Thân pháp, Ngoại công).
Xác nhận bằng phản hồi 516 `1:<roleID>` và báo cáo 50001 sau đó có điểm còn lại giảm đúng. Phản hồi `-1` thì dừng
cộng tới khi cấp đổi, ghi lý do. Code cũ trong `attribute_session.hpp`, `journal.hpp` dùng lại được.

Nhánh nội công có trọng số Sức mạnh và Thân pháp bằng 0 nên chỉ cộng Ngoại công và Nội công; nhánh ngoại công có
trọng số Nội công bằng 0. Trọng số lấy từ `FactionAttributes.xml` theo phái và nhánh.

### Cộng điểm kỹ năng

Chỉ khi đã vào phái và biết nhánh, sau khi server báo danh sách kỹ năng (45000) có điểm kỹ năng còn lại. Gửi một gói
45001 (`PlayAction::distribute`, nhánh và các cặp từ `plan_skill_points`). Xác nhận bằng danh sách kỹ năng mới (45000)
có cấp tăng đúng. Server từ chối thì không gửi lại tới khi cấp đổi.

### Nhịp và ưu tiên

- Mỗi nhịp gửi tối đa một gói. Không cộng điểm khi đang có hộp thoại mở hoặc đang vào phái.
- `status().busy` đúng khi đang giữa hội thoại vào phái hoặc chờ server xác nhận một gói đã gửi.
- Lý do (`status().reason`) bằng tiếng Việt, nêu phái và nhánh đã chọn, ví dụ `vào phái Cái Bang (ngẫu nhiên 3/9),
  nhánh Chưởng Cái (nội công)`.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `game_io.hpp`, `game_data.hpp`.

## Tiêu chí xong của PR cài đặt

- `tests/b3_criteria_test.cpp` đạt; bỏ điều kiện `KTMBOT_B3_CRITERIA` trong `CMakeLists.txt` để test chạy mặc định.
- `tests/builder_test.cpp` viết lại theo quy tắc trên với cổng giả: nhân vật nam, `pick` cố định, có Túi Tân Thủ thì
  gửi 160 rồi 50031 với lựa chọn `1` và `100 + phái`; không có túi thì giao `Mover` mục tiêu NPC Chưởng Môn rồi gửi
  50004, 50006; 50003 của đúng role thì `done`; mất kết nối thì indeterminate, không gửi lại; có điểm tiềm năng thì
  gửi một gói 516 đúng `split_potential`.

## Code chuyển về đây

- src/gameplay/build/*
- src/gameplay/skills/* (đã dời sang `plan.hpp`, `core_plan.hpp`)
- src/gameplay/progression/* (đã dời sang `model.hpp`, `journal.hpp`, `core_snapshot.hpp`, `README.md`)
- src/worker/attribute_session.hpp
- logic vào phái và cộng điểm kỹ năng của PR #17 (chưa merge)

## Build và test riêng

- Target `ktmbot_gameplay_build` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_build` chạy test trong `tests/` của module (gồm `module_gameplay_build_impl` thử factory với cổng giả).
- `-DKTMBOT_B3_CRITERIA=ON` thêm `module_gameplay_build_b3_criteria` (tiêu chí xong B3).

## Dẫn chứng server

- `GameServer/VLTK/Logic/Manager/Player/KTPlayerManager_API_RoleAttributes.cs:37-71`: `JoinFaction` từ chối khi
  `nSexLimit != -1` và khác `RoleSex`, gửi `NotificationFactionChanged` (50003).
- `VLTK/Entities/Faction/KFaction.cs:85,106`: `nSexLimit` đọc từ `Gender` của `Faction.xml` (0 nam, 1 nữ, -1 mọi).
- `VLTK/Core/Player/KPlayer_Events.cs:1063-1066`: đổi phái thì cập nhật nhiệm vụ loại 9; `Core/Task/TaskManager.cs:398`
  và `LuaScripts/Task/GiaNhapMonPhai.lua`: nhận nhiệm vụ 136 khi đã có phái thì xong ngay.
- `VLTK/Network/KT_TCPHandler_RoleFightProperties.cs:30-92`: gói 516 kiểm điểm còn lại, trả `1:<roleID>` hoặc `-1`.
- `VLTK/Network/KT_TCPHandler_Skill.cs:136-300`: gói 45001, trần cấp `RequireLevel + MaxSkillLevel - 1`.
- `VLTK/Network/KT_TCPHandler_NPCAndItem.cs:99`: NPC xa hơn 400 thì không mở hội thoại.
- `VLTK/Entities/Setting/KPlayerSetting.cs:439-442`: server chỉ dùng dòng đầu của phái (SubID 0) cho chỉ số gốc;
  dòng theo SubID là trọng số cộng điểm của nhánh.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số. Không có bảng phái, nhánh, NPC, vật phẩm
viết tay; không hiểu dữ liệu thì dừng với lý do, không đoán.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
