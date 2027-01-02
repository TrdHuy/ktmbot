# Module `src/gameplay/social`

Trạng thái: đã chuyển

## Làm gì

Tổ đội: tạo, mời, nhận lời, rời đội, chat theo luật. Contract B6: đi theo đội trưởng, vào/rời gia tộc, nhận lời chiêu
mộ và rời bang hội theo config hành vi.

## Contract cung cấp

`make_party(data, ports)` trả `Capability` của tổ đội; `make_follower(data, {mover, entry})` trả `Follower`;
`make_clan(data)` trả `Capability` của gia tộc và bang hội; `make_squad(data)` trả `Squad` (`contract/social.hpp`).

Config hành vi (contract `config/README.md`): Capability override `set_behavior_config` và đọc ở mỗi nhịp
`party_mode` (`off`, `lead`, `join`) và `party_partner` (tên nhân vật đồng đội, tối đa 5). `off` thì `tick` trả
`idle`, không gửi gì. Chưa nhận config thì `tick` trả `failed`.

`Ports::rules_dir` khác rỗng: lane QA cô lập như cũ (`party.txt`, `chat.txt`, tùy chọn `party-leave.txt`), dữ liệu
triển khai do nơi dựng truyền vào, không phải khóa hành vi. `lead`/`join` mà `party_partner` rỗng hoặc luật trong thư
mục sai thì `tick` trả `failed`, `status().reason` nêu rõ. Đổi `party_mode`/`party_partner` giữa chừng chỉ có hiệu lực ở
phiên tổ đội sau (lần `interrupted` kế tiếp), vì `PartySession` giữ đối tác của đội đang lập. `rules_dir` rỗng: chế độ
thật, mục "Tổ đội thật" bên dưới (contract B6).

## Contract B6: đi theo đội trưởng, gia tộc, bang hội

### Khảo sát (server `ktmbot-gs/GameServer/KiemThe` `c0f5a92`, GameDB `kiemthe-linux/GameDBServer` `2a977bc`, client `kiemthe-linux/Client` `fdc42ff`, config `ktmbot-qa/bundle/resources`)

| Câu hỏi | Kết quả | Dẫn chứng |
|---|---|---|
| Client có chế độ theo đội trưởng không | Không. `KTLeaderMovingManager` là di chuyển của chính nhân vật mình điều khiển ("Leader" là nhân vật của mình): `ChaseTarget` cứ 0,2 s bước về phía một sprite tới khi trong `distance`, dùng khi đi tới tầm kỹ năng. Auto đánh chỉ tự mời người đứng gần vào đội, không đi theo ai | Client `Assets/Scripts/FSPlay/KiemVu/Logic/KTLeaderMovingManager.cs:50-117`; `Control/Component/Skill/SkillManager_UseSkill.cs:575`; `Logic/AutoFight/KTAutoFightManager_Team.cs:19-51` |
| Thành viên biết đội trưởng ở đâu | Server gửi 50023 cho từng thành viên mỗi 5 s: RoleID, MapCode, PosX, PosY, HP, MaxHP, ảnh, phái của mọi người trong đội. Khác map hoặc khác phụ bản thì PosX, PosY, HP = -1 nhưng MapCode vẫn là map thật. Cùng màn hình thì thấy thực thể người chơi (ktmcore `World::character.peers`, thẻ 12, 13, 14) | `Network/KT_TCPHandler_Team.cs:1029-1065`; `Core/Player/KPlayer_Events.cs:77, 593-605`; ktmcore `src/session/social_frames.cpp:89-98`, `src/protocol/team.cpp:151-166` |
| Đội trưởng qua cổng, Xa Phu | Đội giữ nguyên khi đổi map (`OnPreChangeMap` không đụng đội). Vào map `AllowTeam = false` thì server tự cho rời đội. Server không kéo thành viên theo: người chơi tự đi tới map đó | `Core/Player/KPlayer_Events.cs:797-829, 855-858` |
| Đội trưởng rời đội, thoát game | Thoát game thì rời đội. Đội trưởng rời thì người đầu tiên còn lại lên đội trưởng, server gửi 50022 cho cả đội | `Logic/Core/KTLogic.cs:889-893`; `Core/Player/KPlayer_Events.cs:611-660` |
| Chia kinh nghiệm | Thành viên cùng map, trong 2000 quanh quái chết, còn sống mới được chia. Kinh nghiệm quái nhân (100 + số người) / 100, lấy 90 %; người dứt điểm nhận cả phần đó, người khác 60 % (`KD_MAX_TEAMATE_EXP_SHARE`). Tiến độ nhiệm vụ giết quái (`TaskTypes.KillMonster`) cũng tính cho những người này | `Core/Monster/MonsterDeadHelper.cs:697-765`; `KTGlobal.cs:97` |
| Chia đồ rơi | Gói rơi ghi đội của người giết; mọi thành viên đội đó nhặt được, người ngoài phải chờ hết thời gian thuộc về | `Core/Item/GoodsPackManager.cs:496-519` |
| Quyền đội theo map | Bảy cờ trong thẻ `<Team>` của `MapConfig/<map>/MapSetting.xml`; server kiểm từng gói. 292/292 map của config QA có thẻ này. Đội tối đa 6 người | `Logic/Map/GameMap.cs:375-381`; `Network/KT_TCPHandler_Team.cs:68, 154, 172, 276, 338, 457`; `Logic/Manager/Player/Features/KTTeamManager.cs:17` |
| Tạo gia tộc | Cấp ≥ 30, đã vào phái, chưa có gia tộc, có 1 bạc (chú thích ghi 100000 nhưng code kiểm 1), tên 6–18 ký tự chữ/số không khoảng trắng | `Network/KT_TCPHandler_Family.cs:58-113`; `Utils.cs:143-149` |
| Vào gia tộc | 50085 `roleID` trả danh sách `FamilyInfo` (mã, tên, tộc trưởng, điểm, ..., số thành viên, tên bang). 50083 `roleID:familyID` chỉ là đơn xin; server trả 50083 `0` khi nhận đơn, `-1` đã xin rồi, `-5` đầy. Tộc trưởng hoặc tộc phó duyệt bằng 50090. Tối đa 30 người. Không có điều kiện cấp. Gia tộc đã ở trong bang thì người mới vào luôn bang | `Network/KT_TCPHandler_Family.cs:185-272, 1055-1150`; GameDB `Logic/FamilyLogic/FamilyModel.cs:134-170`, `Family_RequestJoin.cs:12, 50, 162` |
| Rời gia tộc | 50091 `roleID:familyID`. Server đặt gia tộc và bang của role về 0. Server và GameDB không chặn tộc trưởng (gia tộc mất tộc trưởng); ktmcore chặn tộc trưởng và đòi đã mở bảng gia tộc (50092) | `Network/KT_TCPHandler_Family.cs:1219-1290`; GameDB `Server/Network/KT_TCPHandler_Family.cs:579-610`; ktmcore `src/protocol/family.cpp:117-123` |
| Tạo bang | Tộc trưởng, cấp ≥ 30, đã vào phái, 1 bạc (chú thích 1000000), tên 6–18 ký tự | `Network/KT_TCPHandler_Guild.cs:66-117` |
| Vào bang | Bang tính theo gia tộc. Bang chủ mời tộc trưởng (50118 tới tộc trưởng: `roleID:tên:guildID:tênBang`), tộc trưởng trả 50119 `1:bangChủ:guildID:familyID:roleID`; hoặc tộc trưởng xin (50116 tới bang chủ đang online), bang chủ trả 50117. Vào thì mọi người đang online của gia tộc vào bang | `Network/KT_TCPHandler_Guild.cs:1855-1955, 2130-2310`; client `Network/KT_TCPHandler_Guild.cs:556, 603, 663` |
| Rời bang | Chỉ tộc trưởng không phải bang chủ đưa cả gia tộc rời bang: 50121, thân là `guildID`. 50112 là **giải tán bang** của bang chủ, không phải rời. Thành viên thường chỉ rời bang bằng cách rời gia tộc | server `Network/KT_TCPHandler_Guild.cs:1369-1460, 1486-1595`; client `Network/KT_TCPHandler_Guild.cs:431-436` |
| Phí | Vào, rời gia tộc và bang không tốn tiền. Tạo gia tộc, tạo bang 1 bạc | như trên |
| Báo đổi gia tộc, bang | 50122 `roleID:guildID:guildRank:familyID:familyRank:office` tới mọi người trong 9 ô quanh role; ktmcore ghi vào thẻ 6, 38, 8, 39 của role. RoleData lúc vào game cũng có thẻ 6 (bang), 8 (gia tộc), 38, 39 (chức); không có tên gia tộc | `Network/KT_TCPHandler_RoleFightProperties.cs:434-447`; `Network/Data/Role/RoleData.cs:45-58, 237-244`; ktmcore `src/state/updates.cpp:58-74` |

Lỗi có sẵn phát hiện khi khảo sát: `core_adapter.hpp` `encode_guild_leave` gửi 50112 (giải tán bang). Contract B6 cấm
50112; đã sửa thành 50121.

### Tổ đội thật (`rules_dir` rỗng)

Bộ não dựng `make_party(data, {""})`. Mỗi nhịp đọc `party_mode`, `party_partner`, `social_retry_ms`, `reply_ms`.

- Quyền của map đang đứng: `GameData::map(id)->team` (thẻ `<Team>` của MapSetting.xml). Không có GameData hoặc map thì
  không thao tác đội. Không đọc `party.txt`, không chat, không có tín hiệu xong việc.
- `lead`:
  - chưa có đội và `team.create`: gửi 50017 (ý định trước khi gửi), xác nhận khi bảng đội có mình là đội trưởng;
  - là đội trưởng và `team.invite`: mời từng tên trong `party_partner` chưa có trong đội, đang thấy trong
    `World::character.peers` cùng map (như người chơi bấm vào nhân vật để mời), đội chưa đủ 6 người
    (`KTTeamManager.MaxTeamSize`, luật server ghi kèm dòng). Mỗi lúc một ý định. Người đó vào đội thì `confirmed`;
    không vào trong `reply_ms` thì đóng `rejected` (bảng đội server không đổi; nhật ký ý định không ghi được
    `timed_out`) và không mời lại người đó trước `social_retry_ms`;
  - đang ở đội của người khác: không làm gì, không tự rời.
- `join`: chưa có đội, nhận lời mời (50016 tới) của người có tên trong `party_partner`, `team.join` thì gửi 50018
  đúng `serial` của lời mời; xác nhận khi bảng đội có mình. Lời mời của người khác: không gửi gì (như người chơi
  không bấm).
- `party_partner` rỗng mà `party_mode` khác `off`: `idle`, `status().reason` "party_mode <mode> cần party_partner",
  không `failed` (bộ não vẫn chơi tiếp).
- Không bao giờ gửi 50025 (rời đội) ở chế độ thật, kể cả khi `party_mode` đổi về `off`.
- Mất kết nối khi ý định đang chờ: đóng `indeterminate`, không gửi lại; phiên sau đọc lại bảng đội rồi làm tiếp (không
  `failed` như lane QA).
- Log: `party=CREATE|INVITE|ACCEPT role= target= team=`, `party=CONFIRMED kind= team= members=`,
  `party=TIMEOUT kind= target=`, `party=SKIP reason=`.

### Đi theo đội trưởng (`make_follower`)

Khóa: `follow_leader`, `follow_distance`, `follow_cross_map`, `social_retry_ms`. Vị trí đội trưởng: thực thể trong
`World::character.peers` (thẻ 12, 13, 14) nếu đang thấy, không thì dòng của đội trưởng trong bảng đội (`World::team`,
cập nhật bởi 50018/50020 và 50023). Tọa độ < 0 là chưa biết.

- `following(io)` như comment trong `contract/social.hpp`. Không đổi trạng thái.
- `tick` khi `following`:
  - cùng map, xa hơn `follow_distance`: `mover.go({map, vị trí đội trưởng, follow_distance, "task=0 purpose=follow
    leader=<id>"})` rồi tick Mover như Looter. Mover đang đi mà đội trưởng đã lệch đích cũ quá `follow_distance` thì
    `go` lại với vị trí mới (Mover đổi đích như client đuổi mục tiêu, contract `di-nhu-client` #87/#88); lệch ít hơn
    thì để Mover đi tiếp. Trong `follow_distance` thì không gửi gì, trả `idle`;
  - khác map: `entry(map của bot, vị trí bot, map đội trưởng, cấp bot)`; có điểm thì `mover.go({map đội trưởng, điểm,
    follow_distance, ...})`, Mover tự lập đường qua cổng, Xa Phu theo `route_*`. Tới map đó thì nhận vị trí qua 50023
    (tối đa 5 s) và theo như cùng map. `entry` trả `nullopt` hoặc `go` trả false: log `follow=WAIT reason=no-route`,
    không theo tới khi qua `social_retry_ms` (bộ não chạy lại hoạt động của bot trong lúc đó);
  - Mover `failed` thì Follower `failed` với lý do của Mover; Mover dừng mà chưa tới (không có đường trong map) thì
    như `no-route`.
- Thôi theo (`follow_leader` tắt, rời đội, đội trưởng đổi, đội trưởng sang phụ bản...) mà Mover đang đi theo lệnh
  của Follower thì `mover.cancel()` một lần, log `follow=STOP reason=`.
- Mover từ chối đích mới vì còn dở bước đi của chính Follower (đội trưởng sang map khác): cancel, tick tới khi Mover dừng hẳn, rồi
  đi tiếp ngay. Không bao giờ bỏ mặc bước đi dở: ý định đi sẽ treo và chặn mọi việc sau của bot.
- Không đánh quái, không nhặt đồ, không gửi gói nào ngoài qua Mover. Không bao giờ gửi 112, 107 trực tiếp.
- Log: `follow=START leader= map=`, `follow=MOVE leader= map= x= y= dist=`, `follow=MAP from= to= leader=`,
  `follow=WAIT reason=`, `follow=STOP reason=`.

### Gia tộc và bang hội (`make_clan`)

Khóa: `family_mode`, `family_name`, `family_member`, `guild_mode`, `guild_name`, `social_retry_ms`, `reply_ms`. Mỗi lúc một ý định,
ghi nhật ký trước khi gửi (`io.start`), thân gói do ktmcore dựng (`World::family`, `World::guild`, `core_adapter.hpp`).
Trạng thái lấy từ role: thẻ 8 (gia tộc), 39 (chức gia tộc, 1 = tộc trưởng), 6 (bang), 38 (chức bang, 1 = bang chủ).

- `family_mode = join`, `family_name = [tên]`:
  1. Chưa có danh sách: gửi 50085 (`Family::list_packet`), chờ trả lời trong `reply_ms`.
  2. Tìm dòng có tên đúng `family_name` (so nguyên văn). Không có: log `family=SKIP reason=not-found name=`, chờ
     `social_retry_ms` rồi xin lại danh sách. Không có tên nào trong config: `idle`, lý do "family_mode join cần
     family_name".
  3. Role đã ở gia tộc đó (thẻ 8 = mã tìm được): xong, không gửi gì. Ở gia tộc khác: không tự rời, log
     `family=SKIP reason=other-family`.
  4. Chưa có gia tộc: gửi 50083 (`Family::join`); server trả 50083 `0` thì đóng `confirmed` (đơn đã nhận), log
     `family=APPLY id= name=`; `-1` (đã xin) cũng là đơn đang chờ; số âm khác thì `rejected`. Không trả lời trong
     `reply_ms`: `rejected` (như lời mời đội). Chưa được duyệt thì xin lại sau `social_retry_ms` (server bỏ đơn trùng).
  5. Thẻ 8 đổi thành mã đó (50122 hoặc RoleData phiên sau): log `family=JOINED id=`.
- `family_mode = found` (KiemTheMobile#395, mặc định; `family_name` rỗng thì không làm gì): như `join`, thêm:
  1. Tên không có trong danh sách của server, cấp ≥ 30, đã vào phái: gửi 50082 (`Family::create`). Trả lời `0`: `confirmed`, log `family=CREATE name=`. `-1` là tên đã có (bot khác vừa lập
     trước): `rejected`, xin lại danh sách ngay rồi xin vào. Vì vậy nhiều bot cùng lập một tên cũng chỉ ra một gia tộc. Số âm khác: `rejected`, log
     `family=SKIP reason=create-refused reply=`, một giờ sau mới thử lại. Server có thể trả số kèm dấu nháy đơn ở cuối.
  2. Cấp 30 và 1 bạc chỉ có trong code server (`KT_TCPHandler_Family.cs:58-114`).
  3. Lập xong thì xin danh sách mới ngay để biết mã gia tộc rồi mở bảng duyệt đơn. Danh sách mất khi đổi map cũng xin lại (KiemTheMobile#487).
- **Duyệt đơn** (KiemTheMobile#395), khi `family_mode` là `join` hoặc `found`, bot đang ở đúng gia tộc `family_name`, là tộc trưởng hoặc tộc phó (thẻ 39 là 1, 2), và còn tên trong
  `family_member` chưa ở trong gia tộc: mở bảng gia tộc (50092), đồng ý từng đơn của người có tên, trừ đơn của chính mình (50090, `Family::manage(admit)`), mỗi lúc một ý định. Trả lời `200:role:...` là
  `confirmed`, log `family=ADMIT role=`; server im lặng (đơn đã hủy, gia tộc đầy) là `rejected`. 5 phút hỏi lại bảng một lần. Mọi tên đã vào thì thôi hỏi. Đơn của người khác để nguyên,
  không từ chối. Không cần 'mời': server không có gói mời vào gia tộc, người muốn vào phải tự xin.
- `family_mode = leave`: có gia tộc và không phải tộc trưởng: mở bảng gia tộc (50092, `Family::open`), nhận bảng rồi
  gửi 50091 (`Family::manage(quit)`); `confirmed` khi thẻ 8 về 0, log `family=LEFT id=`. Tộc trưởng: không gửi gì,
  `family=SKIP reason=master`.
- `guild_mode = accept`, `guild_name = [tên]`: bot là tộc trưởng (thẻ 39 = 1), gia tộc chưa có bang (thẻ 6 = 0). Nhận
  50118 mà tên bang đúng `guild_name` thì trả 50119 đồng ý (`Guild::answer`, `encode_guild_reply`); `confirmed` khi thẻ
  6 thành mã bang trong lời mời, log `guild=JOINED id=`. Lời mời của bang khác: không gửi gì. Không phải tộc trưởng:
  không gửi gì, `guild=SKIP reason=not-family-master` (thành viên vào bang theo gia tộc).
- `guild_mode = leave`: bot là tộc trưởng, có bang, không phải bang chủ (thẻ 38 khác 1): mở thông tin bang (50101) rồi
  gửi 50121 thân `guildID` (`Guild::request(quit)`); `confirmed` khi thẻ 6 về 0, log `guild=LEFT id=`. Bang chủ hoặc
  không phải tộc trưởng: không gửi gì, `guild=SKIP reason=`.
- Cấm: 50086 (giải tán gia tộc), 50100 (tạo bang), 50112 (giải tán bang), 50084, 50089, 50103, 50104, 50117 (quản lý). 50082 (tạo gia tộc) và 50090 (duyệt đơn) trước đây cũng cấm;
  KiemTheMobile#395 cho phép đúng hai trường hợp ở trên, và chỉ gửi 50090 để đồng ý. Lỗi cổng gửi: `indeterminate`, không gửi lại; mất kết nối: như tổ đội thật.

### Tiêu chí xong (đạt, chạy ở mọi lần build)

`module_gameplay_social_b6_criteria` (`tests/b6_criteria_test.cpp`): server giả bằng World của ktmcore, Mover giả.

- Tổ đội thật: tạo đội khi map cho phép, không tạo khi `team.create = false`; mời người trong `party_partner` đang thấy
  cùng map, không mời người chưa thấy; nhận lời mời của đối tác, bỏ lời mời của người khác; mời không ai vào thì
  `rejected` và nhật ký ý định ghi được, không mời lại trước `social_retry_ms`; `party_partner` rỗng thì `idle` có lý do; không bao giờ gửi
  50025; mọi gói đổi đội có ý định trước khi gửi.
- Follower: chưa có config thì `failed`; `follow_leader = false`, không có đội, mình là đội trưởng, đã chết thì
  `following = false`; cùng map xa hơn `follow_distance` thì `go` đúng map, vị trí, sai số; trong khoảng thì không đi;
  đội trưởng đi xa thì đổi đích, đi ít thì không; khác map thì gọi `entry` đúng tham số và `go` tới điểm vào;
  `follow_cross_map = false` hoặc `entry` trả `nullopt` thì không theo, sau `social_retry_ms` thử lại; thấy thực thể
  thì dùng vị trí thực thể; thôi theo khi đang đi thì `cancel` một lần.
- Lập gia tộc và duyệt đơn (KiemTheMobile#395): `found_cases`.
- Gia tộc: xin danh sách, gửi đơn đúng mã của tên trong config, không gửi khi không có tên hoặc đang ở gia tộc khác,
  xin lại sau `social_retry_ms`, báo `JOINED` khi thẻ 8 đổi; rời khi là thành viên, không rời khi là tộc trưởng.
- Bang: tộc trưởng nhận đúng lời chiêu mộ của `guild_name`, bỏ bang khác; không phải tộc trưởng thì không trả lời;
  rời bang bằng 50121, không bao giờ gửi 50112; bang chủ không rời.
- Cả hai `*_mode = off` và `party_mode = off`, `follow_leader = false` (mặc định): không gửi gói nào.

## Đội tự lập (contract đội Hải Tặc)

`make_squad(data)` trả `Squad` (`ports.hpp`): gom đội quanh một chỗ hẹn, hiện chỉ Hải Tặc dùng. Khác `make_party`: không cần
`party_partner`, và được rời đội do nó lập. `party_mode` khác `off` thì `gather` trả false: đội do người vận hành quản.

**Phối hợp qua game, không qua worker.** Mỗi bot chỉ thấy điều người chơi thấy: người đứng gần (`World::character.peers`: cấp thẻ 5, map
12, đội 34, đội trưởng 35: ktmcore đổi thẻ của RoleDataMini sang thẻ RoleData ở `src/session/remote.cpp`), lời mời 50016, bảng đội 50018/50023. Cách này chạy được khi bot ở khác worker, có người chơi thật lẫn vào, và
không cần kênh dữ liệu mới giữa các phiên. Chỉ chat các câu ở mục "Rao tìm tổ đội" và "Đội đầy mà có người chơi xin vào".

"Hợp" là cùng map với chỗ hẹn, cấp trong `min_level..max_level`, đang không ở đội nào (thẻ 34 < 0). `SquadGoal::family` khác 0 (KiemTheMobile#395) thì còn phải cùng gia tộc đó (thẻ 8); người
khác gia tộc không được mời, lời mời của họ không nhận.

- **Ai làm đội trưởng:** chưa có đội, có lời mời của người đang thấy và hợp cấp thì nhận (50018). Không có lời mời: role ID của mình nhỏ
  nhất trong những người hợp đang thấy (và thấy ít nhất một người) thì lập đội ngay (50017). Không nhỏ nhất thì chờ
  `social_retry_ms`; vẫn không ai mời thì tự lập, vì người có ID nhỏ hơn có thể chỉ là người qua đường.
- **Thấy đội còn chỗ thì chờ được mời trước** (KiemTheMobile#318): đội còn chỗ là thấy đội trưởng (thẻ 35 bằng ID của người đó) cùng map, hợp
  cấp, và đếm được dưới 6 người đang thấy có cùng mã đội. Chờ tối đa `social_retry_ms` kể từ lần đầu thấy một đội như vậy; hết giờ mà
  không ai mời thì theo luật "Ai làm đội trưởng", được lập đội dù đội kia còn đó. Áp dụng cả khi mình có ID nhỏ nhất. Thấy thêm đội khác
  không tính lại từ đầu. Dùng chung cho đội Hải Tặc và đội hạ trùm.
- **Hai đội trưởng chờ nhau:** đội trưởng chưa có thành viên nào mà thấy một đội trưởng khác hợp cấp (thẻ 35 bằng ID của người đó) có ID
  **nhỏ hơn** thì rời đội (50025) rồi chờ mời. ID nhỏ hơn không bao giờ nhường, nên hai bên không nhường qua nhường lại.
- **Mời:** đội trưởng mời (50016) từng người hợp đang thấy, mỗi lúc một ý định, mỗi người cách nhau ≥ `social_retry_ms`, tới khi đủ 6.
  Người không trả lời thì bỏ qua.
- Tới `until_ms` thì thôi mời và thôi nhận lời. `complete` như chú thích trong `ports.hpp`.
- `leave()`: gửi 50025 khi không còn ý định chờ, xác nhận khi bảng đội trống. Đội có từ trước khi `gather` thì không bao giờ rời, và
  không gom (`status().reason` "đang ở đội khác").
- Quyền đội của map, nhật ký ý định (`b6.party`), đóng `rejected` khi hết `reply_ms`, mất kết nối: như "Tổ đội thật".
- Log: `squad=CREATE|INVITE|ACCEPT|YIELD|LEAVE role= target= team=`.

`view().in_team` chỉ đúng với đội do `Squad` lập hoặc vào, để người gọi không nhầm đội của người vận hành. Server trả lời muộn sau khi đã
`leave()` thì đội đó vẫn là của mình và được rời ngay. `status().busy` khi có ý định chờ server hoặc còn phải rời đội; map cấm rời đội thì thôi
bận. `Squad` tự đọc gói 50016, không gọi `Team::snapshot()` vì hàm đó xóa thay đổi mà `make_party` cũng đọc.

Tiêu chí xong: `tests/squad_criteria_test.cpp` (CTest `module_gameplay_social_squad_criteria`).

### Thêm cho đội hạ trùm chính tuyến (contract KiemTheMobile#318)

- **Mời người cấp cao trước**, cùng cấp thì role ID nhỏ trước. Áp dụng cho mọi đội do `Squad` lập, vì đội chỉ có 6 chỗ.
- **`promote(role)`**: gửi 50022, thân là role ID. Xác nhận khi bảng đội đổi đội trưởng; quá `reply_ms` thì `rejected`, người gọi được gọi lại. Đổi xong thì
  `view().leader` sai, `view().in_team` vẫn đúng. Log `squad=PROMOTE role= target= team=`.
- **Hai `Squad` cùng lúc**: bộ não dựng một cái cho Hải Tặc, một cái cho chính tuyến. Mã ý định phải có `SquadGoal::why` để không trùng nhau, cũng không trùng với
  `make_party`. Cái này đang có đội thì cái kia thấy là "đang ở đội khác".
- **`Follower::escort`**: đi theo đội trưởng khi `follow_leader` tắt, sang map khác cũng theo khi `follow_cross_map` tắt. Mọi thứ khác như mục "Đi theo đội trưởng".

Tiêu chí xong: phần KiemTheMobile#318 trong `tests/squad_criteria_test.cpp` và `tests/b6_criteria_test.cpp`; luật "Thấy đội còn chỗ" ở phần
`KTMBOT_PIRATE_RULES_CRITERIA` của `squad_criteria_test.cpp`.

## Rao tìm tổ đội (contract KiemTheMobile#467)

Bot sinh ra để phục vụ người chơi, nên đội của bot phải rao để người thật biết mà vào. `Squad` tự rao khi `SquadGoal::title` khác rỗng và `party_shout` bật. Hàm thuần ở `contract/shout.hpp`.
Đã cài đặt: `shout.cpp` (hàm thuần), `squad.cpp` (rao, nghe, chừa chỗ, duyệt đơn); sáu hoạt động ở bảng dưới đã đặt `title`.

**Server làm gì** (GameServer `KiemThe`, đọc code ngày 01/01/2027):

- Gói 159 `SpriteChat`: 1 tên người gửi, 2 tên người nhận, 3 nội dung, 4 kênh. Bang 2, gia tộc 3, đội 4, lân cận 5, phái 6, mật 7, thế giới 8 (`Enumeration.cs:667`). Bot đã nhận và giải mã được gói
  này (`WorldEvent::profile.row`); Tranh đoạt lãnh thổ đang dùng.
- Gói gửi tới chỉ có **tên** người gửi, không có mã, cấp, vị trí. Câu của server thì tên rỗng. Người nhận là GM thì tên có dạng "mã|tên".
- Thế giới gửi cho mọi người đang online, **cả người gửi**: nghe lại được câu của mình là server đã nhận. Cần cấp 20, 15 giây một câu. Gia tộc, bang 1 giây một câu, không đòi cấp.
- `@GOTO_map_x_y` thành tên map bấm được; client bấm vào thì tự đi tới. `#số` thành biểu cảm. Thẻ `<...>` bị xóa. Server không giới hạn độ dài; ô nhập của client là 150 chữ.
- Lọc từ cấm (`KT_Chat/ChatFilter.xml`): so từng cụm cách nhau bởi dấu cách, đúng y nguyên cụm đó thì thay bằng dấu sao. Không mẫu câu nào của bot dính.

### Hoạt động nào rao

| `title` | Kênh | Ghi chú |
|---|---|---|
| Hải Tặc, Tiêu Dao Cốc, Bí Cảnh, Quân doanh, Hạ trùm chính tuyến | Thế giới | Khoảng cấp, chỗ hẹn, giờ đi lấy từ `SquadGoal` của chính hoạt động đó |
| Vượt ải gia tộc | Gia tộc | `any_size`: câu rao ghi "càng đông càng tốt" vì vào phó bản không cần chung tổ đội |

Hoạt động mới dùng `Squad` thì đặt `title` là tự có câu rao.

### Ai rao, rao lúc nào

1. Chỉ **đội trưởng**, khi đã đứng ở chỗ hẹn. Câu đầu khi tới lượt (`shout_turn`, chậm nhất 30 giây), câu hai sau `party_shout_again_ms` nếu còn chỗ. Tối đa hai câu mỗi chuyến (`may_shout`).
2. **Tới nơi mà chưa thấy ai** thì sau `kShoutTurnMs` vẫn lập đội rồi rao, khác luật cũ là đứng chờ có người. Hết giờ mà vẫn một mình thì về như cũ.
3. **Nghe đội khác đã rao** cùng `title`, cùng map trong `kShoutHeardMs` (10 phút) gần nhất (`shout_read`) thì không rao nữa. Nghe cả lúc còn đang đi tới. Chưa có đội thì tới đúng chỗ đó chờ mời như luật "Thấy đội còn chỗ".
4. Nhường đội trưởng thì người mới không rao lại: họ cũng đã nghe câu đầu. Người mới chưa nghe gì thì rao.
5. Server không nhận câu (không nghe lại được trong `reply_ms`) thì vẫn tính là một câu, không gửi lại. Chat không đổi gì trên server nên không ghi nhật ký ý định.
6. Hai câu thế giới của cùng một bot cách nhau ít nhất `kWorldChatGapMs`, tính theo câu nghe lại được của chính mình. Chưa đủ thì chờ.

Câu rao:

> Tiêu Dao Cốc tìm đội: cấp 50 trở lên, còn 3 chỗ. Hẹn ở [Phòng báo danh (250, 150)], 14:25 đi. Tới nơi mình mời vào đội.

> Hải Tặc tìm đội: cấp 50 tới 59, còn 2 chỗ. Hẹn ở [Phượng Tường (310, 402)], 15:10 đi. Tới nơi mình mời vào đội.

> Vượt ải gia tộc tìm đội: cấp 80 trở lên, càng đông càng tốt. Hẹn ở [Lâm An (210, 180)], 16:00 đi. Tới nơi mình mời vào đội.

### Người chơi thật có chỗ

Bot không biết ai trong đội là người. Vì vậy mỗi bot **tự chừa chỗ**, không ai phải nhận ra ai:

- Bot không nhận lời mời nếu vào rồi thì đội còn ít hơn `party_seats_kept` chỗ (`takes_seat`). Mặc định bốn bot vào, chừa hai chỗ.
- Còn `party_hold_ms` nữa là đi mà chỗ vẫn trống thì bot vào nốt, bằng lời mời gần nhất đã giữ lại. Server không đặt hạn cho lời mời.
- Bot đang chờ chỗ chừa (`waits_for_seat`) thì đứng đó, không lập đội. Đông hơn số chỗ chừa thì người ID lớn lập đội khác theo luật cũ; hạn chờ `social_retry_ms` của họ không đổi.
- **Thứ tự mời** đổi: người chưa được mời lần nào trước, rồi mới tới cấp cao, rồi ID nhỏ. Người chơi vừa tới được mời ngay, không phải chờ bot đã từ chối.
- **Đơn xin vào đội** (50027, người chơi bấm "xin vào đội"): đội trưởng đồng ý (50018) nếu đang thấy người đó, hợp và còn chỗ. Không hợp thì để nguyên, không trả lời. Chỗ chừa không áp dụng cho đơn.
  Duyệt đơn trước khi mời ai. Đội đã đầy thì theo mục dưới.
- **Giờ đi không bao giờ lùi.** `until_ms` và `complete` như cũ. Chừa chỗ chỉ làm đội toàn bot đi muộn hơn trước, trong đúng giờ gom đã đặt, vì trước đây đủ 6 là đi ngay.
- Tắt `party_shout`, hoặc `title` rỗng: gom đúng như trước, không chừa chỗ.

### Đội đầy mà có người chơi xin vào

Chủ dự án chốt 01/01/2027: người chơi được ưu tiên, một bot nhường chỗ.

**Nhận ra người chơi:** bot không bao giờ gửi đơn xin vào đội (50027) khi đội đó đã đầy. Vậy đơn tới lúc đội đầy là của người chơi. Code mới nào làm bot gửi 50027 phải giữ luật này. Trong đội thì vẫn không biết ai
là bot; mỗi bot chỉ biết mình là bot, nên bot tự rời chứ đội trưởng không đuổi ai (không dùng gói trục xuất).

**Server làm gì** (`KT_TCPHandler_Team.cs`, `KPlayer_Events.cs`, đọc code ngày 01/01/2027):

- 50027 không xét đội đầy: đơn vẫn tới đội trưởng. Server không nhớ đơn nên đơn không có hạn; đội trưởng đồng ý lúc nào cũng được, miễn người xin còn online và chưa có đội.
- 50018 khi đội đã 6 người: server chỉ báo "Nhóm đã đầy", không đổi gì. Vì vậy phải có chỗ trống rồi mới đồng ý.
- Đội trưởng rời thì server tự đưa một người khác lên. Đơn cũ không chuyển sang đội trưởng mới, người xin phải gửi lại.
- Chat đội cách nhau 0,5 giây, không đòi cấp.

**Luật:**

1. Đội trưởng là bot, đội đủ 6, có đơn của người đang thấy, hợp và chưa có đội: nói `seat_ask_text` ở kênh đội. Mỗi đơn một chỗ, xử lý lần lượt từng đơn. Mỗi người xin chỉ được nhờ một lần trong một chuyến.
2. Bot thành viên nghe đúng câu đó từ **đội trưởng của mình** thì chờ tới lượt (`seat_turn`, người ID lớn trước, mỗi lượt `kSeatTurnMs`) rồi rời đội. Thấy đội đã bớt người thì thôi. Người chơi chiếm lượt nào thì lượt đó trôi qua.
3. Có chỗ thì đội trưởng đồng ý đơn ngay. Người xin đi mất hoặc đã có đội thì thôi nhờ.
4. Hết `kSeatAskMs` không ai rời, tức là những người còn lại là người chơi: đội trưởng tự rời, rồi nhắn mật `seat_told_text` để người xin gửi lại đơn cho đội trưởng mới.
5. Người đứng ngoài để chỗ vừa trống cho người xin: bot từng thấy đội đó đầy thì không nhận lời mời của nó trong `kSeatFreedMs`.
6. Đội trưởng là người chơi thì họ tự quyết. Bot không tự rời, trừ khi chính họ gõ đúng câu ở điều 1.

**Lúc nào:** khi đội trưởng còn đứng ở chỗ hẹn, kể cả lúc đội vừa đủ người và đang chuẩn bị đi. Đủ 6 là hoạt động chốt đội ngay, nên chỉ xét lúc còn gom thì luật này gần như không bao giờ chạy. Đang đổi chỗ thì
`status().busy`, hoạt động chờ. Không đổi nữa khi đã sang map khác, đã gọi `Squad::under_way()` (đã nhận nhiệm vụ chung, đã lên đường), hoặc map cấm vào hay rời đội.

**Bot vừa nhường:** `SquadView::gave_seat` đúng tới hết chuyến đó. Hoạt động thấy thì thôi chuyến này, không tính là một lần hẹn hỏng, và về việc khác. `Squad` không lập hay vào đội nào nữa trong chuyến đó, nên không
quay lại đội cũ. Vượt ải gia tộc vào không cần chung tổ đội: bot vẫn đứng chờ và đi cùng.

Hai bot rời cùng lúc vì mạng chậm thì đội dư một chỗ, mời thêm như thường.

Câu nhờ nhường chỗ, và câu nhắn mật:

> Có bạn TieuLong xin vào mà đội đủ người rồi. Ai đổi đội được thì nhường một chỗ nhé, không ai nhường cũng không sao.

> TieuLong ơi, mình nhường chỗ rồi. Bạn bấm xin vào đội lần nữa nhé.

### Log

`squad=SEAT-ASK role= target= team=`, `squad=SEAT-GIVE role= target= team=` (`target` là 0), `squad=SEAT-TOLD role= target=`, `squad=SHOUT role= title= channel= seats= count=`, `squad=SHOUT-ECHO title= ms=`, `squad=SHOUT-LOST title=` (không nghe lại được), `squad=HEARD title= from= seats=`, `squad=HOLD team= size=` (đang chừa chỗ),
`squad=APPROVE role= target= team=`. Dashboard hiện "đã rao lúc ..., còn N chỗ" ở lý do của hoạt động.

### Tiêu chí xong

`tests/shout_criteria_test.cpp` (hàm thuần); `shouting` và `crowd` (server giả, tám bot) trong `tests/squad_criteria_test.cpp`:

- `title` rỗng hoặc `party_shout` tắt: không gửi gói 159, gom như trước.
- Tới một mình thì lập đội rồi rao; đúng kênh 8, hoặc kênh 3 khi có `family`; câu hai đúng giờ; không có câu ba.
- Hai đội trưởng lập đội cùng lúc: chỉ một người rao. Thành viên không rao.
- Sáu bot cùng tới: bốn vào đội, hai chờ; người mới tới được mời ở lượt kế và vào; không ai tới thì hai bot vào ở phần cuối giờ gom, `complete` không muộn hơn `until_ms`.
- Đơn xin vào của người hợp được đồng ý; người lệch cấp thì không.
- Đội đủ 6 bot mà có đơn: đúng một bot rời, người xin vào được, bot đứng ngoài không giành chỗ. Hai đơn thì hai bot rời.
- Người chơi trong đội không bao giờ bị đưa ra. Cả năm thành viên là người: đội trưởng bot rời và nhắn người xin.
- Đơn lệch cấp, đội trưởng là người chơi, đã `under_way`, đã rời chỗ hẹn: không ai nhường.
- Bot vừa nhường không vào lại đội trong chuyến đó; hoạt động không tính hẹn hỏng.
- Cấp dưới 20 thì không gửi chat thế giới mà vẫn gom đội.

### Để sau

- Đọc câu tìm đội do người chơi tự viết.
- Nói trong kênh đội cho người thật biết đang chờ gì, ví dụ phải hủy nhiệm vụ Hải Tặc cũ. Nay server từ chối cả đội thì đội thử lại rồi tan theo luật sẵn có.
- Người thật bị nhường đội trưởng mà không bấm NPC thì đội cũng chỉ tan theo hạn chờ sẵn có.

## Nhờ giúp, đi giúp qua chat (contract KiemTheMobile#468)

Đã cài đặt (`help_chat.cpp`). `make_help_desk` trả `HelpDesk` (`ports.hpp`): nói câu nhờ, nghe câu nhờ, nhận lời. Quyết định nhờ việc gì ở `quest/AGENTS.md`, có đi giúp hay không ở `activities/AGENTS.md`. Hàm thuần ở
`contract/help_chat.hpp`. Gói chat như mục "Rao tìm tổ đội".

### Nhờ

- Tối đa hai câu cho một việc (`help_channel`): câu đầu ở kênh bang, không có bang thì gia tộc; một phút sau còn thiếu người thì câu hai ở kênh thế giới. Không có cả bang lẫn gia tộc thì nhờ thẳng thế
  giới, một phút sau nhắc lại.
- `coming()` đếm câu nhận lời đúng mẫu có tên mình, mỗi người gửi một lần. Người chơi không trả lời mà tới thẳng cũng được mời vào đội.

> Nhờ giúp: hạ Hắc Hùng cấp 65, 800.000 máu, cần thêm 4 người. Mình ở [Phục Ngưu Sơn (250, 150)], chờ tới 14:25. Tới nơi mình mời vào đội.

### Hiểu câu nhờ

Một luật chữ cho mọi câu (`help_read`), nghe ở năm kênh: thế giới, bang, gia tộc, lân cận, mật. Bỏ câu của chính mình và câu tên người gửi rỗng (của server). Chữ hoa, chữ thường như nhau.

Câu có dấu thì so có dấu với bảng loại trừ, nên "tới giúp", "chỗ mình giúp", "bản đồ" không bị hiểu thành "tôi giúp", "mình giúp", "bán đồ". Câu không dấu mà mơ hồ thì **nhận**: nhận nhầm chỉ tốn một
chuyến đi, bỏ sót thì người chơi không được giúp.

| Nhận | Không nhận |
|---|---|
| "giúp mình với", "giup em voi" | "không cần giúp nữa", "cảm ơn đã giúp mình" |
| "tới chỗ mình giúp với", "toi giup minh voi" | "ai giúp gì không" |
| "ai rảnh giúp mình con boss này" | "ai cần giúp thì gọi mình", "để mình giúp" |
| "giúp mình ở bản đồ Phục Ngưu Sơn" | "bán đồ giúp mình" |
| "cứu với, bị quái vây" | "giúp mình ít bạc" |
| "cần giúp 2 người cấp 60 [vị trí]" | "ai đi Tiêu Dao Cốc không" |

Hiểu sai thì hậu quả nhỏ: bot hỏi vị trí một câu rồi thôi. Câu nói kiểu khác thì bot bỏ qua, không đoán.

### Nhận lời, không kéo cả đám

- Mỗi bot đợi `help_turn` (2 tới 30 giây, ở gần thì sớm hơn) rồi mới trả lời, ở đúng kênh đã nghe; kênh mật thì trả lời mật.
- Trong lúc đợi mà nghe đủ số người khác nhận lời đó (`help_answer_read`) thì thôi. Đủ là số người trong câu nhờ, không nói thì `help_people`. Chưa biết chỗ thì một người hỏi là đủ.
- Người nhờ gửi vị trí sau đó, cùng kênh, trong `kHelpOpenMs`: lời nhờ thành đủ thông tin, người đã nhận lời đi luôn, người khác đợi lượt lại nếu còn thiếu.
- Cùng một người nhờ lại khi lời cũ còn mở: vẫn là một lời, cập nhật vị trí và số người.
- Hai bot vẫn có thể cùng nhận một lúc và dư một người; không sao, người dư vẫn vào đội được.
- Kênh thế giới 15 giây một câu: chưa đủ thì chờ, quá `kHelpOpenMs` thì bỏ.

> TieuLong ơi, mình tới giúp đây.

> TieuLong ơi, mình giúp được. Bạn bấm gửi vị trí vào kênh này nhé.

### Log

`help=ASK channel= people= count=`, `help=ANSWERED by= coming=`, `help=HEARD from= channel= people= map=`, `help=SAY to= where=0|1`, `help=YIELD to= taken=`. Thêm: `ASK` có `text=` là câu bot đã nói; `SAY` có
`channel=`; `help=LOST ms=` khi nói mà không nghe lại được câu của mình trong `reply_ms`. Không ghi nội dung chat của người chơi vào log.

### Tiêu chí xong

`tests/help_chat_criteria_test.cpp`. `tests/help_desk_test.cpp` với server giả chuyển gói 159 giữa nhiều bot: năm bot rảnh nghe một lời nhờ thì hai bot trả lời; câu của mình và của server thì bỏ; không có vị trí
thì đúng một bot hỏi; tắt `help_ask`, `help_go` thì không gửi gói nào.

### Cách cài

- Nhớ tối đa 32 lời nhờ cùng lúc. Nhờ dồn dập không kéo dài thời gian mở: chỉ lần đầu biết chỗ mới tính lại `kHelpOpenMs` và lượt.
- `Squad` với `radius`: thấy người hợp là lập đội ngay, không nhường đội trưởng, duyệt đơn cả khi không có `title`. Với `only`: nhận lời mời của người đó hoặc của đội trưởng đội họ; họ có đội thì
  xin vào (50027); họ một mình quá 20 giây thì tự lập và mời.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp` (`Mover`), `libs/gametypes/src/contract/game_io.hpp`,
`libs/gametypes/src/contract/game_data.hpp` (`MapInfo::team`), `libs/gametypes/src/contract/behavior_config.hpp`.

## Code chuyển về đây

- src/social/* (đã dời)
- src/worker/party_session.hpp (đã dời; `PartySession` vẫn ở namespace `ktmbot::worker`)

## Build và test riêng

- Target `ktmbot_gameplay_social` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_social` chạy test trong `tests/` của module.
- `module_gameplay_social_party`: `make_party` với config dựng từ schema và mặc định thật (`tests/behavior_fixture.hpp`,
  chép từ module khác): chưa có config, `off`, thiếu `party_partner`, thiếu hay sai `rules_dir`, đủ thì lập phiên.
  PR cài đặt B6 sửa ca "thiếu `rules_dir` thì failed" thành chế độ thật.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số. Không danh sách map, gia tộc, bang viết
tay: quyền đội tra GameData, mã gia tộc tra danh sách của server theo tên trong config.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
