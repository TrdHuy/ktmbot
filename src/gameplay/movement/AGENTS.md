# Module `src/gameplay/movement`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Tìm đường trên lưới map, đi từng đoạn có xác nhận của server, qua cổng giữa các map, hủy và tự gỡ khi kẹt.

## Contract cung cấp

`make_mover(data)` trả `Mover`.

Config hành vi (contract `config/README.md`): Mover override `set_behavior_config` và đọc khóa ở mỗi quyết định từ
bản mới nhất; kiểu, khoảng, giá trị ở `config/behavior.schema.json` và `config/behavior.default.json`, không có giá trị
mặc định trong code. Khóa: `route_travel`, `route_danger_margin`, `route_travel_max_price` (dựng `RouteRules` đủ mọi
trường ở mỗi lần lập đường), `stuck_recovery`, `stuck_max_repaths`, `stuck_retry_ms`, `stuck_reload_timeout_ms`
(hành trình tự gỡ kẹt, chụp lại lúc bắt đầu một hành trình), `move_wait_ms`, `reply_ms`, `search_limit`,
`max_waypoints`, `origin_tolerance`, `arrival_tolerance` (cổng đã kiểm dựng lại khi sai số đổi). Chưa nhận config thì
`go` trả false và `tick` trả `failed` với lý do rõ. `RouteRules` không có giá trị mặc định: Mover điền đủ mọi trường từ
config, test ghi tường minh. Test dựng `BehaviorConfig` bằng `tests/behavior_fixture.hpp`.

Cài đặt `mover.cpp` (`GridMover`) và `route.cpp` (quy tắc đi đường an toàn), log `main-step=QUEUED|CONFIRMED|RECONCILED`, `main-portal=PASS`, `main-route=PLAN|UNSAFE`, `main-travel=PASS|REJECTED`. Cổng cùng socket: `region_entry` có giá trị khi đã nhận phản hồi map đúng cửa ra; `region_entered` ghi nhận rồi chờ đăng nhập lại để xác nhận.

## Đi đường an toàn (contract `contract/di-an-toan`)

Vấn đề chạy thật: bot cấp 12 đi map 6 → 38 (nhiệm vụ 137) chỉ bằng cổng thì mọi đường đều qua map có quái thường cấp
55–85 (91, 90, 104, 111, 101...) và bị đánh chết. Người chơi thật đi Xa Phu: map 6 → Vân Trung Trấn (map 1) → cổng
1 → 38, không qua map dã ngoại nào.

Dẫn chứng (config `ktmbot-qa/bundle/resources`, source server `ktmbot-gs/GameServer/KiemThe`):

- Xa Phu (NPC 3698, `ScriptID="13"` → `LuaScripts/ScriptIndex.xml:24` `NPC/Common/XaPhu.lua`) đặt ở mọi thôn và
  thành, ví dụ `MapConfig/shiguzhen/npcs.xml:8,21` (map 6: (6290,670), (12410,5170)),
  `MapConfig/yunzhongzhen/npcs.xml:5,21` (map 1). `XaPhu.lua:13-32` mở 101 Thành Thị, 102 Tân Thủ Thôn, 103 Môn Phái,
  10011 Hoàng Thành liên server (map 1616); ở map 1616 chỉ có 100012 về map 5. `XaPhu.lua:46-100`: lựa chọn con là
  khóa của `Global_NameMapThanhID`, `Global_NameMapThonID`, `Global_NameMapPhaiID` (`ScriptGlobal.lua:274-339,
  670-695`), gọi `player:ChangeScene(ID, PosX, PosY)`. Ví dụ map 6 → map 1: lựa chọn `102` rồi `1`, đến (8242, 675).
- Miễn phí, không điều kiện cấp: không nhánh nào của Xa Phu gọi `Player.MinusMoney` hay `player:GetLevel()`.
  `ChangeScene` bỏ qua khi đã chết (`Lua_Player.cs:384-390`); `NotifyChangeMap` từ chối map không có hoặc phụ bản
  (`ClientManager.cs:1956-1971`), rồi gửi `CMD_SPR_NOTIFYCHGMAP` như khi qua cổng.
- Gói tin: bấm NPC 50004 (`KT_TCPHandler_NPCAndItem.cs:43`), server kiểm khoảng cách ≤ 5400 (`:88-99`) rồi chạy
  `OnOpen`, gửi hộp thoại 50005; trả lời 50006 (`:307-369`) **không** kiểm khoảng cách và không kiểm lựa chọn có trong
  hộp thoại; hai lần trả lời phải cách nhau ≥ `KTGlobal.DialogClickDelay` = 500 ms (`KTGlobal.cs:300`, `:344-350`).
  NPC đang có nhiệm vụ chính tuyến của bot thì hộp thoại là của nhiệm vụ, không phải Lua (`:139-142`).
- Cổng 1 → 38: `MapConfig/yunzhongzhen/teleports.xml` Code 2, (10250, 830) bán kính 100, đến (970, 1023). Map 6 và 1
  không có quái (`Monsters.xml` rỗng).
- Đường khác server cũng nhận (chưa dùng, xem "Điểm cần chốt" ở PR): gói 50038 `C2G_AutoPathChangeMap{ToMapCode,
  ItemID, UseNPC}` (`KT_TCPHandler_SystemAndAuto.cs:173-303`), server kiểm cách nút `TransferNPC` trong
  `Config/KT_AutoPath/AutoPath.xml` ≤ 100 (`KTAutoPathManager.cs:36-53`) rồi đổi map, không cần hội thoại.

Contract:

- `GameData::map_spawns(map)` và `NpcServiceKind::travel` (đích `to_map`, `arrive`, `price`, `currency`), xem
  `libs/gametypes/src/contract/game_data.hpp`.
- Quy tắc thuần trong `contract/movement.hpp`: `strongest_ordinary`, `dangerous`, `plan_route`, `route_rules`.
  Mover dùng `plan_route` cho mọi mục tiêu khác map, thay `next_map_gate`/`choose_map_route`.

Khóa config hành vi (kiểu, khoảng trong schema; giá trị trong `behavior.default.json`):

| Khóa | Ý nghĩa |
|---|---|
| `route_travel` | dùng Xa Phu và NPC dịch chuyển khác; `false` thì chỉ đi cổng |
| `route_danger_margin` | map có quái thường cấp > cấp bot + biên là map nguy hiểm |
| `route_travel_max_price` | giá tối đa một chặng NPC; 0 = chỉ NPC miễn phí |

Biên 5: Truyền Tống Phù của server chia bãi luyện theo dải 10 cấp quanh mốc ("Bản đồ luyện cấp 15" gồm map 38,
`ScriptGlobal.lua:368-395`, `Item/Common/TruyenThongPhu.lua:165-181`), nên quái ≤ cấp + 5 là vùng server dành cho
cấp đó.

Vùng phải tránh (KiemTheMobile#396): `Mover::avoid(map, areas)`. Khác "Đi vòng quái tự đánh" ở chỗ đây là luật cứng: mọi đường ở map đó coi các vùng là vật cản, không giới hạn đường vòng;
không có đường vòng thì không có đường. Vùng chứa chỗ đứng hoặc đích thì bỏ qua. Dùng cho phó bản có cổng và bẫy dịch chuyển người đi qua.

Hành vi Mover khi cài đặt:

1. Mỗi lần nhận mục tiêu khác map và mỗi lần vào map mới: `plan_route` với cấp hiện tại và tập `avoid` (map vừa chết
   khi đi xuyên qua, còn tránh khi cấp chưa vượt cấp lúc chết). Log `main-route=PLAN maps=6>1>38 legs=npc,gate`;
   có `unsafe_maps` thì `main-route=UNSAFE maps=... reason=strongest=<cấp>` và vẫn đi (như hiện tại).
2. Chặng `gate`: như cũ.
3. Chặng `npc_travel`: đi tới `at` (sai số dưới 400 như build/economy), ghi ý định `movement.travel` trước khi gửi;
   bấm NPC (50004), chờ 50005 trong `reply_ms`, trả lời lần lượt `selections` bằng `World::dialog_reply` (50006),
   mỗi lần cách ≥ 500 ms. Server đổi map thì báo qua `region_entry`/`region_entered` với `destination_map = to_map`,
   giống cổng; log `main-travel=PASS npc= from= to=`.
4. Hộp thoại không phải của Lua (nhiệm vụ), không có 50005, hoặc sau lựa chọn cuối không đổi map trong `reply_ms`:
   log `main-travel=REJECTED reason=...`, bỏ cạnh NPC đó tới khi đổi cấp, rồi lập lại đường.
   Không `failed` chỉ vì một cạnh NPC hỏng khi còn đường khác.

Cài đặt (PR `feat/di-an-toan`, các điểm owner chưa chốt dùng mặc định của contract):

- `route.cpp`: Dijkstra ngược từ map đích với chi phí (map nguy hiểm, số chặng, số chặng NPC, giá), rồi đi xuôi chọn
  cạnh tối ưu, ngang nhau thì điểm bắt đầu chặng gần nhất. `plan_route` dựng cổng như Mover với sai số 0; Mover gọi
  `plan_route_on` (`route.hpp`) với chính `gates_` của nó và các cạnh NPC đang bị bỏ.
- Map tránh: map bot chết khi đi xuyên qua (không phải map đích), giữ tới khi cấp vượt cấp lúc chết (ý tưởng
  `choose_map_route` của `feat/b4-ghep`, chép cả `on_death`).
- Chặng NPC: đứng trong 400 đơn vị của `NpcSpot` (ô đi được gần nhất nếu vị trí NPC không đi được), chờ thấy NPC tối
  đa `reply_ms`. Ý định `movement.travel` mở trước 50004; mỗi 50006 chỉ gửi khi hộp thoại mới của đúng NPC có lựa
  chọn `-selection`, cách lần gửi trước ≥ 600 ms. Server gửi 162 (`NotifyChangeMap`) thì trả 123 bằng chính trường
  ktmcore dựng (như hồi sinh), chờ 123 phản hồi rồi báo `region_entry` với map trong 162; `region_entered` đối chiếu
  map, tọa độ của 123 rồi đóng confirmed ngay trong phiên (contract "luôn ở trong game" bên dưới). Đến map khác
  `to_map` thì vẫn nhận nhưng bỏ cạnh đó.
- REJECTED (đóng ý định rejected theo snapshot): `dialog-not-lua` (hộp thoại không có lựa chọn, ví dụ nhiệm vụ),
  `selection-missing`, `no-dialog`, `no-next-dialog`, `no-map-change`, `map-change-rejected`; không gửi gì thì
  `npc-not-visible`, `npc-unreachable`. Không phản hồi 123 trong `reply_ms` sau khi trả 162 thì xử lý trong phiên như
  cổng (contract "luôn ở trong game" bên dưới).
- Còn phải qua map nguy hiểm thì vẫn đi và log `main-route=UNSAFE ... reason=strongest=<cấp>`. Chưa dùng Truyền
  Tống Phù và gói 50038.

Tiêu chí xong (chạy ở mọi lần build):

- `module_gameplay_movement_travel_criteria` đạt (GameData giả, không cần server).
- `module_gameplay_movement_travel_real_config` đạt với `KTMBOT_SERVER_CONFIG` trỏ tới config thật: cấp 12 từ map 6
  tới 38 có đường, không map trung gian nào có quái thường cấp > 17 (dự kiến 6 > 1 > 38: Xa Phu rồi cổng).
- Test cài đặt (thêm vào `mover_test.cpp`): chặng NPC gửi đúng 50004 rồi 50006 theo `selections`, chờ đổi map như
  cổng; NPC trả hộp thoại nhiệm vụ thì đổi đường; `route_travel = false` thì chỉ đi cổng.
- **Ca 175** (agent điều phối chạy): Minh Giáo cấp 12 ở map 6 nhận nhiệm vụ 137 thì log có
  `main-route=PLAN maps=6>1>38`, `main-travel=PASS npc=3698 from=6 to=1`, vào map 38 không chết dọc đường.

## Chết giữa lúc đi và tránh map nguy hiểm

- Snapshot server báo role chết (thẻ 16 có mặt và `<= 0`) khi Mover còn mục tiêu hoặc ý định đang chờ: Mover đóng
  ý định bằng chính snapshot đó (`rejected`, hoặc `confirmed` nếu đã ở đích / cổng đã đưa sang map đích; phiên mới
  sau khi đóng socket thì đóng dạng đối chiếu), bỏ mục tiêu, trả `idle` với lý do `role died during movement;
  survival owns revival` và log `main-move=DEAD`. Không bao giờ `failed` vì chết, không để `indeterminate` chặn nhật
  ký: Survival cần nhật ký trống để gửi hồi sinh. Căn cứ server: role chết bị bỏ đường đi (`KPlayer_Events`,
  `KTPlayerStoryBoardEx.Remove`) và gói di chuyển của role chết bị bỏ qua (`KT_TCPHandler_Moving`).
- Chọn đường: `plan_route_on` (phần "Đi đường an toàn") nhận tập tránh trong `RouteRules::avoid`, nên đường đi xuyên
  qua ít map tránh nhất rồi mới ít chặng. Có map đang tránh thì dòng `main-route=PLAN|UNSAFE` thêm `avoid=<map,...>`
  (thay dòng `main-route=DETOUR` cũ của `choose_map_route`; `choose_map_route` còn trong `map_route.hpp` cho probe
  và test cũ).
- Tập tránh lấy từ quan sát server: map bot đã chết khi đi xuyên qua (không phải map đích), còn tránh khi cấp chưa
  vượt cấp lúc chết. Không có danh sách map tay. Tránh theo cấp quái của config là phần "Đi đường an toàn"
  (`map_spawns`, `route_danger_margin`).
- Chết giữa chặng NPC dịch chuyển: đóng ý định `movement.travel` bằng snapshot (`confirmed` nếu server đã gửi 162
  về đúng map đang đứng, không thì `rejected`, vì `ChangeScene` bỏ qua role chết).

## Đi như client thật (contract `contract/di-nhu-client`)

Vấn đề chạy thật (ca nghiệm thu PR #81, `moc-qa/ca/nt-cfg`): khi đuổi quái, chặng đi nào cũng kết thúc bằng
`movement awaiting disconnect+fresh104; C413 delivery/ACK UNKNOWN` rồi `phase disconnected: brain-reload`. Ca đó có
51 chặng, cả 51 đều tới đích, nhưng bot vào lại game 57 lần. Nguyên nhân: server không gửi gì cho chính role khi nhận
đường đi hợp lệ, nên bot chỉ biết vị trí của mình khi đăng nhập lại. Client thật không đăng nhập lại.

Client thật (`kiemthe-linux/Client`, Unity C#, bản QA) làm như sau. Đường dẫn dưới đây tính từ `Assets/Scripts/FSPlay/`.

| Việc | Client | Dẫn chứng |
|---|---|---|
| Gửi đường đi | Tìm đường trên lưới của client, gửi **một** C107 cho cả đường, gốc là vị trí client đang tin | `KiemVu/Logic/KTLeaderMovingManager.cs:145-245`, `GameEngine/Network/TCPGame.cs:470-489` |
| Biết đã tới nơi | Tự đi theo đường với vận tốc `tốc_chạy × 15` px/s (đi bộ chia 2, thể lực ≤ 5 % thì đi bộ) rồi gọi `MoveDone`. Không có gói server nào báo tới nơi | `GameEngine/Sprite/GSprite_Moving.cs:37-69, 77-161`, `KiemVu/Logic/Global/KTGlobal_RoleAttributes.cs:54-57`, `KTLeaderMovingManager.cs:223-228, 362-377` |
| Vị trí trong lúc đi | Mỗi khung hình đặt `Coordinate` theo nội suy trên đoạn đang đi | `GSprite_Moving.cs:41-69, 111-128` |
| Đồng bộ vị trí | Gửi 112 mỗi 800 ms, cả lúc đang đi, với vị trí tự tính | `GameEngine/Scene/GScene.cs:37-42`, `GScene_BackgroundWork.cs:68-84`, `TCPGame.cs:541-559` |
| Đuổi mục tiêu | Mục tiêu ngoài tầm thì `ChaseTarget(target, tầm − 20)`. Cứ 0,2 s: đã đủ gần thì xuất chiêu, không thì đi một bước `vận tốc × 0,2 s` về phía mục tiêu bằng một C107 mới từ vị trí đang tin | `KiemVu/Control/Component/Skill/SkillManager_UseSkill.cs:558-581`, `KTLeaderMovingManager.cs:50-117` |
| Dừng tay | Gửi C413 với vị trí đang tin | `KTLeaderMovingManager.cs:384-419`, `TCPGame.cs:495-516` |
| Server kéo về | Nhận 161: dừng đường, ngừng đuổi, bỏ mục tiêu đang chờ đánh, đặt vị trí theo server. Không gửi C413 | `KiemVu/Logic/PlayZone/PlayZone_Network.cs:1619-1632`, `GameEngine/Scene/GScene_Network.cs:871-916`, `GSprite_Moving.cs:248-283` |

Phía server (`ktmbot-gs` c0f5a92):

- Đi cùng công thức với client: `KiemThe/Logic/Manager/Storyboard/KTStoryBoardLogic.cs:129`, `KTGlobal.cs:429-432`.
- C107 mới dừng đường cũ (`Network/KT_TCPHandler_Moving.cs:79`), rồi kiểm gốc với vị trí của server
  (`:149-153`, `Logic/CheatDetector/SpeedCheatDetector.cs:53-111`): gốc lệch tới 100 thì nhận; lệch 100–200 thì nhận
  tối đa 3 lần liền; vật cản hoặc lệch quá 200 thì gửi 161 và bỏ gói.
- 112 không sửa vị trí, chỉ kiểm map và người chơi xung quanh (`Network/KT_TCPHandler_Position.cs:59-156`).

Vậy client tin vị trí tự tính, và chỉ có 161 là sự thật từ server. Mover làm đúng như thế:

1. **Gửi.** Mỗi chặng đi bộ gửi một C107 (như hiện nay: `plan_move`, chia chặng theo `move_wait_ms`). Ghi ý định
   trước khi gửi.
2. **Vị trí dự tính.** Mỗi nhịp, Mover ghi vị trí trên đường theo thời gian đã qua vào role (thẻ 13, 14, 15 của World,
   `GameIo::receiver`). Vận tốc là `Motion::velocity` của ktmcore (`tốc_chạy × 15`, đi bộ chia 2). Hunter, xung 112 và
   module khác đọc vị trí như client.
3. **Tới nơi.** Hết thời gian đi dự tính mà không nhận 161 nào kể từ lúc gửi: đóng ý định `confirmed` bằng
   `Evidence::client_prediction` (`protocol.hpp`), cùng phiên. Receipt dạng `client-prediction-arrival;map=;x=;y=;speed=;
   elapsed-ms=;no-161`. Không C413, không `TickResult::reload`.
4. **Đổi đích khi đuổi.** `go` lúc `walking()`: nhịp sau đóng chặng cũ `superseded` tại vị trí dự tính (receipt
   `client-prediction-superseded;x=;y=`), rồi gửi C107 mới với gốc là vị trí đó (server dừng đường cũ ở `:79`).
5. **Dừng tay.** `cancel` lúc `walking()`: nhịp sau gửi C413 tại vị trí dự tính và đóng chặng `superseded`.
6. **Server kéo về.** Nhận 161 của chính role trong lúc đi: dừng như client, không gửi C413. Ghi vị trí theo 161 và đóng
   ý định bằng `Evidence::server`: `confirmed` nếu 161 trong sai số tới nơi, còn lại `rejected`, receipt có `161`.
   `stuck_recovery` bật thì sau `stuck_retry_ms` đi lại từ vị trí 161, tối đa `stuck_max_repaths` lần. Tắt thì bỏ mục
   tiêu và nêu lý do.
   **Sống lại, dồn về khu an toàn** (119 của chính role, KiemTheMobile#506): xử lý như khinh công ngay dưới đây, chỗ dự tính không được ghi đè chỗ server.
   Server bỏ im lặng C107 trong 1 giây kể từ lúc ngã (`KT_TCPHandler_Moving.cs:72`), nên vừa ngã thì 1 giây sau mới gửi đường mới.
   **Xông tới, khinh công** (45016, 45020 của chính role, KiemTheMobile#279) giữa đường: cũng dừng, không C413, đóng ý định
   bằng `Evidence::server` với receipt có số gói. Không phải kẹt nên giữ mục tiêu và lập lại đường từ điểm đến, không tính
   vào `stuck_max_repaths`; lệnh dừng hoặc đích mới đang chờ vẫn có hiệu lực. Chưa hết thời gian bay trong gói thì chưa
   gửi C107, như client không nhận lệnh đi lúc đang bay (`GScene_InputCtrl.cs:83, 126`).
7. **Mất kết nối giữa chặng.** Ý định thành `indeterminate`, phiên kết thúc, bot không tự đăng nhập lại (contract
   "luôn ở trong game" bên dưới). Lần bật lại sau, worker đối chiếu ý định đó với map và vị trí server gửi
   rồi đóng, không gửi lại (`src/worker/AGENTS.md`, mục "Bật lại sau khi mất kết nối").

Tiêu chí xong: `tests/client_move_criteria_test.cpp` (Mover, ca log thật `nt-cfg`) và
`src/persistence/tests/client_prediction_criteria_test.cpp` (Store). Hai test chạy ở mọi lần build.
Cài đặt: `Walk` trong `mover.cpp` thay `MovementSession` (journey.hpp, đã xóa). Brain cho xung 112 chạy khi `Mover::walking()`. Hunter đổi đích giữa đường mỗi `decision_ms` (vào tầm thì `cancel`, quái chạy thì `go`) trong
combat, contract Hunter không đổi.

## Đường dài vượt ngân sách tìm đường

`Grid::journey` (grid.hpp) tìm trên lưới mịn trong `search_limit` nút; không được thì tìm trên lưới thô 8×8 ô (trước
là ô thô đi được khi mọi ô mịn đi được, sau là theo ô mịn ở tâm) rồi nối các đoạn mịn giữa các điểm ngoặt, mỗi đoạn
vẫn trong `search_limit` và qua `clear()`. Ca chạy thật nhiệm vụ 139 (map 38, từ (4254, 4307) về cổng (680, 984)):
lưới mịn cần khoảng 150000 nút, chính sách QA đặt 100000 nên mọi lần đi đều báo `no collision-valid route` và bot
đứng yên; lưới thô tìm được đường 8 điểm.

## Đi vòng quái tự đánh (KiemTheMobile#308)

Đường trong map đi qua vùng quái tự tìm người (mọi quái `ordinary` sai trong `GameData::map_spawns`, bán kính là tầm đuổi của con đó, `GameData::seek_range`,
cộng độ lệch lúc sinh; tầm 0 thì không có vùng né; mã không có trong danh mục thì lấy tầm xa nhất trong các quái của map; KiemTheMobile#322) thì
`safer_journey` (grid.hpp) tìm lại đường với các vùng đó coi như vật cản. Dùng đường vòng khi nó dài không quá hai lần đường thường và không
quá `max_waypoints`; không có thì đi đường thường. Vùng chứa chỗ đứng hoặc đích thì không tránh, nên vẫn tới được hải tặc hay NPC ở gần nó.
Test: `detour` trong `tests/mover_test.cpp`; `seek_detour` cùng file.

## Thú cưỡi (contract thú cưỡi, KiemTheMobile#287)

`make_mover(data, Ports{rider})`; `rider` rỗng thì đi như trước. Mover chỉ hỏi và nhờ, Rider quyết định và gửi 50046.

- Trước mỗi C107: `worth_mounting` với quãng của chặng này cộng quãng thẳng qua các map sau tới đích (từ cửa ra của mỗi chặng). Đáng thì
  `mount`, giữ đích, bận tới khi Rider hết `changing`, rồi lập lại đường với tốc chạy mới. `mount` không gửi được thì đi bộ
  ngay trong nhịp đó.
- Đang đi bộ: mỗi 500 ms hỏi lại với quãng còn lại. Đáng (vừa hết khóa 15 giây) thì dừng bằng C413 như client, đóng ý định đi
  `superseded;by=mount`, lên ngựa, đi tiếp tới đích cũ. Lần sau hỏi lại sau ít nhất 5 giây.
- Thời gian một chặng vẫn tính từ thẻ 50 lúc gửi C107, nên tự theo tốc cưỡi.
- Thẻ 50 đổi giữa chặng (server gỡ ngựa hết hạn, bùa): tính lại phần còn lại với tốc mới từ vị trí dự tính lúc đó, không gửi C107 mới,
  như server và client (`KTStoryBoardLogic.cs:129`, `Motion::integrate`). Nhật ký `main-move-speed`. Test: `tests/mount_speed_test.cpp`.
- `cancel` hoặc `go` đích khác khi đang chờ thì bỏ chờ; ý định `mount.toggle` là của Rider.

Tiêu chí xong: `tests/mount_criteria_test.cpp` (`module_gameplay_movement_mount`).

## Đoạn đường sượt góc vật cản (KiemTheMobile#316)

Đoạn rút gọn của `Route::simplify` có thể sượt góc vật cản theo cách kiểm của `clear()` (hai bên kiểm theo hai chiều ngược nhau). `fine` khi đó
đi lại đoạn ấy theo đúng các ô của đường, không bỏ cả đường. Ca thật: từ nhiều chỗ phía đông map 28 không tìm ra đường tới cổng sang map 6. Trên
config server thật, 3933 cặp (cửa vào hoặc NPC, cổng) nối với nhau thì trước có 18 cặp không tìm ra đường (15 ở map 28), nay đủ cả.

## Cổng đóng tạm (KiemTheMobile#316)

Đang đứng ở ô đi được mà không đi bộ tới được đầu chặng kế thì bỏ riêng chặng đó và lập đường khác, không bỏ mục tiêu: NPC thì như
`main-travel=REJECTED`, cổng thì `main-gate=CLOSED from= gate= to= reason=`. `plan_route_on` nhận tập cổng đóng nên chọn Xa Phu hoặc cổng khác.
Còn đi tới đúng map đích đó thì cổng vẫn đóng; thôi đi thì mở lại sau `move_wait_ms`. Hết đường thì bỏ mục tiêu, lý do nêu cổng, và `go` tới map đó
trả false tới khi cổng mở lại.

## Lệch vị trí ở cổng (KiemTheMobile#317)

Vị trí bot tin có thể khác server mà không có 161 nào: server bỏ im lặng C107 lúc nhân vật bị khống chế, và gỡ đường đang đi khi nhân vật bị
khống chế giữa đường (`GameObject_FightProperties.cs:537-541`, chỉ báo 413 cho người khác).

- **45021 của chính nhân vật** với trạng thái chặn đi (`Conditions::move_allowed` của ktmcore): dừng dự tính ở chỗ lúc đó, đóng chặng rejected
  (`server-45021-correction`), giữ mục tiêu, chờ hết trạng thái rồi đi lại. Lúc chờ vẫn nhận mục tiêu mới. Kéo và đẩy lui thì lấy điểm trong gói.
- **Server trả "ngoài tầm cổng"**: thử lại sau `stuck_retry_ms`, mỗi lần chờ gấp đôi. Cứ sau `stuck_max_repaths` lần thử lại thì đi một **bước đồng
  bộ** ngắn ra khỏi tâm cổng: gốc C107 lệch hơn 200 thì server trả 161 với chỗ thật (`SpeedCheatDetector.Validate`), log `main-position=SYNCED`, rồi đi lại
  từ đó. Hết `stuck_max_repaths` bước đồng bộ thì đóng cổng tạm (mục trên). Số lần giữ qua `go()`, nên cha giao lại cùng đích không đếm lại từ đầu.
- `stuck_recovery` tắt thì bỏ mục tiêu ngay như trước.

Test: `tests/stuck_test.cpp` (`module_gameplay_movement_stuck`).

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/movement/*
- src/worker/movement_session.hpp
- src/worker/movement_policy.hpp
- src/worker/qa_move.hpp (chỉ dùng cho QA)

## Build và test riêng

- Target `ktmbot_gameplay_movement` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_movement` chạy test trong `tests/` của module (gồm `module_gameplay_movement_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Contract luôn ở trong game (`contract/luon-trong-game`)

Owner chốt 24/12/2026: bot ở trong game như client thật, không tự đăng nhập lại vì bất kỳ lý do gì. Mover không có
kết quả `reload` (`TickResult` không còn giá trị đó) và không chờ "phiên mới" để đối chiếu.

| Việc | Trước | Sau (trong phiên) | Client / server |
|---|---|---|---|
| Qua cổng, server trả 123 (ErrorCode -1) | `region_entered` đóng indeterminate, worker đăng nhập lại, phiên mới đối chiếu | `region_entered` đối chiếu map, cửa ra theo tọa độ của 123 rồi đóng `confirmed` ngay, log `main-portal=PASS ... same-socket=1`; nhịp sau đi tiếp | Client đặt MapCode/PosX/PosY từ 123 rồi tải map, gửi 106, 124 trên cùng socket (`PlayZone_Network.cs:599-614, 4210-4223`, `:4180-4198`, `PlayZone_Network.cs:292-308`); server đặt `client.MapCode/PosX` trước khi gửi 123 (`ClientManager.cs:2067-2068, 2100`), 124 gọi `OnEnterMap` (`KT_TCPHandler_Map.cs:29-64`) |
| Xa Phu: 162 → 123 → đổi map | Như cổng: đăng nhập lại để xác nhận | Như cổng: `region_entered` đóng `confirmed`, log `main-travel=PASS`, chặng sau ở nhịp kế | Client trả 162 bằng 123 (`PlayZone_Network.cs:1634-1641`, `BasePlayZone.cs:134-144`) |
| Hết `reply_ms` mà không có 123 (cổng, Xa Phu) | indeterminate rồi `TickResult::reload` | Chờ thêm tối đa `stuck_reload_timeout_ms` trong phiên. Có 123 thì như trên. Không có: đóng indeterminate, log `main-portal=REJECTED`/`main-travel=REJECTED reason=no-map-change`, bỏ chặng, lập lại đường từ vị trí server đang báo, tối đa `stuck_max_repaths` lần; hết lượt thì bỏ mục tiêu (`idle` có lý do), không `failed` | Client chỉ báo lỗi và để người chơi bấm lại (`PlayZone_Network.cs:613-636`, `BasePlayZone.cs:118-128`) |
| Chặng đi bộ quá hạn (`pending` kind move) | indeterminate rồi `reload` | Đóng theo vị trí đang tin (dự tính hoặc 161 của server): trong sai số thì `confirmed`, không thì `rejected` và đi lại như kẹt | Client tin vị trí tự tính, server sửa bằng 161 (`GScene_Network.cs:871-916`) |
| Server tự chuyển map (không có `region_entry` khớp) | worker `suspend("server-map-transition-resync")` | Kết nối vẫn làm 106/124; `region_entered` trả false: Mover bỏ chặng dở (đóng rejected theo snapshot) và lập lại đường từ map mới | Client luôn làm theo 123 (`ServerMapConversion`) |
| `interrupted` (phiên kết thúc) | Đặt `reloading`, chờ phiên mới đối chiếu | Đóng indeterminate, không giữ trạng thái chờ; Brain không có phiên sau | `PlayZone_Network.cs:41-59`: mất kết nối thì client dừng tự đi |

`RegionEntry::cause`: `"portal"` cho cổng, `"travel"` cho chặng NPC.

Tiêu chí xong: `tests/in_game_criteria_test.cpp` (CTest `module_gameplay_movement_in_game_criteria`, chạy luôn; PR cài đặt `feat/luon-trong-game` đã bỏ cờ `KTMBOT_IN_GAME_CRITERIA`): Xa Phu và cổng xác nhận trong cùng thế hệ kết nối; quá hạn không có 123 thì không
`failed`, thử lại hoặc bỏ mục tiêu có lý do; đổi map lạ thì lập lại đường.
