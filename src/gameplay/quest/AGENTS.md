# Module `src/gameplay/quest`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Một routine tự làm chính tuyến theo dữ liệu: đọc danh sách nhiệm vụ từ GameData, nhận, làm mục tiêu theo TaskType bằng handler chung, trả và nhận thưởng. Không có code riêng cho từng nhiệm vụ; TaskType chưa hỗ trợ thì dừng và báo rõ.

## Contract cung cấp

`make_main_quest(data, ports)` trả `Activity` có id `main_quest`; `supported(target)` cho test độ phủ. Nhiệm vụ thu thập giao `Ports::gatherer` (contract hái vật).
`make_army(data, ports)` trả `Activity` id `army` (Nghĩa Quân), `army_supported(target)` (contract B5, mục dưới).
`make_pirate(data, ports)` trả `Activity` id `pirate` (Hải Tặc), `pirate_supported(target)` (contract Hải Tặc, mục dưới).

Nghĩa Quân và Hải Tặc dùng chung khung nội bộ `daily_quest.hpp` (`DailyQuest`): tra nhiệm vụ theo loại, về NPC, mở hội thoại, nhận,
trả, hủy, chờ server xác nhận, giao Hunter, tạm thôi. Lớp con chỉ giữ luật riêng: đọc chữ hội thoại, chọn mục, làm mục tiêu. Số đo sức
mạnh và các lần thua của Hải Tặc ở `pirate_fight.hpp`. Lựa chọn hội thoại chỉ gửi khi đã hơn 600 ms từ lựa chọn trước hoặc lần báo
EXP gần nhất, vì server bỏ im lặng lựa chọn tới trong 500 ms.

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
  số lần hủy tới 5, lần thứ sáu trở đi đặt chuỗi liên tiếp về 0.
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
  - Không làm được: `army_supported(target)` sai, Hunter hoặc Crafter từ chối (lý do của con), `army_craft` tắt với
    nhiệm vụ chế đồ, hoặc không có NPC/đường tới được.
- Không làm được: `army_unfit = cancel` và C < `army_cancel_max` (C đã đọc được) thì về NPC, chọn 3 nếu server đưa ra,
  chờ 139 tiến độ -1 của đúng `db_id` rồi nhận nhiệm vụ mới. Ngược lại (`skip`, hết lượt hủy hoặc C chưa rõ) thì tạm thôi,
  giữ nhiệm vụ.
- Đủ tiến độ (139): dừng Hunter, về NPC, chọn 2. Xác nhận khi nhiệm vụ biến khỏi danh sách (139 tiến độ -2 hoặc 156 đúng
  `db_id`); log `army=PASS task=<T> today=<N+1> exp=<exp server báo từ lúc chọn 2>`. Hết `reply_ms` mà nhiệm vụ còn thì
  ý định đóng `rejected`, bot mở lại hội thoại (server từ chối khi túi đầy hoặc thiếu vật phẩm, `:661-697`).
- Tạm thôi: `ready` sai trong `army_recheck_ms` kể từ lúc quyết định, log `army=PAUSE reason=<lý do> until=<ms>`; bộ não
  chọn hoạt động khác. Hết thời gian thì về NPC xét lại. Config mới (`set_behavior_config`) xóa trạng thái tạm thôi để
  người vận hành đổi khóa là bot xét lại ngay.
- `focus()`: nhiệm vụ đang làm (`task`, `target`, `progress`, `ready`, `db_id`) cho sống sót; nullopt khi không có.
- `set_active(false)`: làm xong hành động đang chờ server, không nhận nhiệm vụ mới, dừng Hunter.
- Log `army=ACCEPT task=<T> db=<db>`, `army=TURNIN task=<T>`, `army=CANCEL task=<T> reason=<lý do>`,
  `army=PAUSE ...`, `army=BLOCKED reason=<lý do>`; vết `dialog` như chính tuyến. Mọi gói có `ProtocolRequest`
  (`army.talk`, `army.accept`, `army.turnin`, `army.cancel`) qua `io.start`/`io.finish`, mất kết nối thì
  indeterminate, không gửi lại.
- Khóa hành vi: `activity_army` (bộ não), `army_max_per_day`, `army_unfit`, `army_cancel_max`, `army_craft`,
  `army_recheck_ms`, cùng `decision_ms`, `reply_ms`, `arrival_tolerance`, `npc_probe_*` như chính tuyến. Không có giá trị
  mặc định trong code.

Chính tuyến bỏ qua nhiệm vụ khác loại: `make_main_quest` chỉ chọn nhiệm vụ đang làm có `kind == main` (hiện engine lấy
cả nhiệm vụ Nghĩa Quân đang làm khi không có nhiệm vụ chính tuyến dở, rồi báo `target capability not implemented`).

Tiêu chí xong (cờ `KTMBOT_B5_CRITERIA`; PR cài đặt bỏ điều kiện cho test của mình):
`tests/army_criteria_test.cpp` (CTest `module_gameplay_quest_army_criteria`) với GameData, Hunter, Crafter giả:
`army_supported`; chưa có config thì `failed`; `ready` theo cấp, phái; nhận (50004 rồi 50006 lựa chọn 1), giao Hunter
đúng quái/map/số, focus; đủ tiến độ thì về trả lựa chọn 2, không bao giờ 31; `army_max_per_day` đạt thì không nhận và
tạm thôi tới `army_recheck_ms`; hội thoại không có lựa chọn 1 thì tạm thôi; nhiệm vụ chế đồ khi `army_craft` tắt thì
hủy (lựa chọn 3) rồi nhận nhiệm vụ mới; C đạt `army_cancel_max` hoặc `army_unfit = skip` thì không hủy; `army_craft`
bật thì giao Crafter; chính tuyến không làm nhiệm vụ Nghĩa Quân đang dở.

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

- **Trận** bắt đầu ở đòn đầu của bot trúng hải tặc của nhiệm vụ (actor có mã `target_id`), hết khi nó chết hoặc bot thua. Đi đường
  và chờ hồi sinh không tính vào trận.

| Chuyện xảy ra | Tính là thua | Vì sao |
|---|---|---|
| Bot chết giữa trận | Có, `why=death` | Bot không chịu nổi; quay lại y như cũ thì chết tiếp |
| Trận dài quá `pirate_fight_max_ms` | Có, `why=timeout`; bot gọi `Hunter::stop` | Bot không hạ nổi; đánh thêm cũng vậy |
| Người khác đánh đòn cuối | Không, log `pirate=STOLEN` | Không nói gì về sức của bot; chờ con sau, vẫn bị `pirate_wait_max_ms` chặn |
| Bot chết ngoài trận (trên đường, quái khác) | Không | Chưa đánh hải tặc; Sống sót xử lý như thường |
| Mất kết nối, người vận hành tắt | Không | Không phải kết quả trận |

- Phải nhận ra cái chết trong `observe`, vì lúc chết Sống sót giữ nhịp và hoạt động không được tick.
- **Sức mạnh đo được** `strength = dps × hp-max`: `dps` là sát thương bot gây lên quái chia cho thời gian giao tranh, lấy trên tối
  đa 5 phút giao tranh gần nhất (hai đòn cách nhau quá 10 giây thì không tính khoảng giữa); `hp-max` là RoleData 17. Hai số nhân
  nhau vì thắng hay thua là so thời gian hạ hải tặc với thời gian sống sót.
- Thua thì ghi lại `strength`, cấp, máu tối đa, đồ đang mặc, rồi vào **WEAK**: giữ nhiệm vụ, `ready` sai, để hoạt động khác lên cấp
  và Outfitter mua, cường hóa đồ. Có `pirate_party` thì tìm đội trước (mục "Đi săn theo đội").
- Chỉ đánh lại khi đủ **cả hai**: có ít nhất một thứ đã đổi so với lần thua (cấp, máu tối đa, món đang mặc hoặc cấp cường hóa), và
  `strength` ≥ lần thua có `strength` lớn nhất × (1 + `pirate_stronger_percent` / 100). Điều kiện đầu chặn trường hợp chỉ là số đo
  dao động. Chờ lâu không đủ để đánh lại. Lúc đánh lại ghi `pirate=RETRY` nêu đã đổi gì.
- **Hết hướng**: ở WEAK liên tục quá `pirate_weak_max_ms` mà chưa đủ mạnh thì vào **STOP**: `ready` sai tới khi có config mới hoặc bật
  lại bot, `status().reason` ghi rõ để dashboard hiện, và log lại số liệu từng lần thua. Xét việc này trong `observe`, vì hoạt động không sẵn sàng thì
  bộ não không tick. Không cần trần số lần thua: mỗi lần
  đánh lại đòi mạnh hơn hẳn, nên không thể lặp vô hạn.
- Config mới xóa tạm thôi, WEAK, STOP và các lần thua đã nhớ. Bộ nhớ này chỉ có trong phiên: bot không tự đăng nhập lại, nên chỉ
  mất khi người vận hành bật lại bot.

Log (mỗi dòng một sự kiện, khóa cố định để thống kê):

- `pirate=ACCEPT task= db= left=<N>`, `pirate=TURNIN task=`, `pirate=PASS task= left= exp=`, `pirate=CANCEL task= reason=`,
  `pirate=PAUSE reason= until=`, `pirate=BLOCKED reason=`, `pirate=STOLEN task= monster=`.
- `pirate=WIN` và `pirate=LOSE` có cùng số liệu của trận: `task= monster= level= hp-max= gear=<mã món>+<cấp cường hóa>,...
  strength= seconds= dealt= dps= taken= taken-max= taken-other= boss-hp-start= boss-hp-left=`; `LOSE` thêm `why= attempt=<n>`. `dealt` là tổng sát thương bot gây lên hải tặc, `taken` là hải tặc gây lên bot, `taken-max` là đòn nặng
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
  hoặc lớn nhất trong các nhiệm vụ hợp cấp khi chưa nhận. `dps` như phần "Khi thua", cần ít nhất 60 giây giao tranh. Thiếu
  một trong hai số thì chưa kết luận: `need_damage = 1`.
- `need_after_loss`: 1 khi chưa thua nhiệm vụ nào cùng khoảng cấp. Đã thua thì là số `n` nhỏ nhất, lớn hơn số người của lần thua gần
  nhất, mà `dps × n × (n × hp-max)` đủ mức `pirate_stronger_percent` so với `strength` lớn nhất đã thua. Nếu bản thân đã mạnh hơn
  đủ mức với đúng số người cũ thì giữ số người cũ.
- `need = max(need_damage, need_after_loss)`: 1 thì đánh một mình; 2–6 thì tìm đội; trên 6 thì WEAK, làm việc khác để mạnh lên.
- Thua một mình thì tìm đội ngay ở giờ hẹn kế tiếp. Trong lúc chưa tới giờ hẹn hoặc không đủ người, hoạt động khác vẫn chạy nên
  bot vẫn lên cấp và nâng đồ. Mạnh lên đủ để `need` về 1 thì lại đánh một mình.

Gặp nhau, không cần bot nào biết bot nào:

1. **Giờ hẹn:** mốc `now_ms - now_ms % pirate_party_every_ms`. Cần đội thì `ready` chỉ đúng trong `pirate_party_wait_ms` đầu của mốc, hoặc
   khi đã trong đội. Các bot cùng máy có chung đồng hồ (`steady_clock`) nên cùng mốc, kể cả khác worker.
2. **Chỗ hẹn:** NPC nhận nhiệm vụ ở map có mã nhỏ nhất trong các chỗ đặt mà cấp vào được và cho lập, mời, vào đội. Ai cũng tính ra
   cùng chỗ.
3. Tới nơi thì đọc số lượt còn lại trước; hết lượt thì tạm thôi, không vào đội. Còn lượt thì `squad.gather` với khoảng cấp của
   nhiệm vụ và `need`.
4. **Đủ người** (`view().complete`): còn giữ nhiệm vụ Hải Tặc cũ thì hủy (mất 1 lượt, tính vào `pirate_cancel_max`), vì server không cho
   đội nhận khi có người đang giữ. Không được phép hủy thì không tìm đội từ đầu. Chỉ hủy khi đội đã đủ, để không mất lượt vô ích.
5. Đội trưởng chờ `reply_ms` rồi bấm nhận; hỏng thì thử lại mỗi `social_retry_ms`. Thành viên không bấm, chờ gói 125.
6. Hết `pirate_party_wait_ms` chưa đủ người: `squad.leave()`, chờ mốc sau. Đủ người mà hết thêm một `pirate_party_wait_ms` chưa nhận được
   nhiệm vụ cũng vậy (có người không đủ điều kiện).

Cùng đánh:

- Mỗi bot tự đi tới map (Mover) và tự đánh (Hunter), không cần đi theo nhau. Tới gần thì dừng ở ngoài tầm đuổi 600 của hải tặc.
- Bắt đầu khi mọi thành viên đang online đã có mặt (cùng map, còn sống, cách chỗ xuất hiện ≤ 1500 theo 50023). Hết
  `pirate_rally_ms` thì đánh nếu số người có mặt ≥ `need`, không thì giải tán, giữ nhiệm vụ.
- **Một người chết mà đội còn người đánh:** chưa phải thua, log `pirate=DOWN`; hồi sinh rồi quay lại, vẫn là trận đó. Hải tặc chết lúc
  nó chưa về kịp thì nó không được tính: log `pirate=MISSED`, nhiệm vụ còn giữ, xử lý như bước 4 ở lần gom đội sau.
- **Rớt mạng hoặc rời đội:** server bỏ người đó khỏi đội. Còn ≥ `need` người thì đánh tiếp, thiếu thì đánh nốt trận đang dở rồi giải tán.
- **Tụt lại hoặc bận việc khác:** không chờ quá `pirate_rally_ms`; bot đang bận thì không tới giờ hẹn, không ai chờ nó.
- **Đội thua** khi trận đã bắt đầu, hải tặc còn sống mà không thành viên nào còn sống trong 2000 quanh nó suốt 10 giây (hai lần
  50023): `why=wipe`; hoặc quá `pirate_fight_max_ms`. Mỗi bot tự ghi `strength = dps × n × tổng hp-max của đội`.
- Đội thua một lần thì giải tán. Lần sau `need_after_loss` tăng, tức là phải thêm người, hoặc cả nhóm phải mạnh hơn. `pirate=RETRY` ghi
  cả `size:<cũ>><mới>`. Đã 6 người mà chưa mạnh hơn thì WEAK, rồi STOP như phần "Khi thua".

Giải tán (`squad.leave()`, mỗi bot tự rời) khi: hết `pirate_party_outing_ms` và không còn trận hay nhiệm vụ chờ trả; hết lượt hoặc đạt
`pirate_max_per_day`; đội thua; còn ít hơn `need`; `set_active(false)` hay config tắt. Trả xong mà còn giờ, còn lượt thì cả đội ở lại chỗ
hẹn nhận nhiệm vụ tiếp.

Log thêm: `pirate=SEEK need= need-damage= need-loss= dps= max-hp= until=`, `pirate=SQUAD size= leader= levels=`,
`pirate=RALLY present= size=`, `pirate=DOWN`, `pirate=MISSED`, `pirate=DISBAND reason=`. `WIN`, `LOSE` có thêm `size=`.

Cài đặt: Hunter đứng yên ngoài map đích và nêu lý do suốt 10 giây thì coi như không có đường (`pirate_unfit`). Hải tặc biến mất ngay
cạnh bot 10 giây mà không thấy lúc nó chết thì cũng là `STOLEN`, ghi `evidence=gone`. Thua khi chưa đo được `dps` (chưa đủ hai đòn) thì
lấy số đo đầu tiên có được sau đó làm mức đã thua.

Tiêu chí xong: `tests/pirate_criteria_test.cpp` (CTest `module_gameplay_quest_pirate_criteria`).

Cài đặt đi săn theo đội: đang giữ nhiệm vụ đã bắt đầu đánh một mình thì đánh cho xong, không đổi sang tìm đội giữa chừng vì số đo dao
động. Bị tắt khi còn trong đội thì `status().busy` tới lúc rời đội xong. Bot không thấy trận kết thúc (chết, hồi sinh ở map khác, đồng đội
cũng không còn ở map đó 10 giây) thì là `MISSED`; đồng đội rời đội ngay sau đó thì tính là đội đã thua, vì không được đánh lại y như cũ.

## Thua thì mạnh lên rồi mới đánh lại (contract KiemTheMobile#308)

Ca thật: bot cấp 52 hết nội lực, quay lại quái 2132 sau mỗi lần chết chừng 78 giây, tới khi hết lượt hồi sinh. Áp dụng cho nhiệm vụ săn của chính
tuyến (`kill_monster`, `monster_drop`). Luật nằm ở `rematch`, `training_ground` trong `contract/quest.hpp`. Hải Tặc cũng phải gọi `rematch` (với
`refill_used = true`, `dps` và `hp_max` đã nhân theo đội) thay cho phép so riêng của nó, hành vi Hải Tặc không đổi. Đo `dps` dùng chung `Power`.

### Thế nào là thua

| Chuyện xảy ra | Tính thua | Vì sao |
|---|---|---|
| Chết ở map mục tiêu, trong 10 giây trước đó bot đã đánh hoặc bị đánh bởi quái mục tiêu | Có | Bot không chịu nổi mục tiêu |
| Chết ở chỗ khác (đi đường, quái khác) lần đầu của nhiệm vụ này | Không, log `main-fight=DOWN` | Có thể do xui |
| Chết như vậy lần thứ hai của cùng nhiệm vụ | Có, `why=route` | Đi lại đúng đường cũ thì chết tiếp |
| Vào game thấy nhân vật đang chết (server mở bảng hồi sinh), nhiệm vụ săn đang dở và map đang đứng là map mục tiêu | Có, `why=login` | Bot vừa bật lại không nhớ lần thua, nhưng xác nằm ngay chỗ đánh |
| Mất kết nối, người vận hành tắt | Không | Không phải kết quả trận |

- Phải nhận cái chết trong `observe`: lúc chết Sống sót giữ nhịp, hoạt động không được tick. Một lần chết chỉ tính một lần.
- Chết khi đang luyện cấp là thua, `why=train` (mục "Sau khi thua").
- Chết vì vừa hết bình cũng là thua, nhưng `Condition` ghi thứ đang thiếu (`set_lacks` từ Sống sót, `Builder::points_pending`) nên bù đủ là được đánh lại ngay một lần.
  Hồi sinh làm nội lực đầy lại không phải là bù: lúc thua túi hết bình thì phải có bình mới được đánh lại.
- Chưa đo được `dps` lúc thua thì lấy số đo đầu tiên có sau đó làm `strongest`, như Hải Tặc.

### Sau khi thua

Ngay ở nhịp thua: gọi `Hunter::stop`, `lost_fights()` tăng một (Outfitter mở lượt mua, xem AGENTS economy), không giao lại mục tiêu cho Hunter
khi `rematch` khác `again`. `ready()` sai, `can_train()` đúng. Thứ tự làm mạnh lên:

1. **Bình và thức ăn**: Sống sót mua lại, ăn, uống. Còn thiếu là `refill`.
2. **Điểm chưa cộng**: Builder. Còn điểm là `refill`.
3. **Trang bị**, rồi 4. **cường hóa**: Outfitter, lượt mua dịp "yếu", chỉ tiêu tiền dư.
5. **Lên cấp**: `training_ground` với nhịp săn đo được (`Pace`), giao Hunter một `HuntGoal` quái đó. `focus()` vẫn là nhiệm vụ đang dở, để Sống sót
   vẫn mua và ăn. Chọn lại khi lên cấp, không đổi bãi giữa chừng vì số đo dao động. Tiến độ nhiệm vụ do quái luyện cấp mang lại (nếu có) vẫn được ghi.

Bước 1 tới 4 do Sống sót, Builder, Outfitter tự làm vì được tick trước hoạt động, không cần quest điều khiển. `rematch` xét lại ở mỗi nhịp được tick
và ở `ready()`; `again` thì ghi `main-fight=RETRY`, đặt `refill_used` nếu là nhờ bù đủ, rồi săn mục tiêu như thường.

Chết khi đang luyện cấp cũng là một lần thua (`why=train`), nhưng không đổi mức sức mạnh phải vượt để đánh lại mục tiêu: map đó vào `avoid_maps`, `training_ground` tự chọn chỗ thấp hơn hoặc ở map khác. Map của
mục tiêu nhiệm vụ luôn nằm trong `avoid_maps`.

Đổi bất kỳ món đang mặc nào, kể cả Mã bài, là "có thứ đã đổi". Vẫn phải qua mức `pirate_stronger_percent`, để đổi một món không đáng kể không
thành lý do đánh lại.

**So máu lúc không cưỡi.** Phiên Vũ (34701) cộng 600 máu chỉ khi đang cưỡi (`KPlayerEquipBody.AttackAllEquipBody`), còn bot xuống ngựa để đánh. Lên
ngựa vì vậy không phải là mạnh lên. Ca 175 ngày 26/12/2026: thua với 1.144 máu, lên ngựa thành 1.744, bot quay lại và thua ngay.

- `hp_max` luôn là máu tối đa lúc không cưỡi (RoleData 54 sai), cho cả chính tuyến và Hải Tặc, lúc thua và lúc xét lại.
- Đang cưỡi thì dùng số thấy gần nhất lúc không cưỡi, nếu cấp và đồ đang mặc vẫn như lúc đó. Chưa thấy, hoặc cấp hay đồ đã đổi, thì `hp_max` là 0:
  chưa kết luận là mạnh hơn, chờ tới khi xuống ngựa.
- Vừa xuống ngựa, server báo máu tối đa mới (166) sau gói đổi trạng thái cưỡi (50046). Từ lúc xuống tới gói 166 đầu tiên của mình vẫn tính như đang cưỡi.
- Máu đồng đội (50023) cũng chỉ ghi khi không thấy người đó đang cưỡi.

### Chọn bãi luyện cấp

So kinh nghiệm mỗi giây, không theo khoảng cấp: quái trong config server cách nhau 10 cấp, nên khoảng 5 cấp làm bot cấp 51–54 không có bãi nào.

- Kinh nghiệm một con là số server thật sự trả sau khi trừ theo chênh lệch cấp (`kill_exp`). Bot từ cấp 100 giết quái dưới cấp 90 chỉ được 1, nên các
  bãi đó bị loại.
- Thời gian một con là máu chia cho sát thương mỗi giây, cộng thời gian sang con kế tiếp. Phần cộng này do bot tự đo. Thiếu nó thì quái cấp 5 luôn thắng:
  bot cấp 52 được 20 kinh nghiệm trên 134 máu, còn quái cấp 45 là 276 trên 4.210. Nhật ký thật của ktt521c663 mất chừng 3,5 giây giữa hai con.
- Quái có tên riêng (`MonsterType` 0 nhưng 73.375 tới 247.475 máu) tự xếp cuối vì hạ lâu.
- Chưa giết được hai con liền nhau thì chưa có số đo: bỏ quái nhiều máu hơn một quái thường cấp cao hơn, rồi xếp theo phần trăm
  kinh nghiệm bị trừ, rồi kinh nghiệm trên mỗi điểm máu.

`tests/training_ground_real_config_test.cpp` in bãi được chọn cho cấp 10 tới 130 trên config server thật.

### Hết hướng

Vào STOP khi `rematch` khác `again` và không có `training_ground` nào, hoặc đã yếu liên tục quá `pirate_weak_max_ms`. Khi đó `ready()` và `can_train()`
đều sai, hoạt động khác vẫn chạy, bot không thoát game. STOP hết khi `rematch` thành `again`, khi có config mới, hoặc sau
`pirate_weak_max_ms` (khi đó xóa `avoid_maps` trừ map mục tiêu và luyện tiếp; vẫn chưa được đánh lại mục tiêu).

Nhiệm vụ trả xong thì xóa lần thua của nó. Bộ nhớ chỉ có trong phiên; bật lại bot thì mất, trường hợp xác còn nằm ở map mục tiêu đã có
`why=login`.

### Log cho dashboard

Tên quái lấy từ GameData. Dòng WEAK chỉ ghi khi nội dung đổi, thưa nhất 60 giây một dòng.

```
main-fight=LOSE task=361 monster=2132 map=87 why=death|route|login|train attempt=1 level=52 dps=310 hp-max=2100 strength=651000 missing=mana name=<tên>
main-fight=WEAK task=361 monster=2132 step=refill|grow missing=<hp-potion,mana,food,points|none> strength=<nay> need=<cần> train-map= train-monster=
main-fight=RETRY task=361 monster=2132 by=refill|stronger changed=<như pirate=RETRY>
main-fight=STOP task=361 monster=2132 losses=2 tried=<refill,gear,enhance,level> strength=<nay> need=<cần> for-ms=86400000 name=<tên>
```

`tried` là các thứ đã thật sự đổi từ lần thua đầu. Đang WEAK, STOP thì `status().reason` là câu tiếng Việt cho người đọc, ví dụ "Thua <tên>
(2132): đã mua bình, lên 1 cấp; sức mạnh 700.000, cần 781.200", và dashboard hiện nó ở cột Trạng thái như dòng `main-quest=BLOCKED` hiện nay; `RETRY`
thì xóa. PR cài đặt sửa `scripts/dashboard/behavior.py` và thêm ca vào test đọc log.

Ngoài phạm vi: Nghĩa Quân vẫn theo luật cũ của nó; ghép Huyền Tinh; tìm tổ đội cho chính tuyến.

Tiêu chí xong: `tests/stronger_criteria_test.cpp` (`module_gameplay_quest_stronger`), và `pirate_criteria_test.cpp`: các ca cũ không sửa vẫn đạt, thêm ca
so máu lúc không cưỡi (`KTMBOT_ON_FOOT_CRITERIA`, PR cài đặt bỏ cờ).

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
