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
- Config hành vi (contract `config/README.md`): Builder override `set_behavior_config` và đọc khóa ở mỗi quyết định từ
  bản mới nhất; kiểu, khoảng, giá trị ở `config/behavior.schema.json` và `config/behavior.default.json`, không có giá
  trị mặc định trong code. Chưa nhận config (hoặc thiếu GameData) thì `tick` trả `failed`, `join_faction` false, có lý
  do. Tham số `policy` của `make_builder` không được đọc (bỏ ở PR contract cuối, bước 8). Test dựng `BehaviorConfig`
  bằng `tests/behavior_fixture.hpp`. Khóa:

  | Khóa | Dùng ở |
  |---|---|
  | `decision_ms` | nhịp quyết định, cũng là khoảng cách giữa hai lần trả lời hội thoại (server bỏ click cách nhau dưới `DialogClickDelay` 500 ms, schema `minimum` 500) |
  | `reply_ms` | chờ server xác nhận |
  | `build_faction`, `build_branch` | phái, nhánh chỉ định khi `FactionGoal` để 0 (xem "Vào phái", "Chọn nhánh") |
  | `build_branch_auto` | cách tự chọn nhánh |
  | `build_join_via` | `item_then_npc`, `npc_only`, `item_only` |
  | `potential_auto`, `potential_mode`, `potential_single`, `potential_manual_*` | cộng điểm tiềm năng |
  | `skill_auto`, `build_skill_order` | cộng điểm kỹ năng |
- Ba quy tắc thuần, không gửi gói, để test độc lập: `eligible_factions`, `split_potential`, `plan_skill_points`
  (định nghĩa chính xác ở comment trong `build.hpp`).

## Chọn phái thử (contract KiemTheMobile#517)

Chưa cài đặt. `Builder::rank` trả các bộ Thiên Võ Đường theo ý Builder, tính bằng hàm thuần `rank_picks` với khóa `build_faction`, `build_branch`, `build_branch_auto`. Dùng đúng cách chọn của
`join_faction` nên bot thử phái nào thì cũng là phái nó sẽ tự chọn. Nhân vật giữ nguyên thì kết quả giữ nguyên qua các lần khởi động. Đang trong chuỗi thì Builder không được gọi `tick`; `faction()`
trả 0.

**Cấp đã học.** Sau bái sư, cấp server báo (45000, trường 3) gồm cả số cấp đang mượn (trường 9). Cấp đã học là trường 3 trừ trường 9; gói không có trường 9 là không mượn.
Cộng điểm và chờ xác nhận đều tính theo cấp đã học. Thiếu bước này, bot cộng xong mà không thấy cấp tăng nên thôi cộng tới khi lên cấp.

Tiêu chí xong: `tests/dojo_criteria_test.cpp`, sau cờ `KTMBOT_DOJO_CRITERIA`.

## Quy tắc (contract B3)

Dẫn chứng server ở cuối file. "Server báo" nghĩa là đọc từ `World` của ktmcore qua `io.view`, không suy từ cấp.

### Vào phái

1. Phái chỉ định là `goal.faction`, bằng 0 thì `build_faction`. `join_faction(goal)` trả false, ghi lý do, nếu:
   `faction() != 0`; đang có việc dở; phái chỉ định khác 0 mà không có trong `eligible_factions` (không tự đổi phái
   khác); nhánh chỉ định khác 0 mà phái không có; hoặc `eligible_factions` rỗng (lý do nêu giới tính và số phái đã
   xét).
2. Phái chỉ định bằng 0: chọn đều một phái trong `eligible_factions(data, sex, bag_items)` bằng `pick(n)`.
   `sex` là `RoleData.RoleSex` (trường 3 của role), `bag_items` là mã vật phẩm trong túi server báo (rỗng khi
   `build_join_via = npc_only`; `item_only` chỉ giữ phái có vật phẩm vào phái trong túi).
3. Chọn dịch vụ cho phái đó theo `build_join_via`: `item_then_npc` ưu tiên dịch vụ vật phẩm có trong túi (không phải
   đi), rồi dịch vụ NPC; `npc_only` chỉ NPC; `item_only` chỉ vật phẩm. Nhiều NPC thì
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
   Hộp thoại trả về mà không có 50003 trong `reply_ms` thì `failed` với lý do có nội dung hộp thoại. Server im lặng hẳn
   (không mở hộp thoại, không 50003; KiemTheMobile#283) thì đóng `rejected` theo trạng thái chưa có phái và làm lại từ bấm NPC;
   từ lần thứ hai mỗi lần nghỉ thêm một `reply_ms`.
6. Mất kết nối giữa chừng: `interrupted` đóng ý định là indeterminate, không gửi lại. Phiên sau đọc trường 4 của role:
   đã có phái thì xong, chưa có thì làm lại từ bước 2.

### Chọn nhánh

Server ghi nhánh ở lần cộng kỹ năng đầu (`RoleData.SubID`, trường 45 của role; cột `sub_id`) và ngắt kết nối khi 45001
có kỹ năng ngoài nhánh đó. Vì vậy nhánh server đã ghi đi trước mọi lựa chọn, kể cả `build_branch`. Chưa có (bằng 0) thì:
nhánh chỉ định là `goal.branch`, bằng 0 thì `build_branch`; khác 0 thì theo đó (phái không có nhánh đó thì báo lý do,
không cộng điểm). Nếu không chỉ định, kỹ năng chỉ thuộc một nhánh mà server báo đã có cấp cộng > 0 thì theo nhánh đó;
nếu chưa có thì theo `build_branch_auto`: `physical`/`magic` là nhánh đầu tiên có `FactionRoute::physical` đúng/sai;
phái không có loại đó, hoặc `role_id`, thì chọn theo mã nhân vật (mỗi bot một nhánh, giống nhau qua các lần khởi
động). Combat đoán nhánh cùng cách (AGENTS combat).

### Cộng điểm tiềm năng

Nhật ký chỉ nhận một ý định dở mỗi bot, nên builder chỉ mở một ý định cộng điểm mỗi lúc: đang chờ xác nhận cộng kỹ năng
thì không xin cộng tiềm năng, và ngược lại (ca 175 ngày 24/12/2026: xin `build.potential` lúc 45001 đang chờ, bị từ chối
liên tục).

Chỉ khi đã vào phái, biết nhánh và `potential_auto` bật. Điểm còn lại đọc từ báo cáo thuộc tính của server (50001, trường 1 của
`RoleAttributes`), không suy từ cấp. Có điểm thì gửi một gói 516 (`Outgoing::allocate`) với
điểm chia theo `potential_mode`, đổi sang thứ tự của `CSPropAddPoint` (Sức mạnh, Nội công, Thân pháp, Ngoại công).
Xác nhận bằng phản hồi 516 `1:<roleID>` và báo cáo 50001 sau đó có điểm còn lại giảm đúng. Phản hồi `-1` thì dừng
cộng tới khi cấp đổi, ghi lý do. Code cũ trong `attribute_session.hpp`, `journal.hpp` dùng lại được.

`potential_mode`: `weights` là `split_potential(nhánh, còn lại)` (trọng số từ `FactionAttributes.xml` theo phái và
nhánh; nhánh nội công có trọng số Sức mạnh và Thân pháp bằng 0, nhánh ngoại công có trọng số Nội công bằng 0);
`single` dồn hết vào `potential_single` (`route_main` là ô có trọng số nhánh lớn nhất, bằng nhau thì ô đứng trước);
`manual` chia theo bốn `potential_manual_*`. Cả ba dùng cùng cách chia, làm tròn của `split_potential`.

### Cộng điểm kỹ năng

Chỉ khi đã vào phái, biết nhánh và `skill_auto` bật, sau khi server báo danh sách kỹ năng (45000) có điểm kỹ năng còn
lại. Gửi một gói 45001 (`PlayAction::distribute`, nhánh và các cặp từ `plan_skill_points` trên kỹ năng nhánh xếp theo
`build_skill_order`: `route_order` giữ thứ tự `Faction.xml`; `highest_level_first` xếp `RequireLevel` cao trước;
`attack_first` xếp kỹ năng `IsDamageSkill` trước; xếp ổn định). Xác nhận bằng danh sách kỹ năng mới (45000)
có cấp tăng đúng. Server từ chối thì không gửi lại tới khi cấp đổi.

`skill_points` khác rỗng (KiemTheMobile#340) thì dùng `plan_wanted_points` thay cho `plan_skill_points`: cộng cho chiêu người quản lý chỉ định
trước, không vượt cấp họ đặt, điểm dư theo `build_skill_order`. Mọi chiêu còn lại đều đặt cấp 0 thì để dành điểm, không báo lỗi.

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
- `ctest -R module_gameplay_build` chạy test trong `tests/` của module (gồm `module_gameplay_build_impl` thử factory với
  cổng giả và từng lựa chọn của config: `build_faction`, `build_branch`, `build_branch_auto`, `build_join_via`,
  `potential_auto`, `potential_mode` cả ba cách, `skill_auto`, `build_skill_order` cả ba thứ tự, chưa nhận config).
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

## Contract luôn ở trong game (`contract/luon-trong-game`)

- Cộng điểm tiềm năng (`AttributeSession`): sau ACK 516 (hoặc hết hạn), không chờ đăng nhập lại để lấy "profile
  phiên mới". Gửi lại truy vấn profile của chính role (50001, như lúc đầu) trong cùng phiên và đóng ý định bằng báo
  cáo đó (`confirmed` nếu điểm còn lại và chỉ số khớp kế hoạch, không thì `rejected`/indeterminate, không bao giờ gửi
  lại 516). Log `b3-attributes=PASS ... evidence=server-profile`. Client làm mới bảng điểm sau kết quả cộng điểm
  (`PlayZone_Network.cs:640-657`).
- Vào phái: xác nhận bằng 50003 của đúng role trong phiên; bỏ bước `Stage::reconcile` chờ phiên mới. Không thấy 50003
  trong hạn thì đóng indeterminate, chọn lại từ bước chọn phái ở nhịp sau theo snapshot role (thẻ 4).
- Builder không trả `reload`. Tiêu chí: test bảo vệ `tests/in_game_guard_test.py`; `builder_test.cpp` cập nhật ca cộng
  điểm và vào phái: xác nhận cùng thế hệ kết nối.
