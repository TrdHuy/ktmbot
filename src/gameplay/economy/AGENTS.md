# Module `src/gameplay/economy`

Trạng thái: đã chuyển

## Làm gì

Mua bán ở NPC có giới hạn chi tiêu, mặc/bán/cường hóa trang bị, chế đồ bằng kỹ năng sống, đọc ví và túi. Chưa có giao dịch giữa người chơi.

## Contract cung cấp

`make_buyer(data, ports)` trả `Buyer`; `make_outfitter` trả `Outfitter`; `make_crafter` trả `Crafter`.

Cài đặt (B4):

- `buyer.cpp` (`ShopBuyer`): mua món có trong `GameData::offers()`, đi tới NPC qua Mover, mở hội thoại, chọn lần
  lượt `ShopOffer::selections`, chờ 50032 đúng ShopTab (`live_offer`), gửi 128 bằng `quest_purchase.hpp`
  (`plan_purchase`, `purchased`); log `main-supply=BOUGHT`. Không đọc file luật nào.
- `outfitter.cpp` (`GearOutfitter`): mặc, mua vũ khí, bán, cường hóa; log `main-outfit=EQUIPPED|SOLD|ENHANCED|COMPOSED|BUY|BAG-FULL|BAG-OK`.
- `crafter.cpp` (`SkillCrafter`): chế đồ, uống bình, mở rương, luyện nghề; log `main-craft=QUEUED|CRAFTED|BUY|DONE` và `craft=` (mục "Luyện nghề, chế đồ
  Nghĩa Quân"). Đổi bạc mua nguyên liệu nằm ở Outfitter: log `main-outfit=EXCHANGED amount= silver= prestige=`.
- `rules.cpp`: quy tắc thuần của contract.
- `session.hpp`: phần dùng chung (đọc túi, nhân vật, kỹ năng sống từ World; theo dõi hội thoại; chờ server ghi lại túi
  sau đăng nhập).

Config hành vi (contract `config/README.md`): Buyer, Outfitter, Crafter override `set_behavior_config` và đọc khóa ở
mỗi quyết định từ bản mới nhất; kiểu, khoảng, giá trị ở `config/behavior.schema.json` và `config/behavior.default.json`,
không có giá trị mặc định trong code. Chưa nhận config thì `tick` trả `failed` với lý do rõ, `buy`/`craft` từ chối,
Outfitter không xin lượt. Test
dựng `BehaviorConfig` bằng `tests/behavior_fixture.hpp` (`cfg()`, `configured()` trong `tests/b4_fakes.hpp`). Khóa:

| Khóa | Dùng ở |
|---|---|
| `decision_ms`, `reply_ms`, `arrival_tolerance` | nhịp quyết định, chờ server, khoảng cách coi là đã tới NPC (cả ba) |
| `buy_max_spend` | Buyer: trần chi tiêu mỗi lần mua |
| `outfit_try_max` | Outfitter: số lần gửi mặc, tháo, bán cho một món trong phiên khi server không xác nhận mà món vẫn y nguyên; hết lượt thì bỏ món đó tới phiên sau. Mua, chế, cường hóa không tự gửi lại |
| `equip`, `equip_gap_ms`, `buy_weapon` | Outfitter: mặc đồ tốt hơn, khoảng cách hai lần mặc, mua vũ khí khi thiếu (tháo vũ khí sai loại khi không mua được và kỹ năng cho tay không) |
| `buy_gear`, `gear_slot_priority`, `buy_gear_max_hops`, `buy_gear_reserve`, `buy_gear_basic_reserve` | Outfitter: mua trang bị theo cấp (mục "Trang bị theo cấp") |
| `gear_steps`, `buy_gear_occasions`, `buy_gear_town_map_types`, `weak_deaths`, `weak_deaths_window_ms` | Outfitter: thứ tự bước, dịp được đi mua, bot yếu (mục "Thứ tự bước, dịp mua, luật tiền") |
| `ready_gate`, `ready_gate_checks` | Outfitter: cổng sẵn sàng trước khi đánh (mục "Thứ tự bước, dịp mua, luật tiền") |
| `repute_gear`, `repute_gear_kinds`, bước `repute` của `gear_steps` | Outfitter: đổi đồ danh vọng khi đủ mức (mục "Đồ danh vọng") |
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
  Server im lặng tới hết hạn (KiemTheMobile#283): đóng để bộ não đối chiếu, đếm lại túi rồi mở lại hội thoại một lần; im lặng hai bước
  liên tiếp thì bỏ mục tiêu, trả `idle` kèm lý do, bên gọi quyết định. Log `main-supply=TIMEOUT`.
  Tới tiệm mà túi hết ô trống: bỏ mục tiêu (`GIVE-UP`). Sau đó `buy` từ chối ngay, không đi lại, tới khi túi có ô trống. Lần đầu vẫn đi, vì tới thôn, thành
  thì Outfitter mới bán được đồ thừa.
- Outfitter (`make_outfitter`): `wants_turn` true khi một trong ba việc có việc làm và config bật việc đó (`equip`,
  `sell`, `enhance`).
  - Mặc (`equip`): `better_equipment` với `Wearer` từ trạng thái nhân vật và `route_weapon_categories` của nhánh
    hiện tại; gửi 131 cho từng món, cách nhau ít nhất `equip_gap_ms` (`NPCAndItem.cs:817`);
    xác nhận khi server báo món ở đúng vị trí. Vũ khí đúng Category đi trước mọi việc khác: thiếu vũ khí thì kỹ
    năng phái bị server từ chối (xem AGENTS combat). Không có vũ khí hợp trong túi và `buy_weapon` bật thì mua qua
    Buyer món `can_wear` rẻ nhất có Category hợp, nếu có trong `offers`.
  - Bán (`sell`): khi túi còn ít hơn `sell_free_slots` ô trống và có đồ thừa. Nhiệm vụ đã đủ tiến độ mà túi thiếu ô nhận
    thưởng (KiemTheMobile#284: server đòi mỗi món thưởng một ô) thì cũng bán, và đứng ở map không bán được thì đi như
    `travel_to_shop` dù `sell_where` là gì; không có đồ thừa hay tắt `sell` thì chính tuyến báo `free=<n> need=<n>`. Outfitter ghi
    `main-outfit=BAG-FULL free=<n> need=<n> action=selling|no-junk|no-shop|off` mỗi khi trạng thái đổi, và `main-outfit=BAG-OK` khi hết thiếu; dashboard đọc hai dòng này. Đồ thừa là `surplus_equipment` lọc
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
  - Việc vừa ngã ngũ (server xác nhận, hoặc món/NPC vào danh sách bỏ) mà kế hoạch còn việc thì trong lúc chờ `decision_ms`
    `tick` trả `working` để giữ lượt; việc bị chặn mà không có gì thay đổi (không có đường...) thì trả `idle`, nhả lượt.
  - Buyer đứng không (không chờ server, không đi) quá `reply_ms` cộng các nhịp `decision_ms` của lần mua thì bỏ lần mua đó;
    kế hoạch mới vẫn đòi đúng món thì bỏ món trong phiên.
  - Huyền Tinh chỉ dùng ô có `GCount` 1 (server bỏ cả chồng khi cường hóa, `ItemEnhance.cs:514-518`); thiếu thì mua
    đủ một loại, rẻ nhất.
  - Server không xác nhận trong `reply_ms` (hoặc trả -1 với 50047, "-1" với 50059): đóng ý định là `indeterminate`
    (hoặc `rejected`; bộ não đối chiếu lại ý định hết giờ, `src/gameplay/AGENTS.md`). Mặc, tháo, bán mà món vẫn y nguyên
    thì thử lại, tối đa `outfit_try_max` lần mỗi món trong phiên (KiemTheMobile#277). Còn lại không gửi lại món/NPC đó trong phiên; cường
    hóa tắt tới phiên sau. Outfitter không làm hỏng
    bộ não vì việc phụ; Crafter bị server từ chối thì trả `failed` (nhiệm vụ chế không làm tiếp được), server im lặng hoặc Buyer bỏ
    lần mua (KiemTheMobile#283) thì lập lại kế hoạch từ túi, từ lần thứ hai mỗi lần nghỉ thêm một `reply_ms`.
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

## Trang bị theo cấp (contract trang-bi-theo-cap)

Vấn đề (khảo sát 25/12/2026, server `ktmbot-gs`, config `ktmbot-qa/bundle/resources/Config`):

- `route_weapon_categories` bỏ WeaponLimit 11, nên nhánh Chưởng Cái (128, 131, 134 đều 11) coi như không đòi loại vũ khí:
  bot cầm kiếm giá trị cao hơn, server từ chối kỹ năng 128 (`KTSkillManager.cs:306-350`), bot chỉ đánh thường.
- `equip_value` của đồ trắng (ItemValue 1) luôn 0 (`floor(1 / 100 * level_rate)`, `ItemValueCaculation.xml`
  `List_Equip_Level` 5, 10, 20...), nên `better_equipment` không bao giờ thay đồ cấp 1 bằng đồ cấp 2–3, còn
  `sell_kinds` `worse` (`<=`) coi mọi món trắng là kém và bán cả món tốt.
- Outfitter chỉ mua vũ khí; vị trí trống (thắt lưng, dây chuyền...) không mua. Cửa hàng ShopID 1–13, 73–76 bán trang bị
  cấp 1–5 giá 1 bạc thường (`KT_Shop/ShopTab.xml` MoneyType 1), mà `trade_money` mặc định `bound` không cho trả bạc
  thường.

Quy tắc thuần mới hoặc đổi nghĩa ở `contract/economy.hpp`: `route_weapon_categories` (gồm 11), `weapon_fits`,
`Gear::rolled`, `Gear::bound`, `rolled_basic`, `basic_total`, `GearScore`, `gear_score`, `better_equipment` (theo
`gear_score`), `weapon_to_remove`, `surplus_equipment` (theo `gear_score`, giữ đồ tặng phái), `slot_by_name`,
`slot_name`, `GearShopping`, `GearPurchase`, `gear_to_buy`. Dữ liệu mới của `libs/gametypes`: `ItemDef::basic`
(`ListBasicProp`).

Outfitter:

- Đọc túi: `Gear::rolled = rolled_basic(GoodsData.Props)` (trường 8 của dòng túi), `Gear::bound = GoodsData.Binding == 1`
  (trường 10). Mọi so sánh mặc, bán, mua dùng `gear_score`; vũ khí dùng `weapon_fits` với `route_weapon_categories` của
  nhánh hiện tại.
- Thứ tự việc mỗi lần thao tác (mỗi lần một việc): mặc vũ khí hợp, mua vũ khí khi thiếu (`buy_weapon`), tháo vũ khí sai
  loại, mặc món khác, mua trang bị theo cấp (`buy_gear`), bán, cường hóa. Mua trang bị và tháo vũ khí chỉ khi `equip`
  bật (mua để mặc).
- Tháo vũ khí: khi `weapon_to_remove` có món và không mua được vũ khí hợp (`buy_weapon` tắt, không có món bán trong tầm
  tiền, hoặc lần mua đã hỏng trong phiên) thì gửi 131 tháo món đó (`protocol::modify(Action::unequip)`), xác nhận khi
  server báo món về túi (vị trí -1). Log `main-outfit=UNEQUIPPED db= item=`.
- Mua vũ khí khi thiếu (`buy_weapon`): như B4, ứng viên là vũ khí `can_wear` và `weapon_fits` (nay gồm Triền Thủ cho
  nhánh WeaponLimit 11).
- Mua trang bị theo cấp (`buy_gear`): mỗi lần tính lại kế hoạch, dựng `GearShopping`:
  - `slots` = `gear_slot_priority` đổi bằng `slot_by_name`; bỏ `weapon` khi `buy_weapon` tắt;
  - `map_hops`: map đang đứng là 0, map khác theo số chặng cổng ít nhất (cổng tới map không phải phụ bản và đủ cấp, như
    `sell_where = travel_to_shop`), chỉ giữ map có số chặng không quá `buy_gear_max_hops`; Mover tự tìm đường thật theo
    `route_*`;
  - `money` = bạc khóa (RoleData 41) cho `bound_silver`, bạc (RoleData 7) cho `silver`; `allow_silver` theo
    `trade_money`; `max_spend` = `buy_max_spend`; `reserve` = `buy_gear_basic_reserve` cho
    cả bước `empty_slot` và `upgrade`.

  `gear_to_buy` có món và túi còn ít nhất một ô trống thì giao Buyer `PurchaseGoal{offer, số đang có + 1, 0,
  allow_silver, "outfit gear slot <tên vị trí>"}`; Buyer đi tới NPC, mua, rồi lượt sau `better_equipment` mặc món mới.
  Lần mua hỏng thì không mua lại món đó trong phiên (`skip_buy_`). Log `main-outfit=BUY item= slot= offer= shop=`.
- Bán (`sell`): `surplus_equipment` mới, cộng các món Outfitter đã giữ như B4 (vũ khí nhánh, món nhiệm vụ, món có hạn,
  món đã thử bán hỏng); `sell_kinds` `worse` nghĩa là kém hơn hẳn.

### Thứ tự bước, dịp mua, luật tiền (owner chốt hướng ưu tiên tăng sức mạnh)

Owner chốt (25/12/2026): ưu tiên tăng sức mạnh, theo thứ tự (1) vũ khí đúng cho kỹ năng chính, (2) thay đồ trong túi tốt
hơn đồ đang mặc, (3) lấp ô trống, (4) nâng lên bậc cao nhất mặc được ở cửa hàng thường, (5) đồ danh vọng (contract
do-danh-vong), (6) cường hóa. Các điểm đã chốt từ vòng trước: so cấp món trước; thứ tự vị trí là danh sách
(`gear_slot_priority`); giữ đồ tặng phái theo "khóa + có thuộc tính xanh"; không mua được vũ khí đúng thì tháo vũ khí
sai loại (khi kỹ năng cho tay không); chọn ngũ hành của món mua để sau.

- Thứ tự bước: `gear_steps(config gear_steps)` (`GearStep`: `weapon`, `bag`, `empty_slot`, `upgrade`, `enhance`; bước
  không có trong danh sách xếp sau theo danh mục). Mỗi lần thao tác Outfitter làm bước đầu tiên có việc, rồi tới bán.
  Từng bước còn cần công tắc: `weapon` cần `equip` (mua cần thêm `buy_weapon`), `bag` cần `equip`, `empty_slot` và
  `upgrade` cần `equip` và `buy_gear` (`GearShopping::need` tương ứng), `enhance` cần `enhance`.
- Mua gom ở cửa hàng đang đứng (KiemTheMobile#243, owner duyệt 26/12/2026). Lỗi gốc: lấp xong ô trống mới nâng cấp nên
  bot đi Phòng Cụ, Trang Sức rồi quay lại cả hai. Khi việc kế tiếp của `empty_slot` hoặc `upgrade` là mua ở NPC khác,
  Outfitter mua trước món cho ô trống hoặc món nâng cấp bán ở NPC đang đứng cạnh (cùng map, trong `arrival_tolerance`):
  - bạc còn lại sau khi mua phải đủ `buy_gear_basic_reserve`, mọi ô trống chưa mua, vũ khí đúng loại đang mua được và các
    món nâng cấp đứng trước món đó theo thứ tự (tính riêng từng loại tiền);
  - túi phải còn một ô cho món ô trống chưa mua, sau khi trừ một ô cho mỗi món nâng cấp (đồ cũ nằm lại túi);
  - không đủ bạc hoặc chỗ thì giữ nguyên `gear_steps`, `gear_slot_priority`; món nâng cấp quá ngân sách thì bỏ qua, xét món
    sau;
  - món xét là món `gear_wishlist` chọn (tốt nhất trong tầm), không mua tạm món kém hơn chỉ vì tiện đường; vẫn theo dịp
    mua, `ready_gate_checks`, `buy_max_spend` và món đã bỏ trong phiên (`skip_buy_`).
- Dịp mua (`buy_gear_occasions`, `GearOccasion`): mua (bước `weapon` phần mua, `empty_slot`, `upgrade`, Huyền Tinh) và
  cường hóa chỉ khi có dịp. `login`, `level_up`, `faction_join`, `weak` mở một lượt mua: NPC trong `buy_gear_max_hops`
  chặng; lượt đóng khi kế hoạch của các bước mua, cường hóa trống, hoặc khi mất kết nối. `town`
  không mở lượt: khi map đang đứng có `MapType` thuộc `buy_gear_town_map_types` thì mua, cường hóa ở NPC cùng map. Ngoài
  dịp vẫn mặc đồ trong túi, tháo vũ khí sai loại, bán; không bỏ hoạt động để đi tới NPC (`wants_turn` false khi chỉ còn
  việc cần dịp).
  - `login`: lần đầu Outfitter thấy nhân vật của một phiên kết nối (`SessionIdentity` mới).
  - `level_up`, `faction_join`: so RoleData 5, RoleData 4 với giá trị đã thấy trong phiên (lần thấy đầu không tính).
  - `weak`: `bot_weak` với `weak_deaths`, `weak_deaths_window_ms`; hoặc `OutfitSignals::power_need` tăng (KiemTheMobile#298, mục dưới). Lần chết là
    RoleData 16 chuyển từ > 0 về <= 0 (Outfitter đọc ở `observe` và `tick`); danh sách xóa khi lượt mua của dịp `weak`
    đóng. Đánh lâu tự nó không còn mở lượt mua.
- Luật tiền: mọi lần mua (vũ khí, trang bị, Huyền Tinh) và tiền công cường hóa: bạc khóa trước, hết thì bạc thường khi
  `trade_money = bound_then_silver`; số dư loại tiền trả sau khi trả không dưới khoản giữ của bước:
  `buy_gear_basic_reserve` cho `weapon`, `empty_slot`, `upgrade`; `buy_gear_reserve` cho `repute`, `enhance`
  (KiemTheMobile#264: đồ cửa hàng 1 bạc nhưng bot cấp thấp chỉ có khoảng 500 bạc thường). Món đang chờ tiền là món mà giá
  cộng khoản giữ của chính bước đó vượt số dư. Bước `enhance` (và
  bước đồ danh vọng) chỉ khi các bước `weapon`, `empty_slot`, `upgrade` không có món mua được với số dư hiện tại, và chỉ
  tiêu `spare_money(balance, buy_gear_reserve, waiting, signals.supplies_short)` của loại tiền trả (`waiting`: giá món
  các bước đó chọn khi coi như đủ tiền, cùng loại tiền).
- Cổng sẵn sàng (`ready_gate`, `ready_gate_checks`; owner chốt: bot phải nâng sức mạnh tối đa theo cấp hiện tại trước
  khi đi đánh, không thì đánh mãi): mở lượt sẵn sàng khi hoạt động bắt đầu một nhiệm vụ săn hoặc giết quái
  (`OutfitSignals::hunt_task` đổi sang mã khác 0 chưa thấy) và khi lên cấp. Trong lượt: chờ Builder cộng hết điểm
  (`points`, `OutfitSignals::points_pending`); chạy các bước `weapon`, `bag`, `empty_slot`, `upgrade` có trong
  `ready_gate_checks` như lượt mua. Hết việc thì đóng lượt và ghi `main-outfit=READY task= result=ready` hoặc
  `result=limited reason=money item= price= step= reserve=` (khoản giữ của bước đó) / `reason=no_shop slots=` (dashboard thấy "đã tối đa trong khả năng").
  Dịp `weak` vẫn giữ như trên. Chi tiết ở `contract/economy.hpp`.
- Tín hiệu từ module khác (`OutfitSignals` trong `ports.hpp`): bộ não gọi `set_signals({survival.supplies_short(io),
  hunter.fight_ms(now), hunt_task, builder.points_pending(io)})` mỗi nhịp trước `wants_turn`, `tick` của Outfitter
  (`hunt_task` = `ActivityFocus::task` của hoạt động đang chạy khi target là `kill_monster` hoặc `monster_drop`, không
  thì 0). `Survival::supplies_short`, `Hunter::fight_ms`, `Builder::points_pending` là contract mới của
  `libs/gametypes` (ghi ở `ports.hpp`).

Tiêu chí xong của PR cài đặt (đã đạt, đã bỏ cờ `KTMBOT_GEAR_CRITERIA`, chạy ở mọi lần build):

- `tests/gear_criteria_test.cpp` (`module_gameplay_economy_gear_criteria`), dữ liệu chép từ config server thật (mã, cấp,
  yêu cầu, chỉ số, cửa hàng ghi nguồn trong test):
  1. Cái Bang Chưởng Cái (phái 7 nhánh 1, kỹ năng 128/131/134 WeaponLimit 11): `route_weapon_categories` là {11};
     đang cầm Đồng Kiếm 3737 thì `better_equipment` chọn Thô Bố Triền Thủ 3727 trong túi; không có Triền Thủ trong túi
     thì Outfitter giao Buyer mua 3727 ở ShopID 1 (bạc thường, `trade_money` `bound_then_silver`); `trade_money`
     `bound` thì không mua được và Outfitter tháo kiếm (131 unequip).
  2. Bot nam cấp 27 mặc đồ cấp 1 (3152, 3304, 3212, 3375, 3141, 3854), túi có sáu món cấp 3 mặc được (3154, 3306, 3214,
     3377, 3143, 3856), Song Diện Khôi 3401 (cấp 3, cần cấp 29) và Tỏa Tử Giáp 3153 (cấp 2): `better_equipment` chọn đúng
     sáu món cấp 3; Outfitter gửi 131 cho cả sáu, vũ khí trước nếu có.
  3. Không bán đồ tốt: `surplus_equipment` không trả 3401 (tốt hơn, chưa đủ cấp), không trả món bằng điểm món đang mặc,
     không trả Thô Bố Triền Thủ xanh 10151 khóa (đồ tặng phái); trả 3153 sau khi đã mặc 3154; món cùng mẫu thì món có
     chỉ số cơ bản thật thấp hơn (theo `rolled`) bị bán, món cao hơn được mặc.
  4. Mua thắt lưng khi ô trống: không có thắt lưng, `gear_to_buy` trả Thanh Thú Yêu Đái 3214 (cấp 3, cần cấp 25) ở
     ShopID 11; `gear_slot_priority` đổi thứ tự thì đổi vị trí mua trước; vị trí không có trong danh sách thì không mua;
     `buy_gear_max_hops` 0 thì bỏ cửa hàng ở map khác; `buy_gear_basic_reserve` lớn hơn số dư thì không mua; `buy_gear` tắt
     thì Outfitter không mua.
  5. Thứ tự bước: `gear_steps` mặc định là thứ tự owner chốt; Chưởng Cái cầm kiếm, ô thắt lưng trống, túi có giày cấp 3:
     mặc định mua Triền Thủ trước; `bag` đứng trước thì mặc giày trước; `empty_slot` đứng trước thì mua thắt lưng trước.
     `GearShopping::need` `empty_slot` bỏ vị trí đã có món, `upgrade` bỏ vị trí trống.
  6. Dịp mua: không có dịp thì không mua và `wants_turn` false; `login` mua ngay; `level_up` chỉ khi cấp tăng;
     `faction_join` khi phái từ 0 sang 7 (mua Triền Thủ); `town` ở map `village` mua, ở map `fight` không đi về thôn;
     `weak` khi chết `weak_deaths` lần trong khoảng đếm hoặc `power_need` tăng; lượt mua đóng khi hết
     việc, sau đó không mua tới dịp mới. `bot_weak`, `gear_occasion_by_name` đúng ở biên.
  7. Luật tiền: `buy_gear_basic_reserve` chặn mua vũ khí (khi đó tháo kiếm), lấp ô trống và nâng cấp; `buy_gear_reserve`
     không chặn ba bước này nhưng chặn cường hóa, đồ danh vọng (ca `tests/gear_criteria_test.cpp`); còn ô trống mua được thì chưa cường hóa; hết việc
     mua thì cường hóa; `supplies_short` thì không cường hóa; tiền công làm số dư dưới `buy_gear_reserve` thì không;
     `spare_money` trừ tiền giữ lại và giá món đang chờ.
  8. Cổng sẵn sàng: `ready_gate` bật, bot cấp 27 đồ cấp 3 thiếu thắt lưng, không có dịp nào (`buy_gear_occasions`
     rỗng): chưa săn thì không mua; `hunt_task` đổi sang nhiệm vụ săn thì `wants_turn` true, mua thắt lưng ô trống, rồi
     đóng lượt với `main-outfit=READY ... result=ready`; cùng nhiệm vụ không mở lại; nhiệm vụ săn khác mở lại; lên cấp
     mở lại (`READY-CHECK`). Thiếu tiền thì `result=limited reason=money`; cửa hàng ngoài tầm thì
     `reason=no_shop slots=belt`. `points_pending` thì giữ lượt, không gửi gì, hết điểm thì chạy tiếp. Bỏ `points`
     khỏi `ready_gate_checks` thì không chờ; bỏ `empty_slot` thì không mua ô trống trong lượt. `ready_gate` tắt thì
     không mở lượt.
  Cùng test: `rolled_basic` đọc đúng chuỗi Props mẫu (base64 protobuf, có số -1), `basic_total`, `slot_by_name`.
- `tests/shop_trip_criteria_test.cpp` (`module_gameplay_economy_shop_trip_criteria`, chạy ở mọi lần build), chơi hết lượt mua với Buyer giả làm bot đứng ở NPC vừa mua: ca thật của #243 (6778 thắt lưng 3212, giày
  3305 rồi 6779 dây chuyền 3788, hộ thân phù 3142, mỗi NPC một lần); thiếu bạc, túi gần đầy và món nâng cấp đắt thì giữ thứ
  tự cũ; `gear_wishlist` trả từng vị trí theo thứ tự.
- `tests/gear_real_config_test.cpp` (`module_gameplay_economy_gear_real_config`): các ca 1, 2, 4 trên config thật
  (`KTMBOT_SERVER_CONFIG`, không có thì thoát 77).
- `libs/gametypes`: `gamedata_gear`.
- `survival`: test `supplies_short` (thức ăn dưới `food_min` thì true kể cả khi không săn quái; đủ thì false; tắt
  `food_buy` thì không xét thức ăn). `combat`: test `fight_ms` (0 khi chưa có đòn được nhận, tăng theo thời gian khi
  đánh cùng mục tiêu, về 0 khi mục tiêu chết hoặc `stop`). `gameplay` (bộ não): Outfitter nhận `set_signals` với giá
  trị của Survival, Hunter, Builder và `hunt_task` của hoạt động trước `wants_turn`. `build`: test `points_pending`
  (còn điểm tiềm năng, kỹ năng khi `potential_auto`, `skill_auto` bật thì true; tắt hoặc hết điểm thì false).
- `behavior_hardcode` PASS cho economy; không có hằng hành vi mới trong code (ngưỡng, thứ tự vị trí, số chặng, tiền giữ
  lại đều đọc từ config).

## Mã bài (contract thú cưỡi, KiemTheMobile#287)

Mã bài (DetailType 12, vị trí 10, tên `horse`) đi chung đường với trang bị: mặc, bán thừa, mua theo cấp. Chỉ khác điểm so.

- `gear_score` của Mã bài lấy `ItemDef::ride_speed` thay cho bậc của mẫu: tự mặc con nhanh nhất đủ cấp có trong túi.
- Mã bài không bao giờ là đồ thừa, kể cả con chậm hơn con đang mặc: ngựa tặng lúc mới vào game có hạn 30 ngày (KiemTheMobile#304), hết hạn
  server tự gỡ và xóa, lúc đó bot mặc con nhanh nhất còn lại, ví dụ ngựa chính tuyến tặng (KiemTheMobile#305).
- Mua khi `gear_slot_priority` có `horse`. Mặc định đứng cuối: ô ngựa trống được mua ở bước `empty_slot`, sau mọi vị trí khác. Tiệm Ngựa
  bán bằng **bạc thường** nên cần `trade_money` là `bound_then_silver`. Không bao giờ mua bằng đồng như mọi trang bị khác.
- Giá config hiện tại: cấp 1 và 30 là 2.400 bạc (+30 %), cấp 60 là 36.000 bạc (+50 %). Con 480.000 bạc không có tiệm nào bán. Đây là số
  tra lúc viết tài liệu; code đọc GameData.

### Bạc thường để mua ngựa

Khảo sát ngày 26/12/2026: tám bot cấp 39–48 có 1.469–1.481 bạc thường, 16.819–46.904 bạc khóa, 0 uy danh. Quái không rơi bạc thường
(mọi `DropProfile` có `Money="0"`), đồ trắng bán ra 0 bạc, chính tuyến chỉ cho 1.500 bạc thường cả chặng. Vì vậy bot đổi bạc khóa ở Chủ
Thương Hội, đúng lựa chọn người chơi bấm, mọi cấp đều mở được (`KT_TCPHandler_NPCAndItem.cs:122-133`).

- **Khi nào**: `mount_exchange` bật, `trade_money` là `bound_then_silver`, ô ngựa trống, còn ô túi, đang có dịp mua, các bước `weapon`, `bag`,
  `empty_slot`, `upgrade` không còn việc, và `exchange_units` lớn hơn 0 cho `cheapest_mount`. Làm trước `repute` và `enhance`. Cả tiệm Ngựa và Chủ
  Thương Hội phải trong tầm của bước `empty_slot`; thiếu một điều kiện thì bot không đi đâu cả.
- **Tiền**: chỉ tiêu bạc khóa dư theo `spare_money` (giữ `buy_gear_reserve`, trừ món đang chờ, 0 khi thiếu thức ăn). Ngựa giữ
  `buy_gear_basic_reserve` bạc thường như mọi ô trống. Uy danh sau khi đổi không dưới `mount_exchange_prestige_keep`.
- **NPC**: `accept_npc` của nhiệm vụ Thương Hội (`quests_of_kind(QuestKind::firm)`), chỗ đứng từ `npcs()`. Không viết mã NPC trong code.
- **Hội thoại**: chọn 5 (đổi bạc) rồi 100 × số phần. Khóa dương vì là hội thoại C#. Không bao giờ chọn 1, 2, 3 (nhiệm vụ) hay 2525 (tốn đồng).
- **Ý định** `economy.exchange`, `before_state` gồm `amount`, `before-silver`, `before-bound`, `before-prestige`. Xong khi bạc thường (thẻ 7) tăng đủ
  `amount`. Server mở hội thoại khác thay vì đổi là từ chối. Từ chối, hết giờ hoặc không có đường thì phiên này không đổi nữa.
- **Không cản việc khác**: Mã bài chưa đủ tiền không vào danh sách "món đang chờ đủ tiền", nên không làm hoãn cường hóa, đồ danh vọng,
  cũng không làm `main-outfit=READY` báo `limited`.
- **Nhật ký**, chỉ ghi khi đổi: `main-mount=NEED item= price= have= short= prestige= prestige-need= bound= bound-need= reason=`, với `reason` là `off`
  (config không cho đổi), `far` (tiệm hay Chủ Thương Hội ngoài tầm), `prestige`, `bound_silver`, `refused`; `main-mount=EXCHANGED amount=`;
  `main-mount=READY` khi ô ngựa hết trống. Dashboard hiện dòng `NEED` mới nhất cạnh trạng thái bot.

Tiêu chí xong: `tests/mount_criteria_test.cpp` (`module_gameplay_economy_mount`).

Cài đặt:

- Mặc Mã bài trong túi không cần dịp mua: ngựa được tặng giữa phiên được mặc ngay khi Mover rảnh.
- Món có hạn tự rời người mà không do gói của bot là món hết hạn (server tháo rồi mới xóa, `ItemManager.DestroyGoods`): không mặc lại
  trong phiên, mặc món tốt nhì. Nhật ký `main-outfit=EXPIRED item= db= slot=`.
- Mua gom: ngựa chưa đủ tiền không trừ vào ngân sách của món khác (`tests/mount_budget_test.cpp`).
- Ngựa được tặng và hết hạn với bộ não thật: `src/gameplay/tests/mount_gift_test.cpp` (`module_gameplay_mount_gift`).

## Đồ danh vọng (contract do-danh-vong, Nghĩa Quân trước)

Owner chốt bước 5 của thứ tự tăng sức mạnh: đổi đồ danh vọng khi đủ mức, đứng sau mua đồ ở cửa hàng thường và trước
cường hóa. Khảo sát config server thật (`ktmbot-qa/bundle/resources`) và code server (`ktmbot-gs`):

- Server kiểm danh vọng khi mua (`ShopManager.cs:342-349`): tìm mục `RoleData.Repute` có `DBID == ReputeDBID`;
  `Level < ReputeLevel` thì "Danh vọng không đủ"; không có mục thì lỗi. Server không kiểm người mua đang mở cửa hàng nào
  (`KT_TCPHandler_Shop.cs`), nên bot tự giữ luật như người chơi: chỉ mua món của cửa hàng mà NPC mở cho chính nó.
- `RoleData.Repute` (role tag 59, `List<ReputeInfo{1 DBID, 2 Level, 3 Exp}>`) và gói 50069 `CMD_KT_UPDATE_REPUTE`
  đã được ktmcore áp vào role. DBID = phe * 100 + loại trong `KT_Repute/repute.xml` (101 Nghĩa Quân).
- Đồ danh vọng Nghĩa Quân bán ở NPC Quan Quân Nhu 2711 (có ở các thôn, thành), `NPC/Common/QuanQuanNhu.lua`: lựa chọn 1,
  rồi chuỗi `if/elseif player:GetFactionID() == N` mở một ShopTab theo phái (37–48, "<Phái>-Nhiệm vụ môn phái", bạc
  thường). Bộ đọc hiện bỏ các lời gọi này vì nằm trong điều kiện, nên bot chưa thấy cửa hàng nào. Mỗi ShopTab bán bội
  danh vọng cấp 4–10 (`ReputeDBID` 101, `ReputeLevel` 2–10, cần cấp 34–94).
- ShopTab 216–220 "Trang Bị Nghĩa Quân - Kim/Mộc/Thủy/Hỏa/Thổ" không có script NPC nào mở trong bundle, nên không có món
  bán. Sau này server thêm script mở thì bộ đọc tự thấy.

Contract:

- `libs/gametypes`: `ShopOffer::repute`, `repute_level`, `faction`, `other_limits` (cuối struct). `restricted` giữ nghĩa
  cũ cho chỗ chưa xét danh vọng, phái (`other_limits || repute != -1 || faction != 0`). Dịch vụ shop có
  `NpcService::faction` từ nhánh `GetFactionID() == N` (ghi ở `game_data.hpp`, `libs/gametypes/src/AGENTS.md`).
- Quy tắc thuần ở `contract/economy.hpp`: `repute_levels(world)`, `offer_open(offer, faction, repute)`,
  `repute_kinds(names)`, `GearShopping::Need::repute` với `GearShopping::repute`, `repute_kinds`; `gear_to_buy` dùng
  `offer_open` (món thường của cửa hàng phái bot cũng được mua ở bước 3–4).
- Outfitter, bước `repute` của `gear_steps` (sau `upgrade`, trước `enhance`): khi `equip`, `repute_gear` bật và đang trong
  lượt mua (dịp `buy_gear_occasions`, như bước 3–4), dựng `GearShopping` với `need` repute, `slots` từ
  `gear_slot_priority`, cửa hàng trong `buy_gear_max_hops` chặng (dịp `town`: cùng map), `repute` từ
  `repute_levels`, `repute_kinds` từ khóa `repute_gear_kinds`, tiền là `spare_money` của từng loại tiền (luật tiền: giữ
  `buy_gear_reserve`, trừ giá món bước 1–4 đang chờ, 0 khi thiếu thức ăn, bình) với `reserve` 0. Có món thì giao Buyer
  mua đúng món đó (`offer`, `shop`, `npc`, `map`) và ghi `main-outfit=REPUTE item=<id> repute=<DBID> need=<cấp cần>
  have=<cấp có> offer=<ShopItem> shop=<ShopID>`; mua xong bước `bag` mặc món đó. Bước repute không nằm trong
  `ready_gate_checks` (cổng sẵn sàng không chờ đồ danh vọng).
- Buyer: món `restricted` chỉ được chọn khi `offer_open` đúng với phái (RoleData 4) và `repute_levels` của nhịp gần nhất
  (Buyer đọc ở `tick`, `observe` như túi).
- Khóa: `repute_gear` (boolean, contract đặt `false`), `repute_gear_kinds` (danh sách chuỗi DBID có thứ tự, rỗng là mọi
  loại; có mã thì chỉ các loại đó, ngang điểm thì loại đứng trước), enum `repute` của `gear_steps`. Schema lên
  `x-version` 8, chỉ thêm khóa và giá trị enum.

Tiêu chí xong của PR cài đặt (đã đạt, đã bỏ cờ `KTMBOT_REPUTE_CRITERIA`, chạy ở mọi lần build):

- `libs/gametypes` `gamedata_repute` (`src/tests/repute_load_test.cpp`): script Quân Nhu rút gọn ra hai dịch vụ shop
  (37 phái 1, 46 phái 7, lựa chọn 1), nhánh phái 0 không có dịch vụ, cửa hàng thường `faction` 0; món 1294 có
  `repute` 101, `repute_level` 2, `faction` 7, `restricted`, giá `ItemDef.Price`; ShopTab 216 không NPC thì không bán;
  món cần Honor có `other_limits`; đổi `ReputeLevel` thì nạp lại thấy ngay.
- `module_gameplay_economy_repute_criteria` (`tests/repute_criteria_test.cpp`):
  1. Quy tắc thuần: `repute_levels`, `offer_open` (đủ mức, chưa có mục, phái khác, `other_limits`, món thường của cửa
     hàng phái), `repute_kinds`.
  2. `gear_to_buy` need repute: Cái Bang cấp 34, Nghĩa Quân 2 mua Ngọc Thiền Bội 1294; cấp 44, Nghĩa Quân 3 mua món bậc
     cao hơn; chưa đủ mức, chưa có danh vọng, thiếu tiền, đang mặc món bằng điểm thì không; phái 1 chỉ cửa hàng 37;
     `repute_kinds` lọc và phân thứ tự. Need khác repute không lấy món danh vọng.
  3. Outfitter: đủ mức thì giao Buyer đúng món và ghi `main-outfit=REPUTE`; `repute_gear` tắt, chưa đủ mức, loại không
     có trong `repute_gear_kinds`, ngoài dịp thì không; ô trống thì `empty_slot` trước; `gear_steps` đưa `repute` lên
     đầu thì làm trước; `supplies_short` thì không; tiền dư sau `buy_gear_reserve` không đủ thì không.
  4. Buyer: đủ mức, đúng phái thì nhận món; chưa đủ mức hoặc phái khác thì không ("no shop offer"); không chỉ định món
     thì chọn món của phái mình.
- `module_gameplay_economy_repute_real_config` (`tests/repute_real_config_test.cpp`) trên config thật: Quân Nhu 2711 có
  đủ 12 dịch vụ phái -> ShopTab đúng script; 1294 đúng; 216–220 không bán; Cái Bang cấp 34 Nghĩa Quân 2 mua được bội ở
  Quân Nhu, Nghĩa Quân 1 thì không.
- `behavior_hardcode` PASS; không có mã danh vọng, cửa hàng, phái viết trong code.

## Quái quá sức thì đi nâng đồ ngay (contract KiemTheMobile#298)

- `OutfitSignals::power_need` tăng thì mở ngay một lượt mua của dịp `weak` (khi `buy_gear_occasions` có `weak`), làm đủ `gear_steps`, đóng khi hết việc. Luật tiền giữ nguyên: chỉ
  tiêu tiền dư, thiếu bình hoặc thức ăn thì chưa cường hóa, không dùng đồng.
- `power_wanted` đúng mà `maxed` sai thì cũng mở lượt: bot làm việc khác, kiếm đủ tiền cho món tốt hơn thì đi mua luôn, không đợi lên cấp.
- `maxed(io)` như chú thích trong `ports.hpp`. Dùng đúng phần lập kế hoạch của lượt mua, không viết phép tính thứ hai. Vừa thấy `power_need` tăng thì sai cho tới khi lượt đó đóng.
- Bot chết khi đang săn cũng tăng `power_need` (KiemTheMobile#308), nên lượt mua mở ngay từ lần chết đầu, không chờ đủ `weak_deaths`. Mặc định nay cường hóa vũ khí trước
  rồi các món khác, tới +6; bảng chi phí ở `config/README.md`, mục "Thua một lần thì đổi hướng".
- Khóa `weak_kill_ms` đã bỏ, vì nó làm bot bỏ trận đi mua đồ ở giây 60 trong khi luật mới cho đánh tới 2 phút. Outfitter đưa `kill_ms = 0`; PR cài đặt bỏ nốt tham số này.

Tiêu chí xong: phần "quái quá sức" trong `tests/gear_criteria_test.cpp` (`module_gameplay_economy_gear_criteria`).

## Ghép Huyền Tinh (contract KiemTheMobile#380)

Đã cài đặt (`compose_quote`, `crystals_to_compose` ở `rules.cpp`; `plan_compose` ở `outfitter.cpp`).

**Vì sao cần.** Mỗi viên Huyền Tinh chiếm một ô. Bước +3 lên +4 của món không phải vũ khí cần giá trị 10.800, server chỉ nhận từ 100 % tới 120 % (theo `enhance_min_prob` 100).
Quái thường chỉ rơi cấp 1 (100) và cấp 2 (360). Gom đủ thì cần khoảng 77 ô, còn viên cấp 5 (16.796) lại vượt 120 %. Túi đầy trước khi đủ, bot không nhặt được nữa và kẹt
luôn (175, 29/12/2026: ba bot có 50–54 viên cấp 1, đủ 66–78 %). Người chơi thật ghép ở Dã Luyện Đại Sư. Số ở đây để người đọc hiểu, code đọc GameData.

**Server làm gì** (`ItemEnhance.cs:681-893`, `KT_TCPHandler_Equip.cs:193-275`): gói 50048 gồm các viên và loại tiền. Tiền công là một phần mười tổng giá trị. Ra đúng một viên, ở
một trong hai cấp kề nhau; tính trung bình thì không mất giá trị. Cần đứng cạnh Dã Luyện Đại Sư (100) ở thôn hoặc thành, như cường hóa. Viên ra là viên khóa khi trả bằng
bạc khóa hoặc có viên khóa.

**Khi nào ghép**, đủ mọi điều kiện:

1. `enhance` bật, túi còn ít hơn `sell_free_slots` ô trống, hoặc ít hơn `OutfitSignals::bag_slots` (KiemTheMobile#490, chưa cài đặt). Không thêm khóa config.
2. Bước `enhance` tới lượt mà không cường hóa được món nào và không mua được Huyền Tinh. Cường hóa được thì luôn cường hóa trước.
3. `crystals_to_compose` có kết quả. Tiền công theo luật tiền của bước `enhance`: chỉ tiền dư sau `buy_gear_reserve`, bạc khóa trước, không bao giờ dùng đồng.
   Đã cài đặt: túi hết sạch ô trống thì `supplies_short` không khóa tiền công, vì không ghép thì không có ô để mua thức ăn (175,
   29/12/2026: `ktb01d764f1` có 400.885 bạc khóa mà không trả phí 460). Khoản giữ và món đang chờ vẫn trừ như cũ. Còn ô trống, hoặc `OutfitSignals::appointment` đúng, thì vẫn khóa.
   Cường hóa vẫn bị khóa, nên lúc này bot ghép cả khi đá đã đủ để cường hóa.
4. Dã Luyện Đại Sư trong tầm của bước `enhance` (đang có dịp, hoặc đứng cùng map). **Túi hết sạch ô trống**, hoặc ít hơn `OutfitSignals::bag_slots` (KiemTheMobile#490, chưa cài đặt), thì không cần dịp: đi luôn, trong `buy_gear_max_hops` chặng.

**Ghép viên nào**: `step_cost` là bước rẻ nhất trong các món theo `enhance_targets` mà cấp tối đa (`enhance_max`, `max_forge`) khác 0. Món đã tới cấp tối đa thì tính bước cuối
của nó. Viên lớn hơn hoặc bằng viên trần không bao giờ bị ghép. Ghép xong vẫn thiếu ô thì ghép tiếp, tới khi `crystals_to_compose` rỗng.

**Hỏng**: server trả 0 hoặc im lặng thì thôi ghép tới phiên sau. Cường hóa vẫn chạy như thường.

**Log**: `main-outfit=COMPOSED stones=<số viên> money=<tiền công>`.

**Không đổi**: Huyền Tinh không bán (bán được 0 bạc), không vứt. Ghép không tính là "còn nâng được sức mạnh" (`maxed`, dịp `weak`).

Tiêu chí xong: `tests/compose_criteria_test.cpp` (`module_gameplay_economy_compose_criteria`) và ca `economy.compose` trong
`src/gameplay/tests/judge_criteria_test.cpp`.

## Mở rương, dùng lệnh bài (contract KiemTheMobile#438)

**Vì sao cần.** Rương thi đấu môn phái cho Huyền Tinh cấp 5 tới 7, bạc khóa hoặc lệnh bài danh vọng, nhưng bot không mở. Mỗi rương chiếm một ô túi (175,
31/12/2026: một bot giữ 20 rương).

**Khi nào.** Crafter làm trong `spare_work`, sau bước uống bình và trước bước chế sẵn. Cần `use_rewards` bật, **không** cần `army_craft` hay
`craft_allow_cost`. `spare_work` chỉ được gọi trước khi ra bãi farm hoặc khi đổi bãi, nên không mở giữa lúc đánh, trong trận hay trong phụ bản.

**Thứ tự**: lệnh bài trước (chỉ làm túi trống thêm), rồi tới rương.

- **Lệnh bài** (`ItemDef::repute.points` khác 0): dùng tới khi hết hoặc đủ `per_day`. Cần đã vào phái.
- **Rương** (`ItemDef::random_box.free_slots` khác 0): mở khi túi còn ít nhất `free_slots` ô trống, chưa đủ `per_day`, `per_week`. Thiếu ô thì để đó, làm
  việc khác. Trong hội thoại chọn theo `selections` của dịch vụ `consume`, như mở rương chế đồ.

**Xong một món** khi số món đó trong túi giảm. Không kiểm món nhận được, vì ngẫu nhiên và có khi là bạc.

**Hỏng.** Hết hạn mà số món không giảm: thôi mã đó tới ngày hôm sau của máy chủ, làm việc khác. Không bao giờ dừng bot. Lượt trong ngày đếm từ lúc vào game;
server mới là bên quyết định, bị từ chối thì theo luật này.

**Không đổi**: không bán, không vứt, không cất kho. Không tốn đồng.

**Log**: `reward=OPEN item= left= free=`, `reward=TOKEN item= points= today= limit=`, `reward=SKIP item= reason=slots|limit|refused` (chỉ ghi khi đổi).

**Đọc từ server lúc chạy.** `random_box`: script có `Player.OpenRandomBox`, hộp tra theo `ItemValue`. Script không tự xóa rương, server xóa bên trong lời gọi
đó, nên `services(consume)` coi nhánh gọi `Player.OpenRandomBox(player, item:GetID())` là nhánh dùng vật phẩm, như nhánh gọi `Player.RemoveItem`. Số ô như `ItemRandomBox.cs` tính cho một rương: số món
`Type` 0 trong hộp, cộng `Stack` nhỏ nhất chia chính nó, trừ 1; ít nhất là 1. `repute`: script gọi đúng một lần `Player.AddRetupeValue` và một lần `Player.RemoveItem`, điểm
là bảng theo cấp vật phẩm. Dạng khác thì để 0 và bot không dùng món đó. Không viết mã vật phẩm trong code.

Tiêu chí xong: ca nạp dữ liệu với config thật (rương 335 cần 6 ô; lệnh bài 338, 339, 340 được 30, 60, 100 điểm, 5 món mỗi ngày), ca Crafter cho từng luật ở
trên, ca `economy.reward` trong `src/gameplay/tests/judge_criteria_test.cpp`.

## Giữ đồ cho Thương Hội (contract KiemTheMobile#388)

Áp dụng khi `activity_firm` bật, server có `GameData::firm()` và bot đủ cấp vào Thương Hội:

- Crafter không dùng lệnh bài, rương nằm trong `firm_reserve` tới khi túi có nhiều hơn số đó. Chỉ dùng phần dư. Log `reward=SKIP item= reason=firm`.
- Đổi bạc (mua ngựa, mua nguyên liệu) giữ uy danh theo `firm_prestige_keep` thay cho `mount_exchange_prestige_keep`.
- `OutfitSignals::bag_slots` lớn hơn số ô trống thì bán đồ thừa như lúc thiếu ô nhận thưởng (KiemTheMobile#284). Đồ là mục tiêu nhiệm vụ vẫn không bán, như cũ.

Đã cài đặt. Test: `tests/firm_reserve_test.cpp`.

## Luyện nghề, chế đồ Nghĩa Quân (contract KiemTheMobile#331)

Crafter làm chủ tinh lực, hoạt lực. Cần `army_craft` và `craft_allow_cost` bật; tắt một trong hai thì `spare_work` chỉ còn phần "Mở rương, dùng lệnh bài".

Tên gọi: **tinh lực** là GatherPoint (RoleData 22), dùng cho nghề gia công nguyên liệu. **Hoạt lực** là MakePoint (RoleData 23), dùng cho nghề chế tạo. Server
gửi cả hai trong gói 50056 `"tinh:hoạt"`. Câu thông báo thiếu điểm của server ghi ngược tên, đừng dựa vào chữ.

**Lúc rảnh** (`spare_work`, farm gọi), làm theo thứ tự, hết việc thì trả false:

1. **Uống bình.** Món trong túi có `ItemDef::energy` khác 0 thì uống hết. Điểm không mất khi để lâu nên uống ngay cho đỡ chật túi.
   - `per_day` khác 0: đủ số đó trong ngày thì để lại tới hôm sau. Bình mới (script 200098) không giới hạn; bình cũ (508, 509) 15 bình mỗi loại.
   - Uống mà số bình không giảm: thôi mã đó tới ngày hôm sau.
2. **Chế sẵn một lượt nộp** cho từng món Nghĩa Quân có thể đòi mà nghề làm được (`spare_craft` luật 1). Vì vậy bot giữ lại **món**, không giữ điểm.
3. **Luyện nghề** (`spare_craft` luật 2): nghề thấp cấp nhất trước, nên ba nghề lên đều. Bài luyện là rương của chính món nộp.
4. Mọi nghề đủ cấp thì chỉ còn chế bù món đã nộp.

**Khi có nhiệm vụ** (`craft`): dùng món trong túi, rồi rương trong túi, rồi mới chế. Thiếu điểm mà túi có bình thì uống trước. Vẫn thiếu thì trả false:
"thiếu hoạt lực: cần 40, có 12", "cần nghề Phòng cụ cấp 20, đang 14", "thiếu 750 bạc thường". Thay cho câu `no recipe for item` hiện nay.

**Mở rương**: dùng rương (gói 160), chọn theo `selections` của dịch vụ `consume`, xong khi rương mất và túi có thêm món. Cần một ô trống. Server báo lỗi
hoặc hết hạn thì đếm lại túi, thử lại một lần rồi thôi.

**Túi**: luyện hết ba nghề ra khoảng 300 rương, mỗi rương một ô.

- Chỉ luyện khi số ô trống lớn hơn `sell_free_slots`.
- Rương thừa (`surplus_boxes`) là đồ thừa của Outfitter: bán như đồ thừa khác, theo `sell`, `sell_free_slots`, `sell_where`. Rương bán được 0 bạc, chỉ để
  trống ô.
- Nguyên liệu mua ở thôn, thành nên chế luôn ở đó: mua, chế, bán rương thừa, mua tiếp, không phải đi lại.

**Tiền**: nguyên liệu chỉ bán bằng bạc thường, 10 bạc mỗi điểm tinh lực, cả quá trình khoảng 40.000 bạc. Bot gần như không kiếm ra bạc thường.

- Không bao giờ dùng đồng, đồng khóa. Theo `trade_money`, `buy_max_spend`; lúc rảnh giữ lại `buy_gear_reserve`, làm nhiệm vụ giữ `buy_gear_basic_reserve`.
- Thiếu bạc thường thì `silver_short` báo số thiếu, Outfitter đổi bạc khóa ở Chủ Thương Hội đúng luật "Bạc thường để mua ngựa" ở trên (`mount_exchange`,
  10.000 bạc tốn 1 uy danh). Ngựa đi trước nguyên liệu. Cả quá trình cần đổi khoảng 4 lần 10.000.

**Đọc từ server lúc chạy**: `ItemDef::energy`, `ItemDef::opens` lấy từ script Lua và `ListExtPram`. Bộ đọc hiểu ba dạng: số điểm là
`item:GetExtParam(n)`; số điểm là bảng theo cấp vật phẩm (`{500, 1000, 1500, 5000}`) kèm trần mỗi ngày; và `Player.FindItemID` + `Player.AddItemLua` của rương.
Dạng khác thì để 0 và bot không dùng món đó. Không viết mã vật phẩm trong code.

### Số liệu tính thử (27/12/2026)

Tính từ `LifeSkill.xml`, chưa chế thật trên server. Mỗi rương 3 giây.

| Mốc, cả ba nghề | Tinh lực | Hoạt lực | Làm được món Nghĩa Quân |
|---|---|---|---|
| Cấp 1 (có sẵn) | 0 | 0 | cấp 1, 3 trong 12 loại |
| Cấp 10 | 300 | 300 | cấp 1–2, 6 loại |
| Cấp 20 | 1.245 | 1.245 | cấp 1–3, 9 loại |
| Cấp 30 | 3.945 | 3.945 | đủ 12 loại |

| Nguồn điểm | Ngày tới cấp 10 / 20 / 30 |
|---|---|
| 10 bình x 10 điểm mỗi ngày, không tính Nghĩa Quân | 6 / 25 / 79 |
| Chỉ thưởng mốc Nghĩa Quân | 9 / 26 / 56 |
| Cả hai | 4 / 13 / 32 |

Thưởng mốc là **ước lạc quan**: bot làm hết 50 nhiệm vụ mỗi ngày, mọi nhiệm vụ săn quái đều xong, chuỗi chỉ đứt khi hủy quá 5 lần. Trung bình 1,6 mốc một
ngày lúc đầu, 2,8 khi nghề cấp 10, 4,5 khi nghề cấp 20.

### Log và trang theo dõi

- `craft=POINTS gather= make= skills=<nghề>:<cấp>,...` khi vào game và mỗi khi đổi. `gather` là tinh lực, `make` là hoạt lực.
- `craft=DRINK item= gather= make= today= limit=`
- `craft=STOCK item= count=`, `craft=PRACTICE skill= level= recipe=`, `craft=OPEN item= got= count=`
- `craft=WAIT reason=points|silver|slots|skill need= have=`, chỉ khi lý do đổi.

### Tiêu chí xong

`tests/craft_criteria_test.cpp` (CTest `module_gameplay_economy_craft_criteria`) và `libs/gametypes/src/tests/energy_real_config_test.cpp`
(`gamedata_energy_real_config`, cần `KTMBOT_SERVER_CONFIG`), chạy ở mọi lần build. `tests/craft_flow_test.cpp` (CTest `module_gameplay_economy_craft_flow`), với
World của ktmcore: uống bình rồi điểm tăng; bình có trần thì dừng đúng số; mở rương ra món; thiếu ô thì không luyện; `craft` thiếu điểm thì trả false đúng câu; thiếu bạc thì
Outfitter đổi rồi mua; không gói nào mua bằng đồng; sang ngày của máy chủ thì uống tiếp; bán rương thừa; tắt `army_craft` thì chơi như trước.

### Cài đặt

- Tắt `army_craft` hoặc `craft_allow_cost`: `craft` lập kế hoạch bằng `detail::plan_without_boxes`, đúng như trước contract này.
- Ngày để đếm bình lấy từ `Ticks` của gói nhịp tim 23 (giờ máy chủ). Chưa có gói đó thì coi như chưa sang ngày. Số bình đã uống chỉ nhớ trong phiên chạy;
  bot khởi động lại giữa ngày thì thử một bình, server không trừ thì thôi mã đó tới hôm sau.
- Việc lúc rảnh hỏng thì `tick` trả `idle` và nghỉ `army_recheck_ms`. Việc nhiệm vụ hỏng thì trả `failed`; Nghĩa Quân coi nhiệm vụ đó là không làm được.
- Dùng bình, rương theo `ClickClock` chung với thuốc và thức ăn.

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
  `_outfitter`, `_crafter`, `_b4_criteria`, `_gear_criteria`, `_gear_real_config` (config thật, cần
  `-DKTMBOT_SERVER_CONFIG`); thêm `b4_quest_purchase` cho phần mua theo ShopTab.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Contract thao tác treo (KiemTheMobile#250): khóa thêm trong `before_state`

Bộ não cần các khóa này để biết server đã làm thao tác hay chưa khi bot vào lại (`src/gameplay/AGENTS.md`, mục "Contract
thao tác treo"). Các khóa đang có giữ nguyên tên và nghĩa.

| Loại | Khóa thêm | Nghĩa |
|---|---|---|
| `economy.buy` | `money-type` | 0 bạc khóa, 1 bạc thường: ví của `before-balance` |
| `economy.sell` | `money-type`, `gain` | Ví nhận tiền; số tiền tối thiểu server phải cộng |
| `economy.enhance` | `before-balance`, `stone-dbs` | Số dư ví `money-type`; mã các viên Huyền Tinh bỏ vào, cách nhau bằng `|` |
| `economy.compose` | `money-type`, `before-balance`, `stone-dbs` | Như `economy.enhance`, cho các viên đem ghép (KiemTheMobile#380) |
| `economy.craft` | `materials` | `<item>*<số món trong túi trước khi chế>`, cách nhau bằng `|`, đủ mọi nguyên liệu của công thức |
| `economy.drink` | `item`, `before-count`, `gather`, `make` | Bình đang uống, số bình trước khi uống, hai số điểm trước khi uống |
| `economy.open` | `item`, `before-count`, `got`, `got-before` | Rương đang mở, số rương trước khi mở; món sẽ ra và số món đang có |
| `economy.reward` | `item`, `before-count` | Rương ngẫu nhiên hoặc lệnh bài đang dùng, số món trước khi dùng (KiemTheMobile#438) |
