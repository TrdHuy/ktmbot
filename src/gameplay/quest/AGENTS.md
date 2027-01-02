# Module `src/gameplay/quest`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Một routine tự làm chính tuyến theo dữ liệu: đọc danh sách nhiệm vụ từ GameData, nhận, làm mục tiêu theo TaskType bằng handler chung, trả và nhận thưởng. Không có code riêng cho từng nhiệm vụ; TaskType chưa hỗ trợ thì dừng và báo rõ.

## Contract cung cấp

`make_main_quest(data, ports)` trả `Activity` có id `main_quest`; `supported(target)` cho test độ phủ. Nhiệm vụ thu thập giao `Ports::gatherer` (contract hái vật).
`make_army(data, ports)` trả `Activity` id `army` (Nghĩa Quân), `army_supported(target)` (contract B5, mục dưới).
`make_pirate(data, ports)` trả `Activity` id `pirate` (Hải Tặc), `pirate_supported(target)` (contract Hải Tặc, mục dưới).
`make_firm(data, ports)` trả `Activity` id `firm` (Thương Hội), hàm thuần ở `contract/firm.hpp` (contract KiemTheMobile#388, mục "Thương Hội").

Nghĩa Quân và Hải Tặc dùng chung khung nội bộ `daily_quest.hpp` (`DailyQuest`): tra nhiệm vụ theo loại, về NPC, mở hội thoại, nhận,
trả, hủy, chờ server xác nhận, giao Hunter, tạm thôi. Lớp con chỉ giữ luật riêng: đọc chữ hội thoại, chọn mục, làm mục tiêu. Số đo sức
mạnh và các lần thua của Hải Tặc ở `pirate_fight.hpp`. Lựa chọn hội thoại chỉ gửi khi đã hơn 600 ms từ lựa chọn trước hoặc lần báo
EXP gần nhất, vì server bỏ im lặng lựa chọn tới trong 500 ms Mốc tính từ lúc thấy server làm xong lựa chọn trước (chưa thấy thì từ
lúc gửi). Hết `reply_ms` mà trạng thái server chưa đổi sau lệnh nhận hoặc hủy thì mở lại hội thoại một lần; trượt hai lần liền mới tạm
thôi (KiemTheMobile#316).

Config hành vi (contract `config/README.md`): quest override `set_behavior_config` và đọc khóa ở mỗi quyết định từ
bản mới nhất; kiểu, khoảng, giá trị ở `config/behavior.schema.json` và `config/behavior.default.json`, không có giá trị
mặc định trong code. Khóa: `quest_max_completed` (0 là không giới hạn), `npc_probe_attempts` (0 là không dò),
`npc_probe_radius`, `decision_ms`, `reply_ms`, `arrival_tolerance`. Vào phái giao Builder `join_faction({0, 0})`: phái
và nhánh do Builder đọc từ `build_faction`, `build_branch` (AGENTS build). Bật tắt hoạt động (`activity_main_quest`) do
bộ não đọc rồi gọi `set_active`. Chưa nhận config thì `tick` trả `failed` với lý do rõ. Test dựng `BehaviorConfig` bằng
`tests/behavior_fixture.hpp`.

Dùng vật phẩm theo dịch vụ `consume` của GameData, chế đồ qua `Ports::crafter` (B4). Danh sách nhiệm vụ dựng từ `GameData::main_line()`/`quest()`: điều kiện (`max_level`, `sex`, `faction`, `prev`), vật phẩm mục tiêu (`target_items`), vị trí (`target_pos`), câu đố (`question`) và thưởng (`reward`) đều từ `QuestDef`. Trước khi trả kiểm túi đủ chỗ (`reward_capacity`); trả xong chỉ xác nhận khi exp, bạc, bạc khóa, vật phẩm về đúng `reward` (`rewards_observed`). Click vật phẩm theo `Ports::clicks`. `focus()` báo nhiệm vụ đang làm cho sống sót. Vết `dialog` qua `GameIo::trace`. Cài đặt `main_quest.cpp`; log `main-step=`, `main-task=`, `main-quest=BLOCKED reason=`, `main-quest=PASS`.

### Hết hạn chờ (KiemTheMobile#283)

Server im lặng tới hết hạn ở một bước chính tuyến thì không dừng bot: đóng `indeterminate` để bộ não đối chiếu (`judge_live`), log
`main-step=TIMEOUT`, rồi mở lại hội thoại từ đầu theo danh sách nhiệm vụ server đang báo, không trả lời hội thoại cũ. Lần đầu làm lại
ở nhịp kế; vẫn im lặng thì mỗi lần nghỉ thêm một `reply_ms`. Server đã báo xong nhiệm vụ mà thưởng không khớp `QuestDef` tới hết hạn
thì tính là đã trả, biên nhận ghi `rewards=not-as-configured`.

### Nhường chỗ khi chưa có việc (KiemTheMobile#316)

`ready(io)` của chính tuyến sai khi:

- không có nhiệm vụ nào đang làm và nhiệm vụ kế chưa nhận được (`main_goal`: cấp, phái, giới tính). Tính lại từ trạng thái server mỗi lần hỏi, nên
  lên cấp là đúng lại ngay;
- có nhiệm vụ nhưng đứng chờ quá `reply_ms` mà không làm được gì (không có đường tới NPC, Hunter hay Buyer từ chối, không thấy NPC...): tạm thôi, log
  `main-quest=PAUSE`. Lần đầu nghỉ hai `reply_ms`, mỗi lần sau gấp đôi, tối đa 16 lần. Đổi nhiệm vụ hoặc lên cấp thì xét lại ngay; xác nhận được một
  bước thì đếm lại từ đầu. Bãi duy nhất bị quái khác chắn đòn (KiemTheMobile#276) cũng đi đường này: Hunter từ chối kèm lý do, hoạt động khác
  được chạy, hết hạn nghỉ thì săn lại dù sức mạnh không đổi. Test: `src/gameplay/tests/blocked_quest_test.cpp`.

Phiên chưa gửi danh sách nhiệm vụ, đang làm dở một thao tác, hoặc chỉ chờ một khoảng có hạn (túi sau đăng nhập, nhịp bấm), thì vẫn `ready`. Không hoạt động nào được chọn thì `status` nêu lý do thật
(ví dụ `next task conditions not met`), không phải "activity switched off". Test: `tests/idle_test.cpp`.

### Nhiệm vụ vào phái (TaskType 9, contract B3)

`supported(QuestTarget::join_faction)` trả true. Handler chung, không riêng nhiệm vụ 136:

- `Ports::builder.faction() != 0`: không gọi builder; server tự tính tiến độ khi nhận (`TaskManager.cs:398`,
  `Task/GiaNhapMonPhai.lua`) hoặc khi đổi phái (`KPlayer_Events.cs:1066`), chờ tiến độ rồi trả như mọi nhiệm vụ.
- Chưa có phái: gọi `builder.join_faction({0, 0, "nhiệm vụ <id>"})` một lần (phái ngẫu nhiên theo giới tính, Builder
  tự chọn); false thì `main-quest=BLOCKED reason=<builder.status().reason>`. Trong lúc builder làm, quest không gửi
  gói và không mở hội thoại; `focus()` vẫn báo nhiệm vụ.
- Builder `done` và server báo tiến độ đủ thì trả ở `finish_npc` như thường. Builder `failed` thì quest dừng với lý do
  của builder.
- Tiêu chí xong: `tests/main_quest_test.cpp` đổi kiểm `supported(join_faction)` thành true, thêm ca builder giả nhận
  việc rồi báo phái, quest trả nhiệm vụ không gửi gói nào trong lúc chờ.

### Mua, dùng vật phẩm, chế đồ (contract B4)

- Bỏ khóa `item-use`: vật phẩm mục tiêu có script thì dùng qua dịch vụ `services(consume)` có `item` đó (lựa chọn
  `selections`), click theo `Ports::clicks`. Không có dịch vụ thì `BLOCKED reason=no consume service for item <id>`.
  Dịch vụ `selections` rỗng (dùng thẳng, không hội thoại) và chỗ dùng: mục "Dùng vật phẩm tại chỗ" bên dưới.
- Mua vật phẩm nhiệm vụ: `PurchaseGoal{item}` qua Buyer; nếu `QuestDef` có NPC đích thì điền `npc` để Buyer lọc
  `offers`.
- Nhiệm vụ chế (TaskType 10, chính tuyến 144–157): `supported(QuestTarget::crafting)` true; gọi
  `crafter->craft({target_item, target_count, "nhiệm vụ <id>"})`, chờ `count_in_bag` đủ rồi trả. `Ports::crafter`
  nullptr thì `BLOCKED reason=chưa có Crafter`.
- Tiêu chí xong: test quest có Crafter giả: nhiệm vụ chế gọi `craft` đúng vật phẩm và số lượng, trả khi túi đủ;
  `grep -rn "item-use" src/gameplay/quest` rỗng.

### Nhiệm vụ thu thập (TaskType 7, contract hái vật)

Ca chạy thật: bot dừng ở chính tuyến 199 "Địa Căn Thảo 2/2" (`TargetType="7" TargetNPC="1552" TargetMapCode="55"
PropsName="2504" TargetNum="5"`, `SystemTasks.xml:103`) vì `supported_main_target(7)` sai. Chính tuyến hiện có 16
nhiệm vụ loại này (199, 272–275, 321, 393, 394, 413, 432, 436, 467, 471, 475, 479, 533); danh sách chỉ để đối chiếu,
code tra `QuestDef` lúc chạy. `supported(QuestTarget::collect)` trả true. Handler chung, không riêng nhiệm vụ nào:

- Nhận và trả qua hội thoại như mọi nhiệm vụ. `Ports::gatherer` nullptr thì khi đang làm mà chưa đủ tiến độ:
  `main-quest=BLOCKED reason=chưa có Gatherer`.
- Cần đúng một vật phẩm mục tiêu (`target_items` một món, như mua và chế); khác thì
  `BLOCKED reason=collect task needs exactly one target item`.
- Đang làm, chưa đủ tiến độ: giao `gatherer->gather({target_map > 0 ? target_map : 0, target_id, item, target_count,
  "nhiệm vụ <id>"})`. false thì `BLOCKED reason=gather refused: <gatherer.status().reason>`. Trong lúc Gatherer làm,
  quest tick Gatherer mỗi nhịp (như Hunter, Crafter), không tự gửi gói, không gọi Mover. Gatherer `failed` thì quest
  `failed` với lý do `gather: <lý do>`. Gatherer `done` hoặc `idle` thì chờ server báo tiến độ
  (server đặt tiến độ bằng số món trong túi 200 ms sau khi hái xong, `ProcessTask.cs:856-893`); vẫn chưa đủ mà
  Gatherer rảnh thì giao lại ở quyết định sau.
- Đủ tiến độ (`progress >= target_count`): `gatherer->stop()`, về `finish_npc` trả như nhiệm vụ 2, 5: trước khi trả kiểm
  túi có đủ `target_count` món (server xóa đúng số đó khi trả, `ProcessTask.cs:1626-1640`), và `rewards_observed` tính
  cả phần bị xóa.
- Tắt hoạt động (`set_active(false)`) thì `gatherer->stop()`. `focus()` báo nhiệm vụ thu thập như mọi nhiệm vụ.
- Tiêu chí xong: `tests/gather_criteria_test.cpp` (CTest `module_gameplay_quest_gather`): Gatherer giả nhận đúng mục tiêu của nhiệm vụ 199 một lần, quest
  không gửi gói khi chờ, đủ tiến độ thì dừng Gatherer và về NPC trả, thiếu Gatherer hoặc Gatherer từ chối thì chặn rõ;
  `main_quest_test.cpp` kiểm thêm `supported(collect)`.

### Dùng vật phẩm tại chỗ (TaskType 4, contract `contract/dung-vat-pham-tai-cho`)

Ca chạy thật (KiemTheMobile#238): bot nhận chính tuyến 236 "Tâm Pháp Mật Tịch 3/9" (`TargetType="4" TargetMapCode="63"
PropsName="1702" TargetNum="1" TargetPos="-1|-1"`, NPC nhận/trả 493 Đường Phi, `SystemTasks.xml:140`) rồi đứng yên với
`main-quest=BLOCKED reason=no consume service for item 1702`: Trang Sách (`TrangSach.lua`, ScriptID 200075) bị xóa ngay
trong `:OnUse`, không qua hội thoại, nên không có dịch vụ consume B4. Chính tuyến hiện có 2 nhiệm vụ loại này (112
"Đốt Pháo" dùng Pháo Hoa 296 qua hội thoại, 236); danh sách chỉ để đối chiếu, code tra `QuestDef` và
`services(consume)` lúc chạy. Người chơi thật: bấm dòng nhiệm vụ để tự đi tới chỗ dùng, rồi bấm dùng vật phẩm trong túi
(gói 160 `CS_SprUseGoods`, `PlayZone_UI_Bag.cs:65-90`); client không kiểm vị trí, server cũng không
(`ProcessTask.cs:1283-1287` tính mà không dùng). Handler chung, không riêng nhiệm vụ nào:

- Chỗ dùng (như client, `KTGlobal_Quest.cs:1016-1029, 1122-1136`): `target_pos` có và `target_map > 0` thì điểm đó trên
  `target_map`; `target_pos` có mà `target_map <= 0` thì `BLOCKED reason=use position needs a map` (không đoán).
  Không có `target_pos` thì chỗ đặt `finish_npc`, cùng luật tìm NPC như khi trả (map hiện tại trước, không thì chỗ ít
  chặng cổng nhất). Chưa tới (xa hơn `arrival_tolerance`) thì giao `Mover`, `why` = `task=<id> npc=<finish_npc>` (có
  `target_pos` thì `task=<id> use=<x>,<y>`); quest không tự gửi gói đi.
- Tới nơi: kiểm như B4 (map cho dùng, không cấm món, cấp ≥ `min_level`, túi có đúng một dòng món đó). Dịch vụ consume
  của món:
  - `selections` rỗng: ghi ý định `main.quest.use-item` rồi gửi 160 một lần theo `Ports::clicks`, không chờ hội thoại
    vật phẩm.
  - một lựa chọn: như B4 (chờ hộp thoại vật phẩm 50030 rồi chọn).
  - nhiều lựa chọn hoặc không có: `BLOCKED` như B4.
- Xác nhận (`confirmed`): server báo tiến độ của đúng `db_id` nhiệm vụ tăng 1 (139), túi bớt một món và đúng dòng đã dùng
  biến mất. Log `main-step=CONFIRMED task=<id> kind=use-item`. Hết hạn ý định (`2 * reply_ms`) mà chưa đủ bằng chứng thì
  làm như mọi bước chính tuyến (mục "Hết hạn chờ"); mất kết nối thì `indeterminate`, không gửi lại.
- `target_count` > 1: mỗi lần dùng là một ý định riêng, lặp tới khi server báo đủ. Đủ tiến độ thì về `finish_npc` trả
  như mọi nhiệm vụ (nhiệm vụ 236 trả ở chính Đường Phi, nhận tiếp 237).
- Không thêm khóa hành vi: dùng `arrival_tolerance`, `decision_ms`, `reply_ms` và nhịp click chung.
- Tiêu chí xong (đã cài đặt, đã bỏ cờ `KTMBOT_USE_ITEM_CRITERIA`, chạy ở mọi lần build):
  - `tests/use_item_criteria_test.cpp` (CTest `module_gameplay_quest_use_item`), GameData giả chép đúng số của nhiệm vụ 236
    và dịch vụ consume rỗng của 1702: bot ở xa trên map 63 thì Mover đi tới (6399, 5149) của 493; ở map khác thì Mover đi
    sang map 63; tới nơi thì gửi đúng một 160, không chờ hội thoại; server báo tiến độ 1 và túi mất dòng thì xác nhận, không
    gửi 160 nữa và về Đường Phi trả; không có dịch vụ thì chặn như cũ; có `target_pos` thì đi tới điểm đó thay vì NPC;
    `target_pos` không có map thì chặn rõ.
  - `tests/use_item_real_config_test.cpp` (CTest `module_gameplay_quest_use_item_real_config`, chạy với
    `-DKTMBOT_SERVER_CONFIG=<resources/Config>`, không đặt thì bỏ qua): GameData nạp từ config thật, bot cấp 34 có phái
    đứng cạnh Đường Phi, nhiệm vụ 236 tiến độ 0, túi có một Trang Sách: gửi 160; server báo tiến độ 1 và túi mất dòng thì
    `main-step=CONFIRMED task=236 kind=use-item`.

### Nghĩa Quân (contract B5)

`make_army(data, ports)` trả `Activity` id `army`: nhiệm vụ lặp hằng ngày ở NPC Nghĩa Quân. Cùng `Ports` với chính tuyến,
cùng bộ quan sát gói nhiệm vụ (125 nhận, 139 tiến độ, 156 trả) và hội thoại NPC (50004, 50005, 50006). Không có code
riêng cho từng nhiệm vụ hay NPC.

Server (khảo sát `ktmbot-gs/GameServer/KiemThe` commit `c0f5a92`, config `ktmbot-qa/bundle/resources`):

- Nhiệm vụ: `SystemTasks.xml` có `TaskClass="2"` (`TaskClasses.NghiaQuan`, `Logic/Enumeration.cs:152`), server lọc khi
  nạp (`Core/Task/TaskManager.cs:386-388`). Config hiện tại: 151 nhiệm vụ 7000–7389, 139 giết quái (TargetType 1),
  12 chế đồ (TargetType 10, nộp 2 vật phẩm `PropsName`); mọi nhiệm vụ `SourceNPC = DestNPC = 3573` (Bao Vạn Đồng,
  đặt ở 15 map thành thị, thôn trong `MapConfig/*/npcs.xml`), không có `Taskaward`, không ràng buộc giới tính, phái.
  Bot không ghi các số này vào code: mọi thứ tra `GameData::quests_of_kind(int(QuestKind::army))` lúc chạy.
- Bấm NPC (50004): server chặn theo `npc.ResID == 3573` trước khi chạy Lua (`Network/KT_TCPHandler_NPCAndItem.cs:102-112`).
  Có nhiệm vụ để nhận hoặc đang làm thì mở hội thoại `GetNpcDataQuest`, không thì chỉ mở bảng thông tin không có lựa
  chọn (`GetInfoArmyTask`, `TaskDailyArmyManager.cs:343-364`).
- Lựa chọn hội thoại là hằng của server (`TaskDailyArmyManager.cs:298-331`, xử lý ở `QuestArmyProsecc` :768-823):
  1 Tiếp nhận (chưa có nhiệm vụ), 2 Hoàn Thành (đủ tiến độ), 31 Hoàn Thành Nhanh (trừ 300 đồng, `:528-532, 612`),
  3 Hủy (đang làm, chưa xong), 4 Thông tin, 5 Ngày mai quay lại. Bot chỉ chọn lựa chọn server thật sự đưa ra trong
  hội thoại vừa mở; **không bao giờ chọn 31**.
- Nhận được khi: cấp ≥ 20, đã vào phái, hôm nay chưa đủ 50 nhiệm vụ, không có nhiệm vụ Nghĩa Quân khác, cấp trong
  `MinLevel..MaxLevel` (`CanTakeNewTask`, `:149-238`; `AppcepTask` `:825-1003`). Nhiệm vụ được giao là ngẫu nhiên trong
  các nhiệm vụ hợp cấp, đổi khi đăng nhập, lên cấp, trả hoặc hủy (`GiveTaskArmyDaily` `:1011-1076`;
  `KT_TCPHandler_Core.cs:632-638`, `KPlayer_Events.cs:1133`). Hội thoại không ghi mã nhiệm vụ: bot biết nhiệm vụ sau
  khi nhận (gói 125).
- Trả (`CompleteTask` `:633-766`): server kiểm tiến độ đủ, với chế đồ đếm `PropsName` trong túi (`:672-685`); thưởng
  `Experienceaward`, `BacKhoa`, danh vọng `Point2` (`ProcessTask.cs:410-441`), thêm thưởng mốc khi chuỗi liên tiếp đạt
  10-20-30-40-50 (`ProcessTask.cs:445-473`).
- Hủy (`:780-799`, `CancelTask` `:427-473`): xóa nhiệm vụ (139 tiến độ -1), giao nhiệm vụ khác ngay. Không thu phí; đếm
  số lần hủy tới 5, lần thứ sáu trở đi đặt chuỗi liên tiếp về 0. Lựa chọn 3 luôn có khi nhiệm vụ chưa xong (`:308-311`), không xét số lần đã hủy,
  nên hủy được không giới hạn; con số trong chữ dừng ở 5/5.
- Số đã làm, số lần hủy hôm nay chỉ có trong chữ của hội thoại: "Tổng nhiệm vụ đã hoàn thành : N/50" và "Số lần hủy còn
  lại :C/5" (`:290`; C thật ra là số lần đã hủy). Đặt lại khi sang ngày theo giờ máy chủ (`KTLogic.cs:1133-1152`, gọi mỗi
  nhịp ở `ClientManager.cs:4327`; đăng nhập sau một ngày ở `KTLogic.cs:800-830`).

Hành vi:

- `ready(io)`: có config hành vi, `quests_of_kind` không rỗng, cấp role (RoleData 5) nằm trong
  khoảng `min(min_level)..max(max_level)` của các nhiệm vụ đó (0 là không giới hạn trên), role đã có phái (RoleData 4
  khác 0, luật server `:185`, `:849`), và không trong thời gian tạm thôi (dưới). Đang có nhiệm vụ Nghĩa Quân dở (125/139
  của nhiệm vụ có `kind == army`) thì vẫn `ready` để làm tiếp, trừ khi đang tạm thôi vì skip. Không xét `set_active`: bộ não tắt hoạt
  động khi chọn việc khác rồi hỏi lại `ready`, xét thì hoạt động không bao giờ được chọn lại.
- Đi tới NPC: NPC là `accept_npc` (nhận) hoặc `finish_npc` (trả, hủy) của nhiệm vụ; vị trí `npcs(code)`, chọn chỗ ít chặng
  cổng nhất mà cấp vào được như chính tuyến; giao `Mover`, rồi bấm NPC (50004) khi thấy actor đúng mã.
- Đọc hội thoại 50005 của đúng actor: N, C từ chữ như trên. Không đọc được thì N, C là "chưa rõ".
- Chưa có nhiệm vụ: có lựa chọn 1 thì nhận (50006 lựa chọn 1), trừ khi `army_max_per_day > 0` và N ≥ `army_max_per_day`
  (N chưa rõ cũng không nhận, log lý do). Không có lựa chọn 1 thì tạm thôi (server hết lượt hoặc chưa đủ điều kiện).
- Có nhiệm vụ T (`QuestDef` từ `quest(T)`): làm theo loại, như chính tuyến:
  - `kill_monster`: `Hunter::hunt({target_map > 0 ? target_map : 0, target_id, target_count, 0, 0, "army <T>"})`;
    `monster_drop`: như chính tuyến (`drop_item`, `drop_count`).
  - `crafting`: khi `army_craft` bật và có `Ports::crafter`: `craft({target_items[0].item, target_count, "army <T>"})`, xong
    chờ server báo tiến độ đủ (139) như chính tuyến rồi về trả (server đếm túi khi trả). Nhiều món trong `PropsName` thì
    không làm được.
  - Hunter đã nhận săn mà sau đó từ chối, không phải vì quái quá sức (mọi bãi đang bị quái khác chắn đòn, KiemTheMobile#276): lần đầu tạm thôi, giữ
    nhiệm vụ. Thử lại mà vẫn không thêm con nào thì mới là không làm được.
  - Không làm được: `army_supported(target)` sai, Hunter hoặc Crafter từ chối (lý do của con), `army_craft` tắt với
    nhiệm vụ chế đồ, hoặc không có NPC/đường tới được.
- Cấp nhân vật ra ngoài `min_level`-`max_level` của nhiệm vụ đang làm (lên cấp giữa chừng) cũng là không làm được, vì server không tính tiến độ
  (`IsTaskValid`, `ProcessTask.cs:87-97`). Hải Tặc cũng vậy.
- Không làm được thì theo `army_unfit` (contract KiemTheMobile#327):
  - `cancel_any`: về NPC, chọn 3 nếu server đưa ra, chờ 139 tiến độ -1 của đúng `db_id` rồi nhận nhiệm vụ mới. Không xét C, kể cả khi C chưa rõ
    hay đã 5/5. Hủy liền `army_cancel_row_max` lần mà chưa trả xong nhiệm vụ nào thì tạm thôi, giữ nhiệm vụ; hết `army_recheck_ms` thì đếm lại từ
    0. Trả xong một nhiệm vụ cũng về 0. Số đếm này là của bot, chỉ có trong phiên; config mới cũng đưa về 0.
  - `cancel`: như trên nhưng chỉ khi C đã đọc được và C < `army_cancel_max`. Hết lượt hoặc C chưa rõ thì tạm thôi, giữ nhiệm vụ.
  - `skip`: tạm thôi, giữ nhiệm vụ.
- Vì sao `cancel_any` là mặc định: chuỗi chỉ tăng khi trả xong nhiệm vụ, và sang ngày thì về 0 (`KTLogic.cs:1161-1166`). Giữ nhiệm vụ không làm được
  là chuỗi đứng yên tới lúc mất, nên không có trường hợp nào đáng dừng hủy để giữ chuỗi.
- Đủ tiến độ (139): dừng Hunter, về NPC, chọn 2. Xác nhận khi nhiệm vụ biến khỏi danh sách (139 tiến độ -2 hoặc 156 đúng
  `db_id`); log `army=PASS task=<T> today=<N+1> exp=<exp server báo từ lúc chọn 2>`. Hết `reply_ms` mà nhiệm vụ còn thì
  ý định đóng `rejected`, bot mở lại hội thoại (server từ chối khi túi đầy hoặc thiếu vật phẩm, `:661-697`).
- Mover bỏ cuộc trên đường tới NPC quá `stuck_max_repaths` lần liền nhau (chết giữa đường không tính) thì cũng tạm thôi.
- Tạm thôi: `ready` sai trong `army_recheck_ms` kể từ lúc quyết định, log `army=PAUSE reason=<lý do> until=<ms>`; bộ não
  chọn hoạt động khác. Hết thời gian thì về NPC xét lại. Config mới (`set_behavior_config`) xóa trạng thái tạm thôi để
  người vận hành đổi khóa là bot xét lại ngay.
- `focus()`: nhiệm vụ đang làm (`task`, `target`, `progress`, `ready`, `db_id`) cho sống sót; nullopt khi không có.
- `set_active(false)`: làm xong hành động đang chờ server, không nhận nhiệm vụ mới, dừng Hunter.
- Log `army=ACCEPT task=<T> db=<db>`, `army=TURNIN task=<T>`, `army=CANCEL task=<T> cancels=<C sau khi hủy, tối đa 5> row=<số lần hủy liền nhau>
  lost-streak=<chuỗi vừa mất, 0 là không mất> reason=<lý do>` (chuỗi đọc từ chữ "liên tục hoàn thành N nhiệm vụ" của hội thoại, chưa đọc được thì `?`),
  `army=PAUSE ...`, `army=BLOCKED reason=<lý do>`; vết `dialog` như chính tuyến. Mọi gói có `ProtocolRequest`
  (`army.talk`, `army.accept`, `army.turnin`, `army.cancel`) qua `io.start`/`io.finish`, mất kết nối thì
  indeterminate, không gửi lại.
- Khóa hành vi: `activity_army` (bộ não), `army_max_per_day`, `army_unfit`, `army_cancel_max`, `army_cancel_row_max`, `army_craft`,
  `army_recheck_ms`, cùng `decision_ms`, `reply_ms`, `arrival_tolerance`, `npc_probe_*` như chính tuyến. Không có giá trị
  mặc định trong code.

Chính tuyến bỏ qua nhiệm vụ khác loại: `make_main_quest` chỉ chọn nhiệm vụ đang làm có `kind == main` (hiện engine lấy
cả nhiệm vụ Nghĩa Quân đang làm khi không có nhiệm vụ chính tuyến dở, rồi báo `target capability not implemented`).

Tiêu chí xong (cờ `KTMBOT_B5_CRITERIA`; PR cài đặt bỏ điều kiện cho test của mình):
`tests/army_criteria_test.cpp` (CTest `module_gameplay_quest_army_criteria`) với GameData, Hunter, Crafter giả:
`army_supported`; chưa có config thì `failed`; `ready` theo cấp, phái; nhận (50004 rồi 50006 lựa chọn 1), giao Hunter
đúng quái/map/số, focus; đủ tiến độ thì về trả lựa chọn 2, không bao giờ 31; `army_max_per_day` đạt thì không nhận và
tạm thôi tới `army_recheck_ms`; hội thoại không có lựa chọn 1 thì tạm thôi; nhiệm vụ chế đồ khi `army_craft` tắt thì
hủy (lựa chọn 3) rồi nhận nhiệm vụ mới; `army_unfit = cancel` mà C đạt `army_cancel_max`, hoặc `army_unfit = skip` thì không hủy; `army_craft`
bật thì giao Crafter; chính tuyến không làm nhiệm vụ Nghĩa Quân đang dở. Phần `cancel_any` là các ca trong cùng file,
chạy ở mọi lần build: đã 5/5 vẫn hủy; C chưa rõ vẫn hủy; hủy liền đủ `army_cancel_row_max` thì
tạm thôi rồi thử tiếp; trả xong thì đếm lại; không bao giờ chọn 31; config mới và
phiên mới đều đếm lại; nhật ký hủy ghi `row`, `lost-streak`.

#### Nhiệm vụ chế đồ: vì sao Crafter chưa làm được

Khảo sát 27/12/2026 (`gameserver` `3746dad`, config `ktmbot-qa/bundle/resources`). Số liệu chỉ để đối chiếu, bot tra GameData lúc chạy.

- Món phải nộp (265–268 Ma Đao Thạch, 275–278 Hộ Giáp Phiến, 285–288 Ngũ Hành Thạch, cấp 1–4) **không có công thức nào ra thẳng**. Công thức ra cái
  **rương** (301–304, 311–314, 321–324); dùng rương, chọn 1 thì được 10 món (`Item/Common/OpenChess.lua`). Crafter chưa biết bước mở rương, nên báo
  `no recipe for item 265 at current life skill level`. Câu này gây hiểu nhầm: không phải do cấp kỹ năng thấp.
- Kỹ năng Vũ khí (6), Phòng cụ (7), Trang sức (9) và gia công Khoáng (1), Da (5); ai cũng có sẵn cấp 1 (`KPlayer_Data.cs:1058-1071`). Rương cấp
  1, 2, 3, 4 cần kỹ năng cấp 1, 10, 20, 30.
- Nguyên liệu thô mua ở tiệm Khoáng thạch, Da bằng **bạc thường**, 50–1.400 bạc mỗi rương. Không rơi từ quái.
- Một rương tốn 5, 15, 50, 140 tinh lực và 5, 15, 40, 140 hoạt lực. Server không cho tinh lực, hoạt lực khi lên cấp, cũng không hồi theo thời gian.
  Nguồn không tốn đồng bot đang có là thưởng mốc Nghĩa Quân, 20 mỗi loại mỗi mốc, và bình rơi từ Tinh Anh, Thủ Lĩnh (KiemTheMobile#330).
- Cách Crafter mở rương, luyện nghề và chế sẵn món nộp: `economy/AGENTS.md`, mục "Luyện nghề, chế đồ Nghĩa Quân" (KiemTheMobile#331). Thiếu điểm, thiếu
  cấp nghề hay thiếu bạc thì `craft` trả false kèm lý do, và nhiệm vụ đó theo `army_unfit` như mọi nhiệm vụ không làm được. Nghĩa Quân không chờ.

### Hải Tặc (contract Hải Tặc)

`make_pirate(data, ports)` trả `Activity` id `pirate`: nhiệm vụ truy nã Hải Tặc hằng ngày. Cùng khung với Nghĩa Quân (tra nhiệm
vụ theo loại, về NPC, đọc hội thoại, nhận, săn, trả, hủy, tạm thôi); mục này chỉ ghi chỗ khác. PR cài đặt tách khung đó của
`army.cpp` thành file nội bộ của module (không phải contract) cho cả hai dùng, không chép lại; `army_criteria_test` giữ
nguyên và phải đạt.

Server (commit `c0f5a92`, `PirateTaskManager.cs` viết tắt `P`, config `ktmbot-qa/bundle/resources`). Mọi con số nhiệm vụ, NPC,
map, quái dưới đây chỉ để đối chiếu, bot tra `quests_of_kind(int(QuestKind::pirate))` lúc chạy:

- 128 nhiệm vụ `TaskClass="4"` (6000–6127), đều hạ 1 quái có tên; `SourceNPC = DestNPC = 2994`, đặt ở 7 thành. Server chặn
  bấm NPC theo `ResID` trước Lua (`Network/KT_TCPHandler_NPCAndItem.cs:113-123`).
- Nhận được khi cấp ≥ 50, uy danh (RoleData 47, cập nhật bằng gói 50133) ≥ 20, đã vào phái, còn lượt, cấp trong
  `MinLevel..MaxLevel` (`P:271-347`). Server chọn ngẫu nhiên trong các nhiệm vụ hợp cấp (`P:1243-1278`).
- Lựa chọn (`P:538-629, 968-1061`): 1 nhận, 2 trả, 3 hủy, 4 thông tin, 5 đổi thưởng, **2525 hoàn thành nhanh, trừ 300 đồng
  (`P:808-951`)**. Bot chỉ dùng 1, 2, 3 và **không bao giờ chọn 2525**; code không có hằng cho nó. Đổi thưởng (5) chưa làm.
- 6 lượt mỗi ngày; trả và hủy đều mất 1 lượt (`P:556-562, 788-790`). Hội thoại ghi "Tổng số lượt còn lại N nhiệm vụ" (`P:1006`):
  N là số **còn lại**, số đã dùng là `6 - N`. Không có số lần hủy.
- Lần bấm đầu có thể không mở hội thoại vì server chưa chọn sẵn nhiệm vụ (`P:999-1002`).
- Hải tặc là `MonsterType` 4, nên `MonsterSpawn::ordinary` sai. Mỗi con chỉ có một, dùng chung mọi người chơi, chết 300 giây sau
  mới có lại. Người đánh đòn cuối được tính, cùng đồng đội còn sống, cùng map, cách xác ≤ 2000 (`MonsterDeadHelper.cs:698-807`).
- Trả cần 1 ô túi trống (`P:723-731`).
- Đang trong đội mà bấm nhận thì server xét và giao cho cả đội (`P:575-602`).

Hành vi:

- `ready(io)`: như Nghĩa Quân, thêm uy danh ≥ 20 khi chưa có nhiệm vụ Hải Tặc, **không ở trong đội nào ngoài đội do
  `Ports::squad` lập** (đội của người vận hành: đồng đội nhận kèm mà không tự trả thì cả đội kẹt), và không ở trạng thái WEAK hay STOP bên dưới.
- Bấm NPC mà hết `reply_ms` không có hội thoại thì bấm lại một lần; vẫn không có thì tạm thôi.
- Nhận (1) khi N > 0 và (`pirate_max_per_day` là 0 hoặc `6 - N` < `pirate_max_per_day`). N không đọc được thì không nhận, tạm thôi.
- Săn: `Hunter::hunt({target_map, target_id, target_count, 0, 0, "pirate <T>", true})`. `special = true` vì nhiệm vụ chỉ đích danh
  quái không thường; Pirate tự giới hạn thời gian.
- Không làm được (`pirate_supported` sai, Hunter từ chối, không có đường): `pirate_unfit = cancel` và số lần đã hủy <
  `pirate_cancel_max` thì hủy (3), chờ 139 tiến độ -1; không thì giữ và tạm thôi. Bot tự đếm số lần hủy, về 0 khi N đọc được lớn hơn
  lần đọc trước. **Thua hải tặc không phải lý do để hủy.**
- Đủ tiến độ thì dừng Hunter, về NPC chọn 2, xác nhận như Nghĩa Quân.
- Ở map đích mà không thấy hải tặc còn sống liên tục quá `pirate_wait_max_ms`: tạm thôi `reason=no-target`, không tính thua.
- Tạm thôi: như Nghĩa Quân, theo `pirate_recheck_ms`.
- `set_active(false)`, `focus()`, vết, `io.start`/`io.finish`: như Nghĩa Quân. Ý định: `pirate.talk`, `pirate.accept`,
  `pirate.turnin`, `pirate.cancel`.

Khi thua: **thua một lần là phải đổi hướng, không bao giờ đánh lại y như cũ.** Nhớ theo từng nhiệm vụ, xóa khi trả xong hoặc có
nhiệm vụ khác.

- **Trận** bắt đầu ở đòn trúng đầu tiên giữa bot và hải tặc của nhiệm vụ (actor có mã `target_id`), bên nào đánh trước cũng tính. Bot
  chết sau đó là thua, `why=death`, kể cả khi bot chưa đánh trúng lần nào (KiemTheMobile#363). Đi theo đội thì một người chết chưa phải
  là thua, xem "Cùng đánh" ở mục "Đi săn theo đội". Trận hết khi hải tặc chết hoặc bot thua. Đi đường và chờ hồi sinh không tính vào trận.
- Đòn trúng là đòn server báo (45014) có sát thương lớn hơn 0, kể cả sát thương của vòng sáng và chính đòn giết bot. Đòn hụt không
  tính. `pirate_fight_max_ms` cũng đếm từ đòn này.

| Chuyện xảy ra | Tính là thua | Vì sao |
|---|---|---|
| Bot chết giữa trận | Có, `why=death` | Bot không chịu nổi; quay lại y như cũ thì chết tiếp |
| Trận dài quá `pirate_fight_max_ms` | Có, `why=timeout`; bot gọi `Hunter::stop` | Bot không hạ nổi; đánh thêm cũng vậy |
| Người khác đánh đòn cuối | Không, log `pirate=STOLEN` | Không nói gì về sức của bot; chờ con sau, vẫn bị `pirate_wait_max_ms` chặn |
| Bot chết ngoài trận: chưa có đòn trúng nào giữa hai bên (trên đường, quái khác) | Không | Chưa gặp hải tặc; Sống sót xử lý như thường |
| Mất kết nối, người vận hành tắt | Không | Không phải kết quả trận |

- Phải nhận ra cái chết trong `observe`, vì lúc chết Sống sót giữ nhịp và hoạt động không được tick.
- **Sức mạnh đo được** `strength = dps × hp-max`: `dps` là sát thương bot gây lên quái chia cho thời gian giao tranh, lấy trên tối
  đa 5 phút giao tranh gần nhất (hai đòn cách nhau quá 10 giây thì không tính khoảng giữa); `hp-max` là RoleData 17. Hai số nhân
  nhau vì thắng hay thua là so thời gian hạ hải tặc với thời gian sống sót.
- Khi xét hải tặc, `dps` là số dự kiến theo trận đã thua: mục "Tính sức theo trận đã thua" dưới đây.
- Thua thì ghi lại `strength`, cấp, máu tối đa, đồ đang mặc, rồi vào **WEAK**: giữ nhiệm vụ, `ready` sai, để hoạt động khác lên cấp
  và Outfitter mua, cường hóa đồ. Có `pirate_party` thì tìm đội trước (mục "Đi săn theo đội").
- Chỉ đánh lại khi đủ **cả hai**: có ít nhất một thứ đã đổi so với lần thua (cấp, máu tối đa, món đang mặc hoặc cấp cường hóa), và
  `strength` ≥ lần thua có `strength` lớn nhất × (1 + `pirate_stronger_percent` / 100). Điều kiện đầu chặn trường hợp chỉ là số đo
  dao động. Chờ lâu không đủ để đánh lại. Lúc đánh lại ghi `pirate=RETRY` nêu đã đổi gì.
- **Hết hướng**: ở WEAK liên tục quá `pirate_weak_max_ms` mà chưa đủ mạnh thì vào **STOP**: `ready` sai tới khi một khóa Hải Tặc đổi giá
  trị, `status().reason` ghi rõ để dashboard hiện, và log lại số liệu từng lần thua. Xét việc này trong `observe`, vì hoạt động không sẵn sàng thì
  bộ não không tick. Không cần trần số lần thua: mỗi lần
  đánh lại đòi mạnh hơn hẳn, nên không thể lặp vô hạn.
- Config mới xóa tạm thôi. Chỉ khi một khóa Hải Tặc đổi giá trị thì mới xóa WEAK, STOP và các lần thua đã nhớ. Bật lại bot hay khởi
  động lại worker không xóa: mục "Trí nhớ qua lần khởi động lại".

#### Tính sức theo trận đã thua (contract KiemTheMobile#363)

Ca thật QA 175, 28/12/2026, `kttcd55374`: farm quái thường khoảng 1100 máu/giây, đánh hải tặc chỉ 116 máu/giây (6171 máu trong 53
giây). Lấy số farm để đoán trận hải tặc thì bot luôn tưởng mình đủ mạnh.

- **Lúc thua, nhớ hai số:** `dps` của trận (sát thương của riêng bot lên hải tặc chia cho thời gian trận) và `dps` thường ngày đo ngay
  trước trận. `dps` thường ngày là số ở mục trên nhưng **không gồm đòn vào hải tặc**, và cần ít nhất 60 giây giao tranh.
- **Lúc xét lại:** `dps` dự kiến = `dps` thường ngày mới × (`dps` trận thua / `dps` thường ngày lúc đó). Lấy tỉ lệ của lần thua gần nhất
  cùng khoảng cấp nhiệm vụ. Chưa thua lần nào thì dùng thẳng `dps` thường ngày.
- **Dùng ở mọi chỗ của Hải Tặc cần `dps`:** `strength` khi xét đánh lại, `need_damage`, `need_after_loss`. `strength` của lần thua tính bằng
  `dps` của chính trận đó. Thua theo đội cũng vậy: mỗi bot dùng phần sát thương của mình.
- **Tính bằng `expected_rate` của #298** (`contract/quest.hpp`), không viết hàm thứ hai: `rate` là `dps` trận, `usual` là `dps` thường
  ngày lúc đó, `why` là `defeat` hoặc `limit`.

Khi thiếu số đo:

| Thiếu gì | Làm sao |
|---|---|
| Trận ngắn hơn `hunt_probe_ms`, hoặc bot chưa đánh trúng lần nào | Chưa đủ để kết luận: coi `dps` trận bằng `dps` thường ngày (tỉ lệ 1), như #308 |
| Có `dps` trận, chưa có `dps` thường ngày lúc thua | Số thường ngày đo được đầu tiên sau trận làm "lúc đó" |
| Thiếu cả hai | Số thường ngày đo được đầu tiên sau trận làm cả hai |
| Lúc xét lại chưa có `dps` thường ngày | Dùng `dps` của trận thua; cũng không có thì chưa đánh lại một mình |

Tiêu chí xong: phần `KTMBOT_PIRATE_RULES_CRITERIA` trong `tests/pirate_criteria_test.cpp`. Vài ca cũ trong file đó lấy số đo của trận làm sức
thường ngày; PR cài đặt sửa các ca đó cho khớp mục này.

#### Log và khóa

Log (mỗi dòng một sự kiện, khóa cố định để thống kê):

- `pirate=ACCEPT task= db= left=<N>`, `pirate=TURNIN task=`, `pirate=PASS task= left= exp=`, `pirate=CANCEL task= reason=`,
  `pirate=PAUSE reason= until=`, `pirate=BLOCKED reason=`, `pirate=STOLEN task= monster=`.
- `pirate=WIN` và `pirate=LOSE` có cùng số liệu của trận: `task= monster= level= hp-max= gear=<mã món>+<cấp cường hóa>,...
  strength= seconds= dealt= dps=<thường ngày> fight-dps=<của trận> taken= taken-max= taken-other= boss-hp-start= boss-hp-left=`; `LOSE` thêm `why= attempt=<n>`. `dealt` là tổng sát thương bot gây lên hải tặc, `taken` là hải tặc gây lên bot, `taken-max` là đòn nặng
  nhất, `taken-other` là quái khác gây lên bot; lấy từ kết quả đòn server gửi (45014).
- `pirate=WEAK task= strength= need=`, `pirate=RETRY task= attempt= changed=<tên>:<cũ>><mới>,... strength=<cũ>><mới>`.
- `pirate=STOP reason=no-option task= monster= losses=<n>`, kèm một dòng `pirate=LOSS-HISTORY` cho mỗi lần thua (cùng số liệu `LOSE`).

Khóa hành vi: `activity_pirate` (bộ não), `pirate_max_per_day`, `pirate_unfit`, `pirate_cancel_max`, `pirate_recheck_ms`,
`pirate_wait_max_ms`, `pirate_fight_max_ms`, `pirate_stronger_percent`, `pirate_weak_max_ms`, `pirate_party`, `pirate_fight_goal_ms`,
`pirate_party_every_ms`, `pirate_party_wait_ms`, `pirate_party_outing_ms`, `pirate_rally_ms`, cùng các khóa chung như Nghĩa Quân. Cấp, uy danh
20, 6 lượt, mã lựa chọn và chữ "Tổng số lượt còn lại" là luật server, thành hằng có trích dẫn.

#### Đi săn theo đội (contract đội Hải Tặc)

Chỉ khi `pirate_party` bật và có `Ports::squad`. Quest gọi và tick `Squad` như Gatherer, không tự gửi gói đội.

Server xử lý đội (`c0f5a92`):

- Bất kỳ ai trong đội cũng bấm nhận được. Server xét từng thành viên: chưa giữ nhiệm vụ Hải Tặc, cấp ≥ 50 và trong khoảng của
  nhiệm vụ, uy danh ≥ 20, còn lượt, đã vào phái, cùng map với người bấm. Một người hỏng thì không ai nhận; đạt thì cả đội nhận **cùng
  nhiệm vụ** (`P:211-262, 575-602`). Không có luật chênh cấp ngoài khoảng cấp của nhiệm vụ.
- Hủy và trả chỉ tính cho người bấm; mỗi người mất lượt của mình và nhận **đủ** thưởng nhiệm vụ, không chia (`P:544-563, 662-800`).
- Hải tặc chết: người đánh đòn cuối và mọi đồng đội cùng map, cách xác ≤ 2000, còn sống đều được tính (`MonsterDeadHelper.cs:698-788`).
  Chết trước lúc đó thì không được. EXP quái: người dứt điểm phần đầy đủ, người khác 60%.
- Tối đa 6 người (`KTTeamManager.cs:17`). Đội giữ nguyên khi đổi map và khi chết; chỉ tan khi rời, thoát game, hoặc vào map cấm
  đội (`KPlayer_Events.cs:611-680, 855-858`; `KTLogic.cs:889-893`). 7 thành có NPC và 7 map hải tặc cấp 50 đều cho phép đội.
- Trở ngại của #101 (đội tan khi qua cổng vì worker đăng nhập lại) không còn theo code: đổi map giữ nguyên kết nối (architecture §2.2).

Một mình hay theo đội:

- `need_damage = ceil(max_hp / (dps × pirate_fight_goal_ms / 1000))`. `max_hp` là `MonsterSpawn::max_hp` của hải tặc: nhiệm vụ đang giữ,
  hoặc lớn nhất trong các nhiệm vụ hợp cấp khi chưa nhận. `dps` như phần "Khi thua", đã sửa theo trận đã thua nếu có; cần ít nhất 60 giây giao tranh. Thiếu
  một trong hai số thì chưa kết luận: `need_damage = 1`.
- `need_after_loss`: 1 khi chưa thua nhiệm vụ nào cùng khoảng cấp. Đã thua thì là số `n` nhỏ nhất, lớn hơn số người của lần thua gần
  nhất, mà `dps × n × (n × hp-max)` đủ mức `pirate_stronger_percent` so với `strength` lớn nhất đã thua. Nếu bản thân đã mạnh hơn
  đủ mức với đúng số người cũ thì giữ số người cũ.
- `need = max(need_damage, need_after_loss)`: 1 thì đánh một mình; 2–6 thì tìm đội.
- **`need` trên 6:** chưa thua lần nào với đủ 6 người (cùng khoảng cấp) thì coi là 6, gọi đủ 6 và thử. Đã thua với đủ 6 thì WEAK, trừ khi
  `need_after_loss` tính lại còn 6 trở xuống, tức là đã mạnh lên đủ mức; khi đó lại coi là 6 và thử thêm một lần. Như vậy mỗi mức sức mạnh chỉ thử
  đủ 6 người một lần, không đánh lại y như cũ.
- `need` là số của riêng từng bot, tính như thể ai cũng mạnh bằng mình. Trong đội chỉ `need` của đội trưởng được dùng, xem "Đội trưởng quyết số người".
- Thua một mình thì tìm đội ngay ở giờ hẹn kế tiếp. Trong lúc chưa tới giờ hẹn hoặc không đủ người, hoạt động khác vẫn chạy nên
  bot vẫn lên cấp và nâng đồ. Mạnh lên đủ để `need` về 1 thì lại đánh một mình.

Gặp nhau, không cần bot nào biết bot nào:

1. **Giờ hẹn:** mốc `now_ms - now_ms % pirate_party_every_ms`. Cần đội thì `ready` chỉ đúng trong `pirate_party_wait_ms` đầu của mốc, hoặc
   khi đã trong đội. Các bot cùng máy có chung đồng hồ (`steady_clock`) nên cùng mốc, kể cả khác worker.
2. **Chỗ hẹn:** NPC nhận nhiệm vụ ở map có mã nhỏ nhất trong các chỗ đặt mà cấp vào được và cho lập, mời, vào đội. Ai cũng tính ra
   cùng chỗ.
3. Tới nơi thì đọc số lượt còn lại trước; hết lượt thì tạm thôi, không vào đội. Còn lượt thì `squad.gather` với khoảng cấp của
   nhiệm vụ và `need = 2`: ai tới cũng vào đội, không đòi trước số người của riêng mình.
4. **Đủ người** (`view().complete`) và đã có đội trưởng nhận dẫn: còn giữ nhiệm vụ Hải Tặc cũ thì hủy (mất 1 lượt, tính vào `pirate_cancel_max`), vì server không cho
   đội nhận khi có người đang giữ. Không được phép hủy thì không tìm đội từ đầu. Chỉ hủy khi đội đã đủ, và nửa `reply_ms`
   liền không ai rời, không đổi đội trưởng, để không mất lượt vô ích.
5. Đội trưởng nhận dẫn chờ `reply_ms` kể từ lúc cầm đội trưởng rồi bấm nhận; hỏng thì thử lại mỗi `social_retry_ms`. Thành viên không bấm, chờ gói 125.
6. Hết `pirate_party_wait_ms` mà vẫn một mình: `squad.leave()`, chờ mốc sau. Đủ người mà hết thêm một `pirate_party_wait_ms` chưa nhận được
   nhiệm vụ cũng vậy (có người không đủ điều kiện).

##### Đội trưởng quyết số người (contract KiemTheMobile#363)

QA 175, 29/12/2026, 10:17:48: bốn bot vào một đội, cộng lại khoảng 1.417 máu/giây theo số từng bot tự đo. Hai bot tính cần 2 người, hai bot tính cần 5. Hai bot
sau tự bỏ về, đội tan trong ba giây. Ba bot đã thắng ba trận liền lúc 06:17–06:45 với khoảng 1.314 tới 1.668 máu/giây.

Bot chỉ thấy cấp, map, chỗ đứng, máu của đồng đội. Server không gửi sát thương của họ và bot không nói chuyện riêng với nhau, nên không ai cộng được sức cả
đội trước trận. Vì vậy chỉ cần **một** người thấy đủ thì cả đội đi, và người đó phải cầm đội trưởng để người khác biết mà theo.

- **Chỉ đội trưởng so số người với `need` của mình.** Thành viên không tự bỏ về vì thiếu người; chỉ rời khi còn một mình, hoặc vì lý do khác ở mục "Giải tán".
- **Đội trưởng thấy đủ:** giữ đội trưởng, nhận nhiệm vụ như bước 5. Đứng yên không nhường chính là dấu hiệu cho đồng đội hủy nhiệm vụ cũ.
- **Đội trưởng thấy thiếu:** nhường ngay bằng `squad.promote(next_leader)`, cùng thứ tự với đội hạ trùm. Người mới tự xét như trên. Mỗi bot chỉ được từ chối một
  lần trong một chuyến; đội trưởng quay lại người đã từ chối thì người đó rời đội (`nobody-leads`), đội tan dần, không ai hủy nhiệm vụ. Phải nhường xong
  trong nửa `reply_ms`; map không cho đổi đội trưởng hoặc không nhường được thì rời đội (`cannot-hand-over`), server tự đưa người khác lên.
- **Giữa đường bớt người, đội trưởng đổi:** đội trưởng lúc đó xét lại với số người còn lại, đủ thì đi tiếp, thiếu thì nhường như trên. Đang trong trận thì đánh nốt.
- **Không trái luật "thua một lần là đổi hướng":** cả đội thua thì ai cũng nhớ và ai cũng tính cần đông hơn, nên đúng đội đó gặp lại thì không ai nhận dẫn. Bot vừa thua
  vẫn được theo đội trưởng chưa thua, vì đội đã khác.

Cùng đánh:

- Mỗi bot tự đi tới map (Mover) và tự đánh (Hunter), không cần đi theo nhau. Tới gần thì dừng ở ngoài vùng trận đánh.
  Vùng trận đánh là tầm đuổi của chính con hải tặc (`GameData::seek_range`, KiemTheMobile#322), không dưới 600 vì đội trưởng đứng đánh xa tới chừng đó.
  Chỗ chờ cách nó thêm 200 tới 600, nhưng không quá 1500 để còn tính là có mặt.
- Bắt đầu khi mọi thành viên đang online đã có mặt (cùng map, còn sống, cách chỗ xuất hiện ≤ 1500 theo 50023). Hết
  `pirate_rally_ms` mà còn thiếu mặt thì đội trưởng quyết: số người có mặt ≥ `need` của mình thì đánh; thiếu thì nhường, một mình thì giải tán, giữ nhiệm vụ.
  Thành viên không vào trước: thấy đội trưởng đã vào trong vùng trận đánh mới vào. Chờ như vậy thêm quá `pirate_wait_max_ms` thì giải tán.
- **Một người chết mà đội còn người đánh:** chưa phải thua, log `pirate=DOWN`; hồi sinh rồi quay lại, vẫn là trận đó. Hải tặc chết lúc
  nó chưa về kịp thì nó không được tính: log `pirate=MISSED`, nhiệm vụ còn giữ, xử lý như bước 4 ở lần gom đội sau.
- **Rớt mạng hoặc rời đội:** server bỏ người đó khỏi đội. Trận đang dở thì đánh nốt; sau đó đội trưởng xét lại như mục trên.
- **Tụt lại hoặc bận việc khác:** không chờ quá `pirate_rally_ms`; bot đang bận thì không tới giờ hẹn, không ai chờ nó.
- **Đội thua** khi trận đã bắt đầu, hải tặc còn sống mà không thành viên nào còn sống trong 2000 quanh nó suốt 10 giây (hai lần
  50023): `why=wipe`; hoặc quá `pirate_fight_max_ms`. Mỗi bot tự ghi `strength = dps × n × tổng hp-max của đội`.
- Đội thua một lần thì giải tán. Lần sau `need_after_loss` tăng, tức là phải thêm người, hoặc cả nhóm phải mạnh hơn. `pirate=RETRY` ghi
  cả `size:<cũ>><mới>`. Đã 6 người mà chưa mạnh hơn thì WEAK, rồi STOP như phần "Khi thua".

##### Hết bình giữa chuyến Hải Tặc (contract KiemTheMobile#363)

QA 175, 29/12/2026, 07:23–07:24: hải tặc còn khoảng 461.500 máu thì hai bot cùng bỏ đi mua bình. Cả hai ghi `MISSED`, hủy nhiệm vụ, mất lượt.

- **Ở trong đội Hải Tặc thì theo đúng luật của đội hạ trùm** (mục "Một chuyến đi", đoạn "Tiền"): mua đủ trước giờ hẹn; còn thức ăn trong túi hoặc còn hiệu ứng thức ăn
  thì không bỏ đi mua vì hết bình; hết sạch thức ăn thì đi mua như thường. Đánh một mình thì giữ như cũ: đi mua rồi quay lại.
- **Đi mua thật rồi thì quay lại đánh tiếp trận đó.** Từ lúc Buyer bận tới lúc quay lại, bot không kết luận gì về trận: không `MISSED`, không `LOSE`, không hủy, số liệu
  trận giữ nguyên. Về tới bãi thì gặp nhau như bước "Bắt đầu" ở trên rồi đánh tiếp.
- Về tới bãi mà hết `pirate_rally_ms` vẫn không có đồng đội nào ở map đó thì mới là `MISSED`.

Giải tán (`squad.leave()`, mỗi bot tự rời) khi: hết `pirate_party_outing_ms` và không còn trận hay nhiệm vụ chờ trả; hết lượt hoặc đạt
`pirate_max_per_day`; đội thua; còn một mình; không ai nhận dẫn; `set_active(false)` hay config tắt. Trả xong mà còn giờ, còn lượt thì cả đội ở lại chỗ
hẹn nhận nhiệm vụ tiếp.

Log thêm: `pirate=SEEK need= need-damage= need-loss= dps= max-hp= until=`, `pirate=SQUAD size= leader= levels=`,
`pirate=HANDOVER to= need= size=`, `pirate=RALLY present= size=`, `pirate=DOWN`, `pirate=MISSED`, `pirate=DISBAND reason=`. `WIN`, `LOSE` có thêm `size=`.

Cài đặt: Hunter đứng yên ngoài map đích và nêu lý do suốt 10 giây thì coi như không có đường (`pirate_unfit`). Hải tặc biến mất ngay
cạnh bot 10 giây mà không thấy lúc nó chết thì cũng là `STOLEN`, ghi `evidence=gone`. Thua khi thiếu
số đo thì theo bảng ở mục "Tính sức theo trận đã thua".

Cài đặt trận và sức (KiemTheMobile#363): `Fight`, `Loss`, `Power` ở `pirate_fight.hpp`; mọi chỗ cần `dps` gọi `expected_dps` trong `pirate.cpp`. Cả đội chết thì
trận tính tới lúc người cuối ngã, không gồm 10 giây chờ kết luận. Đang chờ nhau mà hải tặc giết một người thì ghi `DOWN`, không phải thua. Bot trúng
đòn rồi sống sót sang map khác quá 10 giây thì bỏ trận dở, để chết ở đó không bị tính là thua hải tặc.

Cài đặt tới được hay không (KiemTheMobile#363): chỗ tập hợp và `Hunter::hunt` cùng dùng bãi của `GameData::spawns`, đã là chỗ hải tặc hiện ra thật
(`libs/gametypes/src/AGENTS.md`, "Chỗ quái không thường hiện ra"). Không bãi nào đánh được thì không đi tập hợp mà về hủy ngay lúc nhận. Hunter
từ chối thì lý do được nhớ tới lúc hủy xong hoặc tạm thôi, để bot không quay lại giữa đường. Hải tặc có thể hiện ra ở nhiều chỗ thì chờ nhau ngoài
tầm đuổi của mọi chỗ, nếu có chỗ đứng như vậy. QA 175, 29/12/2026: nhiệm vụ 6020, cả đội đứng im 11 phút.

Cài đặt số lượt khi đi theo đội (KiemTheMobile#363): server chỉ trừ lượt lúc hủy và lúc trả, không trừ lúc nhận, nên N đọc ở NPC còn gồm cả lượt của
nhiệm vụ đang giữ. Hủy để nhận chung cần `N - 1` > 0 (và còn trong `pirate_max_per_day`). Không đủ thì bot không vào đội, giữ nhiệm vụ, `ready` sai
trừ khi `need` là 1, và không tạm thôi. Bot nhớ N nên khi đang giữ nhiệm vụ, các giờ hẹn sau trong ngày không tới hỏi lại; không giữ nhiệm vụ thì
vẫn xét lại theo `pirate_recheck_ms`. Sang ngày theo giờ máy chủ (`SCClientHeart`, gói 23) thì quên N và số lần đã hủy. Đội vừa đủ người thì chờ `reply_ms / 2` không ai rời mới hủy, để người không đi tiếp
được rời trước. QA 175, 29/12/2026: hủy nhiệm vụ cuối xong mới thấy hết lượt, đội tan.

Cài đặt so với lần thua: "đã đổi" chỉ tính thứ bot giữ được. RoleData 17 gộp cả phần cộng tạm của ngựa đang cưỡi và buff, nên lúc thua bot nhớ
tình trạng tạm thời ở đòn gần nhất (đang cưỡi hay không, các buff). Máu tối đa chỉ là "đã đổi" khi đo lại đúng trong tình trạng đó mà cao hơn;
`strength` lúc xét lại dùng số đo gần nhất không có trợ lực nào mà lúc thua không có. Mã bài không tính là món đang mặc, vì ngựa chỉ cộng lúc
cưỡi. QA 175, 28/12/2026: lên ngựa thêm 600 máu, bot tưởng mạnh lên nên đánh lại và thua y như cũ (KiemTheMobile#363). Gói đủ tiến độ có
thể tới trước gói đòn cuối; đòn đó không mở trận mới, nên `pirate=WIN` ghi một lần với `boss-hp-left` là máu còn trước đòn cuối.

Tiêu chí xong: `tests/pirate_criteria_test.cpp` (CTest `module_gameplay_quest_pirate_criteria`). Các mục "Đội trưởng quyết số người", "`need` trên 6", "Hết bình giữa
chuyến Hải Tặc", "Đánh dở một mình": ca trong file đó, `../tests/boss_party_test.cpp` và `../tests/boss_party_sim_test.cpp`, luôn chạy.

Cài đặt đi săn theo đội: đang giữ nhiệm vụ đã bắt đầu đánh một mình thì đánh cho xong, không đổi sang tìm đội giữa chừng vì số đo dao
động. Bị tắt khi còn trong đội thì `status().busy` tới lúc rời đội xong. Bot không thấy trận kết thúc (chết, hồi sinh ở map khác, đồng đội
cũng không còn ở map đó 10 giây) thì là `MISSED`; đồng đội rời đội ngay sau đó thì tính là đội đã thua, vì không được đánh lại y như cũ.
Từ lúc vào đội tới lúc xong chuyến hoặc giải tán, `meeting(io)` đúng, nên việc đứng trước trong `activity_order` phải chờ (KiemTheMobile#363). Lúc còn đi tới
chỗ hẹn thì vẫn theo `activity_order`.

##### Đánh dở một mình (contract KiemTheMobile#363)

Từ lúc bot đánh trúng hải tặc của nhiệm vụ khi đi một mình, `unfinished(io)` đúng và mọi hoạt động khác phải chờ: Nghĩa Quân, chính tuyến thường, hẹn đi giúp đội hạ trùm.
Sống sót, nhặt đồ, mua bình và thức ăn vẫn làm như thường.

- **Ngoại lệ duy nhất:** bot đang kẹt trùm chính tuyến tới giờ hẹn thì bỏ dở để đi (`meeting` đúng, `helping` sai). Bỏ dở không tính là thua, không hủy nhiệm vụ; xong chuyến
  thì quay lại đánh tiếp.
- **Hết dở** khi: thắng, thua, mất công (`STOLEN`), nhiệm vụ không còn; quay lại đúng chỗ mà không thấy hải tặc 10 giây; hoặc rời map quá `pirate_wait_max_ms`. Hết dở thì theo
  `activity_order` như trước.
- `pirate_fight_max_ms` vẫn áp dụng, nên không giữ bot mãi.
- Vì sao chưa đủ: chỗ chặn "không bỏ dở con đang đánh" của bot đi giúp dùng `Hunter::fight_ms`, mà hàm này luôn trả 0 khi đánh hải tặc.

## Thương Hội (contract KiemTheMobile#388)

Hoạt động id `firm`, mặc định bật (`activity_firm`), đứng thứ tư trong `activity_order`. Dùng khung `DailyQuest` như Nghĩa Quân.

**Server làm gì** (`FirmTaskManager.cs`, `KT_Task/FirmTask.xml`, `SystemTasks.xml` `TaskClass` 3; số chỉ để đối chiếu, bot đọc `GameData`):

- NPC giao và nhận trả là một: Chủ Thương Hội, có ở nhiều thành. Cấp 60, uy danh 50, đã vào phái. Mỗi tuần 40 lượt, có lại lúc 0 giờ thứ Hai.
- Trả hay hủy đều mất một lượt. Hủy thì lần sau được mời nhiệm vụ khác. Nhiệm vụ đã hủy không tính vào mốc thưởng (10, 20, 30, 40).
- Lựa chọn: 1 nhận, 2 trả, 3 hủy, 4 thông tin, 5 đổi bạc, 2525 hoàn thành nhanh (tốn đồng, **không bao giờ chọn**).
- Chữ có "Tuần này bạn đã hoàn thành :N" và "Số lượt còn lại :M". M gồm cả lượt của nhiệm vụ đang giữ. Hết lượt thì NPC chỉ mở bảng thông tin, không có M.
- Đang giữ nhiệm vụ thì luôn trả, hủy được, kể cả khi uy danh đã tụt.
- Thiếu ô túi lúc trả thì server từ chối, không mất gì.

### Khi nào làm

`ready` đúng khi đủ mọi điều; thiếu điều nào thì `status().reason` nói rõ.

1. Có `GameData::firm()` và nhiệm vụ `QuestKind::firm`. Server cũ không có `FirmTask.xml` thì coi như không có hoạt động này.
2. Đủ cấp, đã vào phái. Chưa giữ nhiệm vụ thì cần thêm: đủ uy danh, tuần này còn lượt.
3. Không đang tạm thôi (`kFirmRecheckMs`, chỉ khi NPC hoặc đường đi có chuyện).
4. Không đang chờ hoạt động khác cho món, không đang chờ dọn túi.

Hết lượt: thôi tới tuần sau. NPC không mời nhận mà không ghi số lượt thì thôi tới ngày sau.

### Từng loại nhiệm vụ

- **Nộp món** (`transfer_item`): đủ món thì trả ngay. Chưa đủ thì hỏi `Ports::source`:
  - Có hoạt động đang bật còn cho món đó hôm nay: giữ nhiệm vụ, `ready` sai để hoạt động đó làm. Lý do dạng "chờ Hải Tặc cho món 489, có 4/10".
  - Không có, hoặc hoạt động đó hết lượt hôm nay: hủy. Vừa vào game, chưa có giờ máy chủ thì chưa kết luận.
  - Chờ `kFirmPatienceMs` theo giờ máy chủ mà túi không thêm món nào: hủy. Món còn kiếm được trong Tống Kim thì giữ tiếp.
- **Phải giao trong Tống Kim** (`firm_battle_delivery`): không thử giao trong thành, kể cả khi đã có đủ món. Giữ hay hủy theo mục "Nhiệm vụ làm trong Tống Kim".
- **Nhận món từ NPC** (`get_item`): mở hội thoại NPC lần nữa, server tự đưa món. Hai lần mở mà tiến độ không tăng: hủy.
- **Hái** (`collect`): giao `Gatherer`. Quá sức thì nhờ giúp trước khi hủy, xem "Nhờ giúp khi quá sức". Con canh là quái không thường trên map đó có tầm tới điểm hái (`firm_guards`).
  - `firm_gather` là `cancel`: hủy, không đi. `measure`: đi đánh một con để có số đo rồi xét lại.
  - Có con canh còn sống ở gần thì ngừng hái, hạ nó (`HuntGoal::special`), rồi hái tiếp. Mỗi lần có số đo mới đều xét lại.
  - Bot chết khi đang làm nhiệm vụ này, `Gatherer` bỏ cuộc, hoặc `kFirmGatherMs` không thêm món nào: hủy. Thua một lần là đổi hướng, không quay lại.
- **Loại khác**, hoặc cấp ra ngoài khoảng của nhiệm vụ: hủy.

Món chỉ rơi trong Tống Kim: xem "Nhiệm vụ làm trong Tống Kim".

### Nhiệm vụ làm trong Tống Kim (contract KiemTheMobile#466)

Đã cài đặt trong `firm.cpp`. Chỉ khi `firm_song_jin` bật và có `Ports::battle`. Thiếu một trong hai thì hủy như trước.

**Nhiệm vụ nào:** suy ra từ dữ liệu server, không viết tay mã nhiệm vụ, món, quái hay map. Mã trong ngoặc chỉ để đối chiếu.

- **Giao thư** (8017): `firm_battle_delivery`. Nhận thư ở nhiệm vụ trước nó (8016, làm trong thành), rồi giao cho NPC trả nhiệm vụ đứng trong map trận.
- **Kiếm lệnh bài** (8009, 8012): nhiệm vụ nộp món mà món đó do quái trong trận rơi (`GameData::droppers` giao với `SongJinDef::foes`).

**Giữ hay hủy:** `firm_hold`, hỏi lại ở mỗi lần chọn hoạt động.

1. Còn trận hôm nay hoặc ngày mai mà bot đi được (`Ports::battle` khác rỗng) thì giữ. `ready` sai nên bot làm việc khác. Lý do dạng "chờ trận Tống Kim 19 giờ để giao thư" hoặc
   "chờ trận Tống Kim 19 giờ, món 645 có 1/2".
2. Chờ trận thì không tính `kFirmPatienceMs`. Giữ được qua nhiều ngày, tới khi không còn trận nào để đi.
3. Hết cơ hội thì hủy. Hết cơ hội là một trong các điều: `activity_song_jin` tắt; cấp này không có chiến trường hoặc không có cửa vào; đã đủ `song_jin_per_day` hôm nay mà mai không có
   trận; tối Chủ nhật sau trận cuối; quái rơi lệnh bài quá sức bot; `song_jin_loot` hoặc `loot` tắt (chỉ với lệnh bài); mất thư.
4. Đủ lệnh bài mà chưa trả được trong trận: về Chủ Thương Hội trong thành trả, như mọi nhiệm vụ nộp món. Thư thì không bao giờ trả trong thành.

**Trong trận** (`Activity::errand`, lớp `BattleErrand`): Tống Kim lo đường đi và lúc nào đi, Thương Hội chỉ nói chuyện với NPC.

- `want`: nhiệm vụ trả được ngay, hoặc món còn thiếu mấy cái. Thiếu ô túi để trả (`firm_slots`) thì `npc` là 0.
- `visit`: trả bằng lựa chọn 2, nhận nhiệm vụ kế bằng lựa chọn 1. Nhiệm vụ mới xong được tại chỗ thì làm luôn: lấy thư, trả, nhận nhiệm vụ giao thư, giao thư. Nhận phải nhiệm vụ không xong
  được tại chỗ thì giữ đó và trả `done`.
- Trong trận không bao giờ hủy nhiệm vụ. Việc hủy để về thành xét lại.
- Đang giữ một nhiệm vụ chưa xong thì không tới NPC này chỉ để xem.

Trả đủ số liệu cho `memory()` như khi trả trong thành: đã trả mấy nhiệm vụ, còn mấy lượt.

Log: `firm=HOLD task= for=letter|token battle=` (khi bắt đầu giữ), `firm=PASS ... at=battle`, `firm=CANCEL ... reason=no-battle|too-strong|letter-lost`. Vì sao không còn trận thì
Tống Kim ghi thêm ở `song-jin=NO-BATTLE quest= reason=`. Tiêu chí: `tests/firm_battle_criteria_test.cpp`, chạy mọi lần build. `tests/firm_test.cpp` với cổng giả: có thư, còn trận thì không tới NPC trong thành; hết trận thì hủy; chờ hơn 24 giờ
vẫn giữ; trong trận trả xong thì nhận tiếp; chuỗi lấy thư rồi giao thư xong tại chỗ; không bao giờ hủy trong trận; khóa tắt thì như trước.

### Nhờ giúp khi quá sức (contract KiemTheMobile#468)

Đã cài đặt (`firm_rally.cpp`). Chỉ khi `help_ask` bật, có `Ports::desk` và `Ports::squad`. Thiếu một trong hai thì hủy như trước.

**Việc đáng nhờ** là việc đủ cả bốn điều: bot đã đo sức mình; một mình không làm nổi; không nhờ thì phải hủy; thêm người thì làm được. Nay chỉ có nhiệm vụ hái có quái canh. Trùm chính tuyến và Hải
Tặc đã có giờ hẹn và câu rao riêng nên không nhờ kiểu này. Nhiệm vụ nộp món mà không hoạt động nào của bot cho món đó (ví dụ cần Tiêu Dao Cốc độ khó cao) vẫn hủy, không nhờ.

1. `firm_gather` ra `cancel` thì hỏi `firm_help`. Có giá trị thì đi tới gần điểm hái, đứng ngoài tầm tự đánh của con canh (`GameData::seek_range`), rồi mới nhờ. Chỗ đứng phải đi bộ tới được từ điểm hái, không chỉ là ô đi được.
2. `desk.ask` với con canh nhiều máu nhất, `people - 1` người. Cùng lúc `squad.gather` tại chỗ: mọi cấp, `need = 2`, `radius` 1000, hết giờ sau `help_wait_ms`, không `title`.
   Ai tới cũng mời, kể cả người không trả lời trên chat.
3. Đủ người, hoặc hết giờ mà có ít nhất một người: làm luôn với số đang có. Không có ai: `stop_asking`, rời đội, hủy nhiệm vụ.
4. **Hạ được** (`kill`): cả đội hạ con canh (`HuntGoal::special`, `party`), rồi mình hái. **Giữ chân** (không `kill`): chờ đồng đội đánh con canh rồi mình hái; con canh quay sang mình thì đánh trả,
   hết bị đánh thì hái tiếp.
5. **Thua một lần là đổi hướng:** mình ngã, mọi người đi hết, bị ngắt lúc hái 5 lần liền, hoặc `help_max_ms` không xong: rời đội, hủy. Mỗi nhiệm vụ chỉ nhờ một lần.
6. Xong thì nói ở kênh đội "Cảm ơn mọi người, mình xong rồi." rồi rời đội, đi trả.

`unfinished(io)` đúng từ lúc nhờ tới lúc rời đội, nên việc khác chờ; hẹn của chính mình thì được cắt ngang. `memory()` nhớ đã nhờ cho nhiệm vụ này chưa.

Cách cài: lúc bắt đầu làm thì tính lại `kill` theo số người thật đã vào đội. Giữ chân mà 20 giây không ai ra tay thì mình đánh trước. Mọi người đã về mà con canh cũng đã chết thì hái nốt,
không tính là thua.

Chưa kiểm trên server: con canh có bám người đang đánh nó, để người khác hái được hay không. Nếu không thì bước 4 "giữ chân" thua, và bot hủy như trước.

Log: `firm=HELP task= people= kill=0|1`, `firm=HELPED task= came=`, `firm=CANCEL ... reason=nobody-came|help-failed`. Tiêu chí: `tests/firm_help_criteria_test.cpp`;
`tests/firm_test.cpp` với cổng giả: không ai tới thì hủy đúng lúc; có người tới thì làm xong rồi rời đội; thua thì hủy, không nhờ lại; `help_ask` tắt thì như trước.

### Túi

Trước khi nhận, hái: cần một ô. Trước khi trả: `firm_slots`. Thiếu thì `bag_slots()` báo số ô cần, Outfitter bán đồ thừa, hoạt động khác làm trước; đủ ô thì trả. Không bao giờ hủy vì
thiếu ô.

### Khởi động lại

Nhiệm vụ đang giữ và tiến độ đọc từ RoleData. `memory()` giữ thêm: nhiệm vụ nào, đã có mấy món, từ lúc nào, đã thua chưa, tuần này trả mấy và còn mấy lượt. Có số phiên bản ở đầu.

### Hoạt động khác cho món gì

`Activity::gives` của từng hoạt động, chỉ khi món vào được túi:

- Hải Tặc: món thưởng của nhiệm vụ hợp cấp, khi còn lượt và không đang yếu.
- Nghĩa Quân: Nghĩa Quân lệnh bài, một cái mỗi ngày ở nhiệm vụ thứ 10 liên tiếp. Mã món viết cứng trong `ProcessTask.cs`, không có trong config, nên là số trong code của bot.
- Tiêu Dao Cốc: món do quái ở các ải độ dễ rơi (`GameData::droppers`), khi còn lượt và đủ sức đi.
- Bạch Hổ Đường: như trên, với quái của cửa hợp cấp và các tầng sau nó, khi hôm nay chưa đi.
- Thi đấu môn phái: món mở được từ rương của trận (`GameData::boxes_with`), khi `use_rewards` bật và trong một ngày tới còn kỳ chưa đi.

### Log

`firm=ACCEPT task= db= left=`, `firm=PASS task= done= left= exp=`, `firm=CANCEL task= left= reason=`, `firm=SKIP reason=` (khi lý do đổi), `firm=GUARD monster= actor=`, `firm=LOSE task= why=dead`,
`firm=PAUSE reason= until=`. Ý định: `firm.talk`, `firm.accept`, `firm.turnin`, `firm.cancel`.

Đã cài đặt ở `firm.cpp`. Test: `tests/firm_criteria_test.cpp` (hàm thuần), `tests/firm_test.cpp` (từng luật ở trên với cổng giả), ca nạp config thật
`gamedata_firm_real_config`.

## Quái quá sức thì nâng sức mạnh rồi mới đánh (contract KiemTheMobile#298)

Áp dụng cho nhiệm vụ săn của chính tuyến và Nghĩa Quân. Luật nằm ở `retry` trong `contract/quest.hpp`; phần tính thời gian ở `combat/AGENTS.md`, mục "Tối đa bao lâu
một con". Bốn bước của owner:

1. **Đủ sức**: Hunter nhận việc, đánh bình thường.
2. **Quá mốc, hoặc bot chết khi đang đánh** (`why=defeat`, KiemTheMobile#308): `hunt` trả `false` hoặc `too_strong()` có giá trị khi đang săn. Ngay nhịp đó gọi `Hunter::stop`, lập `GivenUp`, `power_need()` có giá trị, `ready()` sai.
   Bộ não cho Outfitter, Builder, Sống sót nâng sức mạnh (`Retry::upgrade`). `focus()` vẫn là nhiệm vụ đang dở, để Sống sót mua bình và thức ăn.
3. **Đã nâng hết cỡ** (`PowerState::maxed`): mới chỉ đoán thì đánh thử một lần khoảng 20 giây (`fight`), vì với trùm phép đoán có lúc sai hai lần. Đã đo thật mà vẫn quá
   thì `shelve`: để con đó lại. Bot làm hoạt động khác, hết thì train, rồi quay lại khi đã đủ mạnh.
4. **Máu quái không giảm** (`why=healing`): như bước 2, không có đường riêng.

"Hết cỡ" là đủ cả bốn, với tiền và đồ đang có:

| Thứ | Hết cỡ khi | Ai báo |
|---|---|---|
| Đồ | không còn món tốt hơn trong túi, và không còn món tốt hơn mua hay đổi được bằng tiền dư trong tầm đi mua | `Outfitter::maxed` |
| Cường hóa | không còn món nào của `enhance_targets` dưới `enhance_max` mà đủ Huyền Tinh và tiền dư | `Outfitter::maxed` |
| Điểm | không còn điểm tiềm năng, điểm kỹ năng chưa cộng | `Builder::points_pending` |
| Bình, thức ăn | đủ, hoặc thiếu mà lúc này không mua được | `Survival::supplies_short`, `can_restock` |

**Lên cấp cũng là nâng sức mạnh** (owner bổ sung 26/12/2026), nhưng không làm ngay tại chỗ được nên không tính vào "hết cỡ": nó đến từ hoạt động khác và train. Không giới hạn
chênh lệch cấp: bot cấp 50 vẫn quay lại làm nhiệm vụ cấp 35. Chỉ `MinLevel`, `MaxLevel` của chính nhiệm vụ là luật server.

Khi nào đánh lại con đã để lại:

- `PowerMark` đã đổi (lên cấp, đổi món, cường hóa, học chiêu) và thời gian dự kiến với tốc độ đo lại đã xuống tới mốc. Con đó đã đo rồi thì phép tính được sửa theo nó
  (`expected_rate`). Tốc độ đo lại lấy từ quái đánh trong hoạt động khác hoặc train; không có việc nào như vậy thì đánh thử chính con đó.
- Mỗi tình trạng sức mạnh chỉ thử một lần, nên đổi đồ qua lại không thành vòng lặp.
- Lúc bị từ chối đang thiếu bình, thức ăn hoặc điểm, nay đã đủ: một lần.
- Người vận hành đổi một trong ba khóa của luật này: quên hết `GivenUp`, xét lại từ đầu.
- Chờ lâu không phải là lý do.

`ready()` sai khi `retry` là `upgrade` hoặc `shelve`. Vì hoạt động không được tick lúc đó, việc xét lại nằm trong `ready()` và `set_power`. Nhiệm vụ xong hoặc đổi nhiệm vụ thì
xóa `GivenUp`. Bật lại bot hay khởi động lại worker không xóa: mục "Trí nhớ qua lần khởi động lại".

Nghĩa Quân: tới `shelve` thì xử lý như nhiệm vụ không làm được (`army_unfit`, `army_cancel_max`). Hải Tặc: không đổi.

Chính tuyến là chuỗi nối tiếp, nên để lại một trùm là dừng cả chính tuyến ở đó cho tới khi bot đủ mạnh. `status().reason` ghi câu cho người đọc, dashboard hiện ở cột Trạng thái; có đủ tên
quái, thời gian dự kiến, mốc, đã nâng gì, còn thiếu bao nhiêu:

- Đang nâng: "Vô Ưu Tử (418) cần 6 phút 11 giây để hạ, tối đa 2 phút. Đang nâng sức mạnh."
- Để lại: "Để lại Vô Ưu Tử (418): cần 6 phút 11 giây để hạ, tối đa 2 phút, còn thiếu 627 sát thương mỗi giây. Đã nâng: cấp 32 lên 33, vũ khí +2. Làm việc khác, mạnh lên
  thì quay lại."
- Quái hồi nhanh: "... máu không giảm vì nó hồi nhanh ..." thay cho thời gian.

Thời gian làm tròn lên giây. "Đã nâng" so tình trạng nay với lần bị từ chối đầu tiên; chưa đổi gì thì ghi "chưa nâng được gì".

```
main-power=UPGRADE task=254 monster=418 count=1 lacking=0|1 name=
main-power=RETRY task=254 monster=418 by=stronger|refilled|probe|config changed=level:32>33,weapon:3154+0>3154+2 name=
main-power=SHELVE task=254 monster=418 hp=111150 need-ms=370500 limit-ms=120000 short-dps=627 changed=<như trên|none> name=Vô Ưu Tử
main-power=CLEAR task=254 monster=418 reason=killed|quest-changed|config name=
```

Mỗi dòng ghi một lần khi chuyển trạng thái. Dashboard giữ dòng `SHELVE` gần nhất của bot tới khi có `RETRY` hoặc `CLEAR` (`scripts/dashboard/behavior.py`, PR cài đặt thêm ca vào
`tests/dashboard_test.py`).

### Bot chết là thua một lần (contract KiemTheMobile#308)

Thế nào là thua ở `combat/AGENTS.md`, mục "Bot chết là thua". Sau đó đi đúng các bước trên, không có cơ chế thứ hai:

1. **Lập `GivenUp` ngay trong `observe`**, khi `too_strong()` có `why = defeat`. Đừng chờ tới lượt tick: Sống sót hồi sinh và mua bình xong mới nhường, lúc đó `lacking` đã sai
   và bot quên mất mình chết vì thiếu bình. `lacking` là của `PowerState` nhận gần nhất trước khi chết.
2. **Nâng hết cỡ** (`upgrade`): bình, thức ăn, điểm, đồ, cường hóa. Không đánh trong lúc này.
3. **Lúc chết đang thiếu bình, thức ăn hoặc điểm, nay đã đủ**: đánh lại, đúng một lần cho cả nhiệm vụ.
4. **Không phải vậy, hoặc đã dùng lượt đó**: `shelve`. Bot làm hoạt động khác, hết thì farm. Chỉ quay lại khi `PowerMark` đã đổi: lên cấp, đổi món, cường hóa hoặc học chiêu. Mỗi
   tình trạng sức mạnh đánh một lần, nên chết nữa thì lại phải mạnh hơn nữa. Không giới hạn chênh lệch cấp.

Bot tắt rồi bật lại vẫn nhớ con đã để lại (mục "Trí nhớ qua lần khởi động lại"); riêng Nghĩa Quân thì quên. Nghĩa Quân cũng theo mục này: tới `shelve` thì xử lý theo `army_unfit`.

Câu cho người đọc khi `why = defeat`:

- Đang nâng: "Thiết Diều Tử (2132) đã hạ bot. Đang nâng sức mạnh."
- Để lại: "Để lại Thiết Diều Tử (2132): đã hạ bot. Đã nâng: cấp 52 lên 53. Cần lên cấp, đồ hoặc cường hóa tốt hơn rồi mới quay lại." Đang thiếu bình, thức ăn mà không mua được thì
  thêm "Đang thiếu bình hoặc thức ăn, chưa mua được." Tính ra còn quá 2 phút thì thêm phần còn thiếu bao nhiêu sát thương như trên.

Dòng `UPGRADE` và `SHELVE` thêm `why=` trước `name=`; `SHELVE` thêm cả `lacking=0|1` trước `why=` (1: lúc để lại đang thiếu bình, thức ăn hoặc điểm). Dashboard dùng nó để soạn cùng câu này; dòng cũ không có `why` thì đọc như trước.

Tiêu chí xong: hàm `defeat` trong `tests/too_strong_criteria_test.cpp`. PR cài đặt thêm ca bot chết vào `army_criteria_test.cpp`, `src/gameplay/tests/too_strong_test.cpp` (chết,
hồi sinh, mua bình, đánh lại một lần, chết nữa thì sang việc khác) và `tests/dashboard_test.py`.

Hai ca cũ chốt hành vi trái với luật mới, PR cài đặt sửa cùng lúc: `src/gameplay/combat/tests/hunter_test.cpp`, ca "hồi sinh xong thì săn tiếp" (nay phải đánh thử hoặc mạnh lên mới
được nhận lại); `tests/gameplay/control_criteria.cpp`, `death_during_control` (nay hết lượt trong giờ vẫn hồi sinh, rồi nghỉ).


Tiêu chí xong: `tests/too_strong_criteria_test.cpp` (`module_gameplay_quest_too_strong`). PR cài đặt thêm ca Nghĩa Quân vào `army_criteria_test.cpp`: để lại thì theo `army_unfit`.

## Tự tổ đội hạ trùm chính tuyến (contract KiemTheMobile#318)

Chỉ khi `boss_party` bật, có `Ports::squad` và `Ports::escort`. Nối sau bước `shelve` ở mục trên: đã nâng hết cỡ, đã đánh thử thật mà một mình vẫn quá 2 phút.
Luật thuần ở `contract/boss_party.hpp`. Gom đội, vào đội, rời đội dùng lại `Squad` của Hải Tặc.

**Ý chính:** ai kẹt trùm thì tới chỗ hẹn, lập đội với người đang đứng đó. Đội trưởng dẫn cả đội đi hạ trùm của mình, rồi nhường đội trưởng cho người kế. Đồng đội chỉ
cần đi theo đội trưởng và đánh con trùm đội trưởng đang đánh, nên không bot nào phải báo cho bot nào mình kẹt con gì. Không danh sách tên. Tìm người bằng câu rao ở kênh
thế giới như `social/AGENTS.md`, mục "Rao tìm tổ đội" (KiemTheMobile#467).

Server xử lý (`gameserver-306` `56475a6`):

- Trùm chết: người đánh đòn cuối và mọi đồng đội cùng map, còn sống, cách xác không quá 2000 đều được gọi tính nhiệm vụ, cả loại giết quái lẫn loại nhặt đồ rơi
  (`MonsterDeadHelper.cs:698-788`, `ProcessTask.cs:48-53`). Ai không giữ nhiệm vụ đó thì không được gì, kể cả người chưa tới. Đồ rơi thì mỗi người thử vận may riêng.
- Đội tối đa 6 (`KTTeamManager.cs:17`). Chỉ đội trưởng đổi được đội trưởng, gói 50022, và map phải cho phép (`KT_TCPHandler_Team.cs:735-825`).
- Trùm chính tuyến không tự đánh người đứng gần (`MonsterType` 0), sống lại sau 20 giây. Đứng cạnh chờ nhau được. Đây là số trong config lúc khảo sát, bot không dựa vào
  để bỏ qua bước nào.

### Khi nào cần đội, cần mấy người

- Số người là `people_needed`. Chưa đánh chung lần nào trong chuyến thì coi ai cũng mạnh như mình: chỉ là đoán, tối đa 6. Đã đánh chung một trận thì tính theo tốc độ
  thật của cả đội.
- Máu để tính là máu lúc này của con sẽ đánh; chưa thấy con nào thì dùng số đã biết. Vì sao: trùm bị đánh dở cần ít người hơn trùm đầy máu.
- Chưa đủ người thì đội trưởng nhường lượt (`may_lead`). Hết hai vòng không ai có trùm để đánh thì tan đội. Mỗi bot về làm việc khác, chờ giờ hẹn sau.
- Tính ra hơn 6 người là cả đội chưa đủ sức. Trùm vẫn để lại như #298: bot làm việc khác, train, lên cấp.

### Gặp nhau

1. **Giờ hẹn:** `boss_meeting`, cùng nhịp với Hải Tặc nhưng lệch nửa nhịp. Mặc định Hải Tặc hẹn đầu mỗi giờ, đội trùm hẹn giữa giờ, mỗi lần chờ tối đa 10 phút.
2. **Chỗ hẹn:** cùng chỗ với đội Hải Tặc, tính từ GameData bằng cùng một hàm. Không tính ra được chỗ nào thì không gọi đội.
3. **Ai tới:** bot đang kẹt trùm (`Retry::shelve`, đã đo thật) tới từ đầu giờ hẹn. Bot không kẹt trùm nào thì tới giúp, bắt đầu gom từ nửa sau (`Meeting::helpers`), để
   người kẹt có chỗ trước. Bot chết, đang bận chờ server, hoặc đang ở đội khác thì không tới.
4. **Gom:** `squad.gather` với `need = 2`, mọi cấp, `why = "main"`, tới `Meeting::until`. Một mình thì về.
   Gọi `gather` từ lúc còn đang đi, để lời mời tới giữa đường không bị bỏ; tới nơi mới nhận lời.

`meeting(io)` đúng từ lúc giờ hẹn mở mà bot cần đi, và suốt lúc ở trong đội. Lúc đó `ready()` cũng đúng.

### Ai giúp ai

- Bot đã qua nhiệm vụ vẫn đi giúp, vì server không cấm. Bot chưa tới nhiệm vụ đó cũng đi giúp được, nhưng không được tính trước.
- Bot kẹt trùm mà đi cùng đội thì vừa giúp vừa chờ tới lượt mình: không tính vào mức giúp.
- Bot không kẹt trùm nào thì chỉ giúp tối đa `boss_party_help_ms` trong 24 giờ gần nhất (`may_help`). Trong mức đó, giúp đội đứng trước việc của mình,
  trừ khi đang đánh dở hải tặc một mình (mục "Đánh dở một mình"). `helping(io)` đúng khi `meeting(io)` đúng mà bot không kẹt trùm nào. Hết mức thì đánh
  nốt trận đang dở rồi rời đội. Bộ nhớ chỉ có trong phiên.

### Một chuyến đi

1. **Đội trưởng** hỏi `may_lead` cho trùm mình đang kẹt.
   - Không dẫn thì `squad.promote(next_leader)`. Không nhường được sau `social_retry_ms`, thử hai lần, hoặc map cấm, thì rời đội; server tự đưa người khác lên.
   - Dẫn thì đi tới trùm như chính tuyến vẫn đi. Trả nhiệm vụ, nhận nhiệm vụ kế cũng đi như thường, cả đội theo sau. Nhiệm vụ kế lại là trùm quá sức thì đi luôn con đó;
     không thì nhường đội trưởng.
   - Nhiệm vụ kế là trùm chưa đánh thử lần nào thì trong chuyến này không cần đánh thử một mình trước: tính trước thấy quá mốc là đủ.
2. **Thành viên** gọi `Ports::escort` mỗi nhịp. Không tự làm chính tuyến của mình, trừ trả nhiệm vụ vừa xong khi NPC ở cùng map và đội trưởng còn cách không quá 1500.
3. **Chờ nhau:** đội trưởng đứng cạnh trùm chờ mọi người đang online cùng map, còn sống, cách trùm không quá `kTeamReach`. Quá `pirate_rally_ms` thì đánh nếu số người
   có mặt vẫn đủ theo `may_lead`, không thì nhường lượt.
   Người đang ra chiêu vào con khác thì chưa tính là có mặt, đội trưởng chờ người đó. "Đang" là có ra chiêu trong 10 giây gần nhất. Đội trưởng nhận ra bằng đúng
   cách thành viên nhận ra đội trưởng đang đánh con nào (bước 4), nhưng xét mọi quái đang thấy, không chỉ quái nhiệm vụ. Không rõ đang đánh con nào thì vẫn tính là có mặt.
4. **Đánh:** đội trưởng ra đòn trước, `HuntGoal::party` là số người có mặt, `trial = true`. Trùm máu chưa đầy mà nhìn 10 giây không thấy giảm thì vẫn đánh. Vì sao: trùm
   bị đánh dở không hồi máu, chờ nó đầy thì đội trưởng chờ mãi.
   Thành viên chỉ vào khi máu con đó đang giảm (có lần giảm trong 10 giây gần nhất) và đội trưởng đứng cách nó không quá 600 (`leader_target`; đây là cỡ tầm chiêu, không phải tầm đuổi của trùm, nên không đổi theo KiemTheMobile#322). Vì sao: chỉ xét máu chưa
   đầy thì thành viên xông vào trước đội trưởng.
   Cách bot biết đội trưởng đang đánh con nào: gói 45010 (ra chiêu) gửi cho mọi người đứng gần, có chỗ đứng và hướng quay, không có mục tiêu. Con được chọn phải mất máu từ
   lúc đội trưởng ra chiêu và nằm trước mặt anh ta. Con đội vừa hạ trong lượt này xếp sau, trừ khi nhiệm vụ của nó cần nhiều con hoặc nhặt đồ. Vì sao: đòn lan làm trùm bên
   cạnh cũng mất máu, nên chỉ xét máu giảm thì thành viên tự mở trận lúc đội trưởng đi vắng (chuyến 28/12/2026).
   Ba chiêu liền của đội trưởng nhắm con khác thì thành viên bỏ con đang đánh, sang đánh cùng.
   Cả đội đánh đúng một con: chọn xong thì đặt `HuntGoal::actor`. Vì sao: hai con cùng mã đứng gần nhau thì mỗi bot lấy con gần mình nhất. Đang đánh thì không ai rời trùm quá `kTeamReach`, trừ lúc chết.
5. **Đánh mấy lần:** đánh lại tới khi nhiệm vụ của đội trưởng đủ. Người khác đang giữ cùng nhiệm vụ được tính luôn trong mỗi lần. Ai còn thiếu thì chờ lượt mình.

### Khi có chuyện

- **Một người chết:** những người còn lại đánh tiếp. Người chết hồi sinh theo luật của Sống sót rồi quay lại. Trùm chết lúc người đó vắng thì người đó không được tính, ghi
  `MISSED`; đội trưởng bị vậy thì đánh con sau.
- **Cả đội chết**, tức không ai còn sống trong 2000 quanh trùm suốt 10 giây: tính là thua, như Hải Tặc.
- **Người ngoài đang đánh trùm** (máu trùm đang giảm khi đội chưa ra đòn): không chen vào; có con khác cùng mã đang yên thì đánh con đó, không thì chờ con sau. Vì sao:
  máu chưa đầy có thể là do lần đánh dở trước, không phải do có người đang đánh. Đội đang đánh mà người ngoài lấy mất, nhiệm vụ không tăng: `STOLEN`,
  không phải thua, đánh con sau. Chờ và mất tổng cộng quá `pirate_rally_ms` thì nhường lượt.
- **Có người rời đội, rớt mạng:** hỏi lại `may_lead` với số người mới. Đang giữa trận thì đánh nốt theo mốc 2 phút.

### Mốc 2 phút cho cả đội

- Cùng luật của #298, nhưng tốc độ là máu trùm mất do cả đội đánh: tối đa 2 phút, lố 10 %, thấy không kịp thì dừng sớm nhất sau khoảng 20 giây.
- Trận theo đội không tính vào sức riêng của bot (`combat/AGENTS.md`).
- **Thua một lần thì đổi hướng:** ghi `TeamLoss`. Chỉ đánh lại con đó khi đông người hơn, tổng cấp cao hơn, hoặc chính mình mạnh lên. Trong lúc chờ, đội đi trùm của
  người khác.
- **Đội trưởng nhường giữa trận khi trùm còn sống** là đội đã thua: thành viên cũng ghi `TeamLoss` (`why=leader`). Vì sao: không ghi thì tới lượt mình lại dẫn đội
  đánh y như cũ. Trừ khi số đo của trận cho thấy đội hạ kịp trong 2 phút: đội trưởng thôi vì đã đủ nhiệm vụ (con cùng tên đứng cạnh chết vì đòn lan), không phải thua.
- Con vừa đánh dở thì thành viên không vào lại khi máu nó còn đang giảm, và nhớ mọi con như vậy trong chuyến. Vì sao: chỉ nhớ một con thì hai con cùng mã thay nhau lọt,
  mỗi lần vào lại xóa bộ đếm lượt, và đội nhường đội trưởng mãi không tan.
- Con đã để lại khi đánh một mình (`GivenUp`) giữ nguyên, trừ khi nhiệm vụ xong.

### Tan đội

Mỗi bot tự rời (`squad.leave()`) khi một trong các điều sau đúng, và luôn đánh nốt trận đang dở:

- hết `pirate_party_outing_ms`;
- `party_round` là `over`;
- đội còn một mình;
- hết mức giúp (chỉ bot đi giúp);
- `boss_party` hay `activity_main_quest` bị tắt.

Rời xong thì `meeting` sai, bot chọn lại việc theo `activity_order` như trước.

**Với Hải Tặc:** hai giờ hẹn không chồng nhau, vì schema đã buộc `pirate_party_every_ms` lớn hơn hai lần `pirate_party_wait_ms`. Đang trong chuyến nào thì đi hết chuyến đó,
bỏ qua giờ hẹn kia. Đánh hải tặc một mình không phải là chuyến đi cùng đội: mục "Đánh dở một mình". Hai hoạt động có hai `Squad` riêng, nên không ai rời nhầm đội của bên kia.

**Tiền:** không tiêu đồng. Trong chuyến, `power_need()` trống nên không mở lượt đi mua đồ; bình và thức ăn vẫn mua theo Sống sót trước khi tới chỗ hẹn.
Mua đủ trước giờ hẹn. Trong chuyến, còn thức ăn trong túi hoặc còn hiệu ứng thức ăn thì không bỏ đi mua vì hết bình máu; hết sạch thức ăn thì đi mua như thường.

### Dashboard và log

`status().reason`, hiện ở cột Trạng thái:

- Chờ giờ hẹn: câu "Để lại ..." của #298, thêm "Cần 4 người, hẹn lập đội sau 12 phút."
- Đang gom: "Tìm đội hạ Vô Ưu Tử (418): có 2 người, cần 4. Gom thêm 6 phút."
- Đội trưởng đi: "Dẫn đội 4 người đi hạ Vô Ưu Tử (418)." Chờ nhau: thêm "Đã tới 3/4 người."
- Thành viên: "Đi cùng đội của ktt391b118 (6 người)." Bot đi giúp thêm: "Đã giúp 35 phút hôm nay, tối đa 2 giờ."
- Thua: "Đội 4 người cần 2 phút 40 giây để hạ Vô Ưu Tử (418), tối đa 2 phút. Chờ đội đông hoặc mạnh hơn."

```
main-party=SEEK task=254 monster=418 need=4 have=2 until= name=Vô Ưu Tử   (ghi lại mỗi khi số người đổi)
main-party=SQUAD size= leader= levels= role=stuck|help
main-party=LEAD task= monster= need= size= round=first|second name=
main-party=RALLY present= size=
main-party=START task= monster= party= name=
main-party=WIN task= monster= party= took-ms= rate= name=
main-party=LOSE task= monster= party= why=slow|healing|limit|wipe|leader rate= need-ms= name=
main-party=STOLEN|MISSED|DOWN task= monster=
main-party=PASS to= reason=no-boss|need-more|lost-same|rally
main-party=DISBAND reason=outing|over|alone|help-limit|config
```

`name=` luôn ở cuối dòng.

Tiêu chí xong: `../tests/boss_party_sim_test.cpp` (ba bot với chính tuyến, Hunter, Squad, Follower thật trên một server giả) và
`tests/boss_party_criteria_test.cpp` (`module_gameplay_quest_boss_party`), có cả ca `STOLEN`, `MISSED`, `DOWN`, có người rời đội, hết giờ chuyến đi.
Luật "đang ra chiêu vào con khác thì chưa có mặt": ca `busy_member` trong `boss_party_sim_test.cpp`, bật bằng `KTMBOT_PIRATE_RULES_CRITERIA`.
Code: luật thuần ở `boss_party.cpp`, chuyến đi ở `boss_trip.cpp`, nối vào `main_quest.cpp`.
"Đang ra chiêu vào con khác" là `BossTrip::elsewhere`, dùng chung `struck` và `aimed` với `leader_mobs`. "Không bỏ đi mua" là `SupplyBuyer` trong `../brain.cpp`,
chỉ áp khi ở đội của chính tuyến.

## Trí nhớ qua lần khởi động lại (contract KiemTheMobile#363)

Khởi động lại worker, hay tắt rồi bật bot, không được làm bot quên một lần thua. "Thua một lần là phải đổi hướng" tính theo nhân vật, không theo
lần chạy. Đường đi của dữ liệu ở `src/worker/AGENTS.md`, mục cùng tên; đây là phần của `Activity::memory` và `Activity::recall`.

Hai ca thật trên QA 175, cùng bot `ktt391b118`:

- 28/12/2026 23:55 thua hải tặc 3000. Worker khởi động lại 29/12 10:03. 10:05 bot đánh lại đúng con đó, thua sau 19 giây, log lại ghi `attempt=1`.
- 29/12/2026 14:49 bot tính cần 3 người từ `dps` thường ngày đo được (294). Các lần thua cũ đã xóa vì vừa trả xong nhiệm vụ. Worker khởi động lại
  lúc 14:50, bot mất số đo nên coi như một mình đủ sức, nhận nhiệm vụ 6020 rồi chết lúc 15:38. Ca này chỉ nhớ lần thua thì không chặn được.

### Nhớ gì

Chỉ nhớ thứ mà mất đi thì bot lặp lại một lỗi đã biết:

| Của ai | Nhớ | Mất thì sao |
|---|---|---|
| Hải Tặc | Các lần thua: nhiệm vụ, quái, khoảng cấp, số người, cấp, máu, đồ, buff, `strength`, `dps` trận, `dps` thường ngày, máu cả đội, dòng số liệu | Đánh lại y như cũ |
| Hải Tặc | Đang STOP và lý do | Đánh lại dù đã hết hướng |
| Hải Tặc | `dps` thường ngày | Tưởng một mình đủ sức |
| Hải Tặc | Số lượt còn lại, số lần đã hủy, ngày máy chủ của hai số đó | Hủy quá `pirate_cancel_max` trong ngày |
| Hải Tặc | Nhiệm vụ đang đánh dở một mình | Có `dps` nên đòi tìm đội, bỏ trận đang đánh |
| Hải Tặc | Giá trị các khóa Hải Tặc lúc ghi | Không biết người đã đổi khóa |
| Chính tuyến | Con quái đang phải dừng (`GivenUp`), nhiệm vụ của nó, đang nâng, đã để lại hay đang đánh lại, ba khóa của luật 2 phút | Đánh lại y như cũ |
| Chính tuyến | Lần đội hạ trùm thua theo từng quái (`TeamLoss`) | Cả đội đánh lại y như cũ |

Không nhớ: mục tiêu, đường đi, đội, giờ hẹn, chuyến đang đi, trận đang đánh, tạm thôi, mức giúp `boss_party_help_ms`, câu hiện trên dashboard. Khởi động
lại thì tính lại từ trạng thái server. **Nghĩa Quân không nhớ gì:** mặc định bot hủy nhiệm vụ quá sức, mất nhớ thì tốn một lần thử.

`dps` thường ngày: nhớ ngay khi đo đủ 60 giây lần đầu, sau đó nhiều nhất 5 phút một lần để ít ghi kho. Khởi động lại thì dùng số đã nhớ cho tới khi đo đủ 60
giây mới, rồi chỉ dùng số mới.

### Khi đọc lại

- Hải Tặc còn lần thua mà không đi theo đội và không đang đánh dở: vào WEAK, đồng hồ `pirate_weak_max_ms` đếm lại từ đầu. Đang STOP thì vẫn STOP. Lúc xét đánh
  lại, so với đúng cấp, máu, đồ lúc thua; `attempt` đếm tiếp.
- Sang ngày mới của máy chủ (gói 23) thì số lượt và số lần hủy tính lại, như khi đang chơi.
- Chính tuyến: con đã để lại thì xét lại ngay bằng sức mạnh hiện tại, chưa mạnh lên thì để lại tiếp. Đang đánh lại dở thì được đánh lượt đó: trận chưa có kết quả.
  Không còn giữ nhiệm vụ đó thì quên.
- `TooStrong::count` về 0, vì Hunter của phiên mới đếm từ 1. `count` 0 vẫn là đang phải dừng.

### Khi nào quên

| Chuyện xảy ra | Quên |
|---|---|
| Trả xong nhiệm vụ, có nhiệm vụ khác, thắng trùm | Như luật từng mục ở trên |
| Đổi giá trị khóa `activity_pirate` hoặc một khóa `pirate_*` | Mọi lần thua, WEAK, STOP của Hải Tặc. `dps`, số lượt, số lần hủy vẫn giữ |
| Đổi một trong `hunt_max_kill_ms`, `hunt_probe_ms`, `hunt_kill_slack_percent` | Con quái chính tuyến đang phải dừng |
| Đổi khóa khác | Không quên |
| Bản mới thêm hoặc bớt khóa | Không quên: khóa chỉ có ở một bên thì bỏ qua |
| Tắt bật bot, khởi động lại worker, để lâu | Không quên |
| Đổi phái | Không có luật riêng: lần thua vẫn giữ, `dps` đo lại sau 60 giây. Chính tuyến thấy chiêu đổi thì tự xét lại |
| Văn bản hỏng, cụt, phiên bản lạ | Bỏ cả văn bản của hoạt động đó, chơi như chưa nhớ gì |

Đổi khóa lúc bot đang chơi hay lúc đang tắt đều như nhau: so giá trị khóa đã nhớ với config đang dùng. Muốn bot thử lại ngay thì tắt rồi bật công tắc Hải Tặc.

### Văn bản

Mỗi hoạt động tự chọn định dạng, bắt đầu bằng số phiên bản. Văn bản bị cắt hay thừa phải nhận ra được. PR đổi định dạng phải đọc được bản liền trước, vì lên
bản chính là lúc cần nhớ. Không ghi mốc `now_ms`: đồng hồ đó không còn nghĩa sau khi khởi động lại.

Tiêu chí xong: phần cùng tên trong `tests/pirate_criteria_test.cpp`, `tests/too_strong_criteria_test.cpp`, `src/gameplay/tests/boss_party_sim_test.cpp`.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/quest/*
- src/gameplay/npc/dialogue.hpp (đã dời sang `dialogue.hpp`)
- src/worker/main_quest.hpp
- src/worker/qa_quest.hpp (QA)

## Build và test riêng

- Target `ktmbot_gameplay_quest` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_quest` chạy test trong `tests/` của module (gồm `module_gameplay_quest_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Contract luôn ở trong game (`contract/luon-trong-game`)

Đủ `quest_max_completed` nhiệm vụ: trước đây MainQuest trả `reload` để kiểm nhiệm vụ cuối đã lưu ở phiên mới. Nay
`done` ngay trong phiên bằng bằng chứng server của lần trả nhiệm vụ (gói nhiệm vụ xong, exp/bạc/vật phẩm), log
`main-quest=PASS count= last= level= xp= role= generation=` với thế hệ kết nối hiện tại. Kiểm đã lưu xuống GameDB là
việc của QA oracle (`tests/gamedb_oracle.py`), không phải của bot. MainQuest không chuyển `reload` của module con.
