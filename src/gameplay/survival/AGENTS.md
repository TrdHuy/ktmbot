# Module `src/gameplay/survival`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Sống sót, luôn ưu tiên: hồi sinh về thành và ngồi hồi, ăn thức ăn giữ hiệu ứng hồi máu, uống bình khi đánh, mua lại thức ăn ở Tửu Lầu khi thiếu.

## Contract cung cấp

`make_survival(data, ports, previous)` trả `Survival`. `previous` là bản đang dùng trước khi người điều khiển trả nhân vật (KiemTheMobile#294):
chép bảng hồi sinh server đã mở, hạn mức hồi sinh và lệnh ăn, uống chưa rõ kết quả, không chép gì khác. `end_rest(io)` đứng dậy sớm khi đang ngồi hồi.

Config hành vi (contract `config/README.md`): Survival override `set_behavior_config` và đọc khóa ở mỗi quyết định từ
bản mới nhất; kiểu, khoảng, giá trị ở `config/behavior.schema.json` và `config/behavior.default.json`, không có giá trị
mặc định trong code. Chưa nhận config thì `tick` trả `failed` với lý do rõ. Test dựng `BehaviorConfig` bằng `tests/behavior_fixture.hpp`. Khóa:

| Khóa | Dùng ở |
|---|---|
| `food_buy`, `food_min`, `food_batch`, `food_money` | thức ăn dùng được ít hơn `food_min` thì mua cho túi có `food_batch` phần; tiền theo `food_money` (cả khi mua bình) |
| `food_eat` | ăn khi không còn buff thức ăn (chỉ khi đang săn, như đường cũ) |
| `potion`, `potion_hp_percent`, `potion_mp_percent` | uống bình khi dưới ngưỡng; ngưỡng 0 là không uống bình loại đó |
| `potion_min`, `potion_stock` | mỗi loại bình đang bật ngưỡng (máu khi `potion_hp_percent` > 0, nội lực khi `potion_mp_percent` > 0): ít hơn `potion_min` thì mua cho đủ `potion_stock`; `potion_stock` 0 là không mua |
| `potion_max_uses`, `potion_reply_ms`, `item_click_ms` | trần số lần uống mỗi phiên, chờ xác nhận, khoảng click của luật bình |
| `revive`, `revive_per_hour`, `revive_max` | hồi sinh về thành; nghỉ ở thành khi đủ số lần mỗi giờ; số lệnh gửi cho một lần chết |
| `sit_hp_percent`, `sit_timeout_ms`, `sit_entry_settle_ms`, `sit_map_types` | ngồi hồi ở map có `MapType` thuộc `sit_map_types` |
| `supply_retry_ms` | Buyer từ chối hoặc bỏ lần mua (`idle`) thì chờ chừng này mới thử mua lại, trừ khi túi vừa có ô ngay tại chỗ bán (mục dưới) |
| `supply_only_when_hunting` | bật: chỉ mua khi `set_focus` báo đang săn TaskType 1/2 chưa đủ; tắt: thiếu là mua |
| `supply_use_choice` | `strongest`/`weakest`: dùng bình có `per_tick` lớn nhất/nhỏ nhất trong túi. Thức ăn luôn là món tốt nhất (KiemTheMobile#308) |
| `supply_buy_choice` | `cheapest`/`strongest`: mua bình rẻ nhất (cùng giá thì bình hồi nhiều hơn)/hồi nhiều nhất (bằng nhau thì rẻ hơn) trong `offers`. Thức ăn luôn là món tốt nhất (KiemTheMobile#308) |
| `decision_ms`, `reply_ms` | nhịp quyết định, chờ server |

Cài đặt `survival.cpp`: hồi sinh/ngồi hồi, uống bình, ăn thức ăn và mua lại thức ăn qua Buyer (`PurchaseGoal.why` có `supply`) theo các khóa trên. Hồi sinh, ngồi hồi được xác nhận bằng máu, map, tư thế server
báo. Cấp, kinh nghiệm, bạc, túi, tiến độ đổi trong lúc chờ thì chỉ ghi `changed=` vào log và nhật ký, không phải lỗi. Click vật phẩm theo `Ports::clicks`. Hồi sinh về thành ở map khác báo qua `region_entry`/`region_entered`.

Biên nhận túi (131) lệch với món đang nhớ, ví dụ server đã đổi ô (KiemTheMobile#462): đóng ý định theo túi như dưới đây, nhật ký ghi chỗ lệch.
Hết hạn chờ trong phiên (KiemTheMobile#283), không dừng bot: ăn, uống thì đếm món trong túi; mất một là đã dùng, còn nguyên là server
từ chối, dùng lại. Hồi sinh, ngồi thì để bộ não đối chiếu theo máu, nhịp sau tính lại (hồi sinh trong `revive_max`, `revive_per_hour`).
Vẫn không được thì mỗi lần nghỉ thêm một hạn chờ, trong lúc chờ và nghỉ bot đánh tiếp. Biên nhận
về máu, hiệu ứng của bình mâu thuẫn trước hạn, gửi hỏng, đổi phiên vẫn dừng.

Không dùng thừa món khi server làm lệnh muộn hơn hạn chờ (`server_passed.hpp`): món còn nguyên lúc hết hạn chưa phải là server đã bỏ lệnh, nên
chưa dùng món khác. GameServer xử lý gói của một kết nối lần lượt, có trả lời cho gói gửi sau lệnh thì lệnh đã xong hoặc đã bị bỏ. Trả lời ping
(613) không ghi của ping nào, nên chờ lần trả lời thứ ba sau lệnh (khoảng 4 giây khi server bình thường); server làm rơi trả lời ping thì
chờ nhịp tim (23) thứ ba. Món bị trừ trong lúc chờ là đã dùng. Kết quả ghi ở log `main-step=LATE ... kind=food consumed=` và
`combat-potion=LATE ... consumed=`. Không áp cho vật phẩm có script, vì server chạy script ở luồng khác.

## Không ăn, uống thừa dù một món (contract KiemTheMobile#283)

Owner chốt: không ăn thừa dù một món. Áp cho thức ăn và bình, không áp cho vật phẩm có script. Còn hai ca `server_passed.hpp` chưa chặn được.

- **Người trả nhân vật lúc bot đang chờ một lệnh ăn, uống.** `previous` mang sang lệnh đang chờ, số trả lời server đã đếm, thời gian nghỉ và
  hiệu ứng món đã dùng còn tới bao giờ. Bản mới chờ tiếp như chưa có gì xảy ra.
- **Mất gói báo trừ món (131).** Server bỏ gói khi đường truyền nghẽn (`SendBuffer.CanSend2`), nên túi bot thấy còn nguyên chưa phải là chưa dùng.
  Server đã đi qua lệnh mà túi còn nguyên thì bot gửi 237 (thân là mã nhân vật, như nút "Sắp xếp túi" của client; server gửi lại cả túi).
  - Chỉ gói 237 tới **sau khi hỏi** mới là trả lời. Gói tới trước đó, hoặc gói bộ não phát lại khi nhận nhân vật, không tính. Trạng thái "đã hỏi"
    không mang qua `previous`: bản mới hỏi lại.
  - Chưa có trả lời thì hỏi lại, mỗi lần chờ thêm một `reply_ms`. Trong lúc đó không ăn, uống món nào cùng loại, vẫn đánh.
  - Gói hỏi theo `Ports::clicks` như ăn, uống: server dùng chung mốc 500 ms (`LastClickDialog`).
- **Kết luận từ túi mới**: tìm món theo mã riêng (thẻ 1), không theo vị trí, vì sắp xếp túi đổi vị trí. Đúng món đó còn đúng số lượng thì server đã
  bỏ lệnh, được dùng lại. Mọi trường hợp khác là đã dùng.
- **Đã dùng mà không thấy hiệu ứng** (gói 45015 cũng mất): coi là hiệu ứng đang chạy tới hết thời gian của món, tính từ lúc biết đã dùng, rồi mới
  ăn, uống tiếp. Thấy hiệu ứng thật thì theo hiệu ứng thật.

Cái giá: túi của bot bị xếp lại mỗi lần hỏi. Người bán hoặc dùng đúng món đó trong lúc bot chờ thì bot hiểu là đã ăn, nhịn nhiều nhất một thời gian của món.

Tiêu chí xong: các ca sau cờ `KTMBOT_NO_EXTRA_ITEM_CRITERIA` trong `src/gameplay/tests/item_timeout_test.cpp` (`module_gameplay_item_timeout`); PR cài đặt bỏ cờ.
PR cài đặt cũng dạy server giả ở `tests/survival_test.cpp` trả lời 237.
Chạy thật: đếm món trong DB trước và sau, khi người lấy rồi trả nhân vật giữa lúc bot ăn.

Ghi chú cài đặt: `BagQuery` (`server_passed.hpp`) giữ việc hỏi và chờ 237, dùng chung cho thức ăn và bình; lệnh bình đang chờ tính riêng theo máu, nội
lực. Lệnh ăn muộn có tác dụng lúc đang chờ một bình thì bình đó đối chiếu theo túi. Hiệu ứng thật là 45015 của món, hoặc buff của món có trong World
(trừ khi ăn đè, vì buff cùng mã có thể là của món cũ). Log: `main-bag=ASK kind=<food|potion> times=`, `main-bag=ANSWERED times=`, rồi
`main-step=LATE ... kind=food consumed= effect=` (`effect=0`: đã ăn mà không thấy hiệu ứng) hoặc `combat-potion=LATE ... consumed=`.
Bộ não tính 237 vào khoảng click chung (`SharedClicks::sent`); Looter đọc lại cả túi khi 237 tới giữa lần nhặt (`loot/evidence.hpp`).

## Hồi sinh, thuốc, thức ăn từ dữ liệu server (contract B4)

Bỏ khóa `hunt-recovery`, `combat-potions`, `hunt-food`, `food-shop`; dùng quy tắc thuần ở `contract/survival.hpp`.

- Chết là khi server đã mở bảng hồi sinh (S50010) cho phiên đó và chưa đóng (máu dương 166, hồi sinh 120, đổi map
  123), như client chỉ hiện nút "Về thành" khi nhận gói này. Máu 0 mà chưa có bảng thì chờ, không gửi (ca 175 ngày
  24/12/2026: role mới cấp 1 vừa vào game báo máu 0, server bỏ qua lệnh hồi sinh vì role không chết).
- Hồi sinh: chết ở map nào thì gửi lựa chọn 1 (về thành) khi `revive_destinations(data, map)` khác rỗng, rồi nhận nơi
  server chọn (mục "Nơi hồi sinh do server chọn"; báo qua `region_entry` như cũ). Rỗng thì chờ server tự xử lý (phụ bản trừ Du Long Các, sự kiện) và báo
  `reason=revive handled by server for map type <type>`, không `failed`. Không dùng lựa chọn 2 (hồi tại chỗ cần
  buff hồi sinh). Ca chạy thật: bot cấp 12 chết ở map 38 (`MapType="fight"`) từng dừng với `main-recovery=BLOCKED
  reason=dead role outside reviewed town revival maps`; sau B4 về map 6 (NewbieVillages).
- Ngồi hồi: như cũ; `MapInfo::sit_heal_hp` chỉ để ghi log, không chặn. Ngưỡng ở khóa `sit_hp_percent`,
  `sit_timeout_ms`, `sit_entry_settle_ms`; loại map ở `sit_map_types` (không còn hàm `safe_map` viết cứng).
- Bình: `consumables(data)` có `food == false`, `min_level <= cấp`, `usable_here(data, map, item)`; uống khi máu
  (nội lực) dưới `potion_hp_percent` (`potion_mp_percent`) và chưa có buff của loại bình đó; mua lại qua Buyer
  (`PurchaseGoal{item, ...}` lấy currency từ `offers`). Giới hạn `potion_max_uses`, `potion_reply_ms`.
- Thức ăn: `consumables(data)` có `food == true`, `min_level <= cấp`, `usable_here`; ăn khi chưa có buff thức ăn nào
  trong `recovery_buffs(data)`; chọn món trong túi theo `supply_use_choice`, không có thì mua theo `supply_buy_choice`
  cho túi có `food_batch` phần. Ca chạy thật: `food item/map/level permission not reviewed` không còn; ở map 38
  thức ăn 128 dùng được vì MapSetting map 38 không cấm.
- Bình nội lực (contract nội lực): như bình máu, với `Consumable::resource == 1` (`manapotion_v`, ví dụ 111 Ngưng
  Thần Đơn (tiểu)), ngưỡng `potion_mp_percent` trên nội lực tối đa (thẻ 19). Ca chạy thật (PR #81): tắt "Tự ăn" với
  `potion_mp_percent = 0` thì không có gì hồi nội lực khi săn, nội lực còn 23/203 và Hunter bị từ chối `ack=3`. Mua lại:
  `supply_need` xét riêng từng loại bình đang bật ngưỡng, cùng `potion_min`, `potion_stock` (hiện chỉ xét bình máu).
  Mặc định `potion_mp_percent` giữ 0 (owner chốt ở #86: thức ăn hợp cấp lo hồi nội lực; ca nghiệm thu hết nội lực vì
  cố ý tắt "Tự ăn"); chỉ uống và mua bình nội lực khi người vận hành đặt `potion_mp_percent` > 0. Hunter tự đánh
  thường khi thiếu nội lực (AGENTS combat), Survival không cần biết Hunter.
  Đang có buff thức ăn vẫn uống (KiemTheMobile#308). Thiếu cả hai thì máu trước, rồi nội lực; buff bình máu và bình nội lực là hai
  buff riêng, server cộng dồn mỗi 500 ms, nên loại này không chờ loại kia. Xác nhận: túi mất đúng một bình và một nhịp 166 hồi
  nhiều hơn mức của các buff đang có (`lifegrow_v`, `managrow_v`), hoặc đã đầy. Nội lực luôn so từng nhịp vì đòn đánh còn tiêu;
  hết thời gian buff bình mà không nhịp nào vượt thì đóng theo túi, không chờ tới `potion_reply_ms`.
  - Tiêu chí xong của PR cài đặt: `tests/mana_criteria_test.cpp` (`module_gameplay_survival_mana_criteria`) đạt, bỏ
    điều kiện `KTMBOT_MANA_CRITERIA` cho test này; `survival_test.cpp` vẫn đạt.
- Click vật phẩm theo `Ports::clicks` (khoảng cách `item_click_ms`, `minimum` 500 trong schema vì `KTGlobal.cs:305`).
- Tiêu chí xong của PR cài đặt:
  - `tests/b4_criteria_test.cpp` (`module_gameplay_survival_b4_criteria`) đạt, bỏ điều kiện `KTMBOT_B4_CRITERIA`.
  - Test cài đặt: chết ở map `fight` không có khóa `hunt-recovery` thì gửi lựa chọn 1 và báo `region_entry` tới map
    6; thiếu buff thức ăn thì mua 128 qua Buyer rồi dùng; map có `BanItems` chứa thuốc thì không uống.
  - `grep -rn "hunt-recovery\|combat-potions\|hunt-food\|food-shop" src/gameplay/survival` rỗng.

## Nơi hồi sinh do server chọn (contract KiemTheMobile#381)

Người chơi lưu được điểm về thành ở Thủ Khố, và server đưa nhân vật về điểm đó (GameServer PR #62). Người điều khiển bot cũng lưu được. Nên bot
nhận nơi server báo, không so với `NewbieVillages.xml`. Chưa lưu, hoặc server cũ, thì vẫn về một điểm trong file đó.

- **Các gói phải khớp nhau**, sau lệnh hồi sinh của chính bot: 119 của mình, máu dương, đúng một lần, cho tọa độ. Đổi map thì 162 của mình, tới sau 119,
  đúng một lần, cùng tọa độ và hướng, map có trong GameData và khác map đang đứng. Rồi 123 và lúc vào vùng cùng map, cùng tọa độ với 162.
- **Sống lại ngay tại map đang đứng**: server không gửi 162. 119 không nói map, nên chưa kết luận khi mới có 119. Server gửi tốc độ chạy (45019) của nhân vật ở
  cuối mỗi lần hồi sinh, sau cả 162 (`PlayerManager.Relive`, `DoRelive`): có 45019 của mình sau 119 mà không có 162 là sống lại tại chỗ.
- Gói không khớp hoặc lặp thì dừng như trước. Gói của người khác thì bỏ qua. Thiếu gói thì hết `reply_ms` đối chiếu theo máu như trước.
- Nhật ký: `before_state` bỏ `revive-points` (lúc gửi chưa biết nơi về). Nơi về thật ở biên nhận: `to-map`, `to-x`, `to-y`. Bot vào lại thì vẫn chỉ xét máu.
- `revive_destinations` chỉ còn cho biết map này có được bấm "Về thành" không. Không module nào được dùng nó để đoán nơi bot sẽ về.
- Sống lại xong, việc dở được tính đường lại từ map và tọa độ server báo.

Tiêu chí xong: các ca sau cờ `KTMBOT_REVIVE_PLACE_CRITERIA` trong `tests/survival_test.cpp` và `tests/gameplay/s4_brain.cpp` ở gốc; PR cài đặt bỏ cờ.
Chạy thật: lưu điểm ở một thôn khác thôn 6, để bot chết, bot về đúng đó rồi đi săn tiếp.

Ghi chú cài đặt: buff hết hạn cũng gửi 45019, từ luồng khác (`KTBuffManager`), nên gói này có thể chen giữa 119 và 162. Vì vậy có 45019 rồi
bot còn nghe server thêm một `decision_ms` (tính theo giờ nhận gói, không theo đồng hồ), vẫn không có 162 mới kết luận là sống lại tại chỗ.
Log: `main-recovery=CONFIRMED kind=town-revive ... map= x= y=` là nơi về thật.

## Thú cưỡi (contract thú cưỡi, KiemTheMobile#287)

Client không cho ngồi khi đang cưỡi (`PlayZone_UI_Control.cs:222`). Cần ngồi mà đang cưỡi thì `Ports::rider->dismount` trước, xuống xong
mới ngồi; còn khóa 15 giây thì nhịp đó chưa ngồi và nhường lượt cho việc khác. Ăn, uống, hồi sinh không xét trạng thái cưỡi.
Tiêu chí xong nằm ở test bộ não `module_gameplay_mount_brain`.

## Còn mua thêm được không (contract KiemTheMobile#298)

`can_restock(io)`: đang `supplies_short`, và lúc này có chỗ bán tới được cùng đủ tiền cho ít nhất một món theo `food_money`, `supply_buy_choice`. Buyer vừa từ chối thì sai tới khi hết
`supply_retry_ms`. Bộ não dùng để biết bot đã nâng hết cỡ hay còn chờ mua bình. PR cài đặt thêm ca vào `tests/survival_test.cpp`: thiếu và đủ tiền thì đúng, hết tiền thì sai.

## Túi vừa có ô thì mua luôn (contract KiemTheMobile#380)

Đã cài đặt. Lần mua bị từ chối hoặc bỏ lúc túi hết sạch ô, rồi túi có ô trống khi bot đang đứng ở map có bán món cần: mua luôn, không chờ hết
`supply_retry_ms`. Ô trống thường có nhờ Outfitter bán đồ thừa hoặc ghép Huyền Tinh trong cùng chuyến. Được một lần cho mỗi lần hỏng; hỏng vì lý do khác, hoặc đang ở map không bán,
thì chờ như cũ. `can_restock` theo cùng luật. Vì sao: 175, 29/12/2026, `kttcd55374` bốn lần tới tiệm tay không (19:54–20:04), vì bán xong thì đã quay ra bãi nhặt đầy lại.

## Thức ăn tốt nhất, nghỉ khi chết nhiều (contract KiemTheMobile#308)

- **Không đủ tiền cho cả lượt** (bình, thức ăn): mua số món đủ tiền, ít nhất một, thay vì bỏ lượt.
- **Thức ăn: luôn dùng món tốt nhất cấp hiện tại dùng được** (owner chốt 27/12/2026). Tốt nhất là `per_tick` lớn nhất trong các món `min_level <= cấp`, `usable_here`,
  có bán bằng loại tiền `food_money` cho phép.
  - Mua: lấy món tốt nhất đủ tiền ít nhất một phần, không so giá giữa các loại. `supply_buy_choice`, `supply_use_choice` chỉ còn áp dụng cho bình.
  - `food_min` chỉ đếm món tốt nhất đó. Còn món yếu hơn trong túi vẫn tính là thiếu, nên vừa đủ cấp cho món mới là đi mua. Không đủ tiền hoặc không tới được chỗ bán thì món
    yếu hơn vẫn được đếm và ăn tạm, không đi mua lặp lại.
  - Ăn: món tốt nhất có trong túi. Đang có buff của món yếu hơn mà bot biết (chính nó đã ăn trong phiên này) thì ăn món tốt luôn; server thay buff vì món mới còn hạn lâu
    hơn (`ItemManager.cs`, `Buffs.AddBuff`). Không biết đang có buff của món nào thì chờ hết hạn, nhiều nhất 30 phút.
  - Vì sao: 48 lần mua trong nhật ký 27/12 đều là món cấp 1 (hồi 30 nội lực mỗi giây), kể cả bot cấp 55 dùng được món cấp 50 (hồi 90 mỗi giây) ở cùng cửa hàng.
  - Không cần bình nội lực: đo bot `kttcd55374` cấp 55, chiêu 69 tốn 150 trên khoảng 200 nội lực. Món cấp 50 hồi đủ trong khoảng 1,5 giây, chiêu hồi trong 2,5 giây.
- **`revive_per_hour`**: đủ số lần trong một giờ gần nhất thì vẫn hồi sinh về thành ngay, rồi nghỉ tới khi số lần xuống dưới mức. Nghỉ là Sống sót giữ mọi nhịp (kể cả giữa hai
  `decision_ms`), nên không hoạt động nào chạy; ngồi hồi, mua bình và thức ăn vẫn làm. `status().busy` sai, để người điều khiển vẫn nhận được nhân vật. Log một lần
  `main-recovery=REST until-ms=<còn bao lâu>`, và `status().reason` nói nghỉ vì chết mấy lần.
- **`revive_max`**: đếm số lệnh gửi cho một lần chết, sống lại thì về 0. Hết thì một giờ sau thử tiếp. Trước đây đếm cả phiên, nên bot chạy nhiều ngày rồi sẽ nằm chết hẳn.

Tiêu chí xong: `tests/defeat_criteria_test.cpp` (`module_gameplay_survival_defeat`).
PR cài đặt cũng sửa ca `supply_buy_choice` của thức ăn trong `tests/survival_test.cpp` (nay luôn mua món tốt nhất), và thêm ca đổi buff: đang có buff món yếu do bot
vừa ăn, mua được món tốt thì ăn ngay; buff không rõ của món nào thì chờ hết.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`,
`libs/gametypes/src/contract/behavior_config.hpp`.

## Code chuyển về đây

- src/worker/recovery_session.hpp
- src/worker/recovery_exposure.hpp (QA)
- src/worker/potion_session.hpp
- src/gameplay/combat/potions.hpp
- src/gameplay/economy/food.hpp
- src/gameplay/movement/recovery.hpp

## Build và test riêng

- Target `ktmbot_gameplay_survival` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_survival` chạy test trong `tests/` của module (gồm `module_gameplay_survival_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Contract luôn ở trong game (`contract/luon-trong-game`)

Hồi sinh về thành: server đổi map (162 → 123 → 106/124) trên cùng socket. `RecoverySession` xác nhận hồi sinh bằng máu
và map của role sau 123 rồi trả quyền điều khiển (`working`), không trả `reload` (trước: `complete(...) && revive`
xin worker đăng nhập lại). Client đóng khung hồi sinh khi nhận 123 (`PlayZone_Network.cs:599-602`) và chơi tiếp.
`RegionEntry::cause` là `"revive"`. Mất kết nối khi đang chờ hồi sinh: đóng indeterminate (`interrupted`), không chờ
phiên mới. Tiêu chí: test bảo vệ `tests/in_game_guard_test.py` (không còn `TickResult::reload`) và `survival_test.cpp`
cập nhật ca hồi sinh: xác nhận cùng thế hệ kết nối.
