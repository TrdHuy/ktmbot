# Module `src/gameplay/activities`

Trạng thái: đã chuyển

## Làm gì

Danh sách hoạt động game, điều kiện tham gia từ config server, và luật chọn hoạt động theo thứ tự ưu tiên của người vận hành. Các hoạt động ngoài chính tuyến là module con sau này.

## Contract cung cấp

`choose_activity(...)` thuần, không gửi gói. Cài đặt ở `choose_activity.cpp` (target `ktmbot_gameplay_activities`); worker và test gameplay link target này.

`contract/mi_jing.hpp`: hoạt động Bí Cảnh, xem mục cùng tên.

`contract/emperor_tomb.hpp`: hoạt động Tần Lăng, xem mục cùng tên.

`contract/family_fuben.hpp`: hoạt động Vượt ải gia tộc, xem mục cùng tên.

`contract/military_camp.hpp`: hoạt động Quân doanh, xem mục cùng tên.

`contract/guild_war.hpp`: hoạt động Tranh đoạt lãnh thổ, xem mục cùng tên.

`contract/dojo.hpp`: chuỗi người mới Thiên Võ Đường, xem mục cùng tên.

`contract/train.hpp`: hoạt động farm quái, xem mục dưới. Đã cài đặt ở `train.cpp`; bộ não chỉ chọn khi `contracts::fallback_activity.implemented` đúng.

`contract/gifts.hpp`: người nhận quà hằng ngày, xem mục cùng tên. Đã cài đặt ở `gifts.cpp`.
`contract/mail.hpp`: phần nhận thư của người nhận quà, xem mục "Nhận thư có quà".

## Farm quái (contract KiemTheMobile#331)

Hết hoạt động khác thì bot đi farm (id `train`). Khi nào chọn, khi nào nhường đã chốt ở `src/gameplay/AGENTS.md`, mục "Chỗ dành cho hoạt động
train". Mục này chốt cách farm.

### Bot làm gì

1. **Ngày chưa đủ bình**: farm bãi mà bot hạ được cả Tinh Anh lẫn Thủ Lĩnh trong `hunt_max_kill_ms` (2 phút). Nhiều bãi như vậy thì lấy cấp quái
   cho bình nhiều điểm nhất, rồi tới nhiều kinh nghiệm nhất.
2. **Đã đủ bình, hoặc không bãi nào vừa sức**: đánh quái thường ở cấp quái cho nhiều kinh nghiệm mỗi giờ nhất.
3. Trước khi ra bãi, và mỗi lần đổi bãi, gọi `Crafter::spare_work`: uống bình, chế sẵn, luyện nghề. Xong mới đi.

`choose_spot` tính từ sức đánh đo được và config server. Không có danh sách bãi viết tay.

Vì sao phải hạ nổi cả Thủ Lĩnh: hai con ra ở cùng một bãi, và con trước chưa chết thì con sau không ra. Bỏ lại một con quá sức là bãi đó hết bình,
vì server không tự xóa nó.

### Chọn lại bãi khi nào

- Vừa đủ hoặc vừa hết "đủ bình"; lên cấp; `Hunter::power_mark` đổi. Riêng `usual_rate` nhích lên xuống thì không đổi bãi.
- Có Tinh Anh, Thủ Lĩnh quá sức đứng trong bãi (`HuntTally::held`): ghi vào `held`, đi bãi khác. Quên khi `power_mark` đổi.
- Đã hạ `kLeaderAfter` con thường mà không con Tinh Anh, Thủ Lĩnh nào ra: ghi vào `avoid` một giờ. Server đánh số bãi trùng nhau giữa các map (325
  trong 942 mã), nên con đó có thể đã ra ở map khác.
- Có người chơi khác đang đánh trong bãi (`others`): lúc mới tới thì đi bãi khác, `avoid` 10 phút. Đang farm mà có người tới sau thì ở lại.
- Bãi có một phần nằm trong tầm đuổi (`seek_range`) của quái không thường theo config (hải tặc, boss): để sau cùng, chỉ chọn khi không còn bãi nào khác
  (KiemTheMobile#421). Hải tặc vẫn tới bãi thì Hunter thôi mục tiêu, `avoid` một giờ như bãi không tới được.
- Mover không tới được: `avoid` một giờ.
- Chết `weak_deaths` lần trong `weak_deaths_window_ms`: chỉ chọn quái cấp thấp hơn (`max_monster`), tới khi `power_mark` đổi.
- Không còn bãi nào: `ready` sai trong 10 phút, bot về thành đứng như luật cũ.
- Đang đứng trong phụ bản, hay ở map không có cổng và NPC nào đưa ra (chiến trường, đấu trường): `ready` sai, nhưng không tính là hết bãi;
  server đưa ra rồi thì xét lại ngay.

### Không giành bãi

Mỗi bot bắt đầu ở bãi thứ `role chia dư số bãi`, và tránh bãi đang có người. Không cần các bot nói chuyện với nhau, và bot cũng tránh người chơi
thật. Hai bot tới cùng lúc thì bot có mã nhân vật lớn hơn đi.

### Đủ bình trong ngày

- Server tính trần cho người hạ quái (đòn cuối), ngay lúc bình rơi, kể cả không nhặt, và **không báo gì** khi hết trần.
- Bot tự đếm: `Looter::dropped` của mọi món trong `GameData::energy_drop().tiers`, cộng bằng `count_bottles`. Đủ `daily_limit` là đủ bình.
- Sang ngày theo giờ máy chủ, lấy từ gói nhịp tim (`SCClientHeart::Ticks`). Chưa có gói đó thì chưa sang ngày.
- Bot khởi động lại thì đếm lại từ 0. Hậu quả: có thể farm Tinh Anh thêm mà không có bình, tới khi hết ngày. Không mất gì khác.
- Server chưa có `EliteEnergyDrop.xml` thì coi như luôn đủ bình.
- Bình rơi là đồ khóa của người hạ, 15 giây đầu người khác không nhặt được. Looter nhặt như đồ rơi khác, theo khóa `loot`.

### Lửa trại: việc sau

Tinh Anh, Thủ Lĩnh chết để lại đống củi. Bấm 10 giây thì thành lửa cháy 300 giây, mỗi 5 giây cho 2.500 kinh nghiệm: khoảng 150.000 mỗi lửa, gấp
khoảng 16 tới 20 lần đánh quái cấp 55 trong cùng thời gian (`MonsterDeadHelper.cs:367-470, 685-692`). Chưa đưa vào vì:

- Server chỉ cho kinh nghiệm khi người đốt **đang ở trong đội** (một mình một đội cũng được), nên phải thêm lập đội, rời đội.
- Đống củi không phải điểm thu thập có vật phẩm, `Gatherer` hiện không bấm được.
- Lửa cháy thì trong 600 quanh đó không ra Tinh Anh, Thủ Lĩnh. Bình mỗi giờ giảm gần một nửa, nên phải chọn lúc đốt.

### Số liệu tính thử (27/12/2026)

Chỉ để đối chiếu, bot tính lại lúc chạy. **Đo** từ log 8 bot cấp 55 (26/12 18:55 tới 27/12 12:21): tốc độ hạ 107 tới 478 máu mỗi giây.
**Chưa bot nào từng đánh Tinh Anh**, nên các cột dưới là **ước** từ máu trong config chia tốc độ đo được, đứng một mình một bãi, 4 giây giữa hai con.

| Cấp quái | Máu thường | Tinh Anh (x40) | Thủ Lĩnh (x70) | Sức cần để hạ Tinh Anh / Thủ Lĩnh trong 2 phút | Bình cho |
|---|---|---|---|---|---|
| 5 | 134 | 5.360 | 9.380 | 45 / 78 | 10 điểm |
| 15 | 615 | 24.600 | 43.050 | 205 / 359 | 10 điểm |
| 25 | 1.675 | 67.000 | 117.250 | 558 / 977 | 10 điểm |
| 35 | 2.990 | 119.600 | 209.300 | 997 / 1.744 | 50 điểm |
| 45 | 4.210 | 168.400 | 294.700 | 1.403 / 2.456 | 50 điểm |
| 55 | 5.770 | 230.800 | 403.900 | 1.923 / 3.366 | 100 điểm |

Với mốc 2 phút, bot mạnh nhất (478) chỉ farm được quái cấp 5 và 15; bot 335 trở xuống chỉ cấp 5. **Từ cấp 25 trở lên chưa bot nào hạ nổi.**

| Bot | Bãi được chọn | Quái thường/giờ | Cặp Tinh Anh + Thủ Lĩnh/giờ | Bình/giờ | Giờ để đủ 10 bình | Kinh nghiệm/giờ |
|---|---|---|---|---|---|---|
| 478 | cấp 15 | 681 khi không có con to | 8,5 | 1,3 | 8 | dưới 27.000 |
| 335 | cấp 5 | 818 | 12,0 | 1,8 | 6 | dưới 16.000 |
| 107 | cấp 5 | 685 | 8,6 | 1,3 | 8 | dưới 14.000 |
| 478, đã đủ bình | cấp 55, quái thường | 224 | 0 | 0 | | 90.000 |
| 335, đã đủ bình | cấp 55, quái thường | 170 | 0 | 0 | | 68.000 |

Đủ 10 bình là 100 điểm một ngày, trung bình 50 tinh lực và 50 hoạt lực.

Farm quái thường vẫn làm Tinh Anh ra sau 31 con. Ở cấp 55 bot chưa hạ nổi nên phải bỏ bãi, khoảng 8 phút một bãi. Có 98 bãi cấp 55, 8 bot bỏ hết trong
khoảng 3 giờ, vì con bị bỏ không tự mất tới khi máy chủ khởi động lại. Khi đó `choose_spot` quay lại bãi `held` và đánh quái thường né con to,
theo luật "Quái chắn đòn" của combat. Muốn hết hẳn thì server phải cho Tinh Anh tự mất sau một thời gian.

### Log và trang theo dõi

Mỗi dòng chỉ ghi khi có đổi, và `train=STATE` thêm một lần mỗi 60 giây:

- `train=SPOT map= monster= level= area= mode=elite|normal rate= reason=start|capped|new-day|power|held|no-elite|others|unreachable|deaths`
- `train=STATE map= area= normal= elite= leader= bottles= limit= exp=` với `exp` là kinh nghiệm nhận được từ dòng `SPOT`.
- `train=IDLE reason=` khi không còn bãi nào.

`status().reason`: "Farm Tinh Anh ở <map> (quái cấp 15), bình hôm nay 3/10", hoặc "Farm quái cấp 55 lấy kinh nghiệm, hôm nay đã đủ bình". Đang có con
quái bị để lại thì thêm vế "chờ đủ sức đánh ..." như luật cũ. Trang theo dõi: `scripts/dashboard/README.md`, mục "Farm và luyện nghề".

### Tiêu chí xong

`tests/train_criteria_test.cpp` (CTest `module_gameplay_train_criteria`), đã bỏ cờ, chạy ở mọi lần build. Trong đó: `kill_exp`,
`bottle_points`, `choose_spot`, `count_bottles` với số liệu thật ở bảng trên. PR cài đặt viết thêm, với Hunter, Looter, Mover, Crafter giả
(`tests/train_test.cpp`, `combat/tests/area_test.cpp`, `gameplay/tests/too_strong_test.cpp`):

- `spare_work` có việc thì chưa ra bãi; `set_active(false)` thì đánh nốt con đang đánh rồi `busy` sai.
- Từng lý do đổi bãi ở trên; đủ bình thì chuyển sang quái thường, sang ngày thì quay lại.
- Hunter: `HuntGoal::area` giữ bot trong bãi; `elite` đánh Tinh Anh, Thủ Lĩnh trước; không có `elite` thì như cũ; `tally` chỉ đếm con bot hạ.
- Bộ não: `train` chỉ chạy khi không hoạt động nào khác sẵn sàng; tắt `activity_train` thì như hôm nay.

Kiểm trên server: một bot cấp 55 farm tới khi nhận ít nhất một bình và uống được.

## Nhận quà hằng ngày (contract KiemTheMobile#386)

Contract: `contract/gifts.hpp`. Bật bằng khóa `gift_claim`. Mã server: GameServer `e485e992`, cây `GameServer/KiemThe` (bản Linux chỉ biên dịch cây này, không
biên dịch `GameServer/VLTK`).

### Nhận gì

| Trang | Hỏi / nhận | Quà | Trả lời gói nhận |
|---|---|---|---|
| `online` | 541 / 542 | Mốc số giây online trong ngày | `role:1:mốc:giây:món,số`; từ chối là `role:-1:...` |
| `login` | 543 / 544 | Mốc số ngày đăng nhập liền nhau, mỗi mốc một lần trong đời | Như trên, nhưng `-1` luôn là túi thiếu ô; từ chối khác thì **im lặng** |
| `total` | 553 / 554 | Mốc tổng số ngày đăng nhập, mỗi mốc một lần | `role:mốc:mã`: 1 được, -3 túi thiếu ô, còn lại từ chối |
| `level` | 634 / 635 | Mốc cấp, mỗi mốc một lần | `mã:mốc`: 1 được, 5 túi thiếu ô, còn lại từ chối |

- Mốc, món và mốc nào đã nhận đều lấy từ gói server trả khi hỏi trang. Không đọc file, không có danh sách trong code.
- Không bao giờ gửi: 637, 638 (quà nạp), 850, 851 (thẻ tháng), vòng quay, Bách Bảo Rương, 50071 (quà tải game: server giấu nút với người chơi).
- Trang có trường mở là `false` thì không nhận, kể cả `total`: server không tự kiểm và ktmcore không lọc trang này.

### Khi nào

- Chỉ lúc bộ não rảnh tay (`src/gameplay/AGENTS.md`, mục cùng tên). Không đi đâu, không bỏ việc đang làm, không cần ở thành.
- Hỏi bốn trang, mỗi lúc một trang, theo thứ tự của `GiftPage`: sau khi vào game và mỗi khi server báo đã sang ngày (gói 833). **Không** dựa vào giờ: trước gói 833
  server còn từ chối quà của ngày mới.
- Hỏi lại `online` khi tới mốc kế (`next_online_ms`); hỏi lại `level` khi lên cấp; hỏi lại đúng trang đó sau mỗi lần nhận được.
- Luôn hỏi trang trước khi nhận, kể cả sau khi vào lại: chưa ai mở trang `total` lần nào thì server trả nhầm là đã nhận.
- Mỗi lúc một gói nhận. Nhận được quà `online`, `login` thì chờ `kGiftDeliveryMs` rồi mới nhận tiếp, vì món vào túi trễ. Trong lúc chờ bot vẫn làm việc khác.

### Túi, từ chối, im lặng

- Túi còn dưới `kGiftFreeSlots` ô: chưa gửi, chờ. Có đủ ô thì nhận ngay. Không bán hay vứt đồ để lấy chỗ; việc dọn túi theo `sell_free_slots` như cũ.
- Server nói túi thiếu ô dù bot đếm đủ: chờ tới khi số ô trống **tăng** so với lúc đó.
- Bị từ chối, hoặc quá `reply_ms` không có trả lời: thôi trang đó tới gói 833 kế tiếp hoặc lần vào game sau. Các trang khác vẫn nhận. Hỏi trang mà không có trả lời thì
  cũng vậy.
- Đang chờ trả lời một gói nhận mà bot chết, bị đánh (máu tụt) hoặc đổi map: bỏ chờ ngay trong nhịp đó, đóng ý định `rejected`, để bot kịp hồi sinh, uống bình. Chờ
  `reply_ms`, hỏi lại trang đó, rồi mới nhận: server đã trao thì trang ghi đã nhận, nên không nhận trùng. Bỏ chờ kiểu này không tính là bị từ chối hay im lặng. Đang chết
  thì không gửi gì.
- Không quà nào làm bot đăng xuất, vào lại, hay `failed`.

### Nhớ qua lần khởi động lại

Server nhớ mốc đã nhận, nên bot không lưu gì (`memory()` trống) và hỏi lại trang khi vào game. Ý định `gift.claim`, `before_state` là `page=;id=`; hỏi trang là chỉ đọc nên không
ghi ý định. Đứt giữa chừng thì phiên sau đóng `rejected` rồi hỏi lại trang: server đã trao thì trang ghi đã nhận, chưa trao thì nhận lại.

### Log và dashboard

- `gift=GOT page= id= item= count=` mỗi lần nhận được.
- `gift=STATE page= claimed= total= wait=time|bag|refused|silent|closed|none next_ms=` mỗi trang một dòng, chỉ khi có đổi.
- Chỉ khi `wait=bag`, cuối dòng có thêm `free= need=`: số ô trống bot đếm, và số ô phải có thì mới gửi. `need` là `kGiftFreeSlots`; server nói thiếu ô dù bot đếm đủ thì
  là số ô lúc đó cộng 1.
- Vẫn `wait=bag` mà chỉ `free`, `need` đổi: ghi lại khi dòng trước của trang đó đã cách ít nhất `kGiftBagLogMs`. `wait` đổi thì ghi ngay.
- Dashboard dựng từ đây câu cho người đọc, ví dụ "Quà online 2/4, chờ thêm 9 phút" hoặc "Quà đăng nhập 1/7: chờ túi có đủ ô trống (còn 6 ô, cần 10)".

### Tiêu chí xong

`tests/gifts_criteria_test.cpp` (CTest `module_gameplay_gifts_criteria`) và ca `gift.claim` của `judge_criteria_test.cpp` ở `src/gameplay`: chạy ở mọi lần build
(PR cài đặt đã bỏ cờ `KTMBOT_GIFT_CRITERIA`). PR cài đặt viết thêm `tests/gifts_test.cpp` và `gameplay/tests/gifts_brain_test.cpp`. Kiểm trên server: một bot nhận đủ bốn quà online và quà đăng nhập trong ngày, túi đầy thì chờ rồi vẫn nhận được, khởi động lại không gửi lại mốc đã nhận.

## Nhận thư có quà (contract KiemTheMobile#454)

Contract: `contract/mail.hpp`. Bật bằng khóa `mail_claim`, độc lập với `gift_claim`. Người làm là `make_gifts(data)`, có `data` thì mới nhận thư: cùng lúc rảnh tay, cùng cách nhường. Mã server: GameServer
`cd6cf15`, `KiemThe/Network/KT_TCPHandler_Mail.cs`.

| Gói | Gửi | Trả lời |
|---|---|---|
| 365 | `role` | Danh sách thư, mới nhất trước, nhiều nhất 100. Có cờ còn quà hay không, không có danh sách món |
| 366 | `role:thư` | Nội dung một thư, có danh sách món |
| 367 | `role:thư` | `mã:role:thư`: 1 được, -125 túi thiếu ô, mã âm khác là từ chối |

### Khi nào

- Hỏi 365 sau khi vào game, khi server báo sang ngày (gói 833), và cách lần trước `kMailRecheckMs`. Làm sau các trang quà.
- Mỗi lúc một gói, hai gói cách nhau ít nhất `kMailGapMs`.
- Chỉ mở thư còn quà, từ thư cũ nhất. Mở (366) để biết món, đủ ô thì nhận (367).

### Túi, từ chối, im lặng

- Cần `mail_slots` ô trống. Thiếu thì để thư đó lại, xét thư kế; khi số ô trống tăng tới mức cần thì nhận. Server chỉ so số dòng món với số ô, và xóa món khỏi thư trước khi
  tạo món vào túi, nên bot phải tự đếm đủ, không dựa vào mã -125.
- Bị từ chối hoặc quá `reply_ms` không có trả lời: thôi thư đó tới lần vào game sau. Các thư khác vẫn nhận.
- Chết, bị đánh hoặc đổi map khi đang chờ: bỏ chờ ngay, đóng ý định `rejected`, hỏi lại 365 rồi mới nhận tiếp.
- Không xóa thư, không gửi thư. Không việc nào ở đây làm bot đăng xuất hay `failed`.

### Nhớ qua lần khởi động lại

Không lưu gì. Ý định `mail.claim`, `before_state` là `mail=`; đóng khi đứt giữa chừng như `gift.claim`: phiên sau hỏi lại 365, thư đã nhận thì server ghi là hết quà.

### Log và dashboard

- `mail=GOT id= items=<mã>*<số>,… token= money=` mỗi thư nhận được.
- `mail=STATE left= wait=bag|refused|silent|none` khi có đổi; `wait=bag` có thêm `free= need=`.

### Tiêu chí xong

`tests/mail_criteria_test.cpp`. `tests/mail_test.cpp`, với cổng giả: tắt thì không gửi gói thư nào; thiếu ô thì chờ, có ô thì
nhận; từ chối, im lặng thì sang thư khác; đứt giữa chừng không nhận trùng; giữ `kMailGapMs`; ca `mail.claim` của `judge_criteria_test.cpp`.

## Tiêu Dao Cốc (contract KiemTheMobile#387)

Đã cài đặt: hoạt động ở `xoyo.cpp`, các hàm thuần của contract ở `xoyo_rules.cpp`. Hoạt động id `xoyo`, mặc định bật (`activity_xoyo`).

**Phạm vi:** chỉ độ dễ, 13 ải đều là giết quái. Chưa làm: độ trung bình, khó, ải cơ quan, đốt lửa trại. Không làm: ải bẫy (config không có), thưởng tháng (server đang tắt), tiệm danh vọng.

**Server làm gì** (`CopySceneEvents/XoYo/`, `KT_CopyScenes/XoYo.xml`; số ở đây chỉ để đối chiếu, bot đọc `GameData::xoyo()`): Triệu Khản (3237) ở Biện Kinh đưa tới phòng báo danh, map 341. Đội
trưởng chọn độ khó ở Triệu Khản (3238). Cần cấp 50, cả đội cùng map, còn lượt (2 lượt mỗi ngày); một người thiếu là cả đội không vào. Một lượt 5 ải, server chọn ngẫu
nhiên. Thua một ải vẫn sang ải sau. Đã vào thì không ra được tới hết lượt.

### Khi nào đi

`ready` đúng khi đủ mọi điều sau. Thiếu điều nào thì `status().reason` nói rõ điều đó để dashboard hiện.

1. Có `GameData::xoyo()`, đọc được NPC, lựa chọn và giờ mở. Đang trong giờ mở theo giờ máy chủ (gói nhịp tim). Đủ cấp. Không ở đội nào khác.
2. `xoyo_round_left` với số lượt và số ải đã qua hôm nay.
3. Đã đo sức: `Hunter::boss_rate` khác 0. Chưa có thì dùng số đã nhớ. Vẫn không có thì không đi, lý do "chưa đo được sức đánh trùm". Không bao giờ lấy số lúc train thay vào.
4. `xoyo_people` khác 0: đủ 6 người mạnh bằng mình thì qua được ít nhất `xoyo_min_pass_percent` số ải.
5. Có trận thua đã nhớ thì đội 6 người phải qua được `xoyo_may_retry`.
6. Trong giờ hẹn `xoyo_meeting`, hoặc đang ở đội do hoạt động này lập. Khi đó `meeting(io)` cũng đúng, nên đi trước `activity_order`.

### Lập đội và vào

- Dùng lại `Squad` của Hải Tặc (`social/AGENTS.md`, "Đội tự lập"), một cái riêng, `why = "xoyo"`, `need = 2`. Chỗ hẹn là NPC ghi danh ở map báo danh. Đứng ở đó rồi mới gom.
- **Chỉ đội trưởng quyết**, như đội Hải Tặc. Đội đủ (`view().complete`) thì đội trưởng tính `xoyo_pass_percent` với cấp cao nhất đội và `số người * sức của mình`, rồi xét `xoyo_may_retry`.
  Đạt thì vào. Không đạt thì `promote` cho người có role ID lớn hơn kế tiếp, hết thì về ID nhỏ nhất. Mỗi người từ chối một lần; quay lại người đã từ chối thì rời đội.
- Đội trưởng xem lại giờ mở, chờ `reply_ms` không ai rời đội rồi mới bấm. NPC trả lời câu khác thay vì đưa vào thì giải tán, bỏ giờ hẹn này. Hai lần như vậy trong ngày thì thôi tới ngày mai.
- Lượt được ghi vào trí nhớ ngay trước khi bấm, để tắt bot giữa chừng không quên. NPC từ chối thì trừ lại. Thành viên ghi khi được đưa vào ải 1.

### Trong lượt

- **Đổi map:** mọi lần server đưa đi (vào ải, sang ải, chết, ra) đều là 162 không do Mover xin. Hoạt động này trả lời 123 trong một nhịp và báo `region_entry` cho bộ não
  (`gameplay/AGENTS.md`, mục cùng tên). Cả đội vắng 10 giây là mất ải. Ải kế có thể trùng mã map: nhận ra ải mới bằng 162/123 và số ải trong gói 50061, không so mã map. Sang ải thì quên hết quái cũ.
- **Đánh:** ải nào thì lấy `XoyoStage` có cùng map; nhiều dòng cùng map thì chọn dòng có mã quái và chỗ đứng khớp với quái đang thấy. Đánh hết quái thường rồi tới trùm, bằng `HuntGoal` với
  `special = true`, `party` là số người còn sống trong map và `areas` là chỗ đứng của quái. Thành viên đánh con đội trưởng đang đánh; không thấy đội trưởng thì đánh con gần nhất.
- **Qua một ải:** trùm cuối của ải chết khi mình còn sống trong map. Đếm thêm một ải đã qua hôm nay.
- **Chết:** server cho sống lại ở khu chờ (`waiting_map`). Đứng yên chờ ải sau là bình thường: không coi là kẹt, không đi đâu, `status().reason` "chờ ở khu chờ, ải N". Chết ở ải cuối thì về phòng báo danh.
- **Đội trưởng rớt mạng:** server đưa người khác lên, đội đánh tiếp. Còn một mình vẫn đánh tới hết lượt.
- **Bot rớt mạng:** không tự đăng nhập lại. Người vận hành bật lại thì bot ở ngoài, lượt đó coi như đã dùng.
- **Tắt hoạt động giữa lượt:** chơi hết lượt rồi mới thôi, `status().busy` đúng.
- Trong lượt không hoạt động nào khác được chọn. Không đi mua đồ ở map khác.

### Hết lượt

- Rời đội, về việc cũ. Lượt sau chờ giờ hẹn khác.
- **Thua cả lượt** là mình không qua ải nào. Nhớ `XoyoTeam` lúc vào. Chỉ quên khi có một lượt qua được ít nhất một ải, hoặc một khóa `xoyo_*` đổi giá trị. Khởi động lại hay sang ngày không quên.
- Thua vài ải thì không phải thua cả lượt.
- Chết được 1 uy danh, nhưng bot không bao giờ vào chỉ để lấy số đó: ngoài các điều kiện ở "Khi nào đi" không có đường nào khác.
- **Lượt hai:** server cộng dồn số ải đã qua cả ngày mà bảng thưởng chỉ có 5 ải, nên từ ải thứ sáu không có uy danh, danh vọng. Mặc định `xoyo_second_round = rewarded`: chỉ đi lượt hai khi hôm nay
  chưa qua đủ 5 ải. Server sửa xong thì đổi khóa thành `always`.
- `memory()` giữ: ngày máy chủ, số lượt, số ải đã qua, số lần bị từ chối, sức đo gần nhất, trận thua cả lượt. Có số phiên bản ở đầu.

### Phải làm thêm trước khi chạy được

Đã đọc và chạy thử mã `668e224`:

| Chỗ | Bây giờ | Cần |
|---|---|---|
| Đường tới map 341 | Đã làm (`lua::records`). Trước đó bot **không** đọc được. Script để đích trong bảng `EnterSceneInfo = { SceneID = 341, ... }`, còn `lua_syntax.cpp` chỉ hiểu bảng dạng `[số] = {...}`. Đưa script thật vào `travel::analyze` thì ra 0 đường; thay bằng số viết thẳng thì ra đúng 341 (1869, 817) | Bộ đọc hiểu bảng `{ Trường = số }`. Có rồi thì Mover tự đi, vì 341 không phải phụ bản |
| Quái trong ải | Đã làm (`combat/AGENTS.md`, mục "Đánh trong phụ bản"). Trước đó `Hunter` chỉ lấy bãi từ `GameData::spawns`, mà `Monsters.xml` của các map ải rỗng | `HuntGoal::areas` |
| Server đưa sang map khác | Chỉ Mover (NPC, cổng) và hồi sinh về thành trả lời 162. Ngoài hai việc đó không ai trả lời, bot đứng ở map cũ | Đã làm: hoạt động này trả lời |
| Đi lại trong một map ải | Được. Chỉ đường **giữa** các map mới bỏ qua phụ bản | Không |
| Chết trong ải | Sống sót đã chờ server đưa về, không dừng bot | Không |
| Luật ải | Đã làm (`load_xoyo`, `travel::event_entry`) | `GameData::xoyo()` |

### Log

`xoyo=SEEK percent= people= rate= until=`, `xoyo=SQUAD size= leader= levels= percent=`, `xoyo=HANDOVER to=`, `xoyo=ENTER round= size=`, `xoyo=REFUSED text=`, `xoyo=STAGE n= map=`, `xoyo=PASS n= today=`,
`xoyo=DOWN n=`, `xoyo=END passed= round=`, `xoyo=LOSE size= rate= levels=`, `xoyo=SKIP reason=` (chỉ ghi khi lý do đổi).

Cài đặt ghi thêm: `xoyo=DISBAND reason= size=` (bỏ chuyến), `xoyo=MAP-REFUSED to=`, `xoyo=MAP-SILENT to=` (server không cho đổi map, không trả lời), `xoyo=RECALL` (đọc lại trí nhớ).

### Cài đặt chốt thêm

- Trả lời 162 kể cả khi nhật ký còn ý định của việc khác (đòn đánh chưa có kết quả). Lúc đó không có ý định `xoyo.map`, nhưng vẫn thôi chờ sau `reply_ms`.
- 162 tới map ải được nhận cả khi hoạt động không biết mình trong đội; 162 tới map khác chỉ được nhận khi đang trong lượt. Đi NPC, hồi sinh về thành vẫn của Mover và Sống sót.
- Người vận hành lái giữa lượt rồi trả lại: thấy mình ở map ải hoặc khu chờ thì chơi nốt, không đếm thêm lượt.
- Trùm của ải có thể chết và mất xác giữa hai nhịp, nên đếm ở mọi gói.
- Con đang đánh của đội trưởng là con nó vừa đánh trong 10 giây (gói 45014). Quá 10 giây thì đánh con gần nhất.
- NPC im lặng sau khi chọn độ khó tính như một lần từ chối.

### Tiêu chí xong

`tests/xoyo_criteria_test.cpp` (`module_gameplay_xoyo_criteria`) cho các hàm trong `contract/xoyo.hpp`. Ca cho đường tới map 341 và
`GameData::xoyo()` ở `libs/gametypes/src/tests/travel_load_test.cpp`, đã chạy ở mọi lần build. Thêm với cổng giả (`tests/xoyo_test.cpp`, `module_gameplay_xoyo`; phần Hunter ở `module_gameplay_combat_ground`; phần bộ não ở `module_gameplay_boss_party`):

- Đủ 6 người mà đội trưởng thấy yếu: nhường hết vòng rồi tan, không gói nào chọn độ khó được gửi. Đội đủ sức: đúng một lần bấm, chỉ độ dễ.
- Năm lần 162 liên tiếp, có hai ải trùng mã map: mỗi lần một gói 123, quái cũ không còn trong mục tiêu.
- Chết ở ải 2: đứng yên ở khu chờ quá thời gian một ải mà không báo kẹt, không đi, rồi vào ải 3. Chết ở ải 5: hết lượt.
- Không qua ải nào, khởi động lại, sang ngày: vẫn không dẫn đúng đội đó vào. Thêm người thì vào.
- Hết lượt, hoặc đã qua 5 ải với `rewarded`: `ready` sai.
- Hunter: có `areas` thì đánh ở map không có trong `spawns`, không đi map khác; không có `areas` thì như cũ. `boss_rate` không đổi khi đánh quái thường.

Kiểm trên server: một đội 6 bot vào độ dễ, qua ít nhất một ải, một người chết rồi vào lại ải sau, ra về map 341. So máu, uy danh từng ải với bảng của `XoYo.xml`.

## Du Long Các (contract KiemTheMobile#389)

Đã cài đặt (`you_long.cpp`, `you_long_rules.cpp`). Hoạt động id `you_long`, mặc định bật (`activity_you_long`). Đánh một mình với Thiên Thiên (3689), mỗi trận tốn một Chiến Thư (1026).

**Chiến Thư từ đâu ra** (dữ liệu `ext-8426d539`): chỉ đổi bằng Nguyệt Ảnh Thạch (928), mà Nguyệt Ảnh Thạch chỉ bán ở Kỳ Trân Các giá 250 đồng. Bảng rơi có Chiến Thư là
`DropConfig.xml`, server không đọc file đó (nó đọc `DropBuild.xml`). Vì vậy bot chỉ đi khi túi **sẵn có** Chiến Thư. Bot không mua, không đổi Nguyệt Ảnh Thạch.

**Server làm gì** (`CopySceneEvents/YouLong/`, `KT_CopyScenes/YouLong.xml`; số chỉ để đối chiếu, bot đọc `GameData::you_long()`): Long Ngũ Thái Gia (3571) ở tám tân thủ thôn đưa vào map 1665,
chưa mất Chiến Thư. Chọn `kYouLongFight` ở NPC trong đó thì mất Chiến Thư, NPC biến mất, đối thủ hiện ra: máu 10.000 + 1.000 mỗi cấp. Từ lúc trận bắt đầu có 360 giây cho cả đánh và nhận
thưởng, hết thì bị đưa ra. `ChallengeDuration` (300 giây) có trong file nhưng code không dùng.

### Khi nào đi

`ready` đúng khi đủ mọi điều sau. Thiếu điều nào thì `status().reason` nói rõ điều đó.

1. Khóa bật, có `GameData::you_long()`, đủ cấp, không ở trong đội (map này xóa đội).
2. Túi có Chiến Thư và còn ít nhất một ô trống.
3. Hôm nay mới đánh dưới `fights_per_day` trận.
4. `you_long_can_win` với `Hunter::boss_rate`, hoặc số đã nhớ. Chưa đo thì không đi, lý do "chưa đo được sức đánh trùm". Không lấy số lúc train.
5. Chưa thua, hoặc `Hunter::power_mark` đã khác lúc thua.

Khóa tắt thì `ready`, `busy`, `meeting` đều sai và không giữ gì của bot. Hoạt động này không có giờ hẹn: `meeting` luôn sai.

### Một chuyến

- Mover tới NPC vào gần nhất, chọn `entry_selection`. Đổi map vào và ra đều do server đưa: trả lời 162 và báo `region_entry` như Tiêu Dao Cốc.
- Chọn `kYouLongFight`, đếm thêm một trận **trước khi** bấm. Đánh bằng `HuntGoal` với `special = true` và `areas` là `boss_at`.
- Mốc 2 phút dùng để **quyết định vào**. Đã vào trận thì đánh tới khi thắng, chết hoặc bị đưa ra, vì giữa trận không có lối ra và Chiến Thư đã mất.
- Thắng (gói 50095, `step` 0): gửi `draw`, đợi `step` 1, gửi `take`, đợi `step` 2, rồi gửi `you_long_next`. Túi đầy thì server giữ món; dọn được ô thì `take` lại trong thời gian còn lại.
- Luôn nhận món, **không đổi ra Tiền Du Long**: tiệm Du Long rẻ nhất 150 tiền một món, mỗi trận chỉ đổi được khoảng 2 tới 15.
- Còn lần đánh lại thì đánh lại trước khi lấy danh sách mới: giá như nhau, món dễ ra đã bị lấy đi nên lần sau hay ra món hiếm hơn.
- Giữa hai trận mà bị `set_active(false)` thì nhận thưởng xong là ra. `status().busy` đúng từ lúc vào tới lúc đã ra map cũ.

### Thua, hết lượt

- Chết: Sống sót hồi sinh "về thành" như thường, server đưa về chỗ NPC vào. Không vào lại tới khi `power_mark` đổi; hết 360 giây mà chưa thắng cũng vậy.
- Số trận bot tự đếm, vì server không gửi số lượt. Server còn bỏ sót trận đầu của mỗi lần vào; bot vẫn đếm đủ, không lợi dụng.
- NPC từ chối (trả lời bằng hội thoại thay vì đưa vào): thôi tới ngày mai theo giờ máy chủ. Hết Chiến Thư: ra ngay, về việc khác.
- `memory()` giữ: ngày máy chủ, số trận, sức đo gần nhất, `power_mark` lúc thua. Có số phiên bản ở đầu.

### Log

`you-long=ENTER tickets= today= rate= hp=`, `you-long=FIGHT n= again=`, `you-long=WIN ms= item= count=`, `you-long=LOSE why=dead|time rate=`, `you-long=LEAVE reason=`, `you-long=REFUSED text=`,
`you-long=SKIP reason=` (chỉ ghi khi lý do đổi), `you-long=WAIT reason=` (đang trong lượt mà đứng yên, ghi khi lý do đổi).

### Phải làm thêm

- `load_you_long` ở `libs/gametypes`. `travel::event_entry` hiện chỉ nhận sự kiện có tham số số; `EventManager.YouLong_Begin(player)` không có tham số nên phải nới.
- Bộ não: xem `gameplay/AGENTS.md`, mục cùng tên.
- Dùng món thưởng (phù kinh nghiệm, phù uy danh) chưa có trong contract này.

### Tiêu chí xong

`tests/you_long_criteria_test.cpp` (`module_gameplay_you_long_criteria`). PR cài đặt viết thêm với cổng giả:

- Khóa tắt mà túi có Chiến Thư: `ready`, `busy`, `meeting` đều sai, hoạt động khác chạy như thường.
- Không có Chiến Thư: không đi, không gói nào được gửi. Có đồng trong túi cũng không mua.
- Thắng hai trận rồi hết Chiến Thư: đúng hai lần `take`, không lần nào gửi 2, rồi `leave`.
- Chết: không vào lại, kể cả sau khi khởi động lại; `power_mark` đổi thì vào. Hết 360 giây: như chết.
- Hoạt động khác có hẹn giữa hai trận: nhận thưởng, ra, nhường.
- Config server thật: đọc đủ `YouLongDef`, NPC vào có ở tám map.

Kiểm trên server (`CreateItem 1026`, `ResetYouLong`): một trận thắng, một trận thua, hết Chiến Thư thì về train.

## Bí Cảnh (contract KiemTheMobile#392)

Đã cài đặt: hoạt động và hàm thuần ở `mi_jing.cpp`; phần bấm NPC, đổi map, hồi sinh ở `server_trip.hpp`, dùng lại được cho hoạt động khác. Hoạt động id `mi_jing`, mặc định bật (`activity_mi_jing`). Hàm thuần ở `contract/mi_jing.hpp`.

**Server làm gì** (`CopySceneEvents/MiJing/`, `KT_CopyScenes/MiJing.xml`; số chỉ để đối chiếu, bot đọc `GameData::mi_jing()`): đội trưởng nói chuyện với Quan Quân Nhu (chọn 2, rồi 3), nộp một
Bản Đồ Bí Cảnh. Cả đội cấp 80, cùng map, còn lượt (2 lượt mỗi ngày). Vào map 343 trong 2 giờ: 30 quái thường, 1 Tinh Anh, 1 Thủ Lĩnh, hồi sinh sau 8–36 giây, cấp bằng cấp trung bình đội.
Chỉ đội trưởng được nhân đôi kinh nghiệm. Hết giờ server đưa cả đội về chỗ đội trưởng đã bấm.

### Khi nào đi

`ready` đúng khi đủ mọi điều; thiếu điều nào thì `status().reason` nói rõ.

1. Có `GameData::mi_jing()` với NPC và lựa chọn đọc được; đã có giờ máy chủ; đủ cấp; không ở đội nào khác.
2. `mi_jing_left`: còn lượt, và hôm nay chưa đủ `kMiJingMisses` lần hẹn hỏng.
3. `mi_jing_fit` với cấp của mình và `Hunter::usual_rate`. Chưa đo được thì không đi; train đo giúp.
4. Trong giờ hẹn (`xoyo_meeting` với các khóa `mi_jing_party_*`), hoặc đang ở đội do hoạt động này lập. Khi đó `meeting(io)` cũng đúng.

**Công tắc tắt thì `meeting` luôn sai** khi không ở trong lượt: không giữ chỗ, không giữ tiền, không chặn việc khác. Bot không có bản đồ vẫn đi, vì người khác trong đội có thể có.

### Lập đội và vào

- Một `Squad` riêng, `why = "mi_jing"`, `need = 2`, chỗ hẹn là `gate_npc` ở `gate_map`.
- Đội trưởng có bản đồ (`Buyer::count_in_bag(ticket)`) và `mi_jing_fit` với cấp trung bình đội thì bấm. Không thì `promote` người kế như Tiêu Dao Cốc; hết vòng thì giải tán.
- Không vào được vì bất cứ lý do gì là một lần hẹn hỏng. Bot không bao giờ mua bản đồ.
- Lượt đếm khi đã đứng trong Bí Cảnh, cho cả đội trưởng lẫn thành viên.

### Trong lượt

- Trả lời 162 trong một nhịp, như Tiêu Dao Cốc.
- **Mỗi bot một nhóm chỗ quái**: `mi_jing_share` với vị trí của mình trong danh sách role ID tăng dần của người đang ở trong map. Đội đổi người thì chia lại.
- `HuntGoal` với `areas`, `special = false`, `party = 1`: quái thường, đo sức và luật quá sức như lúc train. Không tìm đánh Tinh Anh, Thủ Lĩnh.
- **Chết:** gửi 50011 lựa chọn 1, sống lại ngay trong map rồi đánh tiếp. Đủ `revive_per_hour` lần trong một giờ, hoặc `revive` tắt, thì nằm chờ, không gửi.
- Không chọn hoạt động khác, không đi mua, không theo đội trưởng, tới khi server đưa ra. Công tắc tắt giữa lượt thì farm hết lượt.
- Bật bot lên mà thấy mình đang ở map Bí Cảnh thì farm tiếp, không đếm thêm lượt.

### Hết lượt

Rời đội, về việc cũ. `memory()` giữ ngày máy chủ, số lượt, số lần hẹn hỏng.

**Ưu tiên:** lượt đang chơi đứng trên mọi giờ hẹn khác. Hải Tặc, Tiêu Dao Cốc, hạ trùm hẹn lại mỗi giờ nên hai lượt (4 giờ) không làm mất lượt trong ngày của chúng.

### Log

`mi_jing=SEEK until= tickets=`, `mi_jing=SQUAD size= leader= level=`, `mi_jing=HANDOVER to=`, `mi_jing=DISBAND reason=`, `mi_jing=REFUSED text=`, `mi_jing=ENTER round= size=`, `mi_jing=DOWN count=`,
`mi_jing=END minutes= exp= kills=`, `mi_jing=SKIP reason=`, `mi_jing=WAIT reason=` (đang trong lượt mà đứng yên, ghi khi lý do đổi). `exp` để so với một giờ train của cùng bot.

### Để sau

Tinh Anh, Thủ Lĩnh, lửa trại; đi một mình; tự kiếm bản đồ (Du Long Các, #389); mua đủ thức ăn cho 2 giờ; tự chọn giữa Bí Cảnh và bãi ngoài theo số đo.

### Tiêu chí xong

`tests/mi_jing_criteria_test.cpp` (`module_gameplay_mi_jing_criteria`), `tests/mi_jing_test.cpp` (`module_gameplay_mi_jing`). Đã có: `GameData::mi_jing()` ở `travel_load_test.cpp` và với config thật;
hoạt động với cổng giả: công tắc tắt thì `meeting` sai và không gửi gì; không ai có bản đồ thì giải tán, không bấm; có bản đồ thì chọn đúng chuỗi lựa chọn; chết thì gửi 50011 đúng một lần; hết giờ thì ra.

## Bạch Hổ Đường (contract KiemTheMobile#394)

Đã cài đặt ở `bai_hu_tang.cpp` (bấm NPC, đổi map, hồi sinh: `server_trip.hpp`). Hoạt động id `bai_hu_tang`, mặc định bật (`activity_bai_hu_tang`). Hàm thuần ở `contract/bai_hu_tang.hpp`.

**Server làm gì** (`GameEvents/BaiHuTang/`, `KT_GameEvents/BaiHuTang.xml`, `KT_Activity/Activity.xml`; số chỉ để đối chiếu, bot đọc `GameData::bai_hu_tang()`): Hộ Vệ ở thành đưa tới Đại Điện (sơ 225,
cao 233). Báo danh 10 phút trước 9, 12, 15, 20 giờ ở bốn cửa; cấp 60–89 bản sơ, từ 90 bản cao; mỗi ngày một lần. Ba tầng, mỗi tầng 20 phút, cách nhau 10 phút. Trùm ra ở phút thứ 5, tại một trong năm chỗ.
Trùm chết và tầng sau đã bắt đầu thì cổng mở. Vào trận server ép chế độ bang hội: khác đội, tộc, bang là đánh được nhau. Chết là về Đại Điện, không vào lại được.

**Sức cần có:** trùm sơ tầng 1 là 8 triệu máu, tối đa 15 phút. Bot hiện đánh 150–550 mỗi giây, nên một đội 6 bot không qua nổi nếu không có người mạnh. Bot không tính trước để từ chối, vì không biết ai khác sẽ vào;
đi thử một lần rồi nhớ lần thua.

### Khi nào đi

`ready` đúng khi đủ mọi điều; thiếu điều nào thì `status().reason` nói rõ.

1. Có `GameData::bai_hu_tang()`; đã có giờ máy chủ; có `bai_hu_door` cho cấp của mình; không ở đội nào khác; hôm nay chưa vào.
2. `bai_hu_may_retry` với sức đang có, coi đội đủ 6 người.
3. Đang mở báo danh (`bai_hu_register_left`), hoặc đang trong trận. Khi đó `meeting(io)` cũng đúng.

**Công tắc tắt thì `meeting` luôn sai** khi không ở trong trận: không giữ chỗ, không giữ tiền, không chặn việc khác.

### Báo danh

- Tới Đại Điện hợp cấp, đứng ở cửa của mình. Gom đội bằng một `Squad` riêng (`why = "bai_hu_tang"`, `need = 2`) tới khi đủ 6 người hoặc còn 2 phút là đóng báo danh.
- Đủ người hay không cũng tự bấm vào: mỗi người tự báo danh, đội chỉ để không đánh nhau. Đội phải cùng một cửa.
- `bai_hu_may_retry` được xét lại với số người thật ngay trước khi bấm. Không đạt thì rời đội, thôi lần này.
- NPC từ chối thì thôi tới ngày mai.

### Trong trận

- Trả lời 162 trong một nhịp, như Tiêu Dao Cốc.
- Trước `boss_after_ms`: đánh quái thường (`special = false`). Thấy trùm, hoặc đã tới giờ trùm ra: `HuntGoal` với `special = true`, `areas` là các chỗ trùm có thể ra, `party` là số người trong đội ở map đó.
- Trùm chết: tới `exit`, đứng chờ cổng đưa sang tầng sau. Tầng sau làm lại từ đầu. Tầng cuối thì cổng đưa về Đại Điện.
- **Không bao giờ đánh người.** Hoạt động chỉ giao quái cho Hunter. Bị người khác đánh trúng thì thôi đánh, chạy tới `bai_hu_retreat`, 10 giây không bị đánh nữa mới đánh tiếp.
  Chỗ này sẽ nối vào `Duelist` của contract đánh người (KiemTheMobile#390) khi chủ dự án cho phép; việc nối là một PR contract khác.
- **Chết:** gửi 50011 lựa chọn 1, về Đại Điện, hết trận.
- Công tắc tắt giữa trận thì đánh hết trận, vì không có đường ra giữa chừng. Trong trận không chọn hoạt động khác, không đi mua.

### Hết trận

Rời đội, về việc cũ. Chưa hạ được trùm nào là thua: nhớ `BaiHuTeam`. Hạ được một trùm, hoặc khóa `bai_hu_tang_*` đổi, thì quên. Khởi động lại hay sang ngày không quên. `memory()` giữ ngày máy chủ, đã vào chưa, lần thua.

**Va chạm giờ hẹn:** với config server hiện tại báo danh mở vào phút 50–60, không trùng giờ hẹn mặc định của Hải Tặc, Tiêu Dao Cốc, hạ trùm, Bí Cảnh. Đã vào trận thì bỏ các hẹn đó tới khi ra, chậm nhất phút 40.
Đang trong lượt của hoạt động khác thì bỏ lần báo danh này. Trùng thì theo `activity_order`.

### Log

`bai_hu_tang=SEEK door= left=`, `bai_hu_tang=ENTER map= size=`, `bai_hu_tang=STAGE round= map=`, `bai_hu_tang=BOSS round= hp=`, `bai_hu_tang=PASS round=`, `bai_hu_tang=ATTACKED by=`, `bai_hu_tang=DOWN round=`,
`bai_hu_tang=END passed= minutes= exp=`, `bai_hu_tang=LOSE rate= people=`, `bai_hu_tang=REFUSED text=`, `bai_hu_tang=SKIP reason=`, `bai_hu_tang=WAIT reason=` (đang trong lượt mà đứng yên, ghi khi lý do đổi).

### Để sau

Đánh trả người chơi; hơn một đội phối hợp; tiệm danh vọng; tính trước có hạ nổi trùm không.

### Tiêu chí xong

`tests/bai_hu_tang_criteria_test.cpp` (`module_gameplay_bai_hu_tang_criteria`), `tests/bai_hu_tang_test.cpp` (`module_gameplay_bai_hu_tang`). Đã có: `GameData::bai_hu_tang()` ở `travel_load_test.cpp` và với config thật; hoạt động
với cổng giả: công tắc tắt thì `meeting` sai và không gửi gì; tới giờ thì bấm đúng cửa một lần; bị người đánh thì chạy, không giao mục tiêu nào cho Hunter; trùm chết thì tới cổng; chết là hết trận.

## Tống Kim (contract KiemTheMobile#390)

Đã cài đặt ở `song_jin.cpp`. Hoạt động id `song_jin`, mặc định bật (`activity_song_jin`). Luật đánh người ở `combat/AGENTS.md`, mục "Đánh người". Cách chơi và số liệu server ở ticket.

**Cửa cho cấp dưới 90:** dữ liệu server cũ không đưa ra lựa chọn bậc sơ; khi đó lý do là "server không có chỗ báo danh cho cấp này". Bản Extension #42 đã có lựa chọn 1 ở cả hai NPC. Bot đọc từ
script nên không phải sửa.

### Khi nào đi

`ready` đúng khi đủ, thiếu điều nào thì `status().reason` nói điều đó:

1. `song_jin_tier` của cấp mình có, và có ít nhất một cửa (`doors`) ở map đi tới được. Đã có môn phái.
2. Đang trong `song_jin_slot` theo giờ máy chủ, hoặc đang ở trong trận.
3. Hôm nay chưa đủ `song_jin_per_day` trận. Tính một trận khi đã vào map trận. Trận này chưa bị từ chối.
4. Túi trống ít nhất `kSongJinBagSlots` ô. Thiếu thì chờ Outfitter bán đồ, không tự bỏ món nào.

`meeting(io)` đúng khi `ready` đúng. Hẹn khác đang chạy thì để nó xong. **Tắt thì `ready`, `meeting`, `unfinished` đều sai**, trừ lúc còn ở map trận để rời ra; không giữ chỗ, không chặn việc khác.

### Vào, đánh, ra

- **Báo danh:** tới NPC của phe `song_jin_side`, đứng trong 100, mở hội thoại, bấm lựa chọn của cửa đó khi hội thoại có nó. Không được đưa vào trong `reply_ms` thì sang NPC phe kia một lần. Vẫn không được thì thôi trận này.
- **Đổi map:** lần đưa vào và đưa ra do server làm (162). Hoạt động trả lời 123 như Tiêu Dao Cốc; dịch chuyển trong cùng map (qua cổng, sống lại) thì chỉ có gói đổi vị trí.
- **Đang chờ** (`waiting`): đứng yên trong khu của phe, không giao phép đánh.
- Chỗ cần tới nằm trên ô bị chặn thì tới ô đi được gần nhất trong tầm (tâm cổng phe Kim ở map 1641 là ô bị chặn; trận thật 30/12/2026 bot đứng trong trại hết trận).
- **Đang đánh** (`fighting`): ra cổng của phe, rồi giao `DuelGoal` mỗi nhịp. Điểm dưới `award_points` và tướng phe mình đã ra thì `hold` là chỗ tướng gần nhất còn sống, `leash` là `kSongJinGuardRange`. Còn lại thì `hold`
  là chỗ quái phe kia gần nhất, `leash` 0.
- **`over` hoặc `unknown`:** gọi `stop()` ngay. Server vẫn để chế độ chiến trường trong 15 phút nhận thưởng, nhưng bot không đánh ai nữa.
- **Ngã:** hoạt động tự bấm về (50011, lựa chọn 1), vì Sống sót chỉ bấm ở map thường. Server cho sống lại trong khu của phe. Sống rồi thì ra cổng lại. Không giới hạn số lần, không coi là thua.
- **Hết trận:** điểm từ `award_points` trở lên thì tới NPC nhận thưởng của phe, chọn "Nhận Thưởng", rồi chọn rời trận. Dưới mức thì rời luôn. Server hỏi lại bằng hộp xác nhận thì đồng ý.
- **Tắt giữa trận:** `stop()` ngay, rời trận bằng NPC, không chờ thưởng.
- **Rớt mạng:** không tự vào lại, coi như xong trận. Người vận hành bật lại thì server đưa bot về thành ở chế độ hòa bình.
- Trong trận không hoạt động nào khác được chọn, không đi mua đồ, không nhặt đồ ở xa.
- `memory()` giữ: ngày máy chủ, số trận đã vào hôm nay. Có số phiên bản ở đầu.

**Va chạm giờ hẹn:** một trận từ phút 50 tới khoảng phút 50 của giờ sau, đè Hải Tặc (07–17), Tiêu Dao Cốc (15–25), hạ trùm (37–47).

**`GameData::song_jin()`** đọc mọi `Config/KT_Battle/Battle_SongJin_{Low,Mid,High}.xml` (tên file nằm trong mã server) thành tier 1, 2, 3; cửa đọc từ script của NPC, như `travel::event_entry`: lời gọi
`Player.JoinSongJinBattle(npc, player, "TONG"|"KIM", <tier>)` ở nhánh của lựa chọn mà `OnOpen` có thêm vào ở ít nhất một trạng thái của trận.

Log: `song-jin=SKIP reason=` (khi lý do đổi), `song-jin=REGISTER camp= tier=`, `song-jin=REFUSED camp= text=`, `song-jin=ENTER camp= round=`, `song-jin=PHASE`, `song-jin=GUARD monster=`, `song-jin=SCORE`, `song-jin=AWARD score=`, `song-jin=LEAVE reason=`.

### Việc Thương Hội và nhặt đồ trong trận (contract KiemTheMobile#466)

Đã cài đặt trong `song_jin.cpp`. `SongJinPorts::errand` là nullptr thì không làm việc Thương Hội; `SongJinPorts::looter` là nullptr thì không nhặt. Luật giữ hay hủy nhiệm vụ ở `quest/AGENTS.md`, mục "Nhiệm vụ làm trong
Tống Kim".

**Còn đi được không** (`battles(quest, io)`): `song_jin_chance` có giá trị, bậc của cấp mình có cửa, đã vào phái, và một trong hai:

- nhiệm vụ phải giao trong trận (`finish_map` dương): NPC trả có chỗ đứng ở map của bậc đó;
- món phải nộp: `song_jin_drops` đúng, `song_jin_loot` và `loot` đều bật, và quái đó chưa bị coi là quá sức.

Không đi thêm trận vì Thương Hội: vẫn tối đa `song_jin_per_day`.

**Vào trận:** đang thiếu lệnh bài thì túi phải trống `kSongJinBagSlots` ô cộng một ô cho mỗi cái còn thiếu.

**Giao ở giữa bản đồ** (`want().npc` khác 0). Ở khu chuẩn bị chưa ra được, nên bắt đầu khi trận mở. Ra cổng rồi thì mỗi nhịp hỏi `song_jin_move`:

- `errand`: thôi giao phép đánh, đi bằng `Mover` tới NPC gần nhất có mã đó trên map trận. Quái chặn đường thì bỏ qua, đi tiếp. Tới nơi thì gọi `visit` mỗi nhịp tới khi khác `working`.
- `fight`: đánh như thường và chờ. `waited_ms` chỉ tính lúc `song_jin_move` bắt hoãn.
- Ngã thì sống lại, ra cổng và thử lại. Không giới hạn số lần: trong Tống Kim ngã không mất gì.
- Không có đường tới, hoặc `visit` trả `idle`: thôi tới hết trận, đánh như thường.
- Xong thì đánh trận như thường. Sau đó đủ lệnh bài thì lại có `want().npc`; việc này trả trong thành cũng được nên chỉ đi khi đường vắng.

**Kiếm lệnh bài** (`want().missing` lớn hơn 0). Thứ tự việc trong trận không đổi: điểm chưa đủ nhận thưởng mà tướng phe mình đã ra thì vẫn giữ tướng trước, người phe kia vẫn đánh trước quái.

- Lúc chọn chỗ đánh quái thì dùng `song_jin_post` với `wanted` là các quái rơi món đó. `DuelGoal::prefer` cũng là các mã đó.
- **Quái quá sức** (khoảng 890.000 máu): vẫn theo luật "Bỏ mục tiêu quá sức" của Duelist, không đánh quá `hunt_max_kill_ms`. Cộng `Duelist::tally` của các mã đó mà `song_jin_beyond` đúng thì trong trận này
  thôi ưu tiên, và `battles` trả rỗng cho món đó tới khi bot lên cấp hoặc sang tuần mới. Khi đó Thương Hội hủy nhiệm vụ.
- Đồng đội hạ được mà món rơi cho đội mình thì vẫn nhặt.
- Trận không ra lệnh bài nào mà quái vừa sức: giữ nhiệm vụ, trận sau đi tiếp.

**Nhặt đồ** (`song_jin_loot` và `loot` cùng bật): bộ não không tick Looter trong trận, hoạt động này tự tick.

- Chọn trong `Looter::ours` những món mà `song_jin_take` đúng. Món còn thiếu trước, rồi món gần.
- Chỉ bắt đầu khi không đang ra đòn vào người nào. Đang đi nhặt mà có người phe kia vào `kSongJinClose` thì `stop_take` và đánh người đó.
- Túi đầy thì bỏ món đó, đánh tiếp. Không bán, không vứt gì trong trận. Hết trận, Outfitter dọn túi như thường.
- Hết trận thì thôi nhặt, đi nhận thưởng.

Trí nhớ thêm: cấp và tuần lúc thấy quái quá sức. Bản `memory()` cũ vẫn đọc được.

Log: `song-jin=ERRAND step=go|talk|done|stop waited= falls=`, `song-jin=LOOT item= need=0|1`, `song-jin=BEYOND monsters= dropped=`. Code ghi thêm, để kiểm khi chạy thật:

- `song-jin=ERRAND step=cut`, và `reason=` ở `cut`, `stop`: `cut` là tạm thôi để đánh, ngã hoặc hết trận; `stop` là thôi tới hết trận. `waited` tính bằng giây.
- `song-jin=LOOT-END item= got=` khi nhặt xong hoặc thôi.
- `song-jin=LOOT-SKIP item= reason=bag|far|enemy|off|looter-refused`: mỗi món mỗi lý do một dòng.
- `song-jin=NO-BATTLE quest= reason=` khi lý do đổi.

### Tiêu chí xong

`tests/song_jin_criteria_test.cpp`, chạy mọi lần build. `tests/song_jin_test.cpp`, với cổng giả: công tắc tắt thì `ready`, `meeting`, `unfinished` sai suốt giờ báo danh và không gói nào được gửi; hết
trận thì `stop()` trước mọi việc khác; tắt giữa trận thì không giao phép nữa; config có cửa bậc 1 thì đọc ra cửa đó, còn lựa chọn chỉ nằm trong `OnSelection` thì không.

Phần Thương Hội và nhặt đồ: `tests/song_jin_errand_criteria_test.cpp`, chạy mọi lần build. `tests/song_jin_test.cpp` với cổng giả: có thư thì ra cổng xong đi
tới NPC; có người tới gần thì quay lại đánh; ngã rồi thì đi lại; đang chờ trận bắt đầu thì không đi; không nhặt khi có người phe kia ở gần; hết trận thì thôi cả hai; khóa tắt thì không gói
nhặt nào được gửi. Ca nạp config thật: NPC trả nhiệm vụ giao trong trận có chỗ đứng và có đường đi từ cổng cả hai phe, ở map của mọi bậc (`tests/gameplay/battle_npc_real_config.cpp`).

### Để sau

Xin rương bình trong trận; đánh theo nhóm; tranh Nguyên Soái; bảng hạng (50064); tiệm trang bị Tống Kim.

## Thi đấu môn phái (contract KiemTheMobile#391)

Đã cài đặt ở `faction_battle.cpp`. Hoạt động id `faction_battle`, mặc định bật (`activity_faction_battle`). Luật đánh người ở `combat/AGENTS.md`, mục "Đánh người"; ở đây phe của mỗi người là chính mã nhân vật, nên ai cũng là
đối phương. Cách chơi và số liệu server ở ticket.

### Khi nào đi

`ready` đúng khi đủ, thiếu điều nào thì `status().reason` nói điều đó:

1. Cấp từ `min_level`, phái mình có map đấu (`maps`) và có cửa (`doors`) ở map đi tới được.
2. Đang trong `faction_battle_slot` theo giờ máy chủ, hoặc đang ở trong trận.
3. Kỳ hôm nay chưa vào, chưa bị từ chối.

`meeting(io)` đúng khi `ready` đúng. **Tắt thì `ready`, `meeting`, `unfinished` đều sai**, trừ lúc còn ở map đấu; không giữ chỗ, không chặn việc khác.

### Vào, đánh, ra

- **Báo danh:** tới đứng cạnh Chưởng môn phái mình trong 100. Đang có đội thì chưa bấm, vì server không nhận người có đội: bot không tự rời đội người vận
  hành hay hoạt động khác đã lập, chờ tới hết giờ báo danh rồi thôi kỳ này. Từ lúc mở mới bấm, theo đúng chuỗi `selections`, chỉ bấm lựa chọn có trong hội thoại.
  Không được đưa vào thì thử lại mỗi 10 giây tới hết giờ báo danh, rồi thôi kỳ này.
- **Đổi map:** đưa vào và đưa ra đều do server (162), hoạt động trả lời 123 như Tống Kim.
- **`waiting`:** đứng yên, không giao phép. Kể cả lúc tìm cờ và lúc người khác đấu.
- **`fighting`:** giao `DuelGoal` mỗi nhịp, không chỗ giữ, không tầm. Trong đấu loại chỉ hai người của cặp ở chế độ chiến trường, Duelist tự chọn đúng người đó.
- **Hỗn chiến không thấy ai:** server thả mỗi người một chỗ (`spawns`). `hold` là chỗ thả gần giữa khu nhất, tới nơi 15 giây vẫn vắng thì
  sang chỗ kế. Đấu tay đôi (đang đứng ngoài khu thả) thì `hold` để trống.
- **Ngã:** tự bấm về (50011, lựa chọn 1). Hỗn chiến thì đánh tiếp, đấu loại thì server đã cho về hòa bình.
- **`award`:** `stop()`, tới `kChampionFlagNpc`, bấm `kChampionChoice` nếu hội thoại có, rồi `kAwardChoice`, mỗi cái một lần. Sau đó đứng chờ server đưa ra.
- **Không tự ra giữa chừng**, kể cả khi tắt công tắc: server đang đặt lại chế độ đánh nhau cho người đã ra ngoài. Tắt thì chỉ thôi đánh, thôi nhận thưởng.
- **`unknown`, bảng im quá lâu, rớt mạng:** `stop()` ngay. Rớt mạng thì không tự vào lại.
- `memory()` giữ ngày máy chủ của kỳ đã vào. Có số phiên bản ở đầu.

**Va chạm giờ hẹn:** 19:55 tới khoảng 20:15, đông người thì 20:25. Đè Hải Tặc (07–17), có thể chạm Tiêu Dao Cốc (15–25). Đã vào trận thì bỏ hẹn đó.

**Bộ não** giữ hoạt động này trong trận y như Tống Kim, dùng chung `Duelist`: trả lời 162, không cho Outfitter, Crafter, nhặt đồ, theo đội trưởng chạy; chỉ một trong hai hoạt động cầm phép đánh mỗi lúc.

Log: `faction-battle=SKIP reason=` (khi lý do đổi), `faction-battle=REGISTER npc=`, `faction-battle=REFUSED text=`, `faction-battle=ENTER map=`, `faction-battle=PHASE`, `faction-battle=AWARD choice=`, `faction-battle=LEAVE reason=`.

### Tiêu chí xong

`tests/faction_battle_criteria_test.cpp`, chạy mọi lần build. `tests/faction_battle_test.cpp`, với cổng giả: công tắc tắt thì `ready`, `meeting`, `unfinished` sai suốt giờ báo
danh và không gói nào được gửi; hết vòng đánh thì `stop()` khi nghe bảng; tắt giữa trận thì không giao phép nữa; còn đội thì không bấm; chưa tới giờ mở thì không bấm.

### Để sau

Tìm cờ lấy điểm; nhặt rương quanh lôi đài; xem hạng; mua đồ thi đấu môn phái.

## Đoán hoa đăng (contract KiemTheMobile#393)

Hoạt động id `lantern`, bật tắt bằng `activity_lantern`. Chỉ trả lời câu hỏi, không đánh ai, không tốn tiền hay vật phẩm.

### Server làm gì

- Mở 21:00 tới 21:50 thứ Hai và thứ Sáu (`Activity.xml`, mã 301). Lúc mở, mỗi tân thủ thôn có một Nhan Như Ngọc.
- NPC đứng 60 giây, rồi biến thành quái đi bộ sang chỗ khác, tới nơi mới lại thành NPC. Mỗi lần là một đối tượng mới.
- Bấm NPC là **tính luôn một lượt**, dù có trả lời hay không. Hai lần bấm cách nhau 10 giây, mỗi ngày 30 câu.
- Đúng thì được 100.000 kinh nghiệm, 5.000 bạc khóa, 25 đồng khóa, 1 uy danh. Sai thì không mất gì.
- Hết lượt, chưa đủ cấp 80, chưa hết 10 giây: server chỉ hiện thông báo, không mở hội thoại.

### Luật

- **Trả lời** (owner chốt 31/12/2026): bot biết trước đáp án. Khóa `lantern_random_answer` tắt (mặc định) thì tìm câu trong `LanternDef::questions` rồi chọn đáp án
  đúng, so bằng chữ (`lantern_answer`), không dựa vào mã server đánh. Không nhận ra câu thì chọn ngẫu nhiên, vì bấm rồi là đã mất lượt. Khóa bật thì luôn chọn ngẫu
  nhiên đều trong các đáp án của hội thoại (`lantern_pick`), đúng khoảng một phần tư.
- **Khi nào đi:** đủ cấp, đang mở, hôm nay chưa hết lượt, có đường tới một làng trong `spots`. Thiếu điều nào thì `status().reason` nói điều đó. `meeting(io)`
  bằng `ready(io)`: sự kiện có giờ nên được đi trước việc không hẹn giờ. Đang trong trận hay phụ bản thì không chen ngang.
- **Chọn làng:** đang đứng ở làng nào thì ở lại làng đó; không thì làng đầu tiên Mover nhận đường. Đã chọn thì giữ tới hết.
- **Tìm NPC:** thấy `npc` thì tới. Lúc nó rời đi, server báo điểm đến (gói 107): tới đó đợi, tối đa 3 phút. Chưa biết điểm đến mà thấy `walker` thì đi theo nó. Không thấy gì thì lần lượt ghé các chỗ của làng, gần trước (`lantern_next`).
- **Hỏi:** đứng cạnh trong tầm nói chuyện, chờ đủ `gap_ms` kể từ lần bấm trước rồi mới bấm. Có câu hỏi thì trả lời ngay trong hội thoại đó, đúng một lần. Không gửi lại
  gói nào.
- **Khi thôi:** số câu đọc từ hội thoại (`lantern_count`) đủ tối đa; hoặc hết giờ; hoặc bấm ba lần liền mà NPC đứng cạnh không mở hội thoại, coi như server hết cho hỏi
  và thôi tới kỳ sau.
- **Tắt giữa chừng:** thôi ngay, `ready`, `meeting`, `unfinished` đều sai.
- `memory()` giữ ngày máy chủ của kỳ đã xong. Có số phiên bản ở đầu.

Ý định: `lantern.talk`, `lantern.answer`; đều hết hiệu lực cùng phiên cũ, không gửi lại. Đúng hay sai nhận ra bằng bạc khóa tăng, chỉ để ghi nhật ký.

Log: `lantern=SKIP reason=` (khi lý do đổi), `lantern=GO map=`, `lantern=ASK count=<đã hỏi>/<tối đa>`, `lantern=RIGHT`, `lantern=WRONG`, `lantern=UNKNOWN` (không nhận ra câu), `lantern=DONE right= asked= reason=`.

### Tiêu chí xong

`tests/lantern_criteria_test.cpp`. `tests/lantern_test.cpp`, với cổng giả: tắt thì không gửi gói nào; chưa đủ `gap_ms`
thì không bấm; NPC đổi chỗ thì đi theo; đủ số câu thì thôi và nhớ qua `memory()`; ba lần im lặng thì thôi; trả lời đúng câu có trong dữ liệu dù thứ tự và
mã đáp án thế nào; bật `lantern_random_answer` hoặc gặp câu lạ thì chọn ngẫu nhiên.

## Tần Lăng (contract KiemTheMobile#397)

Hoạt động id `emperor_tomb`, mặc định bật (`activity_emperor_tomb`), đứng gần cuối `activity_order`. Hàm thuần ở `contract/emperor_tomb.hpp`.

**Server làm gì** (`GameEvents/EmperorTomb/`, `KT_GameEvents/EmperorTomb.xml`, `KT_Activity/Activity.xml` mã 400 mở, 402 đóng; số chỉ để đối chiếu, bot đọc `GameData::emperor_tomb()`):

- Mở 18:00 tới 16:00 hôm sau. Cấp 100. Mỗi chu kỳ được ở trong 2 giờ, đồng hồ chỉ chạy khi đang ở trong. Hết giờ thì server đưa về điểm về thành.
- NPC ở thành đưa vào tầng một, không tốn gì. Lên tầng hai, ba bằng cách bước vào cổng (`gates`) ở tầng dưới, tốn Dạ Minh Châu (vật phẩm 796): 1 viên, rồi thêm 2 viên, nhân hệ số theo tổng tài phú
  (`emperor_tomb_pearls`). Thiếu thì server chỉ báo, không đưa đi, và phải bước ra rồi bước vào lại cổng mới xét lại.
- Tiền châu của mỗi tầng trả một lần mỗi **ngày theo lịch** (`GetValueOfDailyRecore`, so `DayOfYear`), không theo chu kỳ 18:00. Qua nửa đêm phải trả lại, kể cả khi đi **xuống** tầng hai từ tầng ba. Xuống
  tầng một không bao giờ tốn.
- Tầng một có 40 quái, tầng hai và ba mỗi tầng 100, mỗi con khoảng 871.000 máu, 40 giây hồi sinh, đều tự đánh người. Trùm nhỏ ra ngẫu nhiên ở một trong các chỗ của nó, trùm lớn ra lúc 9:00. Trùm đuổi trong
  600 quanh chỗ của nó rồi quay về.
- Tầng hai bị các chỗ trùm chia thành bốn góc, mỗi góc 25 quái: cổng lên tầng ba nằm ở góc khác với cổng từ tầng một. Trùm nhỏ của tầng ba có mã 32428 không có trong danh mục quái, nên server không tạo được.
- Chỗ vào ở tầng một có khu an toàn, Xa Phu và tiệm thuốc. Tầng trên không có cả ba. Chết ở tầng nào cũng hồi sinh ở tầng một với đầy máu.
- Người chơi đánh nhau tự do ngoài khu an toàn. Bot không đánh trả.
- Vào rồi mà tài phú đổi bậc (đổi trang bị) thì server đuổi ra, và đuổi tiếp mỗi lần vào lại trong ngày. Vì vậy ở trong thì không thay đồ.

### Khi nào đi

`ready` đúng khi đủ mọi điều; thiếu điều nào thì `status().reason` nói rõ.

1. Có `GameData::emperor_tomb()`; đã có giờ máy chủ; đủ cấp; không ở trong đội.
2. Đang trong `emperor_tomb_cycle`; giờ của mình (`emperor_tomb_left`) và giờ tới lúc đóng đều còn ít nhất `kTombMinStayMs`.
3. `emperor_tomb_fit` của tầng đầu với `Hunter::boss_rate`, hoặc số đã nhớ, và `hunt_max_kill_ms`. Chưa đo thì không đi. Không lấy số lúc train.
4. Chu kỳ này chưa bị NPC từ chối, chưa bị server đuổi ra sớm, và chưa thua; hoặc thua rồi mà `Hunter::power_mark` đã khác lúc thua.
5. Không thiếu bình, thức ăn, không còn điểm chưa cộng (`PowerState::lacking`).
6. Túi trống ít nhất `kTombBagFloor` ô (KiemTheMobile#490). Chỉ còn thiếu điều này, hoặc đủ mọi điều mà túi trống ít hơn `kTombBagRoom` ô, thì `bag_slots()` trả `kTombBagRoom` để Outfitter
   dọn túi trước khi đi. Đang ở trong thì `bag_slots()` là 0.

Không có giờ hẹn: `meeting` luôn sai. Tắt thì `ready`, `busy` sai, trừ lúc còn ở trong để đi ra.

### Một chuyến

- Tới NPC gần nhất theo số lần đổi map, chọn `selections`. Đổi map do server đưa: trả lời 162 như Bí Cảnh.
- `HuntGoal` với `special = true` (quái ở đây là loại 5), `areas` là `emperor_tomb_spots`, bỏ mọi chỗ trong tầm đuổi của trùm cộng `kTombBossGap`. Có hai mã quái: hạ xong một con, hoặc không còn
  thấy con nào của mã đang đánh, thì xét lại mã của con gần nhất.
  Chỉ đánh trong bãi của mình (`emperor_tomb_field`, không đi qua vòng của chỗ trùm nào); bãi trống thì mới lấy cả chỗ phải đi qua chỗ trùm có thể ra, không bao giờ qua trùm đang thấy.
- **Trùm:** không bao giờ là mục tiêu. Thấy trùm còn sống mà mình ở trong tầm đuổi của nó thì thôi đánh. Ở tầng một: chạy về khu an toàn, 10 giây không còn trùm nào với tới thì đánh tiếp ở chỗ xa nó. Ở tầng
  trên: đi theo `emperor_tomb_refuge` tới chỗ gần nhất ngoài tầm đuổi cộng `kTombBossGap` của mọi trùm đang thấy, tới nơi thì đánh tiếp ở chỗ xa nó. Trùm dời chỗ thì tính lại đường.
- **Quá sức:** đang đánh mà số đo mới (`boss_rate`) cho thấy một con lâu hơn `hunt_max_kill_ms` cộng `hunt_kill_slack_percent` là thua.
- **Chết** là thua: hồi sinh (50011, lựa chọn 1) ở khu an toàn tầng một, rồi đi ra. `revive` tắt thì nằm chờ. Thua thì nhớ `power_mark` và chu kỳ.
- **Tự đi ra** bằng NPC `exit` ở khu an toàn tầng một khi: còn `kTombOutMs`; thua; công tắc tắt; hoạt động khác có hẹn (`set_active(false)`); thiếu bình hoặc thức ăn; túi hết ô khi đang ở
  tầng một (KiemTheMobile#490; ở tầng trên thì đánh tiếp, vì lên đó tốn châu). Ba lý do sau thì quay lại được khi hết vướng, vì ở ngoài đồng hồ không chạy. `lacking` phải kéo dài 30 giây mới tính: vừa lên cấp là còn điểm chưa cộng vài giây.
- `Hunter` không nhận chỗ nào suốt 2 phút thì cũng đi ra, và thôi tới chu kỳ sau.
- Ở trong thì không đi mua, không cho Outfitter lượt. `status().busy` đúng từ lúc bấm NPC tới lúc đã ra ngoài.
- Server đưa ra khi giờ đã hết: xong chu kỳ, làm việc khác. Đưa ra khi còn hơn `kTombOutMs`: thôi tới chu kỳ sau.

### Lên tầng (owner chọn 01/01/2027)

Owner chọn: đủ châu và dọn tầng đang đứng nhanh thì lên tầng hai, rồi tầng ba. Xét trong lúc đánh, 5 giây một lần; `emperor_tomb_stay` rỗng thì lên.

1. **Dọn nhanh** (`emperor_tomb_fast`): trong 3 lượt hồi sinh gần nhất, hạ ít nhất 3 lần số con của nhóm đông nhất tầng đó (`emperor_tomb_pack`, bán kính là tầm đuổi của quái). Nhịp đó thì nhóm nào cũng
   hết trước khi con đầu sống lại, bot phải chờ hoặc sang nhóm khác. Đếm theo giờ thật nên đã tính cả lúc đi lại, uống thuốc, tránh trùm. Theo số ngày 01/01/2027: tầng một nhóm 5 con, tức 15 con trong 2 phút;
   tầng hai nhóm 7 con, tức 21 con trong 2 phút. Đạt một lần thì tính là nhanh cho tới khi rời tầng.
2. **Đủ châu** trong túi cho riêng tầng kế. Không mua, không vứt, không bán châu. Đã trả cho tầng đó trong ngày thì không cần.
3. Quái thường của tầng kế vừa sức (`emperor_tomb_fit`). Chuyến này chưa thua: thua là đi ra, không xét nữa.
4. **Đủ giờ**: đi tới cổng xong còn ít nhất `kTombMinStayMs`, tính theo giờ của mình, giờ đóng, và nửa đêm nếu đang xét vào tầng mà cổng xuống sẽ lại đòi châu.
5. **Có đường** tới cổng: `emperor_tomb_road` với trùm đang thấy là tường, chỗ trùm có thể ra là nơi nên tránh. Nhiều cổng thì lấy đường ngắn nhất. Đang đi mà trùm hiện ra thì tính lại, hết đường thì quay lại đánh.

Tới cổng mà 10 giây server không đưa đi thì thôi lên tầng trong chuyến này. Lên được thì nhớ tầng đã trả và ngày trả: vào lại trong ngày thì lên lại không tốn, vẫn phải dọn nhanh tầng dưới trước.

**Ra từ tầng trên:**

- Hết 2 giờ server cho, hoặc tới giờ đóng: ở lại đánh tới khi server đưa về điểm về thành. Đường về tầng một đi qua nhiều chỗ trùm, còn bị server đưa ra thì không mất gì.
- Hết `emperor_tomb_minutes`, có hẹn, thiếu bình, công tắc tắt, quái quá sức: đi bộ xuống từng tầng qua cổng rồi ra bằng NPC. `emperor_tomb_minutes` trừ sẵn thời gian đã đi lên.
- Quái quá sức chỉ tính khi số đo không đạt `emperor_tomb_fit` liên tục suốt thời gian cho một con (`hunt_max_kill_ms` cộng phần lố) mà không hạ được con nào. Ca thật QA 175,
  01/01/2027 18:55: bot farm ổn 50 phút, khởi động lại thì thử từng chiêu, tới chiêu yếu số đo tụt còn 3.869 và bị xử thua ngay (KiemTheMobile#397).
- Còn `kTombDownMs` tới nửa đêm mà cổng xuống sẽ lại đòi châu (tầng ba): xuống tầng hai trước, đánh tiếp ở đó.
- Cổng xuống đòi châu mà không đủ, hoặc trùm chặn hết đường: đứng chờ, nói lý do. Trùm đi thì đi tiếp, hết giờ thì server đưa ra.

### Thời gian còn lại

Server gửi bảng 50061 (`TIME|<giây>`) lúc mình vào. Nó gửi cùng bảng đó cho **mọi người trong map** mỗi khi có ai vào, với giờ của người vừa vào. Trước bảng của
riêng mình, server gửi cho riêng mình gói 50063. Vì vậy bot chỉ tin bảng đến ngay sau 50063, còn lại tự đếm. `memory()` giữ: chu kỳ, đã dùng bao lâu (làm tròn lên phút), bị từ chối, sức đo gần nhất, `power_mark` lúc thua, ngày và các tầng đã trả châu. Có số phiên bản ở đầu (2; đọc được cả 1).

### Log

`emperor_tomb=SEEK map= left=`, `emperor_tomb=ENTER left= rate= hp=`, `emperor_tomb=TIME left= from=board`, `emperor_tomb=BOSS monster= distance=`, `emperor_tomb=DOWN`, `emperor_tomb=LOSE why=dead|slow rate=`,
`emperor_tomb=OUT reason=` (bắt đầu đi ra), `emperor_tomb=END minutes= exp= kills= left= reason=`, `emperor_tomb=REFUSED text=`, `emperor_tomb=SKIP reason=` (khi lý do đổi), `emperor_tomb=WAIT reason=` (ở trong mà
đứng yên). Lên xuống tầng: `emperor_tomb=STAY floor= reason=` (vì sao chưa lên, khi lý do đổi), `emperor_tomb=CLIMB floor= pearls= have= road=` (bắt đầu đi tới cổng, `road` tính bằng giây),
`emperor_tomb=DOWN-FLOOR floor= reason=`, `emperor_tomb=FLOOR floor= left=` (đã sang tầng). `floor` đếm từ 1. `left` tính bằng phút. `exp` để so với một giờ train của cùng bot.

### Chỗ khác có phần của nó

- `load_emperor_tomb` ở `libs/gametypes` đọc mọi tầng và cổng giữa các tầng. NPC trong tầng nằm ở `EmperorTomb.xml`, không ở `npcs.xml` của map, nên script của chúng đọc riêng để có `exit`: đích
  đầu tiên cũng có NPC vào, không có thì đích đầu tiên. Không đọc được NPC vào hoặc NPC ra thì coi như server không có Tần Lăng.
- `Hunter::boss_rate` đo cả quái loại 3 tới 5 của mục tiêu có `areas` (`combat/AGENTS.md`, "Đánh trong phụ bản").
- Bộ não: xem `gameplay/AGENTS.md`, mục cùng tên.

### Test

`tests/emperor_tomb_criteria_test.cpp` (hàm thuần), `tests/emperor_tomb_test.cpp` (cổng giả), `libs/gametypes` `gamedata_travel` (config thu nhỏ) và `gamedata_emperor_tomb_real_config` (config
server thật: đủ số, có NPC vào, có lối ra, mọi chỗ đánh ở tầng một đi bộ tới được từ chỗ vào mà đường ngắn nhất không qua tầm của trùm), `tests/emperor_tomb_road_real_config_test.cpp` (map thật: tầng nào cũng có bãi đánh được, có đường lên, đường xuống). Phải giữ:

- Tắt thì không gửi gói nào và không giữ gì; chưa đo sức thì không đi, có lý do.
- Vào, đánh, hết giờ thì ra bằng NPC; bảng của người khác vào sau không làm đổi giờ của mình.
- Chết: hồi sinh đúng một lần, đi ra, không vào lại kể cả sau khi khởi động lại; `power_mark` đổi hoặc sang chu kỳ thì vào.
- Thấy trùm thì chạy, không bao giờ giao trùm cho Hunter.
- Lên tầng: đủ châu và dọn nhanh mới lên; thiếu châu, chậm, thiếu giờ, không có đường thì ở lại và nói lý do. Vào lại trong ngày không tốn thêm, kể cả sau khi khởi động lại; qua nửa đêm thì tính lại.
- Ở tầng trên: tránh trùm bằng đường đi được, ra qua cổng xuống rồi NPC, chết thì ra từ tầng một, hết giờ thì để server đưa ra.
- Có hẹn thì ra; hết hẹn thì vào lại với phần giờ còn lại.

### Để sau

Đánh trùm; làm hoặc mua Dạ Minh Châu; đổi Hòa Thị Bích; đi theo đội; nhiều bot chia nhau chỗ đánh.

## Vượt ải gia tộc (contract KiemTheMobile#395)

`make_family_fuben` (`family_fuben.cpp`). Hoạt động id `family_fuben`, mặc định bật (`activity_family_fuben`), đứng cuối `activity_order`. Hàm thuần ở `contract/family_fuben.hpp`. Lập gia tộc, xin vào, duyệt đơn là việc của
`make_clan` (`social/AGENTS.md`, "Gia tộc và bang hội"); hoạt động này chỉ đọc thẻ 8 (gia tộc) và 39 (chức, 1 là tộc trưởng) của mình và người quanh mình.

**Server làm gì** (`CopySceneEvents/Family/`, `KT_CopyScenes/FamilyFuBen.xml`; số chỉ để đối chiếu, bot đọc `GameData::family_fuben()`):

- Tộc trưởng bấm Mã Xuyên Sơn. Cần ít nhất 5 người cùng gia tộc, cấp 80, còn lượt, đứng trong bán kính 1.500 quanh tộc trưởng, kể cả tộc trưởng. Mỗi người 2 lượt và mỗi gia tộc 2 lượt
  một tuần. Không tốn gì. Ai đủ điều kiện đứng gần đều bị đưa vào.
- Vào rồi 60 giây sau hai trùm mới ra, mỗi con 600.000 máu. Hạ cả hai thì có cổng đưa về chỗ báo danh. Tối đa 2 giờ.
- Chết thì sống lại ở cửa vào, đầy máu, không mất gì. Muốn có kinh nghiệm phải còn sống trong 2.000 đơn vị quanh trùm lúc nó chết và ở cùng đội.
- Từ cấp 100 mỗi trùm cho 1 kinh nghiệm (`MonsterDeadHelper.cs:323-335`).
- **Dữ liệu cũ** (trước KiemTheMobile#460): giữa lối đi có cổng "Cửa trước" đẩy người quay lại bằng gói 161; trùm không rơi gì; lượt bị trừ trước khi vào. **Dữ liệu mới**: không còn cổng đó;
  mỗi trùm rơi riêng cho từng người 50 Đồng Tiền Cổ và 1 Lệnh Bài Gia Tộc (cao), dùng để tăng danh vọng Ải gia tộc; đủ 2 lượt một tuần là 200 đồng. Vào tới nơi mới trừ lượt.
  Bot chạy được với cả hai, không hỏi đang là bản nào.

### Khi nào đi

`ready` đúng khi đủ mọi điều; thiếu điều nào thì `status().reason` nói rõ.

1. Có `GameData::family_fuben()`; đã có giờ máy chủ; cấp từ `min_level` tới `family_fuben_max_level` (0 là không giới hạn); đã có gia tộc; không ở đội khác.
2. `family_fuben_left` của tuần này; `family_fuben_may_retry` với lần thua gần nhất; hôm nay hẹn hỏng chưa tới `kFamilyFubenMisses` lần.
3. `family_fuben_fit` với `Hunter::boss_rate`, chưa đo thì `usual_rate`, `kFamilyFubenPeople` người, `family_fuben_kill_ms`. Chưa đo gì thì không đi.
4. Đang giờ hẹn (`xoyo_meeting` với `family_fuben_party_*`), hoặc đã nhận hẹn.
5. Túi trống ít nhất `kFamilyFubenBagFloor` ô (KiemTheMobile#490). Đồ trùm rơi là của riêng từng người, mỗi tuần chỉ có hai lượt. Từ lúc tới giờ hẹn cho tới lúc vào, `bag_slots()` trả
   `kFamilyFubenBagRoom` khi túi trống ít hơn số đó. Ở trong thì là 0. Đến giờ vào mà túi vẫn dưới mức `kFamilyFubenBagFloor` thì vẫn vào cho đủ người: vắng một bot là cả đội mất lượt.

`meeting` như Bí Cảnh. Tắt thì `ready`, `meeting`, `busy` sai, trừ lượt đang chơi.

### Một chuyến

- **Gom người:** tới `gate`. `Squad::gather` với `family` là gia tộc của mình, cần 2 người: tổ đội chỉ để chia kinh nghiệm, không phải điều kiện vào. Đợi hết giờ hẹn mới mở, để ai ở xa cũng
  kịp. Đếm người bằng những ai đang thấy quanh mình: cùng gia tộc, cùng map, đủ cấp, trong bán kính `kFamilyFubenRadius`.
- **Mở:** hết giờ hẹn mà đủ `kFamilyFubenPeople` người thì tộc trưởng bấm `selections`. Người khác đứng chờ, tối đa thêm một `family_fuben_party_wait_ms`. Không đủ người, không thấy tộc trưởng,
  NPC từ chối hay im lặng: hỏng một lần, rời đội, về làm việc khác. Không ai nhường quyền bấm được.
- **Trong phó bản:** đánh trùm theo thứ tự trong file, mọi người cùng một con. `HuntGoal` với `special = true`, `party` là số người trong map, `areas` là chỗ của đúng con đó. Hai trùm cùng một
  mã, nên một chỗ là xong khi: thấy trùm quanh chỗ đó chết; hoặc trùm đã phải ra mà mình đứng ở đó 10 giây không thấy con nào còn sống (người khác đã hạ).
- **Nhặt đồ:** trùm chết thì tới chỗ nó chết, đứng ít nhất `kFamilyFubenLootMs` và tới khi `Looter::has_pending_drop` sai, tối đa 30 giây. Looter tự nhặt mọi món rơi cho mình, gồm Đồng Tiền Cổ và Lệnh Bài Gia Tộc.
- **Bị cổng đẩy lại:** Mover đã hiểu gói 161 và tự tìm đường lại từ chỗ mới; hoạt động không làm gì thêm.
- **Ra:** xong mọi trùm thì đi vào `exit`. Không có `exit`, hoặc đứng đó mà chưa được đưa ra, thì chờ. Server đưa ra là hết lượt, rời đội.
- **Thua** (chủ dự án chọn ngày 1/1/2027: nghỉ tới hôm sau, mạnh hơn `family_fuben_stronger_percent` thì đi lại sớm hơn): ngã quá `revive_per_hour`, hoặc đánh một trùm lâu hơn hai lần `family_fuben_kill_ms`. Không có đường ra giữa chừng: quá lâu thì cứ đánh tiếp; ngã quá nhiều thì
  nằm chờ server đưa ra.
- Tắt giữa lượt thì chơi hết lượt.

`memory()` giữ: tuần, số lượt đã vào, ngày, số lần hẹn hỏng, ngày và sức đánh của lần thua gần nhất. Có số phiên bản ở đầu. Bản 1 chỉ ghi đã thua hay chưa: vẫn đọc được, tính là thua ở ngày đã lưu và
không biết sức. Bot không hỏi NPC số lượt: NPC chỉ trả lời tộc trưởng, bằng câu chữ. Số lượt nhớ sai (đổi máy) thì
NPC từ chối, tính là hẹn hỏng.

### Log

`family_fuben=SEEK until=`, `family_fuben=SQUAD size= near=`, `family_fuben=DISBAND reason= near= misses=`, `family_fuben=REFUSED text=`, `family_fuben=ENTER round= size=`, `family_fuben=BOSS index= hp=`,
`family_fuben=KILL index= seen=`, `family_fuben=DOWN count=`, `family_fuben=LOSE why=dead|slow rate=`, `family_fuben=END killed= minutes= exp= coins= downs=`, `family_fuben=SKIP reason=` (khi lý do đổi),
`family_fuben=WAIT reason=` (ở trong mà đứng yên).

### Tiêu chí xong

`tests/family_fuben_criteria_test.cpp` (hàm thuần), phần `found_cases` của `social/tests/b6_criteria_test.cpp`, `tests/family_fuben_test.cpp` (cổng giả), `gamedata_travel` và
`gamedata_family_fuben_real_config` (dữ liệu):

- Tắt thì không gửi gói nào và không giữ gì; chưa có gia tộc, quá cấp, hết lượt, chưa đo sức thì không đi, có lý do.
- Chỉ tộc trưởng bấm; bốn người thì không bấm; NPC từ chối thì về làm việc khác và không thử quá hai lần một ngày.
- Hạ trùm một, nhặt, trùm hai, nhặt, ra cổng; trùm đã bị người khác hạ thì không đứng chờ mãi.
- Bị đẩy lại giữa đường thì đi tiếp. Chết thì hồi sinh đúng một lần rồi quay lại.
- Khởi động lại trong phó bản thì chơi tiếp, không đếm thêm lượt.
- Config server thật, cả bản trước và sau KiemTheMobile#460: đọc đủ, chỗ trùm và cổng ra đi bộ tới được.

### Để sau

- **Đổi 100 Đồng Tiền Cổ lấy thưởng ở Mã Xuyên Sơn.** Muốn đọc được từ dữ liệu phải thêm vào contract một loại dịch vụ mới (NPC đổi vật phẩm: món nộp, số lượng, món nhận, lựa chọn) và bộ đọc
  script riêng. Mỗi tuần bot được tối đa 200 đồng, đủ đổi hai lần. Chưa làm thì bot giữ đồng trong túi, một ô chứa được 1.000.
- Câu Hồn Ngọc gọi trùm (hơn 118 triệu máu một con); phó bản có cơ quan, hộ vệ.

## Quân doanh (contract KiemTheMobile#396)

Đã cài đặt: hoạt động ở `military_camp.cpp`, hàm thuần ở `military_camp_rules.cpp`, bấm cơ quan ở `scene_touch.hpp`. Hoạt động id `military_camp`, mặc định bật (`activity_military_camp`).

**Server làm gì** (`CopySceneEvents/MilitaryCamp/` sau KiemTheMobile#459, `KT_CopyScenes/MilitaryCamp.xml`; số chỉ để đối chiếu, bot đọc `GameData::military_camp()`):

- Đội trưởng nói chuyện với Trịnh Bát Cô ở Ba Lăng Huyện, chọn một trong ba phó bản: Hậu Sơn Phục Ngưu (3 tầng), Bách Man Sơn (6 tầng), Hải Lăng Vương Mộ (7 tầng). Cả đội phải cùng map, 4 đến
  6 người, ai cũng từ cấp 90 và còn lượt. Mỗi người 4 lượt một ngày, **chung cả ba phó bản**. Lượt trừ cho cả đội lúc vào. Phó bản dài 90 phút; không tốn gì.
- Cấp quái là trung bình cấp cả đội, làm tròn lên. Máu quái là `hp + hp_per_level * cấp`, `hp` có thể âm.
- Mỗi tầng có vài nhiệm vụ, có thứ tự trước sau. Xong hết thì mở cổng sang tầng kế. Xong tầng cuối thì ai đang ở trong được thưởng, 30 giây sau server đưa ra.
- 4 lượt hoàn thành đầu tuần nhận mức chính tuyến, sau đó nhận mức hằng ngày. Mỗi mức có nhiều dòng theo cấp người nhận. Nhiệm vụ trong Hải Lăng còn cho rương.
- Bảng tiến độ (50061) ghi "Tầng i/n" rồi mỗi nhiệm vụ đang làm một dòng. Bot chỉ dựa vào bảng này để biết đang tới đâu.
- Chết thì sống lại ở đầu tầng đang chơi. Rớt mạng rồi đăng nhập lại thì vẫn ở trong. Ra ngoài thì gặp lại Trịnh Bát Cô, chọn đúng phó bản đó là vào tiếp: không cần đội, không mất lượt. Cả đội ra
  ngoài 10 phút thì phó bản bị hủy.
- Nguyên liệu bị thu lại khi vào lần đầu và khi ra. Bị đánh khi đang bấm cơ quan hay hái thì phải bấm lại.
- Cửa ngục ở Hậu Sơn chặn đường thật: bước vào là bị đẩy lùi. Cơ quan ở ngả này mở cửa ngả kia, mở một cửa là tới được trùm. Mở rồi thì server báo cho cả đội và cơ quan biến mất.
- **Dữ liệu cũ** (trước KiemTheMobile#459) chỉ là mẫu, không có NPC mở, không có `RoundsPerDay`: coi như server không có hoạt động này.

### Khi nào đi

`ready` đúng khi đủ mọi điều; thiếu điều nào thì `status().reason` nói rõ.

1. Có `GameData::military_camp()`; đã có giờ máy chủ; đủ cấp; không ở đội khác; túi còn ít nhất một ô trống.
2. Còn lượt hôm nay. `military_camp_choices` không rỗng, với `Hunter::boss_rate`, chưa đo thì `usual_rate`, và đội `military_camp_people` người cùng cấp với mình. Hôm nay hẹn hỏng chưa
   tới `kMilitaryCampMisses` lần.
3. Đang giờ hẹn (`xoyo_meeting` với `military_camp_party_*`), hoặc đã nhận hẹn.

**Chọn phó bản nào:** nhiều thưởng nhất với cấp của đội trưởng và số lượt đã hoàn thành trong tuần (kinh nghiệm, rồi bạc, danh vọng, số rương), trong số phó bản đội qua nổi. Qua nổi là cả hai:

- Tổng máu phải hạ xong trong `kMilitaryCampFightPercent` phần trăm thời gian.
- Quái thường phải hạ (rơi món, hoặc do cơ quan gọi ra): cả đội dồn vào một con thì không quá `hunt_max_kill_ms` (2 phút). Trùm không theo mốc này.

`meeting` như Bí Cảnh. Tắt thì `ready`, `meeting`, `busy` sai, trừ lượt đang chơi.

### Lập đội

Như Bí Cảnh: tới `gate`, `Squad::gather` với `need` là `military_camp_people`: số lớn hơn giữa khóa `military_camp_min_people` (mặc định 5) và `min_members` của server. Ai đứng trong đội
cũng tính, kể cả người chơi thật. Chờ đủ số đó dù server cho đi với 4 người. Đội đủ và mọi người cùng map thì đội trưởng xin vào. Chưa đủ thì không xin; đã đủ mà có người rời trước khi vào thì tan đội, tính là một lần hẹn hỏng. Vào
phó bản rồi thì chơi tiếp dù có người ra. `status().reason` ghi có mấy trên mấy người.

Đội trưởng xin lần lượt từng phó bản trong `military_camp_choices` (tính theo số người và cấp của đội thật). NPC từ chối một phó bản, thường vì có người hết lượt, thì xin phó bản kế; bị từ chối hết thì hỏng một
lần hẹn.

### Trong phó bản

Mỗi nhịp: đọc bảng, lấy nhiệm vụ đang làm đầu tiên theo thứ tự trong file mà mình còn việc, làm việc của loại đó. Mọi bot cùng làm một nhiệm vụ.
Người chơi thật trong đội cũng là một phần của `military_camp_seat`. Họ làm xong phần nào thì bảng của server ghi phần đó, bot không làm lại.

| Loại | Bot làm |
|---|---|
| 1 hái đồ | Hái điểm thấy được; ưu tiên điểm thuộc phần mình (`military_camp_seat`). `each_member`: đủ phần mình thì làm việc khác, không thì hái tới khi bảng báo xong |
| 2 trùm | `HuntGoal` với `special`, `party`. Con phụ (`guards`) không cần hạ, chỉ hạ khi nó cản việc |
| 3 nộp đồ | Một người bấm NPC, chọn lựa chọn thứ nhất. Đội thiếu đồ (có người chết, ra ngoài) thì kiếm thêm ở nhiệm vụ hái đồ hoặc rơi đồ cho món đó rồi nộp lại |
| 4 mở rồi diệt | Bấm cơ quan, rồi hạ hết quái hiện ra |
| 5 hộ tống | Đi sát người được hộ tống, đánh quái cản đường nhưng không rời xa |
| 6 mở theo thứ tự | Bảng ghi "k/n": mở cơ quan thứ k + 1 theo `order`, nhận ra bằng tên |
| 7 mở cơ quan | Bấm cơ quan |
| 8 đoán số | Tới lượt mình (bảng ghi tên) thì bấm NPC, nhập số giữa của khoảng còn lại |
| 9 mở cùng lúc | Mỗi người một cơ quan theo thứ tự role ID, bấm liên tục cho tới khi bảng báo xong. Không cần báo nhau. Có người đứng sẵn ở cơ quan của mình thì sang cơ quan chưa ai đứng |
| 10 mở và giữ | Chia cơ quan theo thứ tự role ID; thấy thánh hỏa thì gỡ trước. Bảng tụt số thì mở lại từ đầu |
| 11 quái rơi đồ | Hạ con có mã `drop` tới khi bảng báo xong. Mình đủ rồi vẫn hạ tiếp, vì server đưa món cho đồng đội còn thiếu. Mỗi người một bãi; một mình hạ quá `hunt_max_kill_ms` thì cả đội dồn vào một con (`military_camp_focus`) |
| 12 đoán số xui | Mỗi lượt (bảng ghi "lượt a/b") nói chuyện với NPC một lần, chọn một trong `choices` số, mỗi người một số theo thứ tự role ID |

- **Cổng và bẫy:** `CampPaths` tính đi thẳng hay phải qua cổng nào. `Mover::avoid` giữ cho mọi đường khác không đi vào cổng, bẫy, cửa đang đóng.
- **Cửa chặn đường:** không có đường tới chỗ cần tới thì bấm cơ quan của một cửa đang đóng. Các cơ quan tới được chia theo thứ tự role ID, nên đội tự tách hai ngả; đi một mình thì mở lần
  lượt. Cửa nào đã mở: theo câu server báo cho cả đội, hoặc tới nơi mà không còn thấy cơ quan. Server báo cửa chưa mở thì coi lại là đóng.
- **Quái quấy:** quái sống ở gần chỗ sắp bấm thì hạ trước, vì bị đánh là hỏng lần bấm.
- **Thua**: ngã quá `revive_per_hour`; quái thường phải hạ mà cả đội dồn vào vẫn quá sức (`Hunter::too_strong`); hoặc không có tiến triển suốt một phần `kMilitaryCampStuckPart` thời gian phó bản.
  Tiến triển là: bảng đổi, trùm hay quái rơi đồ mất máu, mình được thêm món của nhiệm vụ. Thua thì tới Xa Phu trong phó bản (`leave_npc`) mà ra. Không tới được Xa Phu (đã sang tầng sau, cổng
  chỉ có một chiều) thì chơi tiếp tới khi server đưa ra: không có đường ra nào khác.
- **Thua một lần thì đổi hướng**: nhớ phó bản đó và sức đội lúc thua, lần sau đi phó bản khác. Sức đội cao hơn `military_camp_stronger_percent` phần trăm thì đi lại. Đã xong phần mình mà chờ đồng
  đội tới hết giờ kẹt thì cũng ra, nhưng không tính là thua.
- **Bị ra ngoài giữa chừng** (chưa xong, chưa thua, phó bản còn ít nhất `kMilitaryCampReturnMs`): giữ đội, tới `gate` chọn lại đúng phó bản đó, trước mọi lần hẹn mới và không cần đủ người. NPC từ chối
  hoặc không trả lời thì thôi, coi như phó bản đã đóng. Vào lại không tính thêm lượt.
- Tắt giữa lượt thì chơi hết lượt.
- Người vận hành tắt rồi bật lại, hoặc rớt mạng rồi người vận hành bật lại: còn ở trong thì chơi tiếp, ở ngoài thì như mục trên. Bot không tự đăng nhập lại.

`memory()` giữ: tuần và số lượt đã hoàn thành, ngày và số lượt đã vào, số lần hẹn hỏng, phó bản đã thua kèm sức lúc thua, phó bản đang đi dở và lúc nó hết giờ (giờ máy chủ). Có số phiên bản ở đầu.

### Log

`military_camp=SEEK until=`, `military_camp=SQUAD size= leader=`, `military_camp=ASK event=`, `military_camp=REFUSED text=`, `military_camp=DISBAND reason= misses=`, `military_camp=ENTER event= round= size=`,
`military_camp=STAGE index= of=`, `military_camp=TASK stage= id= kind=`, `military_camp=PORTAL index=`, `military_camp=DOWN count=`, `military_camp=LOSE why=dead|stuck|too-strong|teammates power=`, `military_camp=FOCUS monster=`, `military_camp=DOOR index= open=`, `military_camp=PICK round=`, `military_camp=RETURN event=`, `military_camp=GONE reason=`,
`military_camp=END done= stage= minutes= exp= downs=`, `military_camp=SKIP reason=` (khi lý do đổi), `military_camp=WAIT reason=` (ở trong mà đứng yên).

### Tiêu chí xong

`tests/military_camp_criteria_test.cpp`; `tests/military_camp_test.cpp` với cổng giả; `gamedata_military_camp_real_config` và `module_gameplay_military_camp_real_config` trên config thật:

- Tắt thì không gửi gói nào và không giữ gì; chưa đủ cấp, hết lượt, quá sức, túi đầy thì không đi, có lý do.
- Bị từ chối một phó bản thì xin phó bản kế; bị từ chối hết thì về làm việc khác.
- Còn lượt tính chung mọi phó bản, sang ngày thì có lại. Thua một phó bản thì xin phó bản khác.
- Mỗi loại nhiệm vụ một ca, đi tới khi bảng báo xong. Loại 9 với hai bot: hai cơ quan khác nhau.
- Phải qua cổng thì qua; chết thì hồi sinh rồi làm tiếp; kẹt hay ngã quá nhiều thì ra bằng Xa Phu và chỉ vào lại phó bản đó khi đã mạnh hơn.
- Cửa chặn: đường đi không qua cửa đóng; mở cơ quan xong thì đi qua được; một mình vẫn mở được; đồng đội mở thì thôi, không bấm nữa.
- Bị ra ngoài giữa chừng thì vào lại đúng phó bản, không đếm thêm lượt; bị từ chối thì hẹn như thường.
- Khởi động lại trong phó bản thì chơi tiếp, không đếm thêm lượt.
- Config server thật: ba phó bản, mọi nhiệm vụ của mọi tầng tới được bằng đi bộ, cổng và cơ quan mở cửa, kể cả khi bắt đầu từ chỗ sống lại. Dữ liệu cũ: không có hoạt động, không lỗi nạp.

### Để sau

Con phụ của trùm (không cần hạ); cửa ngục ở tầng 2 Hậu Sơn Phục Ngưu (đi vòng được, không cần mở).

## Tranh đoạt lãnh thổ (contract KiemTheMobile#398)

Đã cài đặt: hoạt động ở `guild_war.cpp`, hàm thuần ở `guild_war_rules.cpp`. Hoạt động id `guild_war`, mặc định bật (`activity_guild_war`).

**Server làm gì** (`GameEvents/GuildWarManager/`, `KT_Battle/GuildWarConfig.xml`; số chỉ để đối chiếu, bot đọc `GameData::guild_war()`):

- Thứ Bảy, Chủ nhật 20:00 mở tuyên chiến 5 phút, đánh 50 phút (5 phút cuối là chặng chốt), nhận thưởng 5 phút. GM mở và kết thúc được bất cứ lúc nào; server báo từng pha ở kênh hệ thống.
- Chỉ bang chủ tuyên chiến được, ở Quan Lãnh Thổ (7 thành). Bang chưa có đất thì chọn một tân thủ thôn; chỉ có thôn thì chọn một đất ngoài; có đất ngoài rồi thì không tuyên chiến, được đánh
  mọi đất liền kề. Tuyên chiến xong thì server báo tên đất ở kênh bang.
- Thôn đánh ở map hoang cạnh đó, đất ngoài đánh ngay tại chỗ. Đi bộ vào. Vào map lúc đang đánh thì server đặt chế độ chiến trường, phe là mã bang, gửi 50063 sự kiện 50. Bang không tham chiến thì bị
  khóa kỹ năng.
- Mỗi đất có 6 long trụ. Hạ trụ thì trụ mọc lại, thuộc bang người ra đòn cuối. Bang nhiều điểm nhất được đất; đất chưa có chủ thì phải đang giữ ít nhất 3 trụ lúc hết giờ.
- Chết thì về thành, phải đi bộ lại. Không tốn gì. Thưởng: từng người tự nhận ở Quan Lãnh Thổ, cấp 80, túi trống một ô, phải từng vào trận.

### Khi nào đi

Bot **không** lập bang, không xin vào bang ở đây; việc vào bang do `guild_mode` lo. `ready` đúng khi đủ mọi điều; thiếu điều nào thì `status().reason` nói rõ.

1. Có `GameData::guild_war()`; đã có giờ máy chủ; đang ở trong bang (thẻ 6).
2. Đang trong một pha: giờ mở là lịch (`guild_war_open`) hoặc thông báo của server (`guild_war_notice`), cái sau đúng hơn.
3. Theo pha:
   - `soon`: chỉ bang chủ, để kịp đứng ở Quan Lãnh Thổ lúc mở.
   - `declare`: bang chủ chưa tuyên chiến thì đi tuyên chiến. Ai đã biết đất thì tới đó đứng chờ.
   - `fight`, `last`: đã biết đất của bang, chưa ngã quá nhiều.
   - `award`: đã vào trận, chưa nhận thưởng, đủ cấp, túi trống một ô.

`meeting` bằng `ready`: trận chỉ có vài lần mỗi tuần. `unfinished` khi đang ở map đánh trong giờ đánh. Tắt thì mọi thứ trên sai ngay, kể cả giữa trận.

### Biết đất của bang

- **Bang chủ** bấm Quan Lãnh Thổ, chọn bằng `guild_war_choice` trong những đất hội thoại đưa ra, bỏ đất quá cấp hoặc không có đường tới. Mỗi bang một đất riêng, hết đất trống mới đánh nhau
  (chủ dự án chọn ngày 1/1/2027):
  - Lựa chọn của Quan Lãnh Thổ ghi "tên | Đã tuyên chiến:N", người chơi nào là bang chủ cũng thấy. N khác 0, hoặc 50123 cho thấy bang khác đang giữ đất đó, là đất không còn trống.
  - Không hỏi cùng lúc: bang chờ `guild_war_turn` theo mã bang của mình, muộn nhất 50 giây, rồi mới mở hội thoại. Lượt sau đọc được số của lượt trước.
  - Nhiều đất cùng trống thì chọn theo mã bang. Thứ tự: đất trống chưa thua, đất trống đã từng thua, hết đất trống mới vào đất ít bang nhất (chưa thua trước).
  - Vẫn trùng khi: không còn đất trống; hai bang cùng lượt (mã bang chia 11 cùng số dư) mà mã bang cũng cùng số dư theo số đất trống; bang chủ là người chơi bấm cùng vài giây đó.
- **Thành viên** nghe câu của kênh bang (`guild_war_declared`). Lỡ câu đó thì hỏi 50123: dòng "Tuyên Chiến" mang mã bang mình.
- **Bang có đất ngoài:** 50123 cho biết đất đang giữ; cả bang tới đất đầu tiên có đường trong `guild_war_neighbours`, đất chưa có chủ trước.
  Loại này không tuyên chiến nên hai bang không thấy nhau chọn gì, vẫn có thể gặp nhau.

Đất nằm trong trí nhớ nên khởi động lại giữa trận vẫn biết.

### Trong trận

- Chưa tới giờ đánh thì đứng ở chỗ vừa vào map.
- Hỏi 50150 mỗi hơn 5 giây để biết trụ nào của ai, chọn trụ bằng `guild_war_target`, giao phép ngắn hạn cho `Duelist` với `siege` là mã trụ. Không cần tổ đội: cả bang tự chọn cùng một trụ.
- Tên bang mình lấy từ 50123; thấy tận mắt trụ mang phe của mình thì tin cái thấy.
- Người bang khác lại gần thì đánh người trước (`combat/AGENTS.md`, "Đánh công trình").
- Ở trong map lúc đang đánh hơn 35 giây mà server không đặt chế độ chiến trường: bang không tham chiến ở đây, thôi trận này.
- **Ngã:** Sống sót hồi sinh ở thành, rồi đi lại. Ngã tới `revive_per_hour` trừ một lần thì thôi đánh, chờ nhận thưởng: thêm một lần nữa là Sống sót bắt nghỉ, lỡ giờ nhận.
- **Hết trận:** tới Quan Lãnh Thổ gần nhất, nhận thưởng. Hội thoại nói bang có chiếm được hay giữ được đất không.
- **Thua thì đổi hướng:** đất đã tuyên chiến mà không chiếm được thì lần sau bang chủ chọn đất khác cùng mức (cùng trống, hoặc cùng số bang). Không có thì vẫn chọn lại đất đó. Đất liền kề thì xoay theo ngày.

`memory()` giữ: giờ mở, đất, đã vào trận, đã nhận thưởng, thắng hay thua, số lần ngã, các đất đã thua. Có số phiên bản ở đầu.

### Log

`guild_war=OPEN at= by=schedule|server`, `guild_war=DECLARE map= rivals=`, `guild_war=REFUSED text=`, `guild_war=LAND map= by=chat|board|near`, `guild_war=ENTER map=`, `guild_war=TARGET x= y= hold= mine= of=`,
`guild_war=DOWN count=`, `guild_war=AWARD text=`, `guild_war=END map= won= entered= downs=`, `guild_war=SKIP reason=` (khi lý do đổi).

### Tiêu chí xong

`tests/guild_war_criteria_test.cpp`; `tests/guild_war_test.cpp` với cổng giả; ca `sieges` của `module_gameplay_combat_duel`; `gamedata_guild_war_real_config` trên config thật:

- Tắt, chưa có bang, chưa tới giờ, bang chưa tuyên chiến: không gửi gói nào, không giữ gì, có lý do.
- Bang chủ tuyên chiến đúng một lần, bằng đúng lựa chọn hội thoại đưa ra; thua thì lần sau chọn đất khác.
- Thành viên nghe kênh bang thì tới đúng map đánh; khởi động lại vẫn nhớ. Người chơi khác gõ câu giống vậy thì không tin.
- Hai bang bot chọn hai đất khác nhau. Hết đất trống thì mới gặp nhau ở cùng một đất và đánh nhau được; hết trận thì không còn đòn nào.
- Ngã thì về rồi đi lại; hết trận thì nhận thưởng một lần.
- Config server thật: đất nào cũng có ít nhất 3 trụ đi tới được. Không có file thì không có hoạt động, không lỗi nạp.

### Để sau

Giữ đất đang có khi bang khác tới đánh; mua trang bị danh vọng lãnh thổ; đánh trùm của trận.

## Đi giúp người khác (contract KiemTheMobile#468)

Đã cài đặt (`help.cpp`). Hoạt động id `help` (`contracts::help_activity`), bật bằng `help_go`, không nằm trong `activity_order`. Hàm thuần ở `contract/help.hpp`. Nghe và hiểu câu nhờ là việc của `HelpDesk`
(`social/AGENTS.md`, "Nhờ giúp, đi giúp qua chat"). Người nhờ là bot hay người chơi thì làm như nhau.

### Khi nào đi

`ready` đúng khi có lời nhờ trong `HelpDesk::calls` mà `help_verdict` ra `go` hoặc `ask_place`. Nhiều lời thì lấy lời ở gần nhất, rồi tới lời cũ nhất.

1. **Đang rảnh:** chỉ farm hoặc đứng không, không ở đội nào, đủ bình và thức ăn. Đang làm việc của mình thì không bỏ dở, không trả lời.
2. **Chưa quá lượt:** `help_per_person_hour` lần cho một người, `kHelpPerHour` lần cho mọi người, trong một giờ.
3. **Chỗ đó tới được:** có đường đi bình thường, không quá `help_max_hops` lần đổi map, không phải phụ bản, cho phép tổ đội, đủ cấp vào. Chiến trường, đấu trường không có đường nên tự bị loại.
4. **Vừa sức:** quái thường của map và cấp ghi trong lời nhờ không cao hơn cấp mình quá `route_danger_margin`. Map người chơi được đánh nhau vẫn đi, vì hầu hết map ngoài trời đều vậy.

### Một chuyến

1. `HelpDesk::answer`: tới lượt thì nói nhận lời rồi mới đi. Nghe đủ người khác đã nhận thì thôi.
2. Chưa biết chỗ thì câu trả lời hỏi luôn vị trí. Người đó gửi vị trí trong `kHelpOpenMs` thì đi, không thì quên lời đó.
3. Tới nơi, tìm người đúng tên trong những người đang thấy. Người đó có đội còn chỗ thì xin vào đội (đội đầy thì không xin: đơn tới đội đầy được hiểu là của người chơi, KiemTheMobile#467); chưa có đội thì chờ được mời 20 giây, rồi tự lập đội và mời (`SquadGoal::only`).
4. Vào đội rồi mới đánh, để không cướp quái. Đánh con người nhờ đang đánh (`help_target`); người đó đứng yên quá 15 giây thì đánh con nhiều máu nhất gần họ. Đi theo người đó trong cùng map, cách
   không quá `follow_distance`; không theo sang map khác.
5. Rời đội theo `help_end`. Trước khi rời nói ở kênh đội: "Mình đi nhé, cần thì gọi lại."

### Chống lợi dụng

- Ngã một lần khi đang giúp ai thì rời đội ngay, một ngày không giúp người đó nữa.
- Không đánh người, kể cả khi bị đánh. Không giao dịch, không cho đồ, không nhặt đồ của người nhờ: `Looter` chỉ nhặt phần server chia cho mình.
- Không làm gì khác theo lời chat: câu nhờ chỉ kéo bot tới một chỗ và đánh quái quanh đó.
- Đi quá `kHelpTravelMs`, tới nơi không được vào đội trong `kHelpJoinMs`, người nhờ sang map khác hoặc ở lâu quá `help_max_ms` thì về. Lần đó vẫn tính vào số lượt.
- `memory()` giữ: những lần đã giúp trong một ngày, nên khởi động lại không có thêm lượt.

### Log

`help=CALL who= channel= map= verdict=`, `help=GO who= map= hops=`, `help=ARRIVE who=`, `help=JOIN who= team=`, `help=FIGHT monster= actor=`, `help=END who= reason= minutes= kills=`. `CALL` ghi mỗi khi kết luận về một người đổi;
`verdict=busy` thì xem dòng `activity=` gần nhất để biết bot đang làm gì. Thêm `help=SKIP monster= reason=` khi `Hunter` không nhận con đó.

### Cách cài

- Đã nhận lời mà chờ vị trí thì không nhận thêm ai trong `kHelpOpenMs`.
- Mình phải lập đội giúp thì nhường đội trưởng cho người nhờ ngay khi họ vào, để họ tự nhận thêm người.
- Một con không mất máu suốt 30 giây, hoặc `Hunter` không nhận, thì bỏ con đó một phút.
- Nhật ký chuyến: `reason=` theo `HelpEnd`, thêm `no-way` (Mover không tìm được đường), `no-squad` (Squad không nhận), `disconnected`.

### Tiêu chí xong

`tests/help_criteria_test.cpp`; `tests/help_test.cpp` với cổng giả: người chơi gõ "giúp mình với" kèm vị trí thì bot trả lời, tới, vào đội, đánh đúng con, rồi rời; không có vị trí thì hỏi; đang làm
nhiệm vụ thì im lặng; ngã thì không quay lại; tắt `help_go` thì không trả lời ai.

### Để sau

Giúp việc khác ngoài đánh quái (hái hộ, hộ tống, dẫn đường); hiểu tên map viết bằng chữ; đi cùng người chơi rủ đi Tiêu Dao Cốc, Bí Cảnh.

## Thiên Võ Đường (contract KiemTheMobile#517)

Đã cài đặt ở `dojo.cpp`, `dojo_rules.cpp`. Hoạt động id `dojo`, mặc định bật (`activity_dojo`). Hàm thuần ở `contract/dojo.hpp`. Kịch bản ở `Config/KT_Activity/Dojo.xml`, đọc qua `GameData::dojo()`.

**Server làm gì** (`GameEvents/Dojo/`, PR KiemTheMobile.GameServer#88):

- Nhân vật mới không có nhiệm vụ chính mà vào chuỗi 10 chặng: chọn phái để thử, đánh mộc nhân, đánh võ sư, cứu làng, hạ trùm, rồi bái sư.
- Gói 50155 là trạng thái đầy đủ. Server gửi lúc vào game (trước gói 106) và sau mỗi thay đổi. Client gửi `"action:phái:nhánh"`.
- Đang thử thì role mang phái, nhánh, chiêu và đồ cho mượn. Server không cho nhận nhiệm vụ, không cho vào phái thật.
- Quái của chuỗi chỉ chủ nhân thấy và đánh được.

### Khi nào chạy

- `ready` khi có `GameData::dojo()`, khóa bật, và gói 50155 gần nhất có `stage > 0`. Không đoán từ cấp. Thiếu một điều thì bot chơi như cũ.
- Khi đó đây là việc duy nhất. Bộ não dừng mọi việc khác, xem `gameplay/AGENTS.md`, mục cùng tên.
- Không nằm trong `activity_order`. `unfinished` đúng suốt chuỗi. Không có `memory()`: vào lại game thì làm tiếp theo gói của server.
- **Tắt khóa giữa chuỗi:** bot đứng yên, chỉ Sống sót chạy. Lý do trên dashboard: "đang ở Thiên Võ Đường nhưng hoạt động này đang tắt". Bật lại thì làm tiếp.

### Chọn phái

1. `dojo_kits` lọc các bộ server sẽ nhận. `Builder::rank` xếp theo `build_faction`, `build_branch`, `build_branch_auto`. Lấy bộ đầu tiên.
2. Phái chỉ định không hợp giới tính hoặc không có trong `Kits` thì lấy bộ kế tiếp, ghi log.
3. Server từ chối (`refusal` có chữ) thì chờ `kDojoRetryMs` rồi xin lại. Đủ `kDojoTries` lần thì sang bộ kế tiếp; hết danh sách thì vòng lại đầu. Không đổi bộ ngay vì server cũng từ chối
   khi bot đang gục hoặc vừa đánh xong.
4. Đã có `faction`, `route` trong gói thì giữ suốt chuỗi và bái sư đúng bộ đó. Lúc bái sư bị từ chối thì chỉ xin lại, không đổi phái: lý do thường là túi đầy.

### Từng bước

Mỗi nhịp gọi `dojo_task`:

| Việc | Bot làm |
|---|---|
| `choose`, `join` | Gửi `1:phái:nhánh` hoặc `3:phái:nhánh`, chờ gói 50155 mới tới `reply_ms` |
| `go` | Gửi `2:0:0`. Server đổi map bằng 162, trả lời qua `ServerTrip`. Không tự đi bộ sang map khác |
| `kill` (cả cứu dân) | Giao Hunter con của `dojo_prey`: `areas` là chỗ đứng, `special = true` để luật quá sức không bỏ việc. Có gói mới hoặc thấy quái khác thì tính lại |
| `reach` | Mover tới `step.at`, cách không quá `step.radius` |
| `wait` | Chờ gói sau |
| `unknown` | `Dojo.xml` của bot khác của server: ghi `MISMATCH`, đứng yên, báo lý do |

- Chưa thấy con nào thì giao chỗ `x`, `y` của gói cho Hunter trước, vì server chỉ vào cạnh con còn sống gần nhất. Tới nơi vẫn không thấy, hoặc đang kẹt, thì giao mọi chỗ đứng.
- `HuntGoal::kills` để 0: số đã hạ lấy từ `done` của gói, không lấy từ Hunter: võ sư chỉ đánh tới 10% máu rồi biến mất, không chết.
- Mỗi yêu cầu là một ý định trong nhật ký: `dojo.choose`, `dojo.go`, `dojo.join`, `dojo.map`, `dojo.revive`.
- **Đòn báo trước:** Hunter tự né, xem `combat/AGENTS.md`, "Đòn báo trước".

### Gục và kẹt

- **Gục:** hoạt động bấm hồi sinh bằng `ServerTrip::revive`, như Bí Cảnh. Sống sót chỉ biết về thành, còn ở đây server cho đứng dậy ngay trong map. `revive_per_hour` không áp dụng.
  Khóa `revive` tắt thì nằm chờ và báo lý do.
- **Kẹt:** `stage`, `done`, map không đổi suốt `kDojoStuckMs` thì ghi `STUCK` kèm việc đang làm và lý do của Hunter hoặc Mover, đưa lên `status().reason`, hỏi lại trạng thái bằng `0:0:0`, rồi
  làm lại. Còn kẹt thì cứ mỗi `kDojoStuckMs` lặp lại một lần. Không bao giờ bỏ chuỗi.
- Bản đồ riêng hết giờ thì server đưa về võ đường và gửi `next = 2`: bấm `go` như thường.

### Sau bái sư

`stage = 0`: hoạt động hết việc. Server báo nhiệm vụ chính trước `NextTask` là đã xong (gói 125 rồi 139), nên chính tuyến tự thấy `NextTask`. Chiêu thử yếu dần theo `fade`.

### Log

`dojo=ENTER stage= done=`, `dojo=CHOOSE faction= route= wanted=`, `dojo=STAGE stage= done= total= title=`, `dojo=GO map=`, `dojo=DOWN stage= count=`, `dojo=REFUSED action= text=`,
`dojo=STUCK stage= done= map= job= reason=`, `dojo=MISMATCH stage= total=`, `dojo=JOIN faction= route=`, `dojo=DONE fade=`, `dojo=SKIP reason=` (khi lý do đổi). Né vệt: `main-hunt=DODGE` của Hunter.

### Phải làm thêm

- `libs/gametypes`: `load_dojo`. Session: giải mã 50155, trường 6, 7 của 50050 (`src/session/AGENTS.md`).
- Combat: né đòn, chi phí chiêu thử. Build: `rank`. Bộ não và `joined_faction()`: `gameplay/AGENTS.md`.

### Tiêu chí xong

Ba file `tests/dojo_criteria_test.cpp` ở `activities`, `build`, `combat`. Với cổng giả, `tests/dojo_test.cpp`; trong bộ não, `../tests/dojo_brain_test.cpp`; config thật, `tests/dojo_real_config_test.cpp`:

- Không có `Dojo.xml`, `Enable="false"`, hoặc chưa có gói 50155: không gửi gói nào, các việc khác chạy như cũ.
- Đi hết 10 chặng theo gói giả; mỗi yêu cầu gửi một lần cho tới khi có trả lời; bái sư đúng phái đã chọn.
- Trong chuỗi: không gói nhận nhiệm vụ, vào phái, mua, bán, mặc, cường hóa, tổ đội.
- Bị từ chối đủ số lần thì xin bộ kế tiếp. Rớt mạng giữa chặng 5 thì vào lại đánh nốt phần còn lại.
- Gục quá `revive_per_hour` lần vẫn đứng dậy đánh tiếp. Không tiến triển thì có `STUCK` và lý do.
- Tắt khóa giữa chuỗi: đứng yên, có lý do; bật lại thì làm tiếp.
- Config server thật: mọi `Kit` có trong `Faction.xml`, mọi chỗ đứng đi tới được từ chỗ vào map.
- Chạy thật trên server thử: một bot nam, một bot nữ đi từ tạo nhân vật tới khi nhận `NextTask`.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/activities/*
- src/gameplay/pvp/eligibility.hpp (đã dời sang `pvp_eligibility.hpp`)

## Build và test riêng

- Target `ktmbot_gameplay_activities` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_activities` chạy test trong `tests/` của module.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
