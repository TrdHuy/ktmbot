# Module `src/gameplay/loot`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Nhặt đồ rơi của mình quanh bot khi an toàn, đối chiếu túi sau khi nhặt. Hái điểm thu thập trên map cho nhiệm vụ thu thập (Gatherer, mục "Hái vật").

## Contract cung cấp

`make_looter(ports)` trả `Looter`; `make_gatherer(ports)` trả `Gatherer` (contract hái vật).

Config hành vi (contract `config/README.md`): Looter override `set_behavior_config` và đọc khóa ở mỗi quyết định từ
bản mới nhất, không chép ra biến có giá trị mặc định. Khóa (kiểu, khoảng, giá trị ở `config/behavior.schema.json` và
`config/behavior.default.json`): `loot` (tắt thì không bắt đầu lần nhặt mới, việc dở vẫn làm xong), `loot_radius`,
`loot_gap_ms`, `loot_max_requests`, `loot_reply_ms`, `decision_ms`. Chưa nhận config thì `tick` trả `failed` với lý do
rõ; không có giá trị dự phòng.
Không có `Ports::data` thì Looter nghỉ. Cài đặt `looter.cpp`: danh mục nhặt dựng dần từ các gói rơi của mình mà `GameData::item()` biết (trang bị khi genre 1–4, số chồng `stack`), nạp mọi `items()` vào danh mục vật phẩm của core để core giữ gói rơi. Túi đầy thì không nhặt: server đòi `IsHaveSpace(1)` kể cả khi chỉ cộng dồn (`GoodsPackManager.ProcessGetThing`).

## Nhặt đồ theo dữ liệu server (contract B4)

`Ports` thêm `data` (mặc định nullptr để brain hiện tại vẫn build). Bỏ khóa `ground-loot`: nhặt mọi vật phẩm rơi
của mình có `GameData::item()` (không còn ràng buộc map và mã vật phẩm duyệt tay); túi đầy thì chỉ nhặt món cộng
dồn được vào chồng chưa đầy (`ItemDef::stack`). Giới hạn nhặt là khóa config hành vi ở trên (`loot_gap_ms` có
`minimum` 500 trong schema vì `LastPickUpDropItemTicks`).
Hết hạn chờ mà chưa đủ biên nhận (KiemTheMobile#283): đóng để bộ não đối chiếu theo túi, không dừng bot
(`main-loot=TIMEOUT`). Món còn nằm đó thì nhặt lại đúng một lần, lại hết hạn thì bỏ qua (KiemTheMobile#483). Biên nhận mâu thuẫn trước hạn vẫn dừng.
Tiêu chí xong: test cài đặt nhặt món không có trong luật cũ khi có `data`; `grep -rn "ground-loot" src/gameplay/loot` rỗng.

Một gói rơi có thể chứa nhiều cái (thẻ 9 của gói 147, vd. 50 Đồng Tiền Cổ). Nhặt cả gói; server lấp đầy chồng cũ rồi mới thêm chồng mới, nên một lần nhặt có thể có
vài biên nhận 131 và 130, đủ số trong gói mới xong. Mỗi nhịp quyết định lấy hết hàng đợi gói rơi của core, vì trùm rơi hàng chục món của cả đội cùng lúc.

`Looter::dropped(item)` (KiemTheMobile#331): đếm món rơi có chủ là bot, theo mã của từng món rơi, kể cả khi tắt `loot` hay túi đầy. Farm dùng để biết đã đủ
bình trong ngày.

## Nhặt theo chỉ định (contract KiemTheMobile#466)

Đã cài đặt trong `looter.cpp`. Dùng trong trận, khi bộ não không tự cho Looter lượt. `ours` liệt kê món đang nằm đất mà server cho mình nhặt ngay: chủ là mình, hoặc thẻ đội của gói 147 trùng mã đội mình đang ở
(`GoodsPackManager.CanOpenGoodsPack`). Không ở đội nào thì chỉ món của mình. `take` đi tới và nhặt đúng món đó, theo `loot_gap_ms`, `loot_reply_ms` như mọi lần nhặt; không tự chọn món khác. `stop_take`
bỏ đường đang đi, lần nhặt đã gửi vẫn đóng ý định như thường. Nhặt ngoài trận không đổi: vẫn chỉ đồ của mình.

`take` theo danh sách của lần gọi `ours` gần nhất. Không theo khóa `loot`: người gọi tự xét.

Test (`tests/looter_test.cpp`): món của đồng đội có trong `ours`, món của đội khác thì không; `take` món thứ hai thì không đụng món thứ nhất; `stop_take` giữa đường thì không gửi gói nhặt.

## Hái vật (contract hái vật)

Nhiệm vụ thu thập (TaskType 7) cần hái điểm thu thập đặt sẵn trên map, ví dụ chính tuyến 199 "Địa Căn Thảo 2/2" (5
Địa Căn Thảo, vật phẩm 2504, ở 8 điểm Code 1552 trên map 55). `make_gatherer(ports)` trả `Gatherer` (`ports.hpp`), dùng
`Ports::mover` và `Ports::data`. Gatherer không phải Looter: không theo khóa `loot`, không tự chạy trong bộ não; quest
giao việc và tick nó như Hunter. Mọi điểm, vị trí, thời gian thu thập và mọc lại tra `GameData::grow_points(code)` lúc
chạy; không có danh sách điểm hay vật phẩm viết tay.

Config hành vi: `gather_reach`, `gather_fail_limit`, `decision_ms`, `reply_ms` (schema, mục "Hái vật" của
`config/README.md`). Chưa nhận config thì `tick` trả `failed`.

`gather(goal)`:

- false, lý do ở `status().reason`: không có `data`; `code`, `item` hoặc `count` không dương; đang làm mục tiêu khác
  chưa xong (gọi `stop()` trước); `grow_points(code)` không có điểm nào ở `goal.map` (khi `map > 0`) hoặc ở map đã nạp
  nào (khi `map <= 0`).
- Cùng `map`, `code`, `item`, `count` với mục tiêu đang làm: true, làm tiếp, không đặt lại đếm.
- `count_in_bag(item)`: tổng thẻ 9 của các dòng túi (`goods.storage.rows(0)`) có mã (thẻ 2) bằng `item`, như
  `ItemManager.GetItemCountInBag` mà server dùng để tính tiến độ (`ProcessTask.cs:875`).

Mỗi nhịp `tick`, như client tự làm nhiệm vụ thu thập (`AutoQuest_CollectGrowPoint.cs:28-60`, `GScene_Actions.cs:28-148`):

1. Không có mục tiêu: `idle`. `count_in_bag(item) >= count`: `done`, không gửi gì, bỏ mục tiêu.
2. Role chết (thẻ 16 <= 0): `idle`, sống sót lo.
3. Túi không nhận thêm `item`: không còn ô trống (số dòng túi bằng thẻ 25) và không có dòng `item` nào dưới
   `ItemDef::stack`. Server vẫn chạy thanh thu thập nhưng `Player.AddItemLua` không thêm được
   (`GrowPoint_Default.lua:82`), nên không bấm: `idle`, lý do "túi đầy, không nhận thêm vật phẩm <item>".
4. Bot ở map khác map được phép: `Mover::go` tới chỗ đặt trong config gần nhất (theo `grow_points`) của map đó;
   `map <= 0` thì thử các map theo thứ tự `grow_points`. Mover từ chối hết: `idle` với lý do của Mover.
5. Trên map: điểm thấy được là các GrowPoint server đã gửi (50039, `population.plants` cả `pending` lẫn `live`) có
   ResID (thẻ 2) bằng `code`, chưa bị xóa (50040). Chọn điểm gần role nhất (client sắp theo khoảng cách,
   `AutoQuest_CollectGrowPoint.cs:39-46`); điểm vừa hỏng ở lần bấm ngay trước chỉ chọn lại khi không thấy điểm nào
   khác.
   - Xa hơn `gather_reach` (vị trí role thẻ 13, 14): đi bằng Mover như client (`GScene_Actions.cs:129-146`): đích là
     điểm trên đoạn role → điểm thu thập, cách điểm `gather_reach`; ô đó không đi được thì đích là chính điểm thu
     thập; vẫn không đi được thì bỏ điểm đó ở vòng này. Không bao giờ bấm khi xa hơn `gather_reach`.
   - Không thấy điểm nào: đi lần lượt tới các chỗ đặt trong config của map (gần role nhất trước), tới nơi chờ
     `decision_ms` để server gửi các điểm quanh đó. Ghé hết mà không thấy: chờ `respawn_ms` lớn nhất trong các chỗ của
     map (điểm vừa bị hái mọc lại sau chừng đó, `KTGrowPointManager_Logic.cs:21-58`) rồi bắt đầu vòng mới. Mọi chỗ của
     map có `respawn_ms == -100` (hái xong không mọc lại) mà vẫn không thấy: `failed`, lý do "điểm thu thập <code> ở map
     <map> đã hết, không mọc lại".
6. Trong `gather_reach` và cách lần bấm trước ít nhất `decision_ms`: bấm (mục dưới).

Một lần bấm:

- Trước khi gửi: `io.start` với `capability_id` `"loot.gather"`, `has_side_effect` true, hạn
  `now + collect_ms + 2 * reply_ms`. Trạng thái trước ghi `point`, `code`, `item`, số món trong túi, vị trí role và điểm.
- Gửi 50041 với thân là ID điểm (thẻ 1) dạng số thập phân, như client (`KT_TCPHandler_NPCAndItem.cs:153-164`; ktmcore
  `PlayAction::collect`). Từ lúc gửi tới khi đóng ý định, Gatherer không gửi gói nào khác và không gọi Mover (đi hay
  đánh đều làm server hủy thanh thu thập: `KTPlayerStoryBoardEx_API.cs:187`, `KTSkillManager.cs:706`);
  `status().busy` là true.
- Đóng `confirmed` (`Evidence::server`, `server_observed`, `postcondition_verified`): đã nhận 50042 Type 1 (bắt đầu) rồi
  Type 2 (dừng), và trong `reply_ms` sau Type 2 số món `item` trong túi (server báo) lớn hơn lúc bấm. Receipt bắt đầu
  bằng `server gather` và ghi điểm, mã, vật phẩm, số món trước và sau. Đếm hỏng liên tiếp về 0.
- Đóng `rejected` (`server_observed`, `postcondition_verified`: túi không đổi):
  - nhận Type 2 mà sau `reply_ms` túi không tăng (bị ngắt: bị đánh khi `interrupt_on_damage`, bị khống chế;
    `KPlayer_Events.cs:533-541, 1187-1190`; hoặc điểm đã bị hái trước khi xong, `KTGrowPointManager_Logic.cs:146-150`);
  - quá `reply_ms` sau khi gửi mà chưa nhận Type 1 (server không chạy thanh: điểm không còn, đã bị hái, đang bị khống
    chế, `KTGrowPointManager_Logic.cs:67-95`).
  Mỗi lần `rejected` tăng đếm hỏng liên tiếp; đạt `gather_fail_limit` thì `failed`, lý do "hái hỏng <n> lần liên tiếp:
  <lý do lần cuối>".
- Đã nhận Type 1 mà quá hạn chưa có Type 2 (mất gói, KiemTheMobile#283): túi đã tăng thì `confirmed`; không tăng thì `rejected`, tính vào
  `gather_fail_limit` như trên. Bấm lại thì server chạy thanh mới từ đầu.
- `interrupted` (mất kết nối, mất lease): ý định đang chờ đóng `indeterminate` qua `finish`; phiên sau tính lại từ túi
  server báo, không gửi lại gói cũ.
- `stop()`: bỏ mục tiêu, không bấm lần mới; lần bấm đang chờ vẫn đóng như trên rồi trả `idle`.

Log: `gather-step=QUEUED point=<id> code=<code>`, `gather-step=CONFIRMED item=<item> count=<n>/<count>`,
`gather-step=REJECTED reason=<...>`, `gather=BLOCKED reason=<...>`, `gather=FAIL reason=<...>`.

Tiêu chí xong: `tests/gather_criteria_test.cpp` (CTest `module_gameplay_loot_gather`): Mover giả, GameData giả có điểm như map 55, World của core nhận
50039/50040/50042 và túi. Các ca: từ chối khi không có điểm; đi tới đúng đích cách điểm `gather_reach`; bấm gửi đúng
một 50041 "ID" khi trong tầm; không gửi gì khi đang chờ; Type 1, Type 2 và túi tăng thì `confirmed`, đủ số thì `done`;
Type 2 không tăng túi thì `rejected` và bấm lại; hỏng `gather_fail_limit` lần thì `failed`; không thấy điểm thì đi tới
chỗ trong config rồi chờ mọc lại; túi đầy thì không bấm; `behavior_hardcode` PASS cho `src/gameplay/loot`.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`,
`libs/gametypes/src/contract/behavior_config.hpp`. Test dựng `BehaviorConfig` bằng `tests/behavior_fixture.hpp`
(đọc schema và mặc định của repo qua interface contract, không phụ thuộc phần cài đặt của `libs/gametypes`).

## Code chuyển về đây

- src/gameplay/loot/*
- src/worker/loot_session.hpp
- src/gameplay/economy/observed.hpp (trước ở `inventory/`; phần đọc túi dùng chung đưa vào thư viện nếu cần)

## Build và test riêng

- Target `ktmbot_gameplay_loot` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_loot` chạy test trong `tests/` của module (gồm `module_gameplay_loot_impl` thử factory với cổng giả).
- `module_gameplay_loot_gather`: tiêu chí xong của contract hái vật.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
