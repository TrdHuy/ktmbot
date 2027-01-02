# Module `src/gameplay/combat`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Chọn quái, đánh bằng kỹ năng có thời gian hồi, đếm số quái chết và vật phẩm rơi theo xác nhận của server.

## Contract cung cấp

`make_hunter(data, ports)` trả `Hunter`.

Config hành vi (contract `config/README.md`): Hunter override `set_behavior_config` và đọc khóa ở mỗi quyết định từ
bản mới nhất; kiểu, khoảng và giá trị ở `config/behavior.schema.json`, `config/behavior.default.json`, không có giá trị
mặc định trong code. Khóa: `hunt_reject_limit` (số lần server từ chối tạm thời được chịu), `hunt_target_radius` (bán
kính chọn quái quanh bot), `hunt_max_kill_ms`, `hunt_probe_ms`, `hunt_kill_slack_percent` (mục "Tối đa bao lâu một con"), `hunt_skill_order`
(`measured` xếp theo sát thương đo được, mục "Dùng hết chiêu đã học"; `strongest` là thứ tự `attack_skills`; `route_order` xếp kỹ năng nhánh theo thứ tự trong Faction.xml; `basic_only` chỉ
đòn thường đúng loại vũ khí rồi đòn thường GameData), `hunt_blocked_limit` (mục "Quái chắn đòn"), `decision_ms`, `reply_ms`, `arrival_tolerance`. Nhánh theo
đúng luật Builder: nhánh server đã ghi (trường 45 của role), chưa có thì `build_branch` khác 0, rồi nhánh có kỹ năng riêng đã
học, rồi `build_branch_auto`. Chưa nhận config thì `tick` trả `failed` với lý do rõ. Test dựng `BehaviorConfig` bằng `tests/behavior_fixture.hpp`.

Cài đặt `hunter.cpp` (`BasicHunter`): quái, vùng xuất hiện lấy từ GameData; kỹ năng mỗi đòn theo `attack_skills` (`skills.cpp`), thêm đòn thường đúng loại vũ khí đã học (SkillData 1..6) trước đòn thường GameData; server từ chối kỹ năng (mã 3, 4, 5, 6, 13–18) thì bỏ qua kỹ năng đó một lúc (1 s hồi chiêu, 5 s thiếu nội lực/sinh lực/thể lực, 60 s lỗi khác) và thử kỹ năng kế; quái ở map khác thì nhờ Mover đi tới; log `main-hunt=HIT skill=<id> task=...`, `main-hunt=SKIP skill=<id> ack=<mã>`; vết `hit`, `cast`, `hunt` qua `GameIo::trace`. `HuntGoal.why` là mã nhiệm vụ.

Mục tiêu đặc biệt (contract Hải Tặc, `HuntGoal::special`): Hunter bỏ qua quái không thường (`MonsterSpawn::ordinary` sai), nên
không săn được hải tặc (`MonsterType` 4). Khi `special = true`: nhận spawn của đúng `monster` dù không thường; không áp
`hunt_max_kill_ms`, vì Hải Tặc có đồng hồ riêng `pirate_fight_max_ms` (người gọi tự giới hạn bằng thời gian); `fight_ms` trả 0. `special = false` giữ nguyên hành vi. Tiêu chí xong: `tests/pirate_criteria_test.cpp` (CTest `module_gameplay_combat_pirate_criteria`).

Không tới được mục tiêu đặc biệt (KiemTheMobile#363): quái chỉ đích danh không có con khác thay, nên Hunter không đứng chờ.
- Dữ liệu không có bãi nào đánh được ở map đích thì `hunt` trả false ngay, lý do `không có bãi đánh được quái ...`.
- Đã tới map mà ba lần không tới được (Mover từ chối mọi bãi, hoặc thấy nó mà không chỗ nào đứng đánh được) khi chưa đánh trúng lần nào thì log
  `main-hunt=CUT-OFF monster= map= task= reason=`, thôi mục tiêu, và `hunt` trả false tới khi người gọi `stop`.
- Đứng trong bãi mà chưa thấy nó là chờ hồi sinh, không tính. Đã đi được tới một bãi thì bãi khác bị từ chối cũng không tính.

Đòn được server nhận mà không có kết quả vào mục tiêu (#239): server trả ACK 19 nhưng đạn bay hụt (quái đã đi chỗ
khác), trúng quái khác trên đường bay, hay quái bị người khác kết liễu rồi xóa khỏi tầm nhìn. Server không gửi gì khi
đạn không chạm ai (`KTBulletManager_Logic.cs:62-66`), client thật không chờ kết quả (nhận ACK là đánh tiếp). Hunter
đóng ý định `rejected` bằng bằng chứng server, không cách ly bot: đạn của chính đòn (45012, CasterID là role) bay hết
đường server báo cộng `death_settle_ms` mà không nổ (45013/45018) thì `no-effect=bullet-missed`; đòn đã trúng quái khác
và mọi đạn đã hết đường bay thì `hit-other-target` sau thêm một cửa sổ động tác 0,9 s (#267: đạn xuyên hoặc đợt đạn sau
vẫn kịp trúng mục tiêu; đòn không có đạn thì chờ `death_settle_ms`); tới `reply_ms` mà vẫn không trúng thì `hit-other-target`, `exploded-no-hit`, `bullet-missed` hoặc `no-hit`; quái chết/bị xóa thì
`target-dead=1;target=dead|gone`. Log `main-hunt=NO-EFFECT skill=<id> actor=<id> reason=<lý do> target=alive|dead|gone`.
Hồi chiêu và cổng tốc đánh tính từ lúc server nhận đòn (ACK).
Sau đó: quái chết/biến mất thì chọn con khác; quái còn sống mà máu không giảm (không ai đánh trúng) thì đổi mục tiêu như
client đánh hụt; quái vẫn mất máu (người khác đang đánh) thì đánh tiếp. Không có ACK tới hết hạn
(KiemTheMobile#283) thì xử lý như bằng chứng mâu thuẫn (mục #271 dưới): đóng, không gửi lại đòn đó, quá `hunt_reject_limit` mới dừng. Client không tránh quái người khác đang đánh
(`KTAutoFightManager_Target.cs:58-170`), nên Hunter cũng không.

Nhịp độc 0 sát thương (#247): đòn có sát thương độc để lại độc trên quái. Mỗi 500 ms server gửi thêm kết quả loại 4
(Normal) với máu vừa mất (`GameObject_Events.cs:276-302`); `CalcDamage` chia nguyên cho 4 nên độc 1–3 điểm thành 0. Đòn
đánh thật chỉ báo loại 4, 5 khi máu đã giảm, nên loại 4 với 0 sát thương không phải kết quả của đòn đang chờ:
`HuntReceipt` bỏ qua, không xác nhận và không coi là mâu thuẫn. Kết quả khác không hợp lệ (loại 5 với 0 sát
thương, số âm, né mà có sát thương...) vẫn là mâu thuẫn; dòng `main-hunt=AMBIGUOUS` và nhật ký ghi
`hit-kind=`, `damage=`, `hp=` của kết quả bị từ chối, thêm `accepted-*` khi trước đó đã nhận một kết quả.

Kết quả nào là của đòn đang chờ (#271): 45022 không có mã kỹ năng hay mã đòn, và server gom gửi mỗi 500 ms, nên độc và
đạn bay sau của đòn trước nhìn giống hệt đòn mới trúng. `HuntReceipt` chỉ nhận một dòng khi:
- server đã nhận đòn (ACK 19). Đòn bị từ chối không gây gì (`UseSkill_CheckCondition` chạy trước `UseSkill_DoAction`), nên
  kết quả tới cùng lúc là của đòn trước, không phải mâu thuẫn;
- đòn có đạn: đạn của đòn đã nổ vào đúng quái đó (45013, `TargetID`) và đã qua `Delay`; 45013 có thể tới trước 45012;
- không có đạn, hoặc vụ nổ không ghi mục tiêu: quái đang trúng độc (45021, trạng thái 21) thì sát thương loại 4 phải hơn hai
  nhịp độc vừa thấy. Né, hóa giải, chí mạng luôn là của đòn.
Nhịp độc đi cùng kết quả của đòn: 45022 chỉ có người đánh, mục tiêu, loại, sát thương, máu còn (`SkillResult.cs`), và server
cộng dồn theo loại (`KPlayer_Events.cs:1382-1428`), nên không trường nào ghi đó là độc. Nhưng mỗi lần trúng chỉ báo đúng một
kết quả (`AlgorithmProperty.cs`, `AttackEnemy`). Vì vậy khi quái trúng độc (hoặc vừa hết) và đúng một đạn của đòn nổ vào nó, có
cả loại 4 lẫn né, hóa giải hay chí mạng thì loại 4 là độc, kết quả kia là của đòn; không xét độ lớn sát thương. Không tách
được, giữ như cũ: chỉ có một dòng loại 4 (đòn trúng, độc, hoặc cả hai cộng lại), và nhiều đạn cùng nổ vào quái.
Dòng không thuộc đòn được giữ 1,5 s theo từng quái (`EarlierDamage`). Chỉ thấy độc thì đóng `no-effect=earlier-damage-only`;
đạn đã nổ mà không có kết quả thì `exploded-no-hit`, đều sau `death_settle_ms`. Độc giết quái thì log
`main-hunt=KILLED-BY-EARLIER-CAST` và tính vào số quái đã hạ, đòn đang chờ không được ghi là trúng.

Bằng chứng mâu thuẫn ở một đòn (ACK trùng, từ chối mà vẫn báo ra chiêu, kết quả sai định dạng): log `main-hunt=AMBIGUOUS` kèm
loại kết quả và sát thương, đóng `indeterminate`, rồi đối chiếu bằng snapshot quái và đóng `rejected` với `outcome=unknown`
(`main-hunt=RECONCILED`). Không bao giờ ghi `confirmed`, không gửi lại đòn đó; bot đánh đòn khác. Quá `hunt_reject_limit` lần
liên tiếp thì dừng.

Quái không tới được (#249): server cho quái dừng trong ô bị chặn (đường hai điểm, chỉ kiểm ô đích của chặng), còn client
(`SkillManager_UseSkill.cs:558-600`) và server chỉ xét khoảng cách khi ra đòn.
- `Terrain::strikes(from, to)` thay `clear` khi xét đánh được: quái ở ô đi được thì như `clear`; quái ở ô bị chặn thì
  đường thẳng được đi vào chính khối cản chứa quái, không được xuyên khối cản khác. Đòn đầu vào con như vậy log
  `main-hunt=DIRECT`. Ngoài tầm thì thử điểm về phía bot rồi 8 điểm quanh quái, cách quái 0,45 tầm.
- Không chỗ nào đánh được (không có đường, hoặc đòn vào quái ở ô bị chặn không có kết quả) thì bỏ con đó trong
  `reply_ms`, log `main-hunt=UNREACHABLE actor= monster= map= x= y= hero-x= hero-y= distance= blocked-cell= retry-ms=
  task= reason=`. Nhịp sau chọn con khác. Hết hạn, hoặc quái đổi chỗ quá `arrival_tolerance`, thì xét lại con đó.
- Mọi quái đang thấy đều bị bỏ thì sang vùng quái khác ngay, không chờ quái hiện ra. Không vùng nào tới được thì báo
  `main-quest=BLOCKED reason=no reachable hunt approach` (kèm lý do của Mover) và thử lại mỗi `reply_ms`.

Không thấy quái nhiệm vụ (#252): bot đứng trong một vùng xuất hiện (`SpawnArea`: mỗi trục cách tâm không quá `radius` +
`arrival_tolerance`, vì server đặt quái trong hình vuông đó, `KTGlobal_Conversion.cs:297-316`) thì chờ `reply_ms` cho quái
hồi sinh rồi mới sang vùng khác. Ở xa mọi vùng thì đi ngay tới vùng gần nhất. Thấy quái thì hạn chờ tính lại từ đầu. Chặng
đi tới vùng dừng giữa đường thì chờ `reply_ms` rồi thử lại, không đi lại mỗi nhịp.

Tìm quái đi lạc (#297, `search.hpp`): ca thật bot chỉ đi qua lại giữa hai điểm sinh gần nhau nhất suốt 36 phút.
- Server gửi quái trong hình vuông 40 ô mỗi phía quanh ô của nhân vật, tức 800 đơn vị mỗi trục (`KTGlobal.cs:106-111`,
  `Global.cs:5713-5719`), cập nhật mỗi 200 ms. Ở trong tầm nhìn liền 1 giây mà không có gói quái thì coi là đã nhìn rõ.
- Ghé lần lượt từng điểm sinh, gần trước, mỗi điểm chờ `reply_ms`. Điểm đã nằm trong tầm nhìn tổng cộng hai lần `reply_ms`
  thì không cần tới tận nơi.
- Hết điểm sinh thì tìm rộng: chia phần map đi bộ tới được (lưới va chạm của GameData) thành ô 200 đơn vị, đi tới ô chưa nhìn thuộc vòng
  gần bãi nhất (mỗi vòng rộng một tầm nhìn), cùng vòng thì gần bot trước. Mover từ chối chỗ nào thì bỏ chỗ đó trong lượt này. Xem
  hết map thì bắt đầu lượt mới. Không bao giờ giao Mover đích ở map khác.
- Trong lúc tìm, điểm sinh nào không được nhìn `reply_ms` × (số vòng + 1) thì quay lại nhìn, không đứng chờ; giữa hai lần
  quay lại thì tìm ít nhất bằng thời gian lần trước đã tốn. Contract `SpawnArea` chưa có thời gian hồi (`Timeslot`), nên dùng `reply_ms`.
- Trên mọi chặng đi khi chưa thấy quái, mỗi 0,2 giây nhìn quanh; thấy quái nhiệm vụ thì dừng và đánh.
- Các chặng này không tính vào thời gian đánh một con.
- Log mỗi chặng tìm rộng `main-hunt=SEARCH monster= map= x= y= hero-x= hero-y= look=field|spawn away=<cách điểm sinh> seconds=<từ lúc
  bãi trống> task= name=` (dashboard hiện dòng này); lúc bắt đầu đánh hoặc đi tới quái thì `main-hunt=FOUND actor= ... seconds=`.
Test: `tests/search_test.cpp` (`module_gameplay_combat_search`).

Role chết (thẻ 16 `<= 0`) khi đang săn hoặc đang tới map săn: Hunter giữ mục tiêu nhưng không đánh, không đi, không
bận, lý do `role dead; survival owns revival`; đòn đang chờ chưa có trúng (hoặc server trả `Caster_Is_Dead`, mã 10)
đóng `rejected` bằng snapshot (`role-dead=1`). Survival hồi sinh, rồi Hunter săn tiếp (đi lại qua Mover nếu cần).

## Nhịp đánh như tự đánh của client (KiemTheMobile#286)

Client lặp mỗi 0,2 giây (`KTAutoFightManager_Define.cs:58`), chờ server trả lời đòn trước nhưng không chờ kết quả trúng
(`KTTCPSkilManager.cs`, `ReceiveUseSkillResult`), và ra đòn kế khi hết động tác. Bot ra đòn kế ở lúc sớm nhất trong các mốc sau
đều đã qua, không chờ `decision_ms`:

- Cổng tốc đánh `attack_gap_ms(tốc)` tính từ ACK, theo tốc độ server đang báo (45025, thẻ 48 ngoại công, 55 nội công) và loại
  của chiêu sắp dùng (`KTSkillManager.UseSkill_CheckCondition`). Bị từ chối thì vẫn chờ cửa sổ bảo thủ 0,9 giây như trước.
- Hồi chiêu tính từ lúc mốc hồi mới tới (gần như cùng lúc với ACK), không phải lúc đòn được xác nhận.
- Kết quả của đòn trước đã tới hết (`HuntReceipt::results_until`), để đòn sau không nhận nhầm (#267, #271, #276). Lần đầu dùng một
  chiêu thì chờ 1,1 giây sau ACK để xem server có ra thêm đợt đạn hay đợt kết quả. Thấy thêm đợt thì chiêu đó luôn chờ như vậy.
  Không thấy thì từ đòn sau chỉ chờ kết quả của đòn. Nhớ theo chiêu và cấp, học lại ở mỗi phiên.

Giữa hai con quái: quái chết thì hết động tác là chọn con khác, trong tầm thì đánh, ngoài tầm thì đi. Khi đang đuổi thì xem đã vào
tầm chưa mỗi 0,2 giây (`KTLeaderMovingManager.cs:55`); bãi trống thì cũng xem quái mới mỗi 0,2 giây. Đổi đích khi đang đuổi, đổi
map, dời chỗ và tìm vùng quái vẫn theo `decision_ms`.

## Chọn chiêu rồi mới chọn chỗ đứng (KiemTheMobile#308)

Ca thật QA 175, 26/12/2026: Đường Môn cấp 52, chiêu chính 69 tầm 96 đánh 600–800, đòn thường 8 tầm 520 đánh 136. Bot đứng cách 500 đánh
thường 11 giây trên ngựa rồi mới xuống ngựa và chết.

- Client chọn chiêu đầu tiên đã hồi và đủ nội lực (`KTAutoFightManager_Logic.cs:280`), không xét khoảng cách, rồi tiến tới tầm của
  chính chiêu đó trừ 20 (`SkillManager_UseSkill.cs:559-575`). Hunter làm y vậy: chiêu mạnh hơn dùng được mà quái ngoài tầm thì tiến tới,
  không đứng xa đánh chiêu yếu hơn. Mọi tầm, hồi chiêu, nội lực lấy từ GameData và server.
- Chiêu chính đang hồi thì dùng ngay chiêu kế trong tầm. Khác client: chiêu mạnh hơn đang trong tầm mà còn hồi thì chỉ bước tới gần cho
  một chiêu phái tầm ngắn hơn khi kịp đánh trước lúc nó hồi xong, và không bao giờ bước tới gần cho đòn thường. Nhờ vậy phái đánh xa
  không lao vào quái.
- Không tới được tầm chiêu mạnh hơn thì đánh con đó bằng chiêu đang trong tầm trong `reply_ms`, rồi thử lại.

Test: `tests/main_skill_test.cpp` (`module_gameplay_combat_main_skill`).

## Đánh bằng kỹ năng phái đã học (contract B4)

Ca chạy thật: bot cấp 12 Minh Giáo săn quái 2204 ở map 38 chỉ đánh thường 15 sát thương mỗi đòn với quái hơn 300
máu. Nguyên nhân: Hunter chỉ dùng `basic_attack()`, và kỹ năng nhánh chùy (194) đòi cầm chùy (`WeaponLimit=16`,
`KTSkillManager.cs:283-360`).

- Nguồn dữ liệu: `GameData::factions()` (kỹ năng của nhánh theo `FactionRoute::skills`, vì `SkillData.xml` ghi
  `FactionID=0` cho kỹ năng phái) và `GameData::skill()` (B3, thêm `type`, `target_enemy`, `range`, `aura`,
  `weapon_limit`, `horse_limit` ở B4). Cấp đã học lấy từ danh sách kỹ năng server gửi (45000, như Builder B3); phái,
  nhánh từ trạng thái nhân vật; Category vũ khí đang mặc tra `GameData::item()`.
- Mỗi đòn: `attack_skills(data, ctx)`; dùng kỹ năng đầu tiên không đang hồi chiêu (quái ngoài `range` thì tiến tới, mục trên); server từ
  chối (hồi chiêu, thiếu nội lực) thì thử kỹ năng kế, cuối cùng là đòn thường. Log `main-hunt=HIT skill=<id>`.
- Vũ khí đúng loại do Outfitter (economy) mặc; Hunter không tự mặc đồ.
- Tiêu chí xong của PR cài đặt:
  - `tests/b4_criteria_test.cpp` (`module_gameplay_combat_b4_criteria`) đạt, bỏ điều kiện `KTMBOT_B4_CRITERIA`.
  - Test cài đặt: Minh Giáo nhánh 1 đã học 194, cầm chùy thì gói đánh dùng 194; không cầm vũ khí thì dùng kỹ năng
    `weapon_limit` 11 hoặc đòn thường; kỹ năng bị từ chối thì đòn sau dùng kỹ năng kế.
  - Chạy thật (agent điều phối): cùng nhân vật ở map 38 có `main-hunt=HIT skill=` khác đòn thường và sát thương mỗi
    đòn lớn hơn 15.

## Dùng hết chiêu đã học (contract KiemTheMobile#336)

Ca thật QA 175, 27/12/2026, 8 bot cấp 49–56: `ktt3f74187` có Tôi Độc Thuật (61) cấp 13, `ktt3132d03` và `ktt7cf37fb` có A La Hán Thần
Công (25), mà không bot nào bật vòng sáng. Không bot nào có điểm ở chiêu tấn công cấp 50. Thanh kỹ năng của cả 8 bot trên server là mười ô -1.

**Bật vòng sáng và chiêu bổ trợ** (`hunt_self_buffs`: `all` là cả danh sách `support_skills`, `aura_only` chỉ vòng sáng, `off` không dùng).
- Lúc bật: có mục tiêu săn, chưa ra đòn đầu, hoặc giữa hai con quái, khi server không báo buff của chiêu đó trên nhân vật.
- Vòng sáng gửi 45003 `<chiêu>_1` (`KT_TCPHandler_Skill.cs`, `ResponseSetAndActivateAura`). Chiêu bổ trợ gửi như một đòn đánh, không có mục
  tiêu, sau khi qua `cast_shortage`, hồi chiêu và cổng tốc đánh như mọi đòn.
- Xác nhận bằng buff server báo trong `reply_ms`. Không thấy thì đóng `rejected`, đánh tiếp, và chỉ thử lại chiêu đó sau khi `power_mark`
  đổi, hồi sinh hoặc sang phiên mới. Không bao giờ vì thiếu buff mà đứng chờ.
- Chết, đổi map hay hết giờ làm mất buff thì tự bật lại theo đúng điều kiện trên.
- Đang đánh trùm mà buff hết thì bật lại ngay giữa trận, thay cho một nhịp đánh.
- Log `main-hunt=BUFF skill=<id> level=<n> result=on|rejected`.

**Chọn chiêu theo sát thương thật** (`hunt_skill_order = measured`). Xếp theo cấp yêu cầu là sai khi chiêu cấp 50 mới có 1–2 điểm: Phá Giới Đao
Pháp (24) cấp 2 cộng 153% ngoại công, Phục Ma Đao Pháp (21) cấp 20 cộng 150% và có thêm phần sát thương vũ khí 105% so với 59%.
- Hunter ghi máu mục tiêu mất ở mỗi đòn server nhận, đòn hụt ghi 0, giữ 10 đòn cuối của mỗi chiêu, rồi dùng `order_by_damage`.
- Chiêu đang hồi thì dùng chiêu kế như trước. Vì vậy chiêu mạnh có hồi chiêu vẫn được dùng mỗi khi hồi xong.
- Đổi cấp chiêu, vũ khí hoặc đồ thì xóa số đo của các chiêu bị ảnh hưởng và đo lại.
- Đòn thường luôn đứng cuối. Log `main-hunt=ORDER skills=<id:trung bình,...>` mỗi khi thứ tự đổi.

**Thanh kỹ năng** (`skill_bar_auto`). Muốn có, theo thứ tự: chiêu tấn công bot đang dùng, chiêu bổ trợ không phải vòng sáng, rồi
`player_only_skills` (khinh công, chiêu khống chế; xem mục "Chiêu chỉ để người chơi bấm"). Khi `fill_skill_bar`
khác thanh server báo (`RoleData` trường 30) thì gửi một gói 45002, mười số cách nhau bằng `|`. Server không trả lời và chỉ lưu khi
nhân vật thoát, nên mỗi phiên gửi tối đa một lần cho mỗi nội dung và không chờ xác nhận. Người đang điều khiển bot thì không gửi.

**Server làm gì** (đọc source, để hiểu cách cài đặt):
- 45003 không có gói trả lời. Gửi trong cổng tốc đánh, lúc chết hay bị khống chế thì server bỏ im lặng. Nên Hunter chờ hết cổng rồi mới gửi.
- Buff báo bằng 45015, World giữ ở thẻ 36. Chiêu có `StateEffectID` 0 (122, 828) không bao giờ được báo, nên luôn thành `rejected`.
- Chết xóa buff thường, không xóa vòng sáng. Cộng điểm kỹ năng, đổi phái hoặc thoát game thì mất vòng sáng.
- Nhật ký chỉ giữ một ý định, nên ý định của buff mở nhiều nhất một cửa sổ động tác (0,9 giây, là lúc server chưa cho ra đòn kế). Chưa thấy
  buff thì đóng, đánh tiếp và vẫn chờ buff tới `reply_ms` mới ghi `rejected`.
- Số đo sát thương bỏ đòn kết liễu, vì nó chỉ lấy phần máu còn lại. Độc và đạn tới muộn tính cho chiêu gây ra (`skill_meter.hpp`).

**Điểm kỹ năng** đổi mặc định `build_skill_order` thành `attack_first`: từ cấp 50 mỗi điểm mới vào chiêu tấn công cao hơn trước, thay vì vào
kỹ năng cấp 40 cho tới khi đầy ở cấp 59. Điểm đã cộng giữ nguyên. Bot không tự tẩy điểm.

Tiêu chí xong: `tests/skill_use_criteria_test.cpp` (`module_gameplay_combat_skill_use_criteria`, chạy ở mọi
lần build), cả Hunter với server giả trong `tests/skill_use_sim_test.cpp`, và chạy thật: log có `main-hunt=BUFF ... result=on` cho vòng sáng của `ktt3f74187`, máu quái mất mỗi giây sau khi bật
không thấp hơn trước, thanh kỹ năng còn nguyên khi vào lại bằng client.

## Chiêu chỉ để người chơi bấm (contract KiemTheMobile#336)

Owner đồng ý: người vào điều khiển bot có sẵn cả khinh công và chiêu khống chế đã học trên thanh kỹ năng.

- **Bot không bao giờ tự ra các chiêu này.** Bot chỉ đặt chúng lên thanh. Thứ tự ra chiêu và chiêu bổ trợ của bot không đổi.
- **Thứ tự lấy ô trống:** tấn công, bổ trợ, khinh công, khống chế. Thiếu ô thì bỏ từ cuối danh sách. Client chỉ hiện nút cho ô 1–5 (`UISkillBar.cs`), nên năm
  ô đầu quan trọng nhất; ô 6–10 vẫn được lưu.
- **Ô đã có chiêu giữ nguyên**, kể cả khi thanh đầy mà thiếu khinh công. Ô người quản lý chỉ định (`skill_bar`), chiêu tắt (`skill_off`) và
  `skill_bar_auto` tắt vẫn theo luật cũ.
- **Loại chiêu** đọc từ `SkillDef` của config server lúc chạy, luật ở `player_only_skills`. Không có danh sách mã chiêu. Khống chế ở đây là mọi chiêu
  nhắm địch mà không gây sát thương, nên gồm cả bẫy và bùa chú gây bất lợi.
- Khinh công chung của mọi nhân vật (mã 10) không thuộc nhánh nào nên không lên thanh: client đã có nút Nhảy riêng.
- Chiêu chỉ dùng cho đồng đội (hồi máu, hồi sinh) chưa tự lên thanh.

Tiêu chí xong: `tests/player_skills_criteria_test.cpp` (`module_gameplay_combat_player_skills`), bật bằng `KTMBOT_PLAYER_SKILLS_CRITERIA`; PR cài đặt bỏ cờ.
Chạy thật: vào điều khiển bot Đường Môn đã học 64 và 71 thì thấy cả hai trên thanh, và nhật ký không có `main-hunt=HIT` của hai chiêu đó.

Ghi chú cài đặt: cờ `KTMBOT_PLAYER_SKILLS_CRITERIA` đã bỏ, ca tiêu chí chạy ở mọi lần build. Hunter đọc `player_only_skills` ở một chỗ
duy nhất là lúc xếp thanh (`bar_only_skills` trong `hunter.cpp`, sau khi bỏ `skill_off`). Test thêm: `tests/player_skills_test.cpp` (không cài
đặt nào của người quản lý làm bot ra chiêu) và `tests/player_skills_real_config_test.cpp` (mọi nhánh trong config server thật).

## Bảng kỹ năng (contract KiemTheMobile#340)

Người quản lý chỉ định chiêu cho từng bot trên dashboard. Khóa rỗng thì bot tự chọn như mục trên.

- **Thứ tự ra chiêu:** xếp theo `hunt_skill_order`, rồi `choose_skills(…, skill_priority, skill_off)`, rồi mới thêm đòn thường. Tắt hết chiêu thì
  còn đòn thường. `basic_only` thì bỏ qua `skill_priority`. Chiêu ưu tiên chưa đủ 10 đòn vẫn đứng đúng chỗ đã đặt; vẫn ghi số đo để hiện.
- **Vòng sáng, chiêu bổ trợ:** áp `skill_off` trước khi chọn vòng sáng, nên tắt vòng sáng cao nhất thì dùng vòng sáng kế đã học. Tắt vòng sáng
  đang bật thì gửi 45003 `<chiêu>_0`.
- **Thanh kỹ năng:** `pin_skill_bar` trước, rồi `fill_skill_bar` nếu `skill_bar_auto` bật; chiêu trong `skill_off` không tự xếp lên thanh.
- Đổi cài đặt lúc bot đang chạy thì đòn kế tiếp theo cài đặt mới, không vào lại game.
- **Cho dashboard:** một dòng `skills=STATE faction=<f> route=<r> points=<dư> rows=<id>:<cấp>:<trần>:<trung bình>:<số đòn>:<trạng thái>,...` cho
  mọi chiêu của nhánh, theo thứ tự ra chiêu rồi tới chiêu còn lại. Trần tính ở cấp hiện tại, chưa đủ cấp là 0. Trung bình là -1 khi chưa đo.
  Trạng thái: `use` đang dùng để đánh, `on` buff đang bật, `off` bị tắt, `idle` còn lại. Ghi khi vào game và khi nội dung đổi, cách nhau ít nhất
  10 giây.

Tiêu chí xong: `tests/skill_panel_criteria_test.cpp` ở đây và `tests/skill_points_criteria_test.cpp` ở `build`, chạy ở mọi
lần build; cả Hunter với server giả trong `tests/skill_panel_sim_test.cpp`.

## Tối đa bao lâu một con (contract KiemTheMobile#298)

Owner chốt 26/12/2026: mỗi con quái tối đa 2 phút, tất cả quái kể cả trùm nhiệm vụ, và mốc này chỉnh được trên dashboard. Bot phải tính được bao
lâu thì quái chết. Lâu quá thì không đánh, đi nâng sức mạnh rồi tính lại; nâng hết cỡ mà vẫn quá thì để con đó lại và làm việc khác.

| Việc | Ai làm |
|---|---|
| Đo tốc độ, tính thời gian hạ, quyết định đánh hay thôi | Hunter (mục này) |
| Nhớ con nào đã để lại, khi nào đánh lại, báo lý do | Hoạt động (`quest/AGENTS.md`, "Quái quá sức") |
| Mua đồ, mặc, cường hóa | Outfitter (`economy/AGENTS.md`) |
| Cộng điểm; mua bình, thức ăn | Builder; Sống sót |
| Nối các tín hiệu, chọn việc khác, về thành khi hết việc | Bộ não (`src/gameplay/AGENTS.md`) |

Bot chết trước khi hết 2 phút thì theo mục "Bot chết là thua" bên dưới.

Ngoài phạm vi: Hải Tặc (`HuntGoal::special`) vẫn theo `pirate_fight_max_ms`, chờ owner quyết.

**Đo thế nào.** Tốc độ là máu quái mất mỗi giây theo máu server báo, nên đã trừ phần nó hồi và gồm cả sát thương của người đánh cùng.

- Đồng hồ của một con chạy từ kết quả đòn đầu tiên. Khoảng giữa hai đòn dài hơn 10 giây (bot chết, đi mua, đuổi quái) không tính. Đánh lại đúng con đó
  thì cộng dồn tiếp (đòn trượt vào nó cũng là đang đánh nó, #276), nên nghỉ giữa chừng không làm mới được 2 phút. Tốc độ thì đo lại từ sau khoảng nghỉ.
- Con hạ xong được ghi vào danh sách mẫu nếu có ít nhất 5 đòn trúng và dài hơn 3 giây. `loss_rate` lấy 10 con gần nhất, cần ít nhất 3 con.
- Con hạ nhanh hơn thế thì cộng dồn, đủ 5 đòn và hơn 3 giây mới thành một mẫu. Đòn cuối không tính, vì thường thừa sát thương và làm số đo thấp giả. Trước đó bot mạnh
  không bao giờ có số đo nên không đi Bí Cảnh (QA 175, 30/12/2026: hạ 126 con vẫn báo "chưa đo được sức đánh"). Con chết vì đạn, độc của đòn trước hoặc không rõ đòn nào cũng được tính. Con chết trong một hai đòn vẫn không cho số đo.
- `power_mark` đổi (lên cấp, đổi đồ, cường hóa, học chiêu) hoặc `hunt_skill_order` đổi thì xóa danh sách mẫu, đồng hồ và các lần từ chối.

**Trước khi đánh.** `kill_need_ms(máu, loss_rate)` rồi `may_start`.

- Chưa thấy quái thì dùng `MonsterSpawn::max_hp`, và tính ngay trong `hunt()`, để không đi cả quãng đường tới con không đánh nổi. Thấy rồi thì dùng máu
  thật của con đó.
- Chưa có số đo, hoặc config không ghi máu, thì cứ đánh. Phần "Đang đánh" sẽ dừng sau khoảng 20 giây nếu không ổn.
- Một con riêng lẻ nhiều máu hơn `max_hp` (Tinh Anh cùng mã quái) mà quá mốc thì chỉ bỏ con đó, chọn con khác; không tính là mục tiêu quá sức.

**Đang đánh.** Hunter thêm một `KillPoint` mỗi lần máu quái đổi và ít nhất mỗi giây khi đang đánh, rồi gọi `watch_kill`.

- `go`: đánh tiếp. `slow`, `healing`, `limit`: thôi đánh ngay sau khi đòn đang chờ được đóng.
- **Trần cứng**: hết `hunt_max_kill_ms` mà tính ra còn lố không quá `hunt_kill_slack_percent` thì đánh nốt, vì bỏ con quái gần chết là mất trắng hai phút và
  nó hồi đầy. Vẫn chưa chết ở mốc cộng phần lố (2 phút 12 giây với mặc định) thì dừng, kể cả khi máu gần cạn.
- Không đổi ý qua lại: kết quả xấu phải giữ liên tục `hunt_probe_ms` mới dừng; đã dừng thì nhớ, không xét lại bằng số đo mới của con khác khi
  `power_mark` chưa đổi.

**Một con xui không phải là quái quá sức.** (QA 175, 27/12/2026: hạ 37 con 2129, con thứ 38 né liên tiếp trong 20 giây đầu, bot bỏ cả loại rồi đứng trong thành.)

- Với sức hiện tại đã hạ được trong mốc một con cùng mã, nhiều máu không kém, thì `slow` và `healing` chưa làm bot dừng trước `hunt_max_kill_ms`.
- Hết mốc (phần lố như "Trần cứng") thì chỉ bỏ riêng con đó 2 phút, log `main-power=SKIP`, đánh con khác. Hết hạn thì đo lại từ đầu, vì server dùng lại mã quái
  khi hồi sinh.
- Ba con liền nhau như vậy, giữa chừng không hạ được con nào, thì từ chối cả loại. Lần đánh thử sau đó lại dừng sớm.
- Trùm, loại chưa hạ được con nào, hoặc chỉ mới hạ nốt một con còn ít máu: vẫn dừng sau khoảng 20 giây.
- `power_mark` hoặc mốc đổi thì quên các bằng chứng này.
- **Hết nội lực thì không phải xui** (KiemTheMobile#421). Mọi chiêu phái đều thiếu nội lực, chỉ còn đòn thường, mà kết quả là `healing` (máu không giảm): rời chỗ ngay,
  khoảng 20 giây, không chờ hết mốc. Dùng cách rời chỗ của mục "Quái chắn đòn": sang bãi khác, hết bãi thì `rest`, 2 phút sau quay lại, lúc đó nội lực đã hồi.
  Không tính là quái quá sức. Đòn thường vẫn làm máu quái giảm thì đánh tiếp. Log `main-hunt=SPENT`, các trường như `main-hunt=STUCK`.

**`power_mark` không đổi vì thứ tạm thời.** Server gửi phần cộng cấp chiêu là một số chung, gộp cả đồ, ngựa đang cưỡi và buff (`SkillData.BonusLevel`). Hunter lấy
số nhỏ nhất đã thấy khi mặc đúng bộ đồ đang mặc làm phần của đồ, nên lên xuống ngựa hay có buff không làm bot tưởng mình mạnh lên (QA 175, 27/12/2026: lặp 119 lần
với trùm 524, 525).

**Khi từ chối.** `too_strong()` có đủ số liệu, gồm `usual` là `loss_rate` lúc đó (`usual_rate()`), `count` tăng một, `tick` trả `idle`, `status().reason` có lý do. `hunt` cùng mục tiêu trả `false` tới khi
`power_mark` đổi, có config mới làm đổi một trong ba khóa trên, hoặc `HuntGoal::trial`. Đổi khóa lúc đang đánh thì dùng mốc mới ở nhịp kế tiếp.

**Đúng tới đâu.** Chạy lại 13.775 trận trong nhật ký QA 175 ngày 25 và 26/12/2026:

| Cách tính | Sai số giữa | Phán đúng trên hay dưới 2 phút |
|---|---|---|
| Trước trận | 17 % | 99 % |
| Lại sau 10 giây đánh | 13 % | 97 % |

Với trùm, tính trước có lúc sai hai lần (đoán 1.195 giây, thật 481), nên không để lại con nào chỉ vì đoán. Chạy cả bộ luật với ba giá trị mặc định trên
14.434 trận thật dưới 2 phút: bỏ nhầm 94 trận (0,7 %), trong đó 54 do tính trước và 40 do dừng giữa trận.

**Log** (`name=` luôn ở cuối vì tên có dấu cách):

```
main-power=REFUSE task=254 monster=418 map=59 why=forecast|slow|healing|limit|defeat hp=111150 rate=300 need-ms=370500 limit-ms=120000 fought-ms=20000 hp-left=105150 short-dps=627 name=Vô Ưu Tử
main-power=SKIP task=254 actor=<id> monster=418 hp= need-ms= limit-ms= name=
```

`need-ms=0` là không bao giờ hạ được. `REFUSE` ghi một lần cho mỗi `count`, `SKIP` một lần cho mỗi con.

Tiêu chí xong: `tests/kill_time_criteria_test.cpp` (`module_gameplay_combat_kill_time`).

### Bot chết là thua (contract KiemTheMobile#308)

Owner chốt: chỉ cần thua một lần là phải đổi hướng khác.

- **Thế nào là thua**: máu bot đang dương về 0, lúc đó Hunter đang giữ một mục tiêu và bot đứng ở map của mục tiêu. Ai giết cũng vậy, vì quay lại chỗ đó thì vẫn gặp.
- **Không tính**: chết trên đường, ở map khác; đã đủ số con, đang về trả nhiệm vụ; máu 0 ngay từ lúc vào game; Hải Tặc (`special`) và trận theo đội (`party` lớn hơn 1), vì
  có luật thua riêng; farm (`area` từ 0 trở lên), vì đã có luật `weak_deaths` ở `activities/AGENTS.md`.
- **Đã hạ được nhiều con cùng loại vẫn tính**. Luật "Một con xui" ở trên chỉ nói về đánh lâu, không nói về chết. (QA 175, 27/12/2026: một bot hạ 13 con rồi chết 7 lần
  liền ở chính loại đó.)
- **Khi thua**: đi đúng đường "Khi từ chối" với `why = defeat`: `too_strong()` có giá trị, `count` tăng một, `hunt` cùng mục tiêu trả `false` tới khi `power_mark` đổi hoặc
  `HuntGoal::trial`. `hp`, `rate` là của con đang đánh; chưa đánh con nào thì `hp` là máu trong config. Đánh chưa đủ `hunt_probe_ms` thì `rate` lấy bằng `usual`, vì vài
  giây không đủ để nói con đó khó đánh hơn.
- **Lúc chết Sống sót giữ nhịp, Hunter không được tick**, nên phải nhận cái chết trong `observe`. Một lần chết chỉ tính một lần.

Tiêu chí xong: `tests/defeat_criteria_test.cpp` (`module_gameplay_combat_defeat`).

### Đánh theo đội (contract KiemTheMobile#318)

`HuntGoal::party` lớn hơn 1 là đang đánh cùng đội. Quest đặt số này (`quest/AGENTS.md`, "Tự tổ đội hạ trùm chính tuyến").

- Vẫn theo luật "Đang đánh", cùng mốc và cùng phần lố. Đo bằng máu trùm mất nên tự gồm sát thương của cả đội.
- Đồng hồ riêng cho mỗi trận theo đội, không cộng dồn với lần đánh một mình.
- Không ghi vào mẫu của `loss_rate`, `usual_rate`: không thì bot tưởng mình mạnh gấp mấy lần rồi quay lại đánh một mình.
- Bị dừng thì `too_strong()` có `party` là số người của trận đó. Đánh một mình con đó sau này xét như chưa có trận theo đội.
- `team_rate()` là tốc độ của trận theo đội gần nhất, hạ được hay bị dừng. Nhận trận theo đội mới thì về 0. Vì sao: trận quá ngắn từng báo lại số của trận trước.
- `HuntGoal::actor` khác 0 thì chỉ đánh đúng con đó, dù con khác cùng mã đứng gần hơn. Vì sao: trên server thật hai bot cùng đội đã đánh hai con khác nhau cùng mã.
  Bằng 0 (mặc định) thì chọn như trước.
- Dòng `main-power=REFUSE` thêm `party=` trước `name=`.

Tiêu chí xong: phần "Đánh theo đội" trong `tests/kill_time_criteria_test.cpp`.

### Farm Tinh Anh, Thủ Lĩnh (contract KiemTheMobile#331)

Chỉ khi `HuntGoal::elite` bật; mọi mục tiêu khác vẫn không bao giờ nhắm Tinh Anh, Thủ Lĩnh.

- Con cùng mã quái, trường 17 của `MonsterData` là 1 hoặc 2, đang trong bãi: đánh nó trước, xong mới đánh con thường.
- Vẫn mốc `hunt_max_kill_ms`, tính theo máu thật của con đó. Quá mốc thì bỏ, cộng `HuntTally::held`, **không** coi là cả mã quái quá sức.
- Trận Tinh Anh, Thủ Lĩnh có vào mẫu của `loss_rate` như con thường.
- `HuntGoal::area`: chỉ chọn quái trong vòng `radius` của bãi cộng tầm đánh; hết quái thì đứng giữa bãi chờ hồi sinh, không đi bãi khác.
- `tally()` và số con của mục tiêu đếm mọi con chính bot đưa về 0 máu: đòn đang chờ, nhịp sau của đòn đã chốt, độc, chiêu lan trúng con cùng mã. Mỗi con đếm một lần. Log
  `main-hunt=FELLED` khi con đó chết ngoài đòn đang chờ (KiemTheMobile#397).
- `tally().others`: số người chơi khác đứng trong bãi và có ra đòn trong 10 giây gần nhất.

Tiêu chí xong: `tests/area_test.cpp` (CTest `module_gameplay_combat_area`), danh sách ở `activities/AGENTS.md`.

### Đánh trong phụ bản (contract KiemTheMobile#387)

`Monsters.xml` của các map ải rỗng, nên `GameData::spawns` không có quái phụ bản. Người gọi đưa chỗ quái đứng qua `HuntGoal::areas`.

- `areas` khác rỗng: Hunter dùng các chỗ đó thay cho `GameData::spawns`. Rỗng thì mọi thứ như cũ.
- Chỉ đánh ở map đang đứng. `map` khác map đang đứng, hoặc không chỗ nào đi được, thì `hunt` trả false khi `special`, còn đang săn thì đứng yên và nói lý do.
  Không bao giờ tự đi sang map khác.
- Đổi `areas` mà vẫn mục tiêu đó: tìm quái lại từ chỗ mới, giữ số con đã hạ.
- Server đưa bot sang map khác lúc đang chờ kết quả đòn: đóng ý định `indeterminate` rồi `rejected` (`outcome=unknown`), ghi `main-hunt=MOVED`, đánh tiếp được. Không
  gửi lại đòn, không tính vào `hunt_reject_limit`. Mục tiêu không có `areas` vẫn theo luật cũ.

- Quái loại 5, 6, 8 (chữ đỏ, AI luôn chạy, đứng yên) là quái thường của phụ bản: đánh kể cả khi không `special`, và không né như trùm. Ca thật QA 175, 01/01/2027 18:34: năm bot
  đứng cạnh Bích Lân Xà (4122, loại 5) trong Bách Man Sơn mà không ra đòn nào (KiemTheMobile#396).

- Người gọi vừa đi tới chỗ đánh bằng chính Mover đó, lệnh đi còn chờ server: Hunter dừng Mover và chờ nó đóng xong mới ra đòn. Nhật ký chỉ giữ một ý định, ra
  đòn ngay thì bị từ chối và bot dừng hẳn. Ca thật QA 175, 01/01/2027 18:44: `ktt1c1a66f` đăng nhập lại giữa Bách Man Sơn (KiemTheMobile#396).

`boss_rate()` (`boss_meter.hpp`): máu mỗi giây do riêng bot gây ra, đọc từ 45014 có nguồn là bot.

- Quái được tính: `MonsterSpawn::ordinary` sai ở map đang đứng, hoặc quái loại 3 tới 5 (trường 17 của `MonsterData`: trùm, hải tặc, chữ đỏ) của mục tiêu có `areas`. Quái ải
  thường, Tinh Anh, Thủ Lĩnh không tính. Loại 4, 5 thêm vào cho Tần Lăng (KiemTheMobile#397), nơi mọi quái là loại 5. Với loại 4, 5 chỉ đếm con
  đang nhắm: ở đó quái đứng thành cụm, chiêu đánh lan trúng con bên cạnh không được làm đo lại từ đầu.
- Một mình hay theo đội, thắng hay thua đều đo. Đòn của đồng đội không tính. Độc còn trừ máu sau khi bot chết không tính.
- Đổi con, hoặc nghỉ quá 10 giây, thì đo đoạn mới. Đoạn chưa đủ `hunt_probe_ms` thì giữ số cũ. Phiên mới vẫn giữ số cũ.
- Chưa có số nào mà trùm chết hoặc biến mất trước `hunt_probe_ms` thì lấy luôn trận đó. Ca thật QA 175, 01/01/2027: `kttea64852` hạ trùm Du Long trong 7 giây nên không
  có số, và không vào được Tần Lăng (KiemTheMobile#397).

Test: `tests/ground_test.cpp` (`module_gameplay_combat_ground`); mọi ải dễ của config thật: `tests/ground_real_config_test.cpp`.

## Kiểm nội lực trước khi ra đòn (contract nội lực)

Ca chạy thật (PR #81, nghiệm thu config hành vi, bot `ktb01d764f1`): tắt "Tự ăn" với `potion_mp_percent = 0`, nội lực
còn 23/203 mà Hunter vẫn ra đòn 194; server trả `ack=3` (`UseSkillResult.Not_Enough_Mana`, kiểm ở
`KTSkillManager.cs:383-402`, trừ ở `UseSkill_DoSkillCost` `KTSkillManager.cs:456-493`), `main-hunt=SKIP skill=194 ack=3`
8 lần và bot vào lại game sau mỗi lần (nhánh từ chối kỹ năng trả `TickResult::reload`).

- Nguồn dữ liệu: `SkillDef::cost_type`, `SkillDef::cost` (contract nội lực của `libs/gametypes`, đọc từ
  `SkillData.xml` và `SkillPropertiesLua.xml`). Sinh lực, nội lực, thể lực là thẻ 16, 18, 20 của nhân vật.
- `cast_shortage(data, skill, level, bonus, vitals)` (`contract/combat.hpp`, cài ở `skills.cpp`): trả mã server sẽ trả
  (17, 3, 18) khi thiếu, `nullopt` khi đủ hay không có bảng chi phí. Không có ngưỡng của bot.
- Mỗi đòn, trước `plan_cast`: bỏ mọi ứng viên có `cast_shortage(...)` khác `nullopt` với cấp và bonus đã học (45000).
  Không gửi gói, không đặt `skip_until_`, không tính vào `hunt_reject_limit`. Đòn thường (1..6, `cost` rỗng) không bị
  bỏ nên khi thiếu nội lực cho mọi kỹ năng thì Hunter đánh thường; nội lực hồi đủ (thức ăn, bình của Survival, hồi tự
  nhiên) thì đòn kế tiếp dùng lại kỹ năng theo `hunt_skill_order`. Không còn ứng viên nào (GameData không có đòn
  thường) thì chặn với lý do `not enough hp/mp/stamina for any attack skill`.
- Log một lần mỗi khi kỹ năng đứng đầu chuyển từ đủ sang thiếu (không lặp mỗi nhịp):
  `main-hunt=LOW skill=<id> need=<chi phí> have=<giá trị> resource=<hp|mp|stamina> task=<mã>`; vết `cast` có cùng
  trường.
- Server vẫn từ chối vì thiếu tài nguyên (3, 17, 18: nội lực bot thấy cũ hơn server) hay lỗi riêng khác của kỹ năng
  (`HuntReceipt::skill_denial`): bỏ qua kỹ năng như hiện nay, đóng ý định `rejected`, trả `working`, **không trả
  `TickResult::reload`** (không vào lại game). Nạp lại trạng thái không làm nội lực hồi, nên không phải cách xử lý.
- Không thêm khóa config hành vi: lọc theo chi phí là luật server (gửi thì chắc chắn bị từ chối); đánh thường là đường
  duy nhất server luôn nhận khi thiếu. Uống bình nội lực thuộc Survival (`potion_mp_percent`, xem AGENTS survival).
- Tiêu chí xong của PR cài đặt:
  - `tests/mana_criteria_test.cpp` (`module_gameplay_combat_mana_criteria`) đạt, bỏ điều kiện `KTMBOT_MANA_CRITERIA`
    cho test này.
  - `hunter_test.cpp` vẫn đạt (ca "server từ chối kỹ năng (3)" giữ nguyên ý: đòn sau dùng kỹ năng kế).
  - Chạy thật (agent điều phối, server QA): `food_eat = false`, `potion_mp_percent = 0`, bot săn tới khi nội lực dưới chi
    phí 194 thì có `main-hunt=LOW skill=194 ... resource=mp` rồi `main-hunt=HIT skill=6`, không có `ack=3` lặp lại và không
    có `disconnect`/vào lại game do săn quái trong 5 phút.

## Tầm đuổi của từng con (contract KiemTheMobile#322)

Server đọc cột `SeekRange` của `Config/KT_Monster/Monsters.xml` (GameServer#61). Bot đọc cùng cột đó qua `GameData::seek_range`. Đổi tầm của
con nào thì chỉ sửa dữ liệu. Không module nào giữ số 600 thay cho tầm của quái.

Tầm của một con có hai nghĩa trên server: quái tự đánh thấy người trong tầm này, và mọi quái bỏ đuổi khi cách **chỗ ở** từ tầm này trở lên.

| Việc của bot | Cách tính |
|---|---|
| Bãi an toàn | Với **từng con** tự đánh: khoảng cách tới bãi trừ tầm của con đó là phần dư. Bãi an toàn khi phần dư với mọi con ít nhất bằng tầm chiêu xa nhất của bot. Không bãi nào đạt thì chọn bãi còn dư nhiều nhất, không phải bãi cách xa nhất |
| Con tự đánh tới gần | Rời bãi khi nó vào trong tầm của chính nó. Chỗ đã nhớ của một con không che được con có tầm xa hơn |
| Đường đi | Vùng né của mỗi con là tầm của con đó (`src/gameplay/movement/AGENTS.md`) |
| Dời vì bị chắn | Theo tầm của chính con chắn. Mỗi chỗ đã rời nhớ tầm của con chắn ở đó |
| Hải Tặc | Theo tầm của con hải tặc trong nhiệm vụ (`src/gameplay/quest/AGENTS.md`) |

Các trường hợp riêng:

- **Tầm 0** (số âm cũng tính là 0): quái đứng yên, chỉ đáp trả khi bị đánh. Bot không coi nó là quái tự đánh: không né, không bỏ bãi, không
  vòng đường. Nó chắn đạn thì vẫn dời, chỉ cần ra khỏi khoảng lúc nó chắn.
- **Tầm rất lớn:** không có mức trần. Không bãi nào an toàn thì đánh ở bãi dư nhiều nhất; không có đường vòng thì đi đường thường; hết chỗ dời
  thì theo mục "Quái chắn đòn" bước 5 tới 8. Bot không đứng yên vì một con số.
- **Cột thiếu, để trống, không phải số nguyên:** GameData không nạp, worker không chạy, lỗi ghi mã quái và `SeekRange`. Server mới cũng báo lỗi.
  Không có số mặc định.
- **Đang thấy con có mã không nằm trong danh mục:** Config của bot khác Config của server. Dùng tầm xa nhất trong các quái của map đó, log một lần
  `main-hunt=SEEK-UNKNOWN monster= map= use= task=`. Chọn số xa nhất vì né thừa thì mất công, né thiếu thì chết.

Thứ tự lên bản. Không có code tương thích với dữ liệu cũ:

1. Config có mọi `SeekRange` bằng 600 (Extension#29) phải có mặt ở nơi bot đọc **trước** khi chạy bot bản này. Dữ liệu cũ ghi 250 tới 750 trong khi
   server cũ đuổi tới 600: bot mới chạy với dữ liệu cũ sẽ né thiếu.
2. Khi cả cột là 600 thì bot và server (GameServer#61) lên trước hay sau đều được: số nào cũng là 600.
3. Chỉ đổi một số khác 600 khi **cả** server và bot đã đọc cột này, và cập nhật Config của hai bên cùng lúc.
4. Lùi Config về trước Extension#29 thì phải lùi cả bot.

Kiểm trước khi chạy: `real_config_probe` in số quái theo từng `SeekRange`. Ở bước 1 phải chỉ có một dòng 600.

Khi mọi con là 600 thì bot làm y như trước contract này: cùng bãi, cùng đường, cùng chỗ dời.

Tiêu chí xong (chạy ở mọi lần build): các ca `seek_*` trong `tests/avoid_test.cpp`,
`tests/blocked_criteria_test.cpp`, `../movement/tests/mover_test.cpp`; phần #322 trong `../quest/tests/pirate_criteria_test.cpp` và
`libs/gametypes/src/tests/monster_hp_load_test.cpp`. Mọi ca cũ (GameData giả trả 600) giữ nguyên kết quả. Với Config thật toàn 600,
`tests/avoid_real_config_test.cpp` in ra đúng danh sách bãi như trước khi cài đặt.

## Quái chắn đòn (contract KiemTheMobile#276)

Ca thật QA 175, 25/12/2026: Tinh Anh đứng cách bot 59, bot đổi mục tiêu vòng tròn và đánh trượt 47 đòn trong 95 giây.

Căn cứ (GameServer `KiemThe/`, client Unity `FSPlay/KiemVu/`):

- Đạn bay thẳng (`Form` 0) trúng con gặp **sớm nhất** trên đường bay, trong bán kính `ExplodeRadius × (1 +
  ExplodeRadiusAddTimes)` (`KTSkillManager_Logic_Action.cs:212-219`). Con nào ở trong bán kính đó quanh **chỗ bắn** thì
  trúng ngay ở thời điểm 0, không xét hướng (`KTBulletManager_Core.cs:232-247`, xếp theo thời gian ở `:273`). Đạn không xuyên thì
  dừng ở con đầu tiên (`KTBulletManager_Logic.cs:111-118`). Chiêu 175 dùng đạn 117: 30 × 2 = 60, không xuyên.
- Quái cận chiến đuổi tới đúng `CastRange - 20` = 60 (`KTMonsterAI_ScriptDefault.cs:49`, `:271`), nên con bám sát luôn nằm
  trong 60 và chắn mọi hướng. Không hướng bắn nào tránh được khi đứng yên.
- Quái đuổi trong **tầm đuổi** của nó quanh **chỗ ở**; ra tới mép thì bỏ đuổi và về chỗ ở (`Monster_AI.cs:164-174`). Mỗi mã quái một
  tầm, đọc bằng `GameData::seek_range` (mục "Tầm đuổi của từng con"). Nó
  chạy nhanh bằng bot (tốc độ 12), nên chỉ thoát được bằng cách ra khỏi vùng đuổi.
- Tự đánh của client chọn con gần nhất trong tầm chiêu (`KTAutoFightManager_Target.cs:128-166`), nên thường đánh luôn con chắn;
  client không có luật dời chỗ. Tinh Anh máu gấp 40 lần quái thường (`EliteMonsterManager.cs:143-147`), bot cấp 12 đánh
  khoảng 15 phút mới chết và chỉ được tính một con cho nhiệm vụ, nên bot làm như người chơi: bước ra chỗ khác.

| Loại chiêu | Bị chắn không |
|---|---|
| Đạn bay thẳng tầm xa không xuyên (175, 21, 24, 59…) | Có |
| Chiêu tay ngắn gọi đạn bay (194 gọi 195, 38, 43, 50, 143…) | Có, cùng luật đạn bay |
| Đòn thường 1–6, chiêu đặt tại chỗ mục tiêu (`Form` 1, đạn đứng yên) | Không: nổ ngay tại mục tiêu (`KTSkillManager_Logic_Action.cs:386-402`) |
| Đạn xuyên 100 % | Trúng con chắn trước rồi bay tiếp tới mục tiêu |

Bot không cần bảng này lúc chạy: chiêu nào đã bị chắn thì biết từ kết quả server báo.

Hành vi:

1. Đòn đóng `no-effect=hit-other-target` thì đếm thêm một, log `main-hunt=BLOCKED actor=<con chắn> monster= x= y= distance=
   skill= casts=<đếm>/<hunt_blocked_limit> task=`. Vẫn đổi mục tiêu và đánh tiếp ngay (#267). Chỉ đòn trúng mục tiêu mới đếm lại từ 0;
   đổi mục tiêu hay `FOCUS` thì không.
   Con vừa hứng đòn là quái nhiệm vụ thường thì nhắm chính nó ngay ở đòn sau, log `main-hunt=FOCUS actor= casts= task=`. Quái
   nhiệm vụ thường là đúng mã quái và loại 0; loại do server gửi cho từng con ở trường 17 của `MonsterData` (`Monster.cs:174`,
   `MonsterAIType`: 1 Tinh Anh, 2 Thủ Lĩnh), nên Tinh Anh cùng mã quái không bao giờ bị nhắm.
   Chiêu vừa dời bot tới sát mục tiêu thì nhắm tiếp mục tiêu, không nhắm con hứng đòn ở chỗ cũ.
   Con chắn không phải quái nhiệm vụ thường mà có quái nhiệm vụ đứng **trước** nó thì đánh nó, không dời, log
   `main-hunt=FRONT actor= blocked-by= task=`. Đứng trước là hình chiếu của con chắn lên đường đạn xa hơn mục tiêu.
   Gần bot hơn nhưng ở phía ngược lại thì vẫn bị chắn. Chọn kiểu này mà vẫn trượt thì bỏ con đó và đếm tiếp.
2. Đủ `hunt_blocked_limit` đòn liên tiếp, kể cả khi nhiều con thay nhau hứng đòn (với quái nhiệm vụ thường, đòn đầu tiên luôn
   được nhắm lại một lần dù khóa đặt là 1): đi hết một chặng tới chỗ nằm ngoài vùng đuổi quanh con chắn (tầm của nó cộng khoảng cách
   lúc nó chắn). Chọn chỗ cạnh quái nhiệm vụ cũng nằm ngoài vùng đó trước để tới nơi là đánh được, rồi tâm bãi quái; mỗi
   nhóm gần bot trước. Log `main-hunt=RELOCATE from=<con chắn> casts= x= y= to-x= to-y= away=<cách con chắn> task=`.
3. Bot không biết chỗ ở của con chắn, nên lần dời đầu có thể vẫn trong vùng đuổi. Dời xong mà đòn đầu vẫn bị chính nó chắn, hoặc
   sau này lại bị nó chắn đủ số đòn, thì dời xa thêm một lần tầm của nó nữa: chỗ ở của nó ở đâu thì chỗ này cũng ngoài vùng đuổi.
4. Không chạy qua lại: không đứng và không chọn quái trong vùng đuổi quanh các chỗ đã rời khi còn quái chỗ khác, kể cả khi đã
   đi xa và không còn thấy con chắn. Hết quái chỗ khác thì chờ hồi sinh `reply_ms` rồi mới quay lại.
   Riêng quái nhiệm vụ thường vừa hứng đòn thì vẫn nhắm theo mục 1 khi nó còn ở gần bot, không đuổi theo nó về chỗ đã rời.
5. Hết chỗ dời, hoặc đã dời đủ xa mà vẫn bị chắn ngay, thì không dời nữa và không đứng yên: log `main-hunt=CORNERED`, dùng chiêu
   chưa bị chắn (tiến tới tầm của chiêu đó nếu cần) cho tới khi con chắn đi ra ngoài vùng đuổi hoặc không còn thấy. Mọi chiêu
   đều bị chắn, hoặc không tiến tới tầm được, thì theo mục 7.
6. Đang bị dồn thì chiêu bị chắn chỉ tạm nghỉ `reply_ms`, rồi sau ít nhất một đòn chiêu khác thì thử lại một đòn vào đúng mục tiêu đang đánh (KiemTheMobile#308: con
   chắn đã đi khỏi đường đạn mà bot vẫn đánh thường 2.615 đòn). Trúng thì dùng tiếp, log `main-hunt=RESUME skill= actor= amount=
   task=`. Bot đo máu mỗi giây lên đúng mục tiêu của từng chiêu qua `hunt_blocked_limit` đòn gần nhất; chiêu bị chắn, hoặc đã đo đủ
   đòn, mà không hơn chiêu đứng sau nó thì nghỉ tiếp (mỗi chiêu nhớ riêng hạn nghỉ của mình; chiêu trúng nhưng bị né hết chỉ nghỉ khi còn chiêu khác dùng được), log `main-hunt=HOLD skill= per-second= other= retry-ms= task=`. Con chắn là
   quái nhiệm vụ thường thì đánh chính nó bằng chiêu đó một đòn đã rồi mới đổi chiêu.
7. Không trượt mãi (QA 175, 27/12/2026: trượt liền 434 và 1147 đòn). Đang bị dồn mà thêm `hunt_blocked_limit` đòn liền không trúng thì
   bước ra một chỗ trống bất kỳ, xa như lần dời thứ hai ở mục 3, để con chắn bỏ đuổi về chỗ của nó, rồi quay lại như mục 4. Chỉ một lần, tới khi
   có đòn trúng. Hunter cộng thời gian ra đòn mà không trúng con nào, kể cả khi đổi mục tiêu (mỗi khoảng giữa hai đòn tính tối đa 10
   giây). Mốc là 2 x `hunt_probe_ms` khi đã bước ra mà vẫn bị dồn, và `hunt_max_kill_ms` khi còn đang dời.
8. Hết mốc đó thì đây là trở ngại **tạm thời**, không phải quái quá sức: không đi qua `too_strong`, không ghi `main-power=`. Trận quá 2 phút mà do
   đòn trượt (đang trượt liền `hunt_probe_ms`, hoặc bỏ thời gian trượt ra thì vừa sức) cũng xử lý như vậy. Đòn trúng mà máu quái không
   giảm đủ nhanh thì vẫn theo mục "Tối đa bao lâu một con".
   - Nhớ chỗ bị chắn trong 2 phút, mỗi lần bỏ chỗ tiếp theo mà chưa trúng đòn nào thì gấp đôi, tối đa 8 phút, áp cho mọi chỗ đang nhớ (vùng đuổi quanh con chắn, không hẹp hơn 600, riêng cho mã quái đang săn; không còn thấy con chắn thì lấy tầm xa nhất trong các quái của map), quên thời gian đã đánh các con ở đó. Log `main-hunt=STUCK
     monster= blocked-by= map= x= y= casts= dry-ms= retry-ms= task=`. Bãi và quái trong vùng đó bị bỏ qua: bot sang bãi khác của cùng mục tiêu,
     kể cả ở map khác khi `HuntGoal::map` cho phép. Chưa ra hẳn khỏi vùng đó thì chưa ra đòn.
   - Không bãi nào khác tới được: bước ra khỏi vùng đó, thôi ra đòn, `hunt` trả `false` tới khi có chỗ hết hạn, `too_strong()` rỗng, `status().reason` ghi
     quái nào chắn, ở đâu. Log `main-hunt=REST monster= map= task= reason=`. Hoạt động tự tạm thôi rồi giao lại (`quest/AGENTS.md`).
   - `HuntGoal::special` không áp mục này.

Tiêu chí xong: `tests/blocked_criteria_test.cpp` (`module_gameplay_combat_blocked_criteria`), chạy ở mọi lần build.

## Tránh quái tự đánh (KiemTheMobile#308)

Ca thật QA 175, 26/12/2026: nhiệm vụ 361 ở map 87. Bãi gần cổng nhất cách hải tặc 3002 (cấp 55, 507.800 máu) 959 đơn vị, bot đứng xa 458
nên lọt vào tầm của nó; hai bot chết 32 lần. Quái nhiệm vụ 2132 chỉ đánh trả.

- Quái thường (loại 0) chỉ đuổi khi bị đánh. Loại 1–7 (tinh anh, thủ lĩnh, boss, hải tặc, chữ đỏ, đặc biệt) tự tìm người trong tầm đuổi
  của nó (`Monster_AI.cs:221-231`), mỗi mã một tầm (mục "Tầm đuổi của từng con"). Tầm 0 thì không tự tìm ai, nên không phải tránh. Vị trí và loại lấy từ `GameData::map_spawns` (`ordinary` sai).
  Trong `Monsters.xml` chỉ có loại 3, 4, 5. Boss xuất hiện theo giờ cũng bị tính, vì GameData không có `BirthType`.
- Bãi an toàn khi cả bãi (hình vuông nửa cạnh `radius`) cách từng con đó ít nhất tầm của nó cộng tầm xa nhất của các chiêu. Chọn bãi an toàn gần
  bot nhất. Không bãi nào an toàn thì chọn bãi còn dư nhiều nhất sau khi trừ tầm từng con, không đứng yên. Công thức ở `danger.hpp`.
- Chỉ đánh quái trong bãi được chọn, quái ở chỗ an toàn hẳn, và quái đang trong tầm chiêu khi cả nó và bot đều ngoài tầm tự đánh. Tìm
  quái đi lạc (#297) cũng không ghé ô trong tầm tự đánh.
- Đang ở bãi mà một con loại 3–7 vào trong tầm của nó: nhớ chỗ gặp trong 5 phút và sang bãi khác theo luật trên, nếu còn bãi ngoài tầm nó. Mỗi
  bãi chỉ bị bỏ một lần trong 5 phút, nên không chạy qua chạy lại. Hết bãi thì đánh tiếp.
- Tinh Anh, Thủ Lĩnh (loại 1, 2) sinh ra ngay trong bãi khi giết quái thường (`EliteMonsterManager.cs`), không có trong config: vẫn theo mục
  "Quái chắn đòn", tức là chỉ dời khi nó chắn đủ `hunt_blocked_limit` đòn.
- Farm (`HuntGoal::area`) chỉ có một bãi, bãi khác do hoạt động train chọn. Đang ở bãi (tính thêm tầm chiêu) mà lọt vào tầm một con loại 3–7: thôi mục tiêu, log
  `main-hunt=AREA-LOST ... threat=<mã> actor=<id>`, `tick` trả `idle`, để train sang bãi khác. Vì sao: vòng sáng 78 của hải tặc trừ 65 nội lực mỗi nửa giây trong
  tầm 520, món ăn cấp 50 chỉ hồi 45 (QA 175, 30/12/2026, KiemTheMobile#421).
- `HuntGoal::special` (mục tiêu chính là loại đó) thì không tránh gì.
- Không có đường tới bãi an toàn nào: log `main-hunt=AVOID-OFF map= reason= for-ms= task=` rồi săn như thường trong 5 phút.
- Log `main-hunt=AVOID monster=<mã quái tự đánh> actor=<0: theo config, khác 0: đang thấy> map= distance=<cách bãi bỏ> skip-x= skip-y=
  to-x= to-y= away=<bãi chọn cách con gần nhất> task=`, một dòng cho mỗi lần đổi.

Đường đi vòng do Mover lo (`src/gameplay/movement/AGENTS.md`, "Đi vòng quái tự đánh").
Test: `tests/avoid_test.cpp` (`module_gameplay_combat_avoid`); `tests/avoid_real_config_test.cpp` in các nhiệm vụ chính tuyến phải đổi bãi trên
config server thật.

## Đòn báo trước (contract KiemTheMobile#517)

Đã cài đặt: `blast.cpp`, `BasicHunter::dodge`. Hàm thuần ở `contract/blast.hpp`. Hunter làm cho mọi trận, không riêng Thiên Võ Đường.

- Gói 50050 có cả `Radius` và `Delay` là vệt tròn sắp nổ (`read_blast`). Gói 50051 cùng mã là đã nổ. Mất gói 50051 thì quá giờ `kBlastLateMs` là hết. Đổi map thì bỏ hết vệt.
- Đang đứng trong vệt: không mở đòn mới. Đòn đã gửi thì chờ server trả lời rồi đi ngay tới `blast_exit`, bằng lệnh đi thẳng của Hunter.
  Server nhận đòn (`ack=19`) là đã trả lời, không chờ tới lúc có sát thương: đòn đóng `confirmed` với `server hunt-accepted …;result=later`, log `main-hunt=ACCEPTED`; sát thương
  tới sau vẫn vào số đo của chiêu, quái chết vẫn được đếm. Không đứng trong vệt hoặc không có lối ra thì chờ kết quả như thường. Không có lối ra thì đánh tiếp, ghi log.
- Chọn chỗ đứng để đánh: bỏ chỗ nằm trong vệt (`in_blast`) và đường đi xuyên vệt (`crosses_blast`). Không có chỗ nào thì đứng yên tới khi nổ.
- Ra khỏi vệt rồi thì đánh tiếp con đang đánh, không tính là thua hay kẹt. `status().busy` đúng trong lúc né.
- **Không dùng `Mover::avoid`:** nó bỏ qua vùng đang chứa bot nên không giúp bước ra, và mỗi map chỉ giữ một danh sách, sẽ đè danh sách của Quân doanh.
- Log: `main-hunt=DODGE blast= radius= left-ms= from-x= from-y= to-x= to-y=`; không có lối ra thì `main-hunt=DODGE-NONE blast=`.

**Map cấm đánh.** Map của chuỗi (341, 303) cấm ra chiêu theo `MapSetting.xml`, server cho riêng người trong chuỗi (`DojoManager.AllowSkill`). Hunter chỉ bỏ qua lệnh cấm khi `io.view.trying()`, mục
tiêu có `areas`, và map đó có trong `Dojo.xml`.

**Nội lực của chiêu cho mượn.** Trước `cast_shortage`, chi phí nội lực đi qua `trial_cost`: trong chuỗi là 0, sau bái sư có trần. Thiếu bước này thì bot cấp thấp tưởng không đủ nội lực và chỉ
đánh thường.

Tiêu chí xong: `tests/dojo_criteria_test.cpp`; với server giả, `tests/blast_test.cpp`: vệt hiện dưới chân thì bot ra ngoài trước lúc nổ rồi đánh lại đúng con đó; khu
vực không có `Delay` thì không né; server chưa nhận đòn thì chưa đi, nhận rồi thì đi ngay mà không mất sát thương tới sau.

## Thú cưỡi (contract thú cưỡi, KiemTheMobile#287)

`Ports::rider` rỗng thì đánh như trước. Server từ chối chiêu `HorseLimit` khi đang cưỡi (`KTSkillManager.cs:371`).

- `needs_foot(io)`: chiêu đứng đầu lúc đứng dưới đất có `horse_limit`.
- Trạng thái cưỡi hỏi `rider->footing`, không tự đọc RoleData.
- Chiêu đứng đầu có `horse_limit` (kể cả đang thiếu nội lực): xuống ngay khi vào tầm đánh của quái hoặc tầm chiêu, tùy cái nào xa hơn, để không phải xuống giữa
  trận (#308). Tầm đánh của quái theo cấp như server: từ cấp 50 là 520, dưới đó là 80 (`KTMonsterAI_ScriptDefault.cs:44-75, 183-235`).
- `Footing::mounted` (xuống được ngay): chọn chiêu như đứng dưới đất. Quái đã trong tầm và chiêu được chọn có `horse_limit` thì
  `dismount`, xuống xong đánh ngay. Chiêu dùng được trên ngựa thì không xuống, như tự đánh của client
  (`KTAutoFightManager_Logic.cs:349`).
- Còn khóa 15 giây: chỉ chọn trong chiêu dùng được trên ngựa, kể cả đòn thường. Không đứng chờ.
- `dismount` không gửi được: không gửi chiêu server chắc chắn từ chối, thử lại nhịp sau.

Tiêu chí xong: `tests/mount_criteria_test.cpp` (`module_gameplay_combat_mount`).

## Đánh người (contract KiemTheMobile#390, #391)

Đã cài đặt ở `duel.cpp`. Contract: `Duelist` trong `ports.hpp`, `contract/duel.hpp`.

**Hunter không bao giờ đánh người.** Chỉ `Duelist` làm được, và chỉ trong trận do server mở: Tống Kim, thi đấu môn phái, Tranh đoạt lãnh thổ. Mặc định khi không chắc là không đánh.

- **Trước mỗi gói ra chiêu** phải gọi `may_strike` với trạng thái lúc đó. Chỉ `Strike::yes` mới gửi. Không có đường nào khác gửi chiêu vào người.
- **Nguồn dữ liệu:** chế độ PK và phe của mình, của người khác lấy từ thẻ 10, 51 của World (gói vào map và gói 151 `RoleID:PKMode:Camp`); phe của quái từ thẻ 12. Trận đang mở theo gói 50063
  do chính Duelist nghe. Map của trận từ config server. Không dựa vào tên map, tên người, cấp, bang hội, hay danh sách nào.
- **Phép ngắn hạn:** hoạt động giao lại `DuelGoal` ở mỗi nhịp còn được đánh. Ngừng giao quá `kDuelLeaseMs` là hết phép. Vì vậy tắt công tắc, người lái, bộ não đổi việc đều ngừng đánh mà không cần ai gọi `stop`.
- **Hết phép ngay** khi: `stop()`, 50063 State 0, có 162 hoặc 123 đổi map, mình ngã, `yield_control(true)`, mất kết nối. Đang đuổi theo ai thì bỏ đuổi.
- **Chọn người đánh:** gần nhất trong số `may_strike` cho phép, người trước quái khi cách ngang nhau, trong `leash` quanh `hold`. Chiêu, tầm, hồi chiêu, nội lực theo đúng luật của Hunter khi đánh quái
  (`attack_skills`, `cast_shortage`, tốc đánh). Đang cưỡi thì xuống như Hunter.
- **Quái nên đánh trước** (`DuelGoal::prefer`, contract KiemTheMobile#466): khi chọn quái thì xét các mã này trước, trong số đó lấy con gần nhất. Người vẫn trước quái như trên. Mã đó đã bị bỏ vì
  quá sức thì xét quái khác. `tally(mã)` đếm số con đã bỏ và đã hạ trong trận; `OPEN` thì về 0.
- **Bỏ mục tiêu quá sức** (KiemTheMobile#436; chỉ áp dụng cho quái, không áp dụng cho người): đánh một con đủ `hunt_probe_ms` thì lấy máu nó còn chia cho tốc độ máu nó đang giảm.
  Tốc độ tính theo máu server báo, gồm cả đòn của đồng đội. Từ lúc bắt đầu đánh tới lúc hạ được mà quá `hunt_max_kill_ms` thì bỏ con đó và chọn con khác.
  - Con đã bỏ thì trong `hunt_max_kill_ms` kế tiếp chỉ đánh lại khi quanh đó không còn ai khác đánh được. Không đứng không.
  - Đã đánh quá `hunt_max_kill_ms` mà ước tính hạ nốt trong `hunt_probe_ms` nữa thì đánh cho xong, vì điểm chỉ tính cho người ra đòn kết liễu.
  - Đang giữ tướng phe mình thì vẫn trong `leash`, không vì đổi mục tiêu mà rời chỗ giữ.
  - Log: `duel=DROP target= hp= rate= reason=too-long`.
- **Đánh công trình** (`DuelGoal::siege`, contract KiemTheMobile#398): `siege` là mã quái của long trụ. Chỉ đánh quái có mã đó trong `leash` quanh `hold`; quái khác của trận (lính, tướng) thì bỏ qua.
  Long trụ hơn một triệu máu nên không áp dụng "Bỏ mục tiêu quá sức". Có người phe kia trong `leash`, hoặc cách mình không quá `kSiegeGuard`, thì bỏ trụ đánh người đó trước. Trụ đã về phe mình
  thì `may_strike` tự trả `same_side`: đứng giữ ở `hold`.
- **Không trả đũa:** bị đánh ở ngoài trận không phải lý do để đánh người.

**Về hòa bình.** Server tự trả về hòa bình khi vào thành, thôn, môn phái và khi đăng nhập, nhưng quên khi rời Tống Kim ra map khác (`KPlayer_Events.cs:847-907`). Vì vậy `settle`:

- `peace_due` đúng thì gửi gói 151 `<role>:0`, ý định `duel.peace`, tối đa `kPeaceTries` lần cho mỗi lần đổi map, cách nhau `kPeaceRetryMs`. Xong khi 151 của mình báo chế độ 0.
- Trong lúc đó bộ não chỉ cho Sống sót và đi lại, không cho Hunter hay Duelist đánh. Hết số lần thì báo lý do ở `status().reason`, bot về thành là server trả.
- Chỉ đụng tới chế độ 5 mà phiên này đã thấy ở map trận (`MapInfo::type` là `battle`, `factionbattle`): sự kiện khác cũng dùng chế độ 5, và lúc báo danh server
  đặt chế độ trước khi đổi map. Chế độ khác là người điều khiển chọn, để yên. Trong map trận mà chưa nghe 50063 thì không xin về, cũng không đánh.
- Bot vào lại game: `duel.peace`, `duel.cast` còn mở thì đối chiếu bằng trạng thái server lúc đó, không gửi lại.

Log: `duel=OPEN event= map= camp=`, `duel=CAST target= kind=person|monster skill=`, `duel=KILL`, `duel=HOLD reason=<Strike>` (chỉ ghi khi lý do đổi), `duel=PEACE try=`, `duel=CLOSED reason=`.

**Tiêu chí xong:** `tests/duel_criteria_test.cpp`, chạy mọi lần build. `tests/duel_test.cpp`, với World và cổng giả: mỗi cách ra khỏi trận ở trên, dù người phe kia vẫn đứng
cạnh, không còn gói ra chiêu nào; ngừng giao phép thì ngừng đánh; ở ngoài trận có người chế độ 5 đứng cạnh cũng không đánh; người cùng phe đứng gần hơn thì bỏ qua; còn chế độ 5 ở ngoài trận thì đúng một
gói 151 trong `kPeaceRetryMs`.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/combat/{planner,hunt_cooldown,evidence,quest_hunt}.hpp

## Build và test riêng

- Target `ktmbot_gameplay_combat` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_combat` chạy test trong `tests/` của module (gồm `module_gameplay_combat_impl` thử factory với cổng giả).
- `module_gameplay_combat_mana_criteria` (tiêu chí xong contract nội lực) chạy ở mọi lần build.

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

Đuổi quái như client thật (`src/gameplay/movement/AGENTS.md`, "Đi như client thật"): khi đang đi bộ tới một quái
(`Mover::walking()`), mỗi 0,2 giây Hunter xem quái đã vào tầm chưa, mỗi `decision_ms` xem có phải đổi đích không, như client `DoFollowTarget` (Client
`KiemVu/Logic/KTLeaderMovingManager.cs:50-107`). Quái đã vào tầm kỹ năng thì `Mover::cancel` (C413 tại vị trí đang tin),
nhịp sau đánh. Quái chạy làm điểm tới lệch quá `arrival_tolerance` thì `Mover::go` với điểm mới: Mover đổi đích giữa
đường, không đăng nhập lại, và quãng đuổi không tính vào thời gian đánh một con. Vết `chase` ghi điểm cũ và điểm mới.

## Contract luôn ở trong game (`contract/luon-trong-game`)

Hunter không trả `reload` ở bất kỳ nhánh nào (`TickResult` không còn giá trị đó):

| Nhánh | Trước | Sau | Client |
|---|---|---|---|
| ack 0 (`None`) hoặc 7 (`No_Target_Found`) sau đòn | `TickResult::reload` | Bỏ mục tiêu này, nhịp sau chọn mục tiêu khác (hoặc đánh lại khi quái còn thấy); tính vào `hunt_reject_limit`, quá giới hạn thì như cũ `failed` (bộ não dừng, bot vẫn đứng trong game) | `KTTCPSkilManager.cs:160-225`: chỉ báo lỗi, `ChangeAutoFightTarget` khi 2, 7, 9 |
| Ack 2 quá `hunt_reject_limit` lần liền (KiemTheMobile#496) | `failed`, bộ não dừng | Bỏ con đó trong `reply_ms` rồi đánh con khác hoặc sang bãi khác, log `main-hunt=RETARGET actor= ack=2`; đếm lại từ đầu, không bao giờ `failed` | như trên |
| Sau ack 2 không có chặng đồng bộ nào đi được | `TickResult::reload` để lấy vị trí từ server | Bỏ mục tiêu đó, chọn mục tiêu khác ở nhịp sau, log `main-hunt=RETARGET actor= reason=no-resync-leg` | như trên |

Vị trí quái sau ack 2 (KiemTheMobile#496): server dời quái về `StartPos` mà không gửi gói nào (`Monster.Reset`, `Monster_AI.cs`) mỗi khi có
thêm người thấy nó (`Global.cs:5902` thêm lại luồng quái, `KTMonsterTimerManager_Monster.cs`), cả nhóm cùng lúc. Ca thật `kttcd55374` 02/01/2027
05:35:33: gói 110 (người khác tới) rồi 0,7 giây sau đòn nào cũng bị ack 2 dù bot đứng ngay chỗ nó nhớ. Hunter gửi 211
`<role>:<quái>` cho mọi quái còn sống đang thấy, như client hỏi khi quái vừa hiện; server trả chỗ đứng thật, `WorldProjection` ghi vào
World. Chỗ mới khác chỗ lúc bị từ chối thì đuổi tới như thường; vẫn chỗ cũ thì mới đi chặng đồng bộ `resync=1`. Test:
`tests/gameplay/displaced_test.cpp` (`silent_reset`), `tests/hunter_test.cpp` (`out_of_range_forever`).

Tiêu chí xong: `tests/in_game_criteria_test.cpp` (CTest `module_gameplay_combat_in_game_criteria`, chạy luôn; PR cài đặt `feat/luon-trong-game` đã bỏ cờ `KTMBOT_IN_GAME_CRITERIA`): ack 7 và ack 0 không dừng săn, Hunter đánh tiếp.

## Ô chính trên thanh kỹ năng (contract KiemTheMobile#414)

Ca thật 30/12/2026: `ktb01d764f1` để Khốn Hổ Vân Tiếu (199, dữ liệu ghi "Chủ động hỗ trợ chiến đấu", hồi 3 giây) ở ô 1, còn Khai Thiên
Thức (194, không hồi, ra nhiều nhất) ở ô 2. Lý do: `fill_skill_bar` xếp theo lúc học và không bao giờ dời ô.

- Ô 1 là `main_slot_skill`: chiêu tấn công cấp cao nhất không có hồi chiêu. Thời gian hồi lấy từ server, không có danh sách chiêu.
  Thứ tự cố định theo `attack_skills`, không theo số đo sát thương (`hunt_skill_order`), để ô chính không nhảy qua lại giữa trận.
- `set_main_slot` đổi chỗ hai chiêu, không xóa chiêu nào. Thanh đầy mà chưa có chiêu đó thì giữ nguyên. Ô 1 là chiêu không phải
  chiêu tấn công của bot (người chơi tự đặt, như #336) thì cũng giữ nguyên.
- Chỉ làm khi `skill_bar_auto` bật, trước `pin_skill_bar`. Vì vậy muốn ô 1 là chiêu khác thì đặt `skill_bar`, bot không đè.
- Người đang điều khiển thì không gửi, như cũ. Người đặt một chiêu tấn công khác của bot vào ô 1 mà không đặt `skill_bar` thì bot xếp
  lại khi nhận quyền.
- Gói 45002 và luật mỗi nội dung gửi một lần không đổi.

Tiêu chí xong: `tests/main_slot_criteria_test.cpp`, và chạy thật: tám bot bỏ hết `skill_bar` mà ô 1 vẫn là chiêu đánh liên tục.
