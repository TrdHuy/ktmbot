# Module `src/gameplay/economy`

Trạng thái: đã chuyển

## Làm gì

Mua bán ở NPC có giới hạn chi tiêu, mặc/bán/cường hóa trang bị, chế đồ bằng kỹ năng sống, đọc ví và túi. Chưa có giao dịch giữa người chơi.

## Contract cung cấp

`make_buyer(policy, data, ports)` trả `Buyer`; `make_outfitter` trả `Outfitter`; `make_crafter` trả `Crafter`.

Cài đặt (B4):

- `buyer.cpp` (`ShopBuyer`): mua món có trong `GameData::offers()`, đi tới NPC qua Mover, mở hội thoại, chọn lần
  lượt `ShopOffer::selections`, chờ 50032 đúng ShopTab (`live_offer`), gửi 128 bằng `quest_purchase.hpp`
  (`plan_purchase`, `purchased`); log `main-supply=BOUGHT`. Không đọc file luật nào.
- `outfitter.cpp` (`GearOutfitter`): mặc, mua vũ khí, bán, cường hóa; log `main-outfit=EQUIPPED|SOLD|ENHANCED|BUY`.
- `crafter.cpp` (`SkillCrafter`): chế đồ; log `main-craft=QUEUED|CRAFTED|BUY|DONE`.
- `rules.cpp`: quy tắc thuần của contract.
- `session.hpp`: phần dùng chung (đọc túi, nhân vật, kỹ năng sống từ World; theo dõi hội thoại; chờ server ghi lại túi
  sau đăng nhập; đọc khóa chính sách).
- Khóa chung: `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`,
  `arrival_tolerance`.

## Mua bán, trang bị, cường hóa, chế đồ (contract B4)

Không còn file luật cửa hàng ghim SHA: mọi món tra `GameData::offers(item)`, `item()`, `recipes()`, `services()` lúc chạy.
Quy tắc thuần ở `contract/economy.hpp` (mỗi hàm ghi dòng code server tương ứng). Gói tin đã có trong ktmcore
(`protocol::Shop::buy/sell`, `protocol::modify(Action::equip)`, `Outgoing::forge`, `PlayAction::craft`) và
`core_commands.hpp`.

- Buyer (`make_buyer`): `buy(goal)` chỉ mua món có trong `offers(goal.item)`; trường khác 0 của goal (`npc`,
  `shop`, `offer`, `currency`) dùng để lọc, không có thì `cheapest_offer(data, item, goal.allow_silver ||
  behavior.trade_silver)`. Số mua = `goal.count` trừ số đang có trong túi, mỗi gói tối đa `ItemDef::stack`. Tiền:
  tổng `price - price * discount / 100` nhân số lượng không vượt `goal.max_spend` (nếu > 0), khóa `buy_max_spend`
  và số dư ví đúng loại tiền. Luồng: đi tới `(map, npc)` qua Mover, mở hội thoại, chọn `selections` theo thứ tự,
  chờ 50032 đúng `shop`, gửi 128 `roleID:offer:num:shop:0`, xác nhận `0:count:id` và túi tăng. Log
  `main-supply=BOUGHT item= offer= shop= npc= spent=`; không có món thì `BLOCKED reason=no shop offer for item <id>`.
- Outfitter (`make_outfitter`): `wants_turn` true khi một trong ba việc có việc làm và `Behavior` cho phép.
  - Mặc (`equip`): `better_equipment` với `Wearer` từ trạng thái nhân vật và `route_weapon_categories` của nhánh
    hiện tại; gửi 131 cho từng món, cách nhau ít nhất `equip_gap_ms` (mặc định 1000, `NPCAndItem.cs:817`);
    xác nhận khi server báo món ở đúng vị trí. Vũ khí đúng Category đi trước mọi việc khác: thiếu vũ khí thì kỹ
    năng phái bị server từ chối (xem AGENTS combat). Không có vũ khí hợp trong túi thì mua qua Buyer món
    `can_wear` rẻ nhất có Category hợp, nếu có trong `offers`.
  - Bán (`sell`): khi túi còn ít hơn `sell_free_slots` ô trống và có `surplus_equipment`; chỉ ở map có
    `MapInfo::type` thuộc `sell_map_types` (mặc định `village,city,faction`, `KT_TCPHandler_Shop.cs:302`). Đi tới
    NPC dịch vụ `shop` gần nhất cùng map, mở cửa hàng (server không kiểm NPC nhưng bot làm như người chơi), gửi 129
    `roleID:dbID` từng món cách nhau ít nhất `sell_gap_ms` (mặc định 500), xác nhận món biến mất và tiền tăng
    `price / 2`.
  - Cường hóa (`enhance`, mặc định tắt): vũ khí đang mặc rồi tới các món khác, `forge < min(enhance_max,
    max_forge)`. Chọn số Huyền Tinh ít nhất để `enhance_quote` có `true_prob` trong `[enhance_min_prob, 120]`
    (`enhance_min_prob` mặc định 100); thiếu thì mua qua Buyer. Đi tới NPC dịch vụ `enhance`, mở hội thoại (OnOpen
    đặt `LastEquipMasterNPC`), đứng cách không quá 100, map loại `enhance_map_types` (mặc định `village,city`), gửi
    50047 (`EquipDbID`, `CrystalStonesDbID`, `MoneyType` theo `trade_money`); `ret` 1 hoặc 0 là xong một lần, -1
    thì dừng với lý do.
- Crafter (`make_crafter`): `craft(goal)` lập `plan_craft` với cấp kỹ năng sống server báo (50057) và túi; có
  `missing` thì mua qua Buyer rồi lập lại; mỗi bước gửi 50058 `"<recipe>"`, chờ 50059, lập lại kế hoạch sau mỗi
  lần. `craft_allow_cost` (mặc định 1) cho dùng công thức tốn hoạt lực/tinh lực. Không cần NPC
  (`KT_TCPHandler_Crafting.cs:34`). `count_in_bag(item)` đếm cả món khóa và không khóa (server đếm theo tên,
  `ProcessTask.cs:771-800`).
- Khóa `PolicyValues` mới (hằng số chỉ có trong code server hoặc là lựa chọn lối chơi): `buy_max_spend`,
  `equip_gap_ms`, `sell_gap_ms`, `sell_free_slots`, `sell_map_types`, `enhance_min_prob`, `enhance_map_types`,
  `craft_allow_cost`. Thiếu khóa thì dùng mặc định ghi ở trên; hai khóa contract chưa ghi mặc định, cài đặt chọn
  `buy_max_spend` 50000 và `sell_free_slots` 5 (chờ owner chốt).
- Cách cài đặt chọn ở chỗ contract để mở:
  - Buyer, Crafter không có `Behavior`: Buyer dùng `goal.allow_silver`; Crafter mua nguyên liệu chỉ bằng bạc khóa.
  - Mỗi lần thao tác chỉ một việc của Outfitter, theo thứ tự: mặc vũ khí đúng loại, mua vũ khí, mặc món khác, bán,
    cường hóa. Kế hoạch tính lại tối đa mỗi `decision_ms`.
  - Huyền Tinh chỉ dùng ô có `GCount` 1 (server bỏ cả chồng khi cường hóa, `ItemEnhance.cs:514-518`); thiếu thì mua
    đủ một loại, rẻ nhất.
  - Server không xác nhận trong `reply_ms` (hoặc trả -1 với 50047, "-1" với 50059): đóng ý định là `indeterminate`
    (hoặc `rejected`), không gửi lại món/NPC đó trong phiên; cường hóa tắt tới phiên sau. Outfitter không làm hỏng
    bộ não vì việc phụ; Crafter trả `failed` (nhiệm vụ chế không làm tiếp được).
  - Bán: chỉ khi đang đứng ở map loại `sell_map_types`, không đi xa để bán; NPC cửa hàng gần nhất cùng map.
  - Cường hóa: NPC dã luyện ở map hiện tại trước, không có thì NPC có `(map, npc)` nhỏ nhất, map loại
    `enhance_map_types`.
- Tiêu chí xong của PR cài đặt (đã đạt):
  - `tests/b4_criteria_test.cpp` (`module_gameplay_economy_b4_criteria`) đạt, đã bỏ điều kiện `KTMBOT_B4_CRITERIA`.
  - Test cài đặt với `GameIo` giả (`tests/b4_fakes.hpp`): mua thức ăn 128 ở NPC lấy từ `offers` khi policy không có
    file luật cửa hàng (`buyer_test.cpp`); Minh Giáo nhánh 1 có chùy trong túi thì gửi 131 mặc chùy trước mọi việc
    khác, bán đồ thừa chỉ ở map `village`, cường hóa gửi 50047 sau khi mở NPC dã luyện (`outfitter_test.cpp`); nhiệm
    vụ chế gửi 50058 1291 rồi thấy 3787 trong túi (`crafter_test.cpp`).
  - `grep` tên hai file luật cửa hàng cũ trong `src/gameplay/economy` rỗng.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/economy/{transactions,core_commands,quest_purchase}.hpp (đã ở đây)
- src/gameplay/inventory/* (đã dời sang `observed.hpp`)
- src/gameplay/crafting/quotes.hpp (đã dời sang `quotes.hpp`)

## Build và test riêng

- Target `ktmbot_gameplay_economy` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_economy` chạy test trong `tests/` của module: `module_gameplay_economy_impl` (Buyer),
  `_outfitter`, `_crafter`, `_b4_criteria`; thêm `b4_quest_purchase` cho phần mua theo ShopTab.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
