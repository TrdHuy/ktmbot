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
  sau đăng nhập).

Config hành vi (contract `config/README.md`): Buyer, Outfitter, Crafter override `set_behavior_config` và đọc khóa ở
mỗi quyết định từ bản mới nhất; kiểu, khoảng, giá trị ở `config/behavior.schema.json` và `config/behavior.default.json`,
không có giá trị mặc định trong code. Chưa nhận config thì `tick` trả `failed` với lý do rõ, `buy`/`craft` từ chối,
Outfitter không xin lượt. `Outfitter::set_behavior(Behavior)` còn trong `ports.hpp` nhưng không làm gì; tham số
`policy` của `make_buyer`/`make_outfitter`/`make_crafter` không được đọc (cả hai bỏ ở PR contract cuối, bước 8). Test
dựng `BehaviorConfig` bằng `tests/behavior_fixture.hpp` (`cfg()`, `configured()` trong `tests/b4_fakes.hpp`). Khóa:

| Khóa | Dùng ở |
|---|---|
| `decision_ms`, `reply_ms`, `arrival_tolerance` | nhịp quyết định, chờ server, khoảng cách coi là đã tới NPC (cả ba) |
| `buy_max_spend` | Buyer: trần chi tiêu mỗi lần mua |
| `equip`, `equip_gap_ms`, `buy_weapon` | Outfitter: mặc đồ tốt hơn, khoảng cách hai lần mặc, mua vũ khí khi thiếu |
| `trade_money` | Outfitter, Crafter: `bound` chỉ bạc khóa; `bound_then_silver` cho bạc thường khi mua vũ khí, Huyền Tinh, nguyên liệu và trả tiền cường hóa. Buyer theo `PurchaseGoal::allow_silver` người gọi đặt (Outfitter, Crafter theo `trade_money`; Survival theo `food_money`) |
| `sell`, `sell_where`, `sell_kinds`, `sell_forged`, `sell_free_slots`, `sell_gap_ms`, `sell_map_types` | Outfitter: bán đồ thừa |
| `enhance`, `enhance_max`, `enhance_min_prob`, `enhance_targets`, `enhance_map_types` | Outfitter: cường hóa |
| `craft_allow_cost` | Crafter: cho dùng công thức tốn hoạt lực/tinh lực |

## Mua bán, trang bị, cường hóa, chế đồ (contract B4)

Không còn file luật cửa hàng ghim SHA: mọi món tra `GameData::offers(item)`, `item()`, `recipes()`, `services()` lúc chạy.
Quy tắc thuần ở `contract/economy.hpp` (mỗi hàm ghi dòng code server tương ứng). Gói tin đã có trong ktmcore
(`protocol::Shop::buy/sell`, `protocol::modify(Action::equip)`, `Outgoing::forge`, `PlayAction::craft`) và
`core_commands.hpp`.

- Buyer (`make_buyer`): `buy(goal)` chỉ mua món có trong `offers(goal.item)`; trường khác 0 của goal (`npc`,
  `shop`, `offer`, `currency`) dùng để lọc, không có thì `cheapest_offer(data, item,
  goal.allow_silver)`. Số mua = `goal.count` trừ số đang có trong túi, mỗi gói tối đa `ItemDef::stack`. Tiền:
  tổng `price - price * discount / 100` nhân số lượng không vượt `goal.max_spend` (nếu > 0), khóa `buy_max_spend`
  và số dư ví đúng loại tiền. Luồng: đi tới `(map, npc)` qua Mover, mở hội thoại, chọn `selections` theo thứ tự,
  chờ 50032 đúng `shop`, gửi 128 `roleID:offer:num:shop:0`, xác nhận `0:count:id` và túi tăng. Log
  `main-supply=BOUGHT item= offer= shop= npc= spent=`; không có món thì `BLOCKED reason=no shop offer for item <id>`.
- Outfitter (`make_outfitter`): `wants_turn` true khi một trong ba việc có việc làm và config bật việc đó (`equip`,
  `sell`, `enhance`).
  - Mặc (`equip`): `better_equipment` với `Wearer` từ trạng thái nhân vật và `route_weapon_categories` của nhánh
    hiện tại; gửi 131 cho từng món, cách nhau ít nhất `equip_gap_ms` (`NPCAndItem.cs:817`);
    xác nhận khi server báo món ở đúng vị trí. Vũ khí đúng Category đi trước mọi việc khác: thiếu vũ khí thì kỹ
    năng phái bị server từ chối (xem AGENTS combat). Không có vũ khí hợp trong túi và `buy_weapon` bật thì mua qua
    Buyer món `can_wear` rẻ nhất có Category hợp, nếu có trong `offers`.
  - Bán (`sell`): khi túi còn ít hơn `sell_free_slots` ô trống và có đồ thừa. Đồ thừa là `surplus_equipment` lọc
    theo `sell_kinds` (`unwearable`: không bao giờ mặc được theo phái, nhánh, ngũ hành, giới tính; `worse`: không hơn
    món đang mặc cùng vị trí; rỗng là không bán) và `sell_forged` (tắt thì giữ món có cấp cường hóa > 0). Server chỉ
    kiểm loại map, không kiểm NPC hay khoảng cách (`KT_TCPHandler_Shop.cs:298-318`). `sell_where`:
    - `here`: ở map loại `sell_map_types` thì gửi 129 `roleID:dbID` ngay tại chỗ, không mở cửa hàng;
    - `npc_same_map`: ở map loại `sell_map_types` thì đi tới NPC dịch vụ `shop` gần nhất cùng map, mở cửa hàng rồi
      bán (129 do ktmcore dựng từ cửa hàng đang mở);
    - `travel_to_shop`: như `npc_same_map`; map đang đứng không bán được thì đi tới NPC dịch vụ `shop` ở map loại
      `sell_map_types` ít chặng cổng nhất (qua cổng tới map không phải phụ bản và đủ cấp; Mover tự kiểm đường thật).

    Từng món cách nhau ít nhất `sell_gap_ms`, xác nhận món biến mất và tiền tăng `price / 2`.
  - Cường hóa (`enhance`): món đang mặc theo `enhance_targets` (`weapon_then_others`: vũ khí rồi tới các món khác;
    `weapon_only`: chỉ vũ khí), `forge < min(enhance_max, max_forge)`. Chọn số Huyền Tinh ít nhất để `enhance_quote`
    có `true_prob` trong `[enhance_min_prob, 120]`; thiếu thì mua qua Buyer. Đi tới NPC dịch vụ `enhance`, mở hội
    thoại (OnOpen đặt `LastEquipMasterNPC`), đứng cách không quá 100, map loại `enhance_map_types`, gửi
    50047 (`EquipDbID`, `CrystalStonesDbID`, `MoneyType` theo `trade_money`); `ret` 1 hoặc 0 là xong một lần, -1
    thì dừng với lý do.
- Crafter (`make_crafter`): `craft(goal)` lập `plan_craft` với cấp kỹ năng sống server báo (50057) và túi; có
  `missing` thì mua qua Buyer rồi lập lại; mỗi bước gửi 50058 `"<recipe>"`, chờ 50059, lập lại kế hoạch sau mỗi
  lần. `craft_allow_cost` cho dùng công thức tốn hoạt lực/tinh lực. Không cần NPC
  (`KT_TCPHandler_Crafting.cs:34`). `count_in_bag(item)` đếm cả món khóa và không khóa (server đếm theo tên,
  `ProcessTask.cs:771-800`).
- Cách cài đặt chọn ở chỗ contract để mở:
  - Buyer dùng `goal.allow_silver` của người gọi; Crafter mua nguyên liệu theo `trade_money`.
  - Mỗi lần thao tác chỉ một việc của Outfitter, theo thứ tự: mặc vũ khí đúng loại, mua vũ khí, mặc món khác, bán,
    cường hóa. Kế hoạch tính lại tối đa mỗi `decision_ms`.
  - Huyền Tinh chỉ dùng ô có `GCount` 1 (server bỏ cả chồng khi cường hóa, `ItemEnhance.cs:514-518`); thiếu thì mua
    đủ một loại, rẻ nhất.
  - Server không xác nhận trong `reply_ms` (hoặc trả -1 với 50047, "-1" với 50059): đóng ý định là `indeterminate`
    (hoặc `rejected`), không gửi lại món/NPC đó trong phiên; cường hóa tắt tới phiên sau. Outfitter không làm hỏng
    bộ não vì việc phụ; Crafter trả `failed` (nhiệm vụ chế không làm tiếp được).
  - Cường hóa: NPC dã luyện ở map hiện tại trước, không có thì NPC có `(map, npc)` nhỏ nhất, map loại
    `enhance_map_types`.
- Tiêu chí xong của PR cài đặt (đã đạt):
  - `tests/b4_criteria_test.cpp` (`module_gameplay_economy_b4_criteria`) đạt, đã bỏ điều kiện `KTMBOT_B4_CRITERIA`.
  - Test cài đặt với `GameIo` giả (`tests/b4_fakes.hpp`): mua thức ăn 128 ở NPC lấy từ `offers` khi policy không có
    file luật cửa hàng (`buyer_test.cpp`); Minh Giáo nhánh 1 có chùy trong túi thì gửi 131 mặc chùy trước mọi việc
    khác, bán đồ thừa chỉ ở map `village`, cường hóa gửi 50047 sau khi mở NPC dã luyện (`outfitter_test.cpp`); nhiệm
    vụ chế gửi 50058 1291 rồi thấy 3787 trong túi (`crafter_test.cpp`).
  - Mỗi lựa chọn của config có test hành vi: `buy_max_spend` (kể cả đổi lúc chạy), `equip`, `equip_gap_ms`,
    `buy_weapon`, `trade_money`, `sell_where` cả ba giá trị, `sell_kinds`, `sell_forged`, `sell_free_slots`,
    `sell_map_types`, `enhance_max`, `enhance_map_types`, `enhance_targets`, `craft_allow_cost`, `trade_money` của
    Crafter; chưa nhận config thì
    `failed`.
  - `grep` tên hai file luật cửa hàng cũ trong `src/gameplay/economy` rỗng.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`,
`libs/gametypes/src/contract/behavior_config.hpp`.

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
