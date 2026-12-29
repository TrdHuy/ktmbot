# Module `src/gameplay/activities`

Trạng thái: đã chuyển

## Làm gì

Danh sách hoạt động game, điều kiện tham gia từ config server, và luật chọn hoạt động theo thứ tự ưu tiên của người vận hành. Các hoạt động ngoài chính tuyến là module con sau này.

## Contract cung cấp

`choose_activity(...)` thuần, không gửi gói. Cài đặt ở `choose_activity.cpp` (target `ktmbot_gameplay_activities`); worker và test gameplay link target này.

`contract/train.hpp`: hoạt động farm quái, xem mục dưới. Đã cài đặt ở `train.cpp`; bộ não chỉ chọn khi `contracts::fallback_activity.implemented` đúng.

`contract/gifts.hpp`: người nhận quà hằng ngày, xem mục cùng tên. Đã cài đặt ở `gifts.cpp`.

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
- Mover không tới được: `avoid` một giờ.
- Chết `weak_deaths` lần trong `weak_deaths_window_ms`: chỉ chọn quái cấp thấp hơn (`max_monster`), tới khi `power_mark` đổi.
- Không còn bãi nào: `ready` sai trong 10 phút, bot về thành đứng như luật cũ.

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
