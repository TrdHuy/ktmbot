# Module `src/gameplay`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Bộ não của một bot. Dựng các module con, nối chúng qua `contract/ports.hpp`, và quyết định mỗi nhịp: sống sót luôn trước, sau đó hoạt động đứng đầu danh sách đang bật và sẵn sàng; chỉ đổi hoạt động khi hoạt động cũ không bận.

## Contract cung cấp

`make_brain(config, data)` trả `contracts::Brain`; `contract/ports.hpp` là giao diện chung giữa các con.

Cài đặt ở `brain.cpp` (target `ktmbot_gameplay`): dựng Mover, Buyer, Hunter, Builder, Survival, Looter rồi `main_quest`, nối bằng `ports.hpp`. Mỗi nhịp: Survival trước (trừ khi con khác đang chờ server), rồi Looter, rồi hoạt động được `activities::choose_activity` chọn lại sau mỗi `activity_check_ms` (log `activity=<id|none>`). `observe`/`interrupted` chuyển cho mọi con. `scene_pulse_allowed()` sai khi Mover hoặc Survival đang bận.

Bộ não không đọc file nào: `make_*` của module con chỉ nhận GameData và cổng, mọi khóa hành vi tới qua `set_behavior_config` (mục "Contract config hành vi" bên dưới). Nhiệm vụ tra `GameData::quest()` lúc chạy. Lỗi dựng con thì `make_brain` trả bộ não luôn `failed` với lý do rõ.

Vòng đời phiên: `role_loaded` đặt lại khóa click sau khi server ghi lại túi; `region_entry`/`region_entered` gom Survival (hồi sinh về thành) trước, rồi Mover (cổng), như `MainQuest::region_entry` cũ; `socket_closed` chuyển `interrupted` cho mọi con.

Builder (contract B3): dựng bằng `build::make_builder(data, {*mover, &clicks, {}})`, tức là đưa cả
`ClickClock` chung (vào phái bằng vật phẩm là một lần click) và để `pick` trống (nguồn ngẫu nhiên hệ thống).
Builder vẫn được tick đầu mỗi nhịp để cộng điểm khi rảnh; khi `builder->status().busy` (giữa hội thoại vào phái hoặc
chờ server xác nhận) thì `busy_except` tính cả builder như các con khác, để sống sót và nhặt đồ không chen hội thoại.
Builder đang rảnh mà sống sót hoặc nhặt đồ đang dở thì bỏ tick builder ở nhịp đó, để hai bên không cùng điều khiển
`Mover`. Chỉ bộ não tick builder (quest không tick); builder trả `failed` thì bộ não dừng với lý do của builder.

Bộ não giữ một `ClickClock` chung (khoảng cách = khóa `item_click_ms` của config hành vi, cộng 500 ms sau gói 237 ghi lại túi; chưa có config thì không click) và đưa vào `Ports` của quest và survival. Mỗi nhịp đưa `main_quest->focus()` vào `Survival::set_focus`.
Server dùng một mốc click chung (`KPlayer.LastClickDialog`) cho trả lời hội thoại NPC (50006), hội thoại vật phẩm
(50031) và dùng vật phẩm (160), bỏ im lặng gói đến sớm hơn 500 ms; nên `tick` gói `io.send` của mọi con để gói nào
trong ba loại này gửi được cũng ghi nhịp chung (ca 175 ngày 24/12/2026: ăn 418 ms sau khi nhận nhiệm vụ, server bỏ gói
ăn, ý định `b4.food.use` hết hạn).
Thao tác túi đồ có mốc chung khác (`KPlayer.LastPickUpDropItemTicks`): nhặt (150) cần 700 ms, sửa túi/mặc đồ (131)
1000 ms, bán NPC (129) 500 ms, gói đến sớm bị bỏ. Bộ não giữ một đồng hồ chung cho cả ba (`GoodsGap`), chỉ cho Looter lượt mới sau
700 ms, Outfitter (mặc, tháo, bán) lượt mới sau 1000 ms (ca 175 ngày 24/12/2026: nhặt rồi 784 ms sau mặc đồ,
`economy.equip` hết hạn). Server đo lúc nó xử lý, còn bot chỉ biết giờ đầu nhịp, nên mốc lấy từ đầu nhịp kế tiếp sau khi gửi
và cộng 300 ms cho dao động đường truyền; nhịp click chung cũng lấy mốc như vậy và cộng 100 ms (KiemTheMobile#277).
Giữa một lượt của Outfitter (nhịp trước Outfitter trả `working`) mà `wants_turn` còn đúng, trong khoảng đó bộ não trả
`working` và không tick hoạt động, để bot không bỏ tiệm đi tới NPC nhiệm vụ rồi quay lại (KiemTheMobile#243). Sống sót,
nhặt đồ, tổ đội đứng trước nên vẫn chen được. Test: `tests/outfit_turn_test.cpp`.

Hết giờ chờ trong phiên (KiemTheMobile#277): module con đóng ý định là `indeterminate` sau hạn chờ thì cuối nhịp bộ não đối chiếu bằng
`judge_live` (`judge.cpp`) với trạng thái server của chính phiên đó. Phiên còn sống thì server vẫn có thể xử lý gói muộn, nên
chỉ đóng loại mà kết quả tới muộn không gây hại: mặc, tháo, bán, cường hóa, ghép Huyền Tinh (theo túi đồ); mở NPC, chọn mục, ngồi
(`timed-out-no-asset=1`); `build.potential`, `build.skills` (`timed-out-asks-server-before-next=1`); ăn, uống, dùng vật phẩm nhiệm vụ,
mua, chế, nhặt, nhận và trả nhiệm vụ, hồi sinh (KiemTheMobile#283): đọc lại trạng thái server, làm rồi thì `confirmed`, chưa thì `rejected`, không rõ
thì `rejected` với `outcome=unknown`. Module con tính lại từ trạng thái đó rồi mới thử lại; muộn hơn cả hạn chờ thì tốn thêm nhiều nhất
một lượt mua, một lượt chế. Ăn và uống bình không tốn thêm món nào: Survival chờ server đi qua lệnh cũ rồi mới dùng lại (`survival/AGENTS.md`). Thêm loại nào phải xét kết quả tới muộn. Đóng `confirmed` hoặc `rejected`
và ghi `intent-reconciled=CLOSED ... was=timeout`, để ý định đó không chặn mọi việc sau; không chứng minh được thì vẫn treo.
Con tự đóng lại bằng bằng chứng của nó trong cùng nhịp (Mover) thì bộ não không đụng tới.
Không áp dụng cho ý định đóng trước hạn (gửi hỏng, mất kết nối). Server im lặng hẳn từ lúc gửi (không gói nào) thì giữ ý định, nhịp
sau hỏi lại, module con chưa quyết định gì tới lúc đó. Bộ não không gửi lại gói nào; module con tự quyết định.

Dùng vật phẩm (160) và trạng thái của chính nhân vật (KiemTheMobile#283): server bỏ im lặng lệnh này khi nhân vật chết hoặc bị khống chế
(`ItemManager.UseItem`, `IsCanDoLogic`) và khi cách lần bấm trước dưới 500 ms. `ClickClock` chung (`SharedClicks`) trả
`ready() == false` trong cả hai trường hợp; trạng thái đọc từ 45021 bằng `Conditions` của ktmcore, cùng nguồn với Hunter. Khống chế
có thể tới sau khi đã gửi, nên phần đối chiếu lúc hết giờ ở trên vẫn là chính. Test: `tests/item_timeout_test.cpp`.

Contract B4 (kinh tế, bỏ file luật ghim SHA):

- `resources_dir` chỉ còn đọc `policy.txt` (khóa giới hạn); bỏ nạp và kiểm `.sha256` của `quest-shop`, `food-shop`,
  `item-use`, `combat-potions`, `hunt-food`, `hunt-recovery`, `ground-loot`. File cũ còn trong thư mục thì bỏ qua.
- `ClickClock` chung: khoảng cách là khóa `item_click_ms` (mặc định 500, `KTGlobal.ItemClickDelay`), không còn lấy
  từ `combat-potions`.
- Dựng thêm `economy::make_outfitter(data, {*mover, *buyer, &clicks})` và
  `economy::make_crafter(data, {*buyer})`; đưa `crafter` vào `quest::Ports`, `data` vào `loot::Ports`.
- Outfitter chạy sau Survival và Looter, trước hoạt động, chỉ khi `wants_turn` và hoạt động hiện tại không bận; khi
  `outfitter->status().busy` thì `busy_except` tính cả Outfitter.
- Cài đặt: `brain_impl.hpp` (không phải contract) tách `brain_detail::make_brain(config, data, children)` để
  `tests/brain_test.cpp` thay Outfitter, Crafter bằng bản giả; `make_brain` truyền `economy::make_outfitter`,
  `economy::make_crafter`. Trong lúc PR economy B4 chưa vào, `economy/b4_pending.cpp` là bản tạm (Outfitter không xin
  lượt, Crafter từ chối "chưa có Crafter"); ghép PR economy thì xóa file đó.
- Tiêu chí xong: test brain với `resources_dir` chỉ có `policy.txt` vẫn dựng đủ con, không `failed`;
  `grep -rn "config_sha\|\.sha256" src/gameplay` chỉ còn ở test cũ đã ghi rõ.

Contract hái vật (nhiệm vụ thu thập TaskType 7):

- Dựng `loot::make_gatherer({*mover, data})`, đưa vào `quest::Ports::gatherer`, thêm vào `all()` để nhận config hành vi,
  `observe`, `interrupted` như mọi con. Bộ não không tick Gatherer (quest tick, như Hunter); khi
  `gatherer->status().busy` (đang chờ thanh thu thập) thì `busy_except` tính cả Gatherer, để sống sót, nhặt đồ,
  Outfitter không chen giữa lúc server đang chạy thanh (đi hay đánh đều làm server hủy).
- Tiêu chí xong: `brain.cpp` dựng Gatherer, đưa vào `quest::Ports` và `all()`; `ctest -R module_gameplay_brain` vẫn
  đạt; `python3 tests/behavior_hardcode_test.py . src/gameplay` PASS.

Contract config hành vi (`config/README.md`):

- Bộ não override `set_behavior_config` và chuyển bản mới cho mọi con (Mover, Buyer, Hunter, Builder, Survival, Looter,
  Outfitter, Crafter, hoạt động). Danh sách hoạt động lấy từ `activity_order` và `activity_main_quest`; nhịp chọn
  hoạt động từ `activity_check_ms`; khoảng click từ `item_click_ms`. (Đã cài.)
- `brain_detail::ranked_activities(config)`: `activity_order` rồi các hoạt động còn lại của `contracts::activities`;
  giữ hoạt động `implemented` có công tắc `activity_<id>` trong schema bằng `true`. Config mới thì chọn lại hoạt động
  ở nhịp kế tiếp. Chưa có config hành vi thì `tick` trả `idle` (không giá trị dự phòng).
- Bước 8 đã bỏ `set_behavior`/`set_activities` và `BrainConfig::policy`: hành vi và hoạt động chỉ tới qua config.
- Đã bỏ `expand()` và khóa `resources_dir`: `policy.txt`, `hunt-policy.txt`, `npc-probe.txt`, `movement-recovery.txt`
  thành khóa của schema (bảng "Kiểm kê"). Khóa của từng module con ghi trong AGENTS của con chỉ còn là tham chiếu tới
  schema, không ghi giá trị mặc định.
- Tiêu chí xong: `python3 tests/behavior_hardcode_test.py . src/gameplay` và từng module con PASS.

Contract B5 (Nghĩa Quân, AGENTS của quest mục "Nghĩa Quân (contract B5)"):

- Dựng thêm `army_ = quest::make_army(data, {*mover, *hunter, *buyer, *builder, clicks, crafter})` qua
  `brain_detail::Children::army` (kiểu `std::function<std::unique_ptr<Activity>(std::shared_ptr<const GameData>,
  quest::Ports)>`; `make_brain` truyền `quest::make_army`, test truyền bản giả). `army_` có trong `all()`: nhận
  `set_behavior_config`, `observe`, `interrupted`, tính vào `busy_except`.
- Chọn hoạt động: `choose_activity(ranked_, activity_, !<hoạt động hiện tại>.status().busy, ready)` với `ready(id)` hỏi
  đúng hoạt động có id đó (`main_quest` hoặc `army`). Sau khi chọn, `set_active(true)` cho hoạt động được chọn và
  `set_active(false)` cho hoạt động còn lại; tick hoạt động được chọn, và tick cả hoạt động không được chọn khi nó còn
  bận (làm xong hành động đang chờ server). Không có hoạt động nào được chọn thì không tick hoạt động nào mới.
- `Survival::set_focus` nhận `focus()` của hoạt động đang chạy; `status().reason` là lý do của hoạt động đang chạy
  (không có thì của chính tuyến).
- Thứ tự mặc định giữ `activity_order` của `behavior.default.json`: chính tuyến đứng trước Nghĩa Quân, nên khi cả hai bật
  thì Nghĩa Quân chạy lúc chính tuyến không sẵn sàng (hết nhiệm vụ hợp cấp, đạt `quest_max_completed`). Người vận hành
  muốn ưu tiên Nghĩa Quân thì đưa `army` lên đầu `activity_order`.
- Tiêu chí xong (cờ `KTMBOT_B5_CRITERIA`): `tests/army_criteria_test.cpp` (CTest `module_gameplay_army_criteria`) với
  Nghĩa Quân giả: `activity_army` bật và `army` đứng đầu thì `activity() == "army"`, Nghĩa Quân được `set_active(true)`
  và được tick; Nghĩa Quân không sẵn sàng thì chọn `main_quest`; đang bận thì giữ; nhận config, gói server và
  `interrupted` như mọi con.

Contract Hải Tặc (AGENTS của quest mục "Hải Tặc (contract Hải Tặc)"):

- Dựng thêm `pirate_ = quest::make_pirate(...)` với cùng cổng như `army_`, qua `brain_detail::Children::pirate` (cùng kiểu với
  `Children::army`). `pirate_` có trong `all()` và mọi chỗ bộ não đang xét `army_`: `activity_by_id`, `set_active`, tick hoạt
  động còn bận, và tắt khi đi theo đội trưởng. PR cài đặt đổi các chỗ đó thành danh sách hoạt động để thêm Thương Hội không
  phải sửa lại từng chỗ.
- Contract đội Hải Tặc: dựng `squad_ = social::make_squad(data)`, thay được qua `brain_detail::Children::squad`; có trong `all()`, truyền
  vào `quest::Ports::squad` của Hải Tặc. Hải Tặc tick nó, bộ não không tick. Khi đang ở đội do `squad_` lập thì không đi theo đội
  trưởng dù `follow_leader` bật: mỗi bot tự đánh.
- Thứ tự mặc định giữ `activity_order`: chính tuyến, Nghĩa Quân, rồi Hải Tặc. Hải Tặc WEAK hoặc STOP thì không sẵn sàng, nên các
  hoạt động khác chạy tiếp và bot vẫn ở trong game.
- `judge_intent`: `pirate.talk`, `pirate.accept` như `army.talk`, `army.accept`; `pirate.turnin`, `pirate.cancel` như `army.turnin`,
  `army.cancel` (bảng "Contract thao tác treo").
- Tiêu chí xong: `tests/pirate_criteria_test.cpp` (CTest `module_gameplay_pirate_criteria`), chạy ở mọi lần build. Danh sách hoạt động của
  bộ não ở `GameBrain::every_activity()`.

Contract B6 (đi theo đội trưởng, gia tộc, bang hội; `social/AGENTS.md`):

- Dựng thêm qua `brain_detail::Children` (để test thay bằng bản giả): `party` (`social::make_party(data, {""})`, chế
  độ thật), `follower` (`social::make_follower(data, {*mover, entry})`), `clan` (`social::make_clan(data)`). Ba con vào
  `all()`: nhận config, `observe`, `interrupted`, tính trong `busy_except`.
- `entry` là adapter trong `brain.cpp`: `movement::plan_route(*data, from_map, here, {to_map}, rules)` với
  `RouteRules{level, route_danger_margin, route_travel, route_travel_max_price, {}}` đọc từ config hành vi hiện tại;
  trả `arrive` của chặng cuối, không có chặng thì `nullopt`. Không có GameData hoặc chưa có config thì `nullopt`.
- Thứ tự mỗi nhịp: Builder, Survival, Looter như cũ; rồi `party`, `clan` (chỉ khi con đó bận hoặc không con nào khác
  bận; trả `idle` thì đi tiếp); rồi theo đội trưởng: `follower->following(io)` thì `main_quest->set_active(false)` và
  `army->set_active(false)`, hoạt động (chính tuyến hoặc Nghĩa Quân) đang bận thì chỉ tick hoạt động cho xong việc dở, không thì tick Follower; không tick Outfitter và không
  chọn hoạt động trong lúc theo. `activity()` trả `follow_leader`, log `activity=follow_leader` khi bắt đầu theo; thôi
  theo thì chọn lại hoạt động ngay ở nhịp đó (log `activity=<id|none>`). Không theo mà Follower còn bận (vừa thôi
  theo, Mover đang dừng) thì tick Follower trước Outfitter để nó `cancel` và dừng hẳn.
- Follower `failed` thì bộ não `failed` với lý do của Follower; `party`, `clan` `failed` cũng vậy.
- Tiêu chí xong (đạt, chạy ở mọi lần build): `module_gameplay_b6_criteria` (`tests/b6_criteria_test.cpp`): dựng đủ ba
  con với đúng cổng (`rules_dir` rỗng, `entry` có), chuyển config; `following = false` thì chính tuyến chạy như cũ;
  `following = true` thì Follower được tick, Outfitter không, `activity()` là `follow_leader`; thôi theo thì quay về
  chính tuyến; `party`, `clan` được tick khi rảnh; `observe`, `interrupted` tới cả ba; `entry` trả điểm đến của cổng
  sang map đích, `nullopt` khi map đích cấp cao hơn bot.

Còn khác đường cũ: `interrupted` không mang `now_ms` nên Mover dùng nhịp gần nhất.

## Contract thú cưỡi (KiemTheMobile#287)

Bộ não dựng `mount::make_rider` trước Mover, đưa Rider cho Mover, Hunter, Survival; Rider hỏi ngược `Hunter::needs_foot` và trạng thái
khống chế (`SharedClicks::can_act`). Rider đang chờ server thì nhịp đó chỉ tick Rider rồi trả `working`: nhật ký mỗi lúc một ý định, chờ
tối đa `mount_reply_ms`. Hết hạn thì `judge_live` so `want` với thẻ 54: bằng nhau là `confirmed`, khác là `rejected`, nên
`mount.toggle` không bao giờ treo. Trong giờ hẹn Hải Tặc mà bot tới được, hoặc khi ở đội tự lập, bộ não báo `supplies_short` cho Outfitter: không đi đổi bạc mua ngựa, mua đồ danh vọng, cường hóa.
Lúc đó `OutfitSignals::appointment` cũng đúng, để Outfitter không bỏ hẹn đi ghép Huyền Tinh (KiemTheMobile#380). Tiêu chí xong: `tests/mount_criteria_test.cpp` (`module_gameplay_mount_brain`).

## Quái quá sức (contract KiemTheMobile#298)

Luật ở `combat/AGENTS.md` ("Tối đa bao lâu một con") và `quest/AGENTS.md` ("Quái quá sức"). Phần của bộ não, mỗi nhịp:

- Tính `PowerState`: `mark` từ `hunter->power_mark(io)`; `lacking` là `survival->supplies_short(io)` hoặc `builder->points_pending(io)`; `maxed` là `outfitter->maxed(io)`, không
  `points_pending`, và không (`supplies_short` cùng `can_restock`); `rate` là `hunter->usual_rate()`;
  `can_measure` là còn hoạt động khác, kể cả train, đang `ready`. Gọi `set_power` cho mọi hoạt động trước khi hỏi `ready`.
- `OutfitSignals::power_need` là `TooStrong::count` lớn nhất trong `power_need()` của các hoạt động, không giảm trong phiên. `power_wanted` là có hoạt động nào đang `power_need()`.
- Chọn hoạt động như cũ theo `ready`. Outfitter đang có lượt thì vẫn đứng trước hoạt động, nên bot nâng xong mới làm việc khác.
- Thứ tự khi có con quái bị để lại: hoạt động khác theo `activity_order`, hết thì train, không có train thì mới về thành.
- Không việc nào làm được mà có hoạt động đang `power_need()`, và Outfitter, Sống sót đều hết việc: giao Mover đi một lần tới chỗ đứng NPC gần nhất ở map có `MapType` thuộc
  `sit_map_types`, rồi đứng đó. Bot vẫn ở trong game. Log một lần `activity=none reason=too-strong task= monster= map=`, và `status().reason` là lý do của hoạt động đó.
  Có hoạt động sẵn sàng trở lại thì làm ngay.

Phần thêm của KiemTheMobile#308 (luật ở `quest/AGENTS.md`, "Bot chết là thua một lần"):

- `observe` của Hunter chạy trước `observe` của các hoạt động (thứ tự trong `all()` hiện nay), để hoạt động thấy `too_strong()` ngay trong gói báo bot chết.
- Hết lượt hồi sinh trong giờ: Sống sót giữ nhịp để nghỉ (`survival/AGENTS.md`), bộ não không cần luật riêng.

### Chỗ dành cho hoạt động train

Owner chốt 26/12/2026: làm hết hoạt động thì bot đi train để lấy kinh nghiệm và bạc khóa. Cách train và khóa `activity_train` ở `activities/AGENTS.md`, mục "Farm quái"
(KiemTheMobile#331): một mình, chưa có lửa trại. Train là một `Activity` bình thường, `id()` là `contracts::fallback_activity.id`, và:

- **Khi nào chọn**: mỗi `activity_check_ms`, khi không hoạt động nào của `activity_order` đang bật mà `ready`, còn train thì `ready`. Áp dụng cả khi không có con quái nào bị để
  lại. Luôn đứng cuối; không có trong `activity_order`.
- **Khi nào nhường**: có hoạt động khác `ready` thì bộ não gọi `set_active(false)`. Train đánh nốt con đang đánh, đóng ý định đang chờ rồi báo `status().busy` sai. Chậm nhất là hết
  trần cứng của một con. Outfitter và Sống sót chen vào như với mọi hoạt động.
- **Quan hệ với luật 2 phút**: train đánh qua cùng `Hunter`, nên quái train cũng theo mốc này và các trận đó cho số đo để biết lúc nào quay lại trùm. Gặp con quá sức thì train tự
  chọn con khác; `power_need()` của train luôn trống.
- Log `activity=train`, `status().reason` nói đang train để làm gì, ví dụ "Train lấy kinh nghiệm, chờ đủ sức đánh Vô Ưu Tử (418)".
- Khi `fallback_activity.implemented` còn sai, hoặc `activity_train` tắt, thì bộ não bỏ qua bước này.
- Bộ não đưa `Crafter::silver_short` vào `OutfitSignals::craft_silver`, và giao `ClickClock` chung cho Crafter.

Tiêu chí xong của bộ não do PR cài đặt viết trong `tests/too_strong_test.cpp` với hoạt động giả: nối đủ các điểm trên; không có việc khác thì về thành một lần rồi đứng yên. Ca chọn và
nhường train do PR train viết.

## Đội hạ trùm chính tuyến (contract KiemTheMobile#318)

Luật ở `quest/AGENTS.md`, mục cùng tên. Phần của bộ não:

- Dựng `Squad` thứ hai cho chính tuyến, chuyển config, gói, mất kết nối cho nó như cái đầu. Nối `quest::Ports::escort` với `Follower::escort`.
- **Có hẹn thì đi trước:** hoạt động nào `meeting(io)` thì được chọn trước `activity_order`, khi việc đang làm không bận. Hai hoạt động cùng có hẹn thì giữ cái đang chạy.
  Sống sót, nhặt đồ vẫn chen được như thường.
- **Đang đánh dở thì giữ** (KiemTheMobile#363): có hoạt động `unfinished(io)` thì chọn nó trước `activity_order`; hẹn có `helping(io)` không tính. Hẹn còn lại, tức là bot cần cho
  việc của mình, vẫn đi trước. Hiện chỉ Hải Tặc dùng `unfinished`, luật ở `quest/AGENTS.md`, mục "Đánh dở một mình".
- **Không bỏ đi mua khi còn thức ăn** áp cho đội của cả hai `Squad`, không chỉ đội hạ trùm (`quest/AGENTS.md`, mục "Hết bình giữa chuyến Hải Tặc").
- `meeting` của hoạt động nào đúng thì `appointment(io)` cũng đúng: Outfitter giữ tiền và không mở lượt đi xa.
- Đang ở đội do một trong hai `Squad` lập thì không chạy phần "theo đội trưởng" của `follow_leader`: hoạt động tự gọi `escort`.
- `status().reason` của chính tuyến lên cột Trạng thái như câu "Để lại" của #298.

Tiêu chí xong của bộ não do PR cài đặt viết trong `tests/boss_party_test.cpp` với hoạt động, `Squad` và `Follower` giả: có hẹn thì chính tuyến chạy trước Nghĩa Quân dù
`activity_order` để Nghĩa Quân đứng trước; việc đang bận thì chờ; hết hẹn thì trở lại thứ tự cũ; `escort` tới đúng `Follower`; hai `Squad` là hai đối tượng.

## Tiêu Dao Cốc (contract KiemTheMobile#387)

Luật ở `activities/AGENTS.md`, mục cùng tên. Đã cài đặt. Phần của bộ não:

- Dựng `activities::make_xoyo` với `Squad` thứ ba. Hoạt động có trong mọi danh sách như Hải Tặc; đội này cũng tính là đội tự lập (`appointment`, không theo đội trưởng, không bỏ đi mua khi còn thức ăn).
- **Đổi map do server:** thêm `region_entry`, `region_entered` cho hoạt động này. `Brain::region_entry` hỏi Sống sót, Mover, rồi tới nó. Khi đang trong lượt thì chỉ nó trả lời 162; không trả lời hai lần.
  `Activity` không có hai hàm đó, nên bộ não giữ nơi đến từ gói 162 (`carried_`). Có nó thì hoạt động được tick trước mọi con khác, kể cả lúc nhân vật đang ngã.
- Đang trong lượt (kể cả đứng ở khu chờ) thì không chọn hoạt động khác, không cho Outfitter lượt.
  Sống sót, nhặt đồ vẫn chen được, trừ lúc hoạt động đang chờ server trả lời. Trong ải và khu chờ thì từ chối mọi lần đi mua, vì không có đường ra tiệm.

## Du Long Các (contract KiemTheMobile#389)

Luật ở `activities/AGENTS.md`, mục cùng tên. Đã cài đặt. Phần của bộ não:

- Dựng `activities::make_you_long`, có trong mọi danh sách như Tiêu Dao Cốc nhưng không có `Squad` riêng và không bao giờ có hẹn.
- Đổi map do server và luật "không đi mua khi ở trong phụ bản": dùng lại đúng phần của Tiêu Dao Cốc.
- Hoạt động khác có `meeting(io)` trong lúc `you_long` đang bận: gọi `set_active(false)` cho nó. Nó đánh nốt trận, nhận thưởng rồi ra, chậm nhất 6 phút. Giờ hẹn Hải Tặc, Tiêu Dao Cốc,
  hạ trùm dài 10 phút nên vẫn kịp nếu đường không xa.
- `judge_intent`: `you_long.talk`, `you_long.fight`, `you_long.award`, `you_long.map` hết hiệu lực cùng phiên, như `xoyo.*`.

## Thương Hội (contract KiemTheMobile#388)

Luật ở `quest/AGENTS.md`, mục cùng tên. Đã cài đặt. Phần của bộ não:

- Dựng `quest::make_firm`, có trong mọi danh sách như Nghĩa Quân. Không có `Squad`, không bao giờ có hẹn.
- `Ports::source`: hỏi `gives` của các hoạt động trong `ranked_` theo đúng thứ tự, trả tên đầu tiên khác rỗng.
- `OutfitSignals::bag_slots` là số lớn nhất trong `bag_slots()` của các hoạt động trong `ranked_`.
- `judge_intent`: `firm.talk`, `firm.accept`, `firm.turnin`, `firm.cancel` như của Nghĩa Quân.

## Thương Hội trong Tống Kim (contract KiemTheMobile#466)

Luật ở `quest/AGENTS.md` và `activities/AGENTS.md`, mục "Tống Kim". Phần của bộ não:

- `quest::Ports::battle`: hỏi `battles` của các hoạt động trong `ranked_`, trả câu đầu tiên khác rỗng.
- Dựng Thương Hội trước Tống Kim; `SongJinPorts::errand` là `errand()` của Thương Hội, `SongJinPorts::looter` là Looter duy nhất của bộ não. Hoạt động nào tắt thì coi như nullptr.
- Trong trận vẫn không tự tick Looter; Tống Kim tick. Gói server vẫn chuyển cho Thương Hội và Looter như thường. `GoodsGap` vẫn áp dụng cho lần nhặt.
- Ý định `firm.talk`, `firm.accept`, `firm.turnin` mở trong trận xét như trong thành.

## Nhờ giúp, đi giúp qua chat (contract KiemTheMobile#468)

Luật ở `social/AGENTS.md`, `activities/AGENTS.md`, `quest/AGENTS.md`, các mục cùng tên. Đã cài đặt. Phần của bộ não:

- Dựng một `social::make_help_desk`, có trong `all()`, tick ở mọi nhịp kể cả lúc Sống sót đang bận: nó chỉ nghe và nói. Đưa vào `quest::Ports::desk` của Thương Hội cùng một `Squad` riêng.
- Dựng `activities::make_help` với một `Squad` riêng. `HelpRoute` là số chặng của `movement::plan_route`, cùng `RouteRules` với `entry` của Follower. Hoạt động `help` được xét **sau mọi hoạt động trong
  `activity_order`, trước `train`**. Đang giúp thì `unfinished(io)` giữ nó; hẹn mà bot cần cho việc của mình cắt ngang được.
- Cách cài: lúc đang farm hoặc đứng không, bộ não cho `help` một lượt xen vào mỗi nhịp (`set_active(true)`) để nó chờ tới lượt trả lời; farm vẫn chạy. Chỉ khi nhận lời xong (`unfinished` đúng) mới đổi
  hoạt động. Lúc khác `set_active(false)`, `help` ra `busy` và chỉ ghi log. Đang đi giúp hoặc đang có người giúp thì Outfitter không được lượt.
- Cả hai `Squad` tính là đội tự lập. Chat không có ý định trong nhật ký nên không thêm gì vào `judge_intent`.

## Tần Lăng (contract KiemTheMobile#397)

Luật ở `activities/AGENTS.md`, mục cùng tên. Bộ não làm như với Du Long Các: không có `Squad` riêng, không bao giờ có hẹn; 162 lúc vào và ra là của hoạt động; ở trong thì không chọn
hoạt động khác, không cho Outfitter lượt, từ chối đi mua. Hoạt động khác có `meeting(io)` thì gọi `set_active(false)`: nó đi ra ngay, giờ chưa dùng để đi sau. Map này không phải phụ bản theo
`MapSetting.xml`, nên phải nhận ra bằng hoạt động, không bằng map. `judge_intent`: `emperor_tomb.talk`, `emperor_tomb.choose`, `emperor_tomb.map`, `emperor_tomb.revive` hết hiệu lực cùng phiên.

## Vượt ải gia tộc (contract KiemTheMobile#395)

Luật ở `activities/AGENTS.md`, mục cùng tên. Bộ não làm như với Bí Cảnh: `Squad` riêng tính là đội tự lập; `region_entry` cho 162; đang trong phó bản thì không chọn hoạt động
khác, không cho Outfitter lượt, từ chối đi mua; Sống sót, nhặt đồ vẫn được chen. `judge_intent`: `family_fuben.talk`, `family_fuben.choose`, `family_fuben.map`, `family_fuben.revive` hết
hiệu lực cùng phiên.

## Quân doanh (contract KiemTheMobile#396)

Luật ở `activities/AGENTS.md`, mục cùng tên. Đã cài đặt. Bộ não làm như với Bí Cảnh: `Squad` riêng tính là đội tự lập; `region_entry` cho 162; đang trong phó bản thì không chọn hoạt động khác,
không cho Outfitter lượt, từ chối đi mua; Sống sót vẫn được chen. `judge_intent`: `military_camp.talk`, `military_camp.choose`, `military_camp.map`, `military_camp.revive`,
`military_camp.open` hết hiệu lực cùng phiên.

## Thiên Võ Đường (contract KiemTheMobile#517)

Luật ở `activities/AGENTS.md`, mục cùng tên. Đã cài đặt (`GameBrain::trial`). Khi `io.view.trying()`, bộ não chỉ cho ba bên chạy: Sống sót, hoạt động `dojo`, và Hunter hoặc Mover mà nó dùng.

- Không chạy: Builder, Outfitter, Crafter, nhặt đồ, quà, thư, tổ đội, gia tộc, theo đội trưởng, đi giúp, mọi hoạt động khác. Từ chối đi mua. Làm như `battle()`: việc đang chờ server thì đóng
  xong rồi mới dừng. Log chọn hoạt động là `activity=dojo`.
- Sống sót vẫn ăn, uống bình. Nó không hồi sinh, không nghỉ vì `revive_per_hour`; việc đứng dậy do hoạt động lo.
- Khóa `activity_dojo` tắt thì mọi việc trên vẫn dừng, vì server chưa cho làm gì khác.
- `region_entry` cho 162 của chuỗi, như Tiêu Dao Cốc. `judge_intent`: `dojo.choose`, `dojo.go`, `dojo.join`, `dojo.map`, `dojo.revive` hết hiệu lực cùng phiên.

**Một cửa cho câu hỏi "đã vào phái nào": `CoreStateView::joined_faction()`.** Đang thử thì trả 0, dù thẻ 4 của role mang phái thử. PR cài đặt đổi mọi nơi đang đọc thẳng thẻ 4 để hỏi câu đó:

| Module | File |
|---|---|
| quest | `main_quest.cpp`, `daily_quest.cpp`, `firm.cpp`, `pirate.cpp`, `army.cpp` |
| build | `builder.cpp` (kéo theo `Builder::faction()`), `core_snapshot.hpp` |
| economy | `outfitter.cpp`, `buyer.cpp`, `quest_purchase.hpp`, `session.hpp` |
| activities, social | `song_jin.cpp`, `faction_battle.cpp`, `clan.cpp` |
| bộ não | `judge.cpp` (`build.join_faction`) |

Hàm nào chỉ nhận `World` thì nhận thêm phái từ nơi gọi, không tự đọc 50155. Ngoại lệ duy nhất là `combat/attack_choice.hpp`: ra chiêu phải theo phái đang thử, lấy ở 50155 vì đổi phái thử giữa phiên server không gửi lại thẻ 4, 45.

## Tranh đoạt lãnh thổ (contract KiemTheMobile#398)

Luật ở `activities/AGENTS.md`, mục cùng tên. Đã cài đặt. Bộ não làm như với Tống Kim khi `unfinished` (ở map đánh, trong giờ đánh): giữ hoạt động suốt trận, không cho Outfitter, Crafter, nhặt đồ, theo đội trưởng chạy,
từ chối đi mua. Khác Tống Kim: map đánh là map thường nên Sống sót lo hồi sinh ở thành; đường đi từ thành tới trận là việc bình thường. `judge_intent`: `guild_war.talk`, `guild_war.choose` hết hiệu lực
cùng phiên.

## Bạch Hổ Đường (contract KiemTheMobile#394)

Luật ở `activities/AGENTS.md`, mục cùng tên. Đã cài đặt. Bộ não làm như với Bí Cảnh: `Squad` riêng tính là đội tự lập; `region_entry` cho 162 của trận; đang trong trận thì không chọn hoạt động khác, không cho
Outfitter lượt, từ chối đi mua. Hai việc cùng có hẹn thì theo `activity_order` như nay.

## Bí Cảnh (contract KiemTheMobile#392)

Luật ở `activities/AGENTS.md`, mục cùng tên. Đã cài đặt. Bộ não làm như với Tiêu Dao Cốc: `Squad` riêng tính là đội tự lập; `region_entry` cho 162 của lượt; đang trong lượt thì không chọn hoạt động
khác, không cho Outfitter lượt, từ chối đi mua. Sống sót không gửi hồi sinh trong phụ bản (như nay), hoạt động tự gửi.

## Đánh người, Tống Kim (contract KiemTheMobile#390)

Đã cài đặt. Luật ở `combat/AGENTS.md` ("Đánh người") và `activities/AGENTS.md` ("Tống Kim"). Phần của bộ não:

- Dựng đúng một `Duelist`, chuyển config, gói, mất kết nối cho nó như Hunter. `yield_control(true)`, `region_entered`, `socket_closed` thì gọi `stop()`.
- Mỗi nhịp gọi `settle(io)` trước khi chọn hoạt động, kể cả khi mọi hoạt động tắt. True thì chỉ Sống sót và Mover được chạy.
- Chỉ hoạt động đang được chọn mới được giao phép đánh. Không module nào khác cầm `Duelist`.
- Dựng `activities::make_song_jin`. Trả lời 162 và giữ hoạt động suốt trận như Tiêu Dao Cốc. Trong trận không cho Outfitter, Crafter, nhặt đồ, theo đội trưởng được chạy.

## Contract dùng

`src/contract/` (game_io, game_data, behavior, activity) và contract của các con trực tiếp.

## Code chuyển về đây

- phần quyết định trong src/worker/async_bot.hpp (chọn hoạt động mỗi giây)
- các file con liệt kê trong AGENTS.md của từng con

## Build và test riêng

- Target `ktmbot_gameplay` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay` chạy test trong `tests/` của module.

## Điều cấm

Không gửi gói trực tiếp; chỉ con gửi qua `GameIo::send`. Không include phần cài đặt của con.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Contract luôn ở trong game (`contract/luon-trong-game`)

- Bộ não sống đúng một phiên. Không có `TickResult::reload`: bộ não không chuyển kết quả đó từ con nào (các dòng
  `if(r==TickResult::reload)return r;` đã xóa).
- `region_entry()` gom Survival ("revive") trước rồi Mover ("portal"/"travel"), chỉ để worker ghi `cause` vào log;
  `region_entered(io)` chuyển cho con đang chờ, trả true nếu con đó xác nhận. Không con nào chờ thì trả false và báo
  mọi con có việc gắn với map cũ (Mover bỏ chặng, Hunter bỏ mục tiêu ở nhịp sau vì map đổi) để lập lại kế hoạch.
- `socket_closed` chuyển `interrupted` cho mọi con; không con nào giữ trạng thái chờ phiên mới.
- Tiêu chí: test bảo vệ `tests/in_game_guard_test.py` và các tiêu chí của movement, combat; `brain_test.cpp` cập nhật
  ca đổi map: false khi không chờ, không bao giờ xin đăng nhập lại.

## Người điều khiển bot (KiemTheMobile#294)

Worker giao nhân vật cho người rồi nhận lại (`src/worker/AGENTS.md`, mục cùng tên). Bộ não có hai hàm, luật ở `game_io.hpp`:

`yield_control(true)`:

- Không gọi con nào để mở việc mới. Con đang bận vẫn được tick cho tới khi đóng xong thao tác của nó.
- Mover đang đi bộ: `cancel()`, gửi 413 ở nhịp kế và đóng `b1.move` là `superseded`. Không chờ đi hết đường, vì một chặng có thể dài
  hơn 15 giây.
- Survival đang ngồi hồi: đóng `b1.recover.sit` như lúc hết giờ rồi đối chiếu. Hồi máu có thể mất tới `sit_timeout_ms` (180 giây).
- Đòn đánh, mua bán, hội thoại, qua cổng, Xa Phu, hồi sinh, hái vật: chờ server trả lời hoặc hết hạn như thường, không cắt.
- `yield_control(false)` khi chưa giao: chọn lại việc ở nhịp sau, không coi là lỗi, không tính vào số lần thử.

Trong lúc người điều khiển: không có `tick`; `observe` và `region_entered` vẫn được gọi. Con không được đóng, mở ý định hay coi gói của người
là kết quả của mình.

`control_returned(io)`: kết quả phải giống một bộ não mới tạo, đã nhận config và trí nhớ lúc giao (mục "Trí nhớ qua lần khởi động lại"), đang đứng ở trạng thái trong `io.view`. Cách chắc nhất là dựng lại
mọi con. Đặc biệt không được giữ:

- mục tiêu, đường đi, con quái đang đánh, chuyến mua sắm, bước hội thoại, cửa hàng đang mở;
- số đếm trước của túi, tiền, nhiệm vụ: người có thể đã trả nhiệm vụ, bán đồ, tiêu tiền. Chênh lệch đó không phải phần thưởng hay mất mát
  của thao tác nào của bot;
- điểm tiềm năng, kỹ năng còn dư đọc trước đó: hỏi lại server;
- đội đang có do người lập hoặc rời: đọc lại từ World rồi áp dụng khóa `party_*` như lúc mới vào game.

Phải giữ: bảng hồi sinh 50010 server đã mở mà chưa đóng (server chỉ gửi một lần, Survival không hồi sinh nếu chưa thấy), và mốc đếm hạn
mức `revive_per_hour`.

Luật khi dựng lại:

- Bảng nhiệm vụ trong World (tag 26, 61 của role) là của lúc đăng nhập và không được cập nhật. Bộ não phải tự nhớ các gói nhiệm vụ đã nhận
  trong phiên rồi phát lại cho con mới, cùng túi hiện tại (237).
- `make_survival(..., previous)` mang sang bảng hồi sinh, các lần hồi sinh đã tính, và lệnh ăn, uống chưa rõ kết quả (KiemTheMobile#283, AGENTS
  survival mục "Không ăn, uống thừa dù một món"); ngoài trí nhớ nói trên, không con nào khác được nhận số liệu cũ. Số món ghi trong lệnh đang chờ chỉ dùng để biết lệnh
  đó đã xong chưa, không phải số đếm trước của túi.
- Mã ý định phải duy nhất trong cả phiên. Con mới đếm lại từ 1, nên bộ não thêm đuôi `-c<số lần nhận lại>`.

Người để nhân vật cưỡi ngựa: contract thú cưỡi (KiemTheMobile#287) đọc trạng thái ngựa từ World nên tự xử lý. PR cài đặt của #294 vì vậy
merge sau PR cài đặt của #287. Chế độ PK giữ nguyên như người để lại.

Bot ngồi hồi và hồi sinh về thành ở mọi chế độ PK, kể cả khi chưa từng có người điều khiển. Trước đây chế độ PK khác hòa bình thì Survival
không làm cả hai, nên bot chết sẽ nằm mãi. Server cho làm: ngồi (`KT_TCPHandler_Action.cs`) và nút "Về thành" (`KT_TCPHandler_Revive.cs`, lựa
chọn 1) không xét chế độ PK. Server chỉ từ chối hồi sinh tại chỗ (lựa chọn 2, 3) ở chế độ sự kiện `Custom`, và bot không dùng hai lựa chọn đó.

Tiêu chí xong: `gameplay_control_criteria`.

## Nhận quà hằng ngày (contract KiemTheMobile#386)

Luật ở `activities/AGENTS.md`, mục cùng tên. Bộ não dựng `activities::make_gifts()`, thay được qua `brain_detail::Children::gifts`; có trong `all()` và `busy_except`.
Mỗi nhịp tick nó ngay sau `clan`, trước phần đi theo đội trưởng và Outfitter, **chỉ khi không con nào khác bận** và không ở giữa một lượt của Outfitter; trả `idle` thì đi
tiếp. Nó không nằm trong `activity_order`. Ca thử của bộ não do PR cài đặt viết: đang đánh, đang đi, đang mở tiệm thì không tick; rảnh thì tick; trả `idle` thì hoạt động
vẫn chạy trong cùng nhịp.

## Trí nhớ qua lần khởi động lại (contract KiemTheMobile#363)

Luật nhớ gì, khi nào quên: `quest/AGENTS.md`, mục cùng tên. Đọc, ghi kho: `src/worker/AGENTS.md`. Bộ não chỉ gom và chia, không hiểu nội dung và không biết kho:

- `memory()`: mỗi hoạt động một phần, tên là id của hoạt động (`activity_order`), rỗng thì không có phần đó.
- `recall(saved, io)`: đưa từng phần cho đúng hoạt động. Mỗi phần một dòng log `brain-memory=RECALLED part=<id> bytes=<n>`, hoặc `IGNORED` khi hoạt động không đọc
  được. Phần hỏng không ảnh hưởng phần khác. Phần của hoạt động không còn thì bỏ qua.
- Hoạt động có `power_need()` với `count` 0 (nhớ từ lần chạy trước) vẫn là đang phải dừng.
- **Người điều khiển bot:** từ `yield_control(true)`, `memory()` trả đúng bản lúc đó, nên việc người làm không thành trí nhớ của bot. `control_returned` đưa bản đó cho các
  con mới dựng, sau khi phát lại gói nhiệm vụ. Từ nhịp `tick` đầu tiên sau khi thôi nhường, `memory()` lại trả bản hiện tại.

Tiêu chí xong: phần cùng tên trong `tests/too_strong_test.cpp`; lớp bọc ở `src/worker_app.cpp` chuyển tiếp cả hai hàm (`tests/scoped_brain_test.cpp` ở gốc).

## Contract thao tác treo (KiemTheMobile#250)

`Brain::judge_intent(intent, io)` phán quyết một ý định của phiên trước theo trạng thái server gửi ở gói 104 khi bot vào
lại (dựng ở `KTLogic.cs:41`: map và tọa độ :58-61, máu :63-64, bạc :52-53, nhiệm vụ :72, túi :75, nhiệm vụ đã xong
:116). Hàm thuần: không gửi gói, không ghi nhật ký. Không bao giờ gửi lại thao tác cũ.

`before` là giá trị đọc từ `before_state`: tách theo `;`, khóa là phần trước dấu `=` đầu tiên của mỗi mảnh. Thiếu khóa
cần dùng, giá trị không phải số, hoặc loại không có trong bảng thì `indeterminate`. "Không rõ" trong bảng là
`indeterminate`. Số món tính theo tổng `GCount` của túi, không tính đồ đang mặc.

| Loại (`operation`) | Server cho biết gì khi vào lại | Gửi lặp có hại không | `confirmed` | `rejected` | Không rõ |
|---|---|---|---|---|---|
| `b1.move` | Map, tọa độ. Đường đi bị bỏ lúc thoát (`KTLogic.cs:880`) | Không | | Luôn luôn (hết hiệu lực cùng phiên) | Chưa có map |
| `b1.move.portal`, `movement.travel` | Map đặt trước khi gửi 123 (`ClientManager.cs:2067-2068, 2100`) | Không; Xa Phu có giá thì mất tiền | Map bằng `destination` / `to-map` | Map khác đích và `price` là 0 (cổng: luôn miễn phí) | Xa Phu có `price` khác 0 và map khác đích |
| `b1.combat.cast`, `b1.recover.sit` | Không báo đòn cũ | Không mất tài sản | | Luôn luôn (hết hiệu lực cùng phiên) | |
| `b1.revive.town` | Máu | Không | Máu > 0 | Máu = 0, bộ não hồi sinh lại | |
| `*.npc-open`, `*.shop-open`, `*.shop-select`, `main.quest.open`, `main.quest.offer`, `main.quest.turnin`, `army.talk`, `army.accept`, `pirate.talk`, `pirate.accept`, `xoyo.talk`, `xoyo.enter`, `xoyo.map` | Hội thoại đóng cùng phiên; Nghĩa Quân, Hải Tặc đọc lại danh sách nhiệm vụ; Tiêu Dao Cốc: vào lại là đã ở ngoài, số lượt ở trí nhớ | Không | | Luôn luôn | |
| `b1.loot.take`, `loot.gather` | Túi | Không | Số món tăng so với `item-count-before` / `have` | Số món không tăng | |
| `b4.food.use`, `b1.potion.use` | Túi (`KT_TCPHandler_NPCAndItem.cs:619-752`) | Mất thêm một món | Dòng túi `db` còn `count-before - 1` (hết dòng khi `count-before` là 1) | Dòng `db` còn đúng `count-before` | Khác |
| `main.quest.use-item`, `economy.drink`, `economy.open` | Túi | Mất thêm một món | Số món bằng `before-count - 1` | Bằng `before-count` | Khác |
| `economy.buy` | Túi và bạc (`ShopManager.cs:506, 541`) | Mất tiền | Số món tăng đúng `quantity` và ví `money-type` giảm đúng `cost` | Cả hai không đổi | Chỉ một bên đổi, hoặc thiếu `money-type` |
| `economy.sell` | Túi và bạc (`KT_TCPHandler_Shop.cs:394, 399`) | Server từ chối vì `db` không còn | Hết dòng `db` và ví `money-type` không dưới `before-balance + gain` | Còn dòng `db` | Hết dòng `db` mà tiền chưa đủ, hoặc thiếu khóa |
| `economy.equip`, `economy.unequip` | Túi | Không | Dòng `db` ở đúng chỗ muốn (mặc ở `slot` / nằm trong túi) | Dòng `db` còn, ở chỗ khác | Hết dòng `db` |
| `economy.enhance` | Cấp cường hóa, túi, bạc (`ItemEnhance.cs:491, 519, 531, 548`) | Mất đá và tiền | `Forge_level` của `db` lớn hơn `forge` | `forge` không đổi và: còn đủ mọi `stone-dbs`, ví đúng `before-balance` (server chưa làm); hoặc hết mọi `stone-dbs`, ví giảm (server làm rồi, thất bại) | Khác, hoặc thiếu khóa |
| `economy.compose` (KiemTheMobile#380) | Túi, bạc (`ItemEnhance.cs:719, 730, 754, 770`): trừ tiền, xóa đá, rồi tạo viên mới | Mất đá và tiền | Hết mọi `stone-dbs` và ví giảm so với `before-balance` | Còn đủ mọi `stone-dbs` và ví đúng `before-balance` | Khác, hoặc thiếu khóa |
| `economy.exchange` | Bạc, uy danh (`FirmTaskManager.cs:576-589`) | Đổi thêm một lượt | Bạc thường tăng ít nhất `amount` so với `before-silver` | Bạc thường chưa tăng đủ, bạc khóa và uy danh không giảm | Khác, hoặc thiếu khóa |
| `economy.craft` | Túi (`ItemCraftingManager.cs:234, 247, 306`): nguyên liệu mất ngay, đồ tạo sau | Mất nguyên liệu | Số món `item` lớn hơn `have` | Số món không đổi và mọi `materials` còn đúng số trước khi chế | Nguyên liệu đã mất mà chưa có đồ, hoặc thiếu khóa |
| `main.quest.accept` | Danh sách nhiệm vụ đang làm và đã xong | Server từ chối nhận hai lần | `task` đang làm hoặc đã xong | Không có | |
| `main.quest.complete`, `main.quest.answer` | Như trên (`MainTaskManager.cs:659`) | Server từ chối trả hai lần | Hết nhiệm vụ `db` và `task` đã xong | Còn nhiệm vụ `db` đang làm | Hết `db` mà `task` chưa có trong danh sách đã xong |
| `army.turnin`, `army.cancel`, `pirate.turnin`, `pirate.cancel` | Danh sách nhiệm vụ đang làm; server không báo nhiệm vụ ngày đã xong | Server từ chối vì nhiệm vụ không còn | `task` không còn đang làm | `task` còn đang làm | `task` là 0 |
| `build.join_faction` | Phái | Server từ chối vào hai lần | Phái bằng `faction` | Phái = 0 | Phái khác |
| `build.potential`, `build.skills` | Builder hỏi lại điểm còn trước mỗi lần cộng | Server chỉ cho cộng số điểm còn | | Luôn luôn | |
| `gift.claim` (KiemTheMobile#386) | Hỏi lại trang quà trong phiên | Server nhớ mốc đã nhận và từ chối | | Luôn luôn | |
| `mail.claim` (KiemTheMobile#454) | Hỏi lại hộp thư trong phiên | Server nhớ thư đã nhận và từ chối | | Luôn luôn | |
| `mount.toggle` | Đang cưỡi hay không (thẻ 54), mốc 15 giây về 0 | Không mất tài sản | | Luôn luôn (hết hiệu lực cùng phiên) | |
| `b6.party`, `b6.clan` | Tổ đội, gia tộc hỏi lại trong phiên | Không | | Luôn luôn | |

Khóa `before_state` phải ghi thêm để kết luận được (`src/gameplay/economy/AGENTS.md`): `economy.buy` thêm `money-type`;
`economy.sell` thêm `money-type`, `gain`; `economy.enhance` thêm `before-balance`, `stone-dbs`; `economy.craft` thêm
`materials`. Ý định ghi trước bản này thiếu khóa thì giữ nguyên và cần người vận hành gỡ.

Tiêu chí xong: `tests/judge_criteria_test.cpp` (`module_gameplay_judge_criteria`), chạy ở mọi lần build.
