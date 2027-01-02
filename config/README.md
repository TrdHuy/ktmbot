# Config hành vi bot (contract `contract/config-hanh-vi`)

Yêu cầu của owner: không viết cứng hành vi gameplay của bot. Mọi khóa và ngưỡng hành vi chỉnh được trên dashboard,
mỗi bot có file JSON config riêng, giá trị mặc định nằm trong một PR riêng để owner duyệt từng giá trị.

Tài liệu này là contract. Code cài theo đúng các mục dưới đây; muốn đổi thì đi lại quy trình §9 của
`docs/architecture.md` (PR contract riêng, owner duyệt).

## File

| File | Ai sửa | Nội dung |
|---|---|---|
| `config/behavior.schema.json` | PR contract | Mọi khóa: kiểu, khoảng, nhóm, nhãn và mô tả tiếng Việt. Không có giá trị mặc định |
| `config/behavior.default.json` | PR mặc định, owner duyệt | Giá trị cho **mọi** khóa của schema. Là nơi duy nhất có giá trị mặc định |
| `<dir>/worlds/<world>.json` | manager (API) | Ghi đè theo world, tùy chọn |
| `<dir>/groups/<group>.json` | manager (API) | Ghi đè theo nhóm bot, tùy chọn |
| `config/behavior.migrate.json` | PR contract | Bảng cho lệnh `behavior-migrate`: đổi tên khóa settings cũ, cách đọc `policy.txt` và file ngưỡng |
| `<dir>/bots/<bot_id>.json` | manager (API) | Ghi đè riêng một bot, tùy chọn. Chỉ chứa khóa khác lớp dưới |

`<dir>` là thư mục config hành vi lúc chạy: biến môi trường `KTM_BOT_BEHAVIOR_DIR` của manager và worker, không đặt thì
là `<botstore.sqlite>.behavior/` (giống thư mục trace `<botstore.sqlite>.trace`). Bước cài đặt chép
`config/behavior.schema.json` và `config/behavior.default.json` của đúng bản build vào `<dir>`; hai file này chỉ đọc lúc
chạy. Khi cần chạy `behavior-migrate` thì chép thêm `config/behavior.migrate.json`. Thư mục `<dir>` nằm ngoài repo, không commit.

File ghi đè là JSON object phẳng, khóa đúng tên trong schema, giá trị đúng kiểu JSON (công tắc là `true`/`false`, không
phải `"enabled"`). Ví dụ `bots/qa-minhgiao-1.json`:

```json
{
  "food_min": 3,
  "potion_hp_percent": 60,
  "route_travel": false
}
```

Tên world, nhóm, bot dùng làm tên file chỉ gồm `[A-Za-z0-9_.-]`, dài 1–64, không bắt đầu bằng dấu chấm.

## Schema

`config/behavior.schema.json` dùng một tập con của JSON Schema 2020-12, cộng các trường `x-`:

- Gốc: `x-version` (bằng `kBehaviorSchemaVersion` trong code), `type: object`, `additionalProperties: false`,
  `x-groups` (thứ tự nhóm trên dashboard), `x-checks` (ràng buộc trên bản hợp nhất: tổng một hay nhiều khóa số so với khóa số khác nhân hệ số hoặc với hằng
  `value`, tùy chọn `when` chỉ kiểm khi một khóa lựa chọn bằng giá trị cho trước), `properties`.
- Mỗi khóa: `type` (`boolean`, `integer`, `number`, `string` có `enum`, `array` chuỗi có `items.enum` hoặc
  `items.pattern`, `uniqueItems`, `minItems`, `maxItems`), `minimum`/`maximum` cho số, `description`, `x-label`,
  `x-group`, `x-kind` (`behavior` hoặc `technical`), tùy chọn `x-unit`, `x-enum-labels`, `x-ordered`, `x-suggest`.
- **Cấm từ khóa `default`** ở mọi chỗ. Từ khóa ngoài tập trên làm schema bị từ chối.
- `x-suggest: "skills"`: mã kỹ năng, dashboard hiện tên từ `SkillData.xml` (`combat_skills_file`).
- `x-suggest: "map_types"`: dashboard gợi ý các `MapType` lấy từ `MapConfig.xml` (`maps_file`), không có danh sách viết tay.

Hiện có 210 khóa trong 24 nhóm, `x-version` 39 (mục "Thiên Võ Đường" thêm 1 khóa; mục "Thương Hội trong Tống Kim" thêm 2 khóa; mục "Nhờ giúp, đi giúp qua chat" thêm 7 khóa; mục "Rao tìm tổ đội" thêm 4 khóa; mục "Tranh đoạt lãnh thổ" thêm 1 khóa và một mục trong `activity_order`; mục "Quân doanh" thêm 6 khóa; mục "Thương Hội" thêm 1 khóa; mục "Vượt ải gia tộc" thêm 8 khóa, một giá trị của `family_mode` và một mục trong `activity_order`; mục "Tần Lăng" thêm 2 khóa; mục "Nhận thư có quà" thêm 1 khóa; mục "Đoán hoa đăng" thêm 2 khóa và một mục trong `activity_order`; mục "Mở rương, dùng lệnh bài" thêm 1 khóa; mục "Bạch Hổ Đường" thêm 2 khóa; mục "Thi đấu môn phái" thêm 1 khóa và một mục trong `activity_order`; mục "Tống Kim" thêm 2 khóa và nhóm "Chiến trường"; mục "Bí Cảnh" thêm 4 khóa và nhóm "Bí Cảnh"; mục "Du Long Các" thêm 1 khóa; mục "Nhận quà hằng ngày" thêm 1 khóa; mục "Tiêu Dao Cốc" thêm 7 khóa và nhóm "Tiêu Dao Cốc"; mục "Bảng kỹ năng" thêm 4 khóa và nhóm "Chọn kỹ năng"; mục "Dùng hết chiêu đã học" thêm 2 khóa; mục "Farm quái, luyện nghề" thêm 1 khóa; mục "Hủy nhiệm vụ Nghĩa Quân không làm được" thêm 1 khóa; mục "Đội hạ trùm chính tuyến" thêm 2 khóa; mục "Tối đa bao lâu một con quái" thêm 3 khóa, bỏ 2 khóa; mục "Người điều khiển bot" thêm 3 khóa và nhóm "Người điều khiển bot"; mục "Thú cưỡi" thêm 6 khóa và nhóm "Thú cưỡi"; mục "Hải Tặc" thêm 9 khóa và nhóm "Hải Tặc"; mục "Đội Hải Tặc" thêm 6 khóa; bảng "Kiểm kê" bên dưới, mục "Nghĩa Quân", mục "Hái vật"; B6 thêm 8 khóa
và nhóm "Gia tộc và bang hội"; mục "Trang bị theo cấp" thêm 12 khóa; mục "Đồ danh vọng" thêm 2 khóa; mục "Khoản giữ cho đồ cơ bản" thêm 1 khóa; mục "Quái chắn đòn" thêm 1 khóa; mục "Số lần thử" thêm 1 khóa).

## Hợp nhất

Thứ tự: `default` → `worlds/<world>` → `groups/<group>` → `bots/<bot_id>`. Lớp sau đè lớp trước theo từng khóa; danh
sách thay cả danh sách, không nối. Lớp `default` phải đủ mọi khóa; lớp khác chỉ có khóa cần đè. Mỗi giá trị hiệu lực
mang nguồn (`default`, `world:qa`, `group:g1`, `bot:b1`) để dashboard và log cho biết giá trị lấy từ đâu (§3).

Sau khi hợp nhất kiểm `x-checks`, ví dụ `npc_probe_radius > 2 × arrival_tolerance`, hay khi `potential_mode = manual`
thì tổng bốn `potential_manual_*` phải lớn hơn 0.

Trần tài nguyên và `hard_deny` của world (§3, không ghi đè được) không phải hành vi: vẫn ở bảng `settings` scope world.

## Ai ghi, ghi thế nào

- `behavior.default.json` chỉ đổi qua PR có owner duyệt. Dashboard hiển thị, không sửa.
- File ghi đè chỉ manager ghi, qua `BehaviorFiles::write`: áp JSON merge patch (RFC 7396, `null` là bỏ ghi đè), kiểm
  lớp mới và bản hợp nhất, rồi ghi nguyên tử (file tạm cùng thư mục, `fsync`, `rename`). File không hợp lệ không bao giờ
  được ghi. Patch làm file rỗng thì xóa file.
- Chống ghi đè lẫn nhau: người sửa gửi `base_sha` (SHA nội dung file lúc tải); khác hiện tại thì 409, không ghi.
- Mỗi lần ghi có một dòng `audit` trong SQLite (`action = behavior_set`, `detail` gồm scope, subject, patch,
  `before_sha`, `after_sha`, nội dung file trước). Manager ghi dòng này bằng `Store::audit(action, subject, detail)` với
  subject `"<scope>:<tên>"` (`bot:b1`, `world:qa`), đọc lại bằng `Store::audits` (lịch sử) và `Store::audit_row`
  (rollback). Rollback là ghi lại nội dung trước đó qua cùng đường.
- Dashboard không ghi file trực tiếp: mọi lệnh đi qua API manager (như hiện nay).
- Sửa tay file trên máy được, nhưng sai thì worker từ chối (mục dưới).

## Worker nạp và nạp lại

- Khởi động: `open_behavior_files(dir)`. Schema hoặc default sai, thiếu khóa, sai `x-version` thì worker dừng với
  `worker-summary=FAIL reason=behavior-config ...`. Không có giá trị dự phòng trong code.
- Nhận bot: `load(bot)` trước khi xin lease. Lỗi thì không chạy bot đó: `mark_status(bot, "config_invalid")`, log
  `behavior-config=INVALID bot=<id> origin=<nguồn> key=<khóa> reason=<lý do>` cho từng lỗi.
- Hợp lệ: `brain->set_behavior_config(config)` trước nhịp đầu, log `behavior-config=APPLIED bot=<id> sha=<sha>`.
- Mỗi giây so `stamp(bot)`. Đổi thì `load(bot)`:
  - hợp lệ và `sha` khác: `set_behavior_config`, Brain chuyển cho mọi module con, áp ở quyết định kế tiếp, không vào lại
    game; log `behavior-config=APPLIED` và trace `config-reloaded`;
  - sai: giữ bản hợp lệ đang chạy (§3 "invalid config retains last valid revision"), log `behavior-config=INVALID`,
    trạng thái bot có `config_problems` để dashboard tô đỏ. Bot dừng hoặc khởi động lại thì không chạy được tới khi
    sửa file (xem "Điểm cần chốt").
- Module đọc khóa ở mỗi quyết định từ bản mới nhất (`config->integer("food_min")`...), không chép ra biến có giá trị
  mặc định. Đọc khóa không có trong schema ném `std::logic_error`: lỗi lộ ra ngay ở test của module.

## Bản đang chạy (contract `contract/noi-luc-va-ban-dang-chay`)

Ca chạy thật (PR #81, ca 3b): sửa tay `bots/<bot>.json` thành giá trị sai thì `GET /behavior/effective` chỉ có
`problems`, `values` rỗng; form dashboard hiện "chưa rõ" ở mọi ô và ô tick để trống, trong khi bot vẫn chơi bằng bản
đúng gần nhất. Manager tự nạp file nên không biết bản worker đang giữ. Worker báo bản đó qua `Store`:

- Kiểu `RunningBehavior` và `Store::put_running_behavior`, `running_behavior`, `clear_running_behavior`
  (`libs/gametypes/src/contract/store.hpp`). Persistence lưu mỗi bot một dòng (bảng `behavior_running`, khóa `bot_id`),
  ghi đè khi worker ghi lại, không ghi audit.
- Worker ghi (`worker_id`, giờ hệ thống ms):
  - áp bản đầu trước nhịp đầu và mỗi lần `APPLIED`: `sha`, `values = BehaviorConfig::json()`, `applied_ms` là lúc
    `set_behavior_config`, `checked_ms`, `file_ok = true`, `problems = "[]"`;
  - nạp lại bị `INVALID` khi đang chạy: giữ `sha`, `values`, `applied_ms` của bản đang chạy, đặt `file_ok = false`,
    `problems` là mảng lỗi của lần nạp đó, `checked_ms` mới. Sửa lại đúng bản đang chạy: `file_ok = true`, không đổi
    `applied_ms`;
  - thôi chạy bot (dừng, mất lease, `offline`, `quarantined`, worker thoát sạch): `clear_running_behavior(bot, worker_id)`.
  - Bot bị từ chối trước khi chạy (`config_invalid`) thì không ghi dòng nào: chưa có bản đang chạy.
  - Lỗi khi ghi `Store` (SQLite bận...) không làm dừng bot: log `behavior-running=FAIL bot=<id> reason=<lý do>` một
    lần, thử lại ở lần ghi kế tiếp.
- Manager: `GET /behavior/effective?id=<bot>` thêm trường `running`:
  `{"sha","values","worker","applied_ms","checked_ms","file_ok","problems","matches"}` với `values` là object nguyên văn
  của worker, `problems` là mảng, `matches = (running.sha == sha)` (`sha` của bản manager vừa hợp nhất, rỗng khi file
  sai). Không có dòng, hoặc trạng thái bot không phải `starting`/`online` (dòng cũ do worker chết giữa
  chừng) thì `running: null`. Các trường cũ giữ nguyên.
- Dashboard (`scripts/dashboard/README.md`, mục "Hành vi từng bot"): `GET /api/bot` chuyển `running` vào
  `behavior.running`.
  - File sai (`problems` khác rỗng) và có `running`: form hiện giá trị và nguồn của `running.values` (không còn "chưa
    rõ"), ô vẫn sửa được; khung cảnh báo đỏ ở đầu mục: "File config đang sai, bot vẫn chạy bản áp lúc <giờ
    applied_ms> (sha <8 ký tự đầu>). Sửa các ô báo đỏ rồi bấm Lưu." kèm danh sách `origin`, `key`, `reason` như hiện nay.
  - File sai và `running: null`: giữ "chưa rõ", thêm dòng "Bot chưa chạy được vì file config sai" khi trạng thái bot
    là `config_invalid`.
  - File đúng mà `matches = false` quá 5 s: dòng vàng "Bot chưa nhận bản mới (đang chạy sha <8 ký tự>)".
  - Lưu từ form khi file sai: patch tính từ giá trị trên form so với file đang có, như hiện nay; `base` là `file_sha`.
- Tiêu chí xong (test sau cờ `KTMBOT_RUNNING_CONFIG_CRITERIA`, mỗi PR cài đặt bỏ điều kiện cho test của mình):
  - persistence: `src/persistence/tests/running_criteria_test.cpp` (`module_persistence_running_criteria`): ghi, đọc,
    ghi đè, xóa đúng worker, worker khác không xóa được, dữ liệu còn sau khi mở lại file;
  - worker: ca `behavior_running_reported` trong `src/worker/tests/run_test.cpp` (`module_worker_running_criteria`):
    bản đầu ghi trước nhịp đầu, file sai giữ `sha` và đặt `file_ok = false`, sửa lại thì `file_ok = true`, dừng thì xóa;
  - manager: `src/manager/tests/running_criteria_test.cpp` (`module_manager_running_criteria`): file bot sai mà Store có
    bản đang chạy thì `/behavior/effective` trả `running` đủ trường, `matches = false`; bot `offline` thì `running: null`;
  - dashboard: `tests/dashboard_test.py` thêm ca file sai có bản đang chạy (form hiện giá trị đang chạy và khung cảnh
    báo), chạy khi đặt `KTMBOT_RUNNING_CONFIG_CRITERIA=1` trong môi trường của CTest `dashboard`;
  - ca 175 (agent điều phối): lặp ca 3b của PR #81, ảnh form có giá trị đang chạy và cảnh báo đỏ thay vì "chưa rõ".

## Nghĩa Quân (contract B5, `x-version` 4)

Chỉ thêm khóa nên file ghi đè cũ không cần chuyển; `behavior.migrate.json` chỉ lên `x-version` 4 cùng schema (bản 3 là của contract nhat-ky-bot, merge trước). Hành vi
đầy đủ ở `src/gameplay/quest/AGENTS.md` mục "Nghĩa Quân (contract B5)", bộ não ở `src/gameplay/AGENTS.md`.

| Khóa | Nhóm | Mặc định | Lý do |
|---|---|---|---|
| `activity_army` | hoat_dong | `true` | Mọi hoạt động mặc định bật; hoạt động nào chưa đủ điều kiện thì bot bỏ qua |
| `army_max_per_day` | nghia_quan | `0` | Làm tới khi server hết lượt (50/ngày, `TaskDailyArmyManager.cs:190`); không tốn tiền |
| `army_unfit` | nghia_quan | `cancel_any` (bản 4 tới 16 là `cancel`) | Hủy không mất phí và server giao nhiệm vụ khác ngay (`:780-799`); lý do đổi ở mục "Hủy nhiệm vụ Nghĩa Quân không làm được" |
| `army_cancel_max` | nghia_quan | `5` | Chỉ dùng với `army_unfit` = `cancel`. Server không mất chuỗi liên tiếp trong 5 lần hủy đầu mỗi ngày (`:788-796`); hết thì như `skip` |
| `army_craft` | nghia_quan | `true` | Bật cùng nhiệm vụ Nghĩa Quân. Chế đồ tốn tinh lực, hoạt lực và có thể phải mua nguyên liệu bằng bạc |
| `army_recheck_ms` | nghia_quan | `3600000` | Server đặt lại lượt theo giờ máy chủ, bot không biết múi giờ: xét lại mỗi giờ, tối đa khoảng 24 lần về NPC mỗi ngày |

Không thành khóa: lựa chọn "Hoàn Thành Nhanh (300 đồng)" (lựa chọn 31). Bot không bao giờ chọn vì trừ đồng (tiền nạp),
xem "Điểm cần chốt" của PR contract.

## Hải Tặc (contract Hải Tặc, `x-version` 11)

Chỉ thêm khóa nên file ghi đè cũ không cần chuyển; `behavior.migrate.json` chỉ lên `x-version` 11. Hành vi đầy đủ ở
`src/gameplay/quest/AGENTS.md` mục "Hải Tặc (contract Hải Tặc)".

| Khóa | Nhóm | Mặc định | Lý do |
|---|---|---|---|
| `activity_pirate` | hoat_dong | `true` | Mọi hoạt động mặc định bật; hoạt động nào chưa đủ điều kiện thì bot bỏ qua |
| `pirate_max_per_day` | hai_tac | `0` | Làm tới khi hết 6 lượt server cho; không tốn tiền |
| `pirate_unfit` | hai_tac | `cancel` | Giữ nhiệm vụ không tới được thì bot kẹt ở nó mãi; hủy chỉ mất 1 lượt |
| `pirate_cancel_max` | hai_tac | `2` | Mỗi lần hủy mất 1 trong 6 lượt: chừa ít nhất 4 lượt để đánh |
| `pirate_recheck_ms` | hai_tac | `3600000` | Như `army_recheck_ms`: bot không biết múi giờ máy chủ |
| `pirate_wait_max_ms` | hai_tac | `900000` | Bằng ba lần thời gian hồi sinh 300 giây của hải tặc |
| `pirate_fight_max_ms` | hai_tac | `3600000` | Ước lượng từ log: bot cấp 47 gây khoảng 280 máu mỗi giây, 507.800 máu mất 30–50 phút |
| `pirate_stronger_percent` | hai_tac | `20` | Đủ lớn để không nhầm với dao động khi đo: cùng một bot đo hai lần ra 272 và 293 máu mỗi giây, lệch 8% |
| `pirate_weak_max_ms` | hai_tac | `86400000` | Một ngày làm hoạt động khác mà không mạnh thêm 20% thì báo người vận hành |

Không thành khóa: lựa chọn "Hoàn Thành nhanh (300 đồng)" (2525), bot không bao giờ chọn; cấp 50, uy danh 20 và 6 lượt là luật
server.

## Đội Hải Tặc (contract đội Hải Tặc, `x-version` 12)

Chỉ thêm khóa. Hành vi ở `src/gameplay/quest/AGENTS.md` mục "Đi săn theo đội" và `src/gameplay/social/AGENTS.md` mục "Đội tự lập".

| Khóa | Mặc định | Lý do |
|---|---|---|
| `pirate_party` | `true` | Mọi hoạt động mặc định bật; hoạt động nào chưa đủ điều kiện thì bot bỏ qua |
| `pirate_fight_goal_ms` | `600000` | Với 507.800 máu và bot gây 280 máu mỗi giây thì ra 4 người; bot 110 máu mỗi giây ra 8, nên đi mạnh lên trước |
| `pirate_party_every_ms` | `3600000` | Mỗi giờ một lần, bot không bỏ việc khác quá lâu |
| `pirate_party_wait_ms` | `600000` | Đủ để về thành; nếu không đủ người thì mất tối đa 10 phút mỗi giờ |
| `pirate_party_outing_ms` | `3600000` | Khoảng ba tới bốn lượt với trận 10 phút cộng đi lại |
| `pirate_rally_ms` | `300000` | Bằng thời gian hồi sinh của hải tặc |

Không thành khóa: tối đa 6 người (`KTTeamManager.MaxTeamSize`), khoảng 2000 quanh xác là luật server; tầm đuổi của hải tặc đọc từ `Monsters.xml` (KiemTheMobile#322).

## Thú cưỡi (contract thú cưỡi, `x-version` 13)

Chỉ thêm khóa và một giá trị enum nên file ghi đè cũ không cần chuyển. Hành vi đầy đủ ở `src/gameplay/mount/AGENTS.md`;
mua, mặc, bán Mã bài ở `src/gameplay/economy/AGENTS.md`, mục "Mã bài".

| Khóa | Nhóm | Kiểu | Mặc định | Ý nghĩa |
|---|---|---|---|---|
| `mount_use` | thu_cuoi | boolean | `true` | Cưỡi thú khi đi xa |
| `mount_min_gain_ms` | thu_cuoi | integer 500–120000 ms | `3000` | Cưỡi phải nhanh hơn đi bộ ít nhất chừng này |
| `mount_calm_ms` | thu_cuoi | integer 0–60000 ms | `3000` | Bot cần đánh dưới đất vừa mất máu thì chưa lên ngựa |
| `mount_exchange` | thu_cuoi | boolean | `true` | Thiếu bạc thường mua ngựa thì đổi bạc khóa ở Chủ Thương Hội |
| `mount_exchange_prestige_keep` | thu_cuoi | integer 0–10000 điểm | `20` | Uy danh còn lại sau khi đổi không dưới mức này |
| `mount_reply_ms` | ky_thuat | integer 1000–15000 ms | `3000` | Chờ server xác nhận lên, xuống ngựa |
| `gear_slot_priority` (đổi) | trang_bi | thêm giá trị `horse` | `horse` đứng cuối | Mua Mã bài sau khi mọi vị trí khác đã có đồ |

Vì sao `mount_min_gain_ms` là 3000: ngựa rẻ nhất cho 30 %, đo theo công thức server là nhanh hơn 1,25 lần (tốc 12 lên 15).
Lên ngựa tốn một lượt hỏi đáp server và khóa trạng thái 15 giây, nên quãng dưới 15 giây đi bộ không đáng. Trong nhật ký tám
bot (3.263 chặng, 13,5 giờ đi), chặng từ 15 giây chiếm 86 % thời gian đi, từ 20 giây chiếm 80 %.

Vì sao `mount_exchange_prestige_keep` là 20: nhiệm vụ Hải Tặc đòi 20 uy danh, còn chính tuyến 342 (cấp 50) cho 21. Bot đổi được đúng một
phần 10.000 bạc rồi mua ngựa 2.400 bạc mà vẫn làm được Hải Tặc. Tỉ lệ đổi, mỗi phần 10.000 và trần 120.000 một tuần là luật server.

Giãn cách 15 giây giữa hai lần đổi trạng thái là luật của server (`KTGlobal.cs:273`) nên ở trong code (mục "Ranh giới").

Tiêu chí xong: `module_gameplay_mount_criteria`, `module_gameplay_movement_mount`, `module_gameplay_combat_mount`,
`module_gameplay_economy_mount`, `module_gameplay_mount_brain`.

## Người điều khiển bot (KiemTheMobile#294, `x-version` 14)

Chỉ thêm khóa nên file ghi đè cũ không cần chuyển; `behavior.migrate.json` chỉ lên `x-version` 14. Hành vi ở
`src/worker/AGENTS.md`, mục "Người điều khiển bot". Đọc bởi worker, có hiệu lực ngay cả khi đang có người điều khiển.

| Khóa | Nhóm | Mặc định | Lý do |
|---|---|---|---|
| `control_yield_ms` | dieu_khien | `15000` | Owner chốt: bot nhường trong khoảng 15 giây; bằng `reply_ms`, hạn chờ server của hầu hết thao tác |
| `control_link_grace_ms` | dieu_khien | `30000` | Owner chốt: mất kết nối quá 30 giây thì trả lại cho bot |
| `control_idle_ms` | dieu_khien | `300000` | Owner chốt: không thao tác 5 phút thì trả lại cho bot |

Không thành khóa: giới hạn cỡ gói, số gói mỗi giây và danh sách lệnh bị chặn (`libs/gametypes/src/contract/control.hpp`), vì đó là
bảo vệ phiên game, không phải hành vi.

## Tối đa bao lâu một con quái (KiemTheMobile#298, `x-version` 15)

Luật ở `src/gameplay/combat/AGENTS.md` (tính thời gian) và `src/gameplay/quest/AGENTS.md` (nâng sức mạnh, để lại, đánh lại). Chỉnh được cho từng world, nhóm, bot; có hiệu
lực ngay, cả khi đang đánh hoặc đang để lại một con.

| Khóa | Nhóm | Kiểu | Mặc định | Lý do |
|---|---|---|---|---|
| `hunt_max_kill_ms` | san_quai | integer 10000–3600000 ms | `120000` | Owner chốt: tối đa 2 phút một con, mọi con quái |
| `hunt_probe_ms` | san_quai | integer 5000–60000 ms | `10000` | Tính lại sau 10 giây đánh thì đúng 97 % |
| `hunt_kill_slack_percent` | san_quai | integer 0–50 % | `10` | Con gần chết thì đánh nốt; bỏ là mất trắng hai phút |

Luật chéo: `hunt_max_kill_ms` ít nhất bằng hai lần `hunt_probe_ms`.

Bỏ hai khóa để không có hai luật cho một việc:

- `hunt_max_actions` (trần 1024 thao tác một con): thay bằng `hunt_max_kill_ms`.
- `weak_kill_ms` (đánh một con quá 60 giây thì bỏ đi mua đồ): trái với mốc 2 phút.

Chuyển file ghi đè cũ: `behavior.migrate.json` có `overrides_drop`. Lệnh `behavior-migrate` xóa các khóa đó khỏi mọi file trong `worlds/`, `groups/`, `bots/` (liệt kê bằng
`BehaviorFiles::overrides`), không đổi sang giá trị nào, vì số thao tác không quy ra thời gian được. Mỗi file đã sửa ghi một dòng audit và in `dropped=<khóa> scope= subject=`.
File chỉ còn `{}` thì xóa. Khóa lạ khác vẫn báo lỗi và dừng trước khi ghi. Chạy lại lần hai không đổi gì.

Thứ tự triển khai: file cũ còn hai khóa này là file sai với schema 15 và bot sẽ báo `config_invalid`. Vì vậy dừng worker và manager, thay bản, chạy `behavior-migrate`, rồi mới bật lại.

## Đội hạ trùm chính tuyến (KiemTheMobile#318, `x-version` 16)

Luật ở `src/gameplay/quest/AGENTS.md`, mục "Tự tổ đội hạ trùm chính tuyến". Chỉnh được cho từng world, nhóm, bot, có hiệu lực ngay; đang trong trận thì đánh nốt.

| Khóa | Nhóm | Kiểu | Mặc định | Lý do |
|---|---|---|---|---|
| `boss_party` | to_doi | boolean | `true` | Mọi hoạt động mặc định bật; hoạt động nào chưa đủ điều kiện thì bot bỏ qua |
| `boss_party_help_ms` | to_doi | integer 0–86400000 ms | `7200000` | Bot không kẹt trùm giúp tối đa 2 giờ trong 24 giờ; 0 là chỉ gọi đội cho mình |

Dùng chung với đội Hải Tặc, không thêm khóa: `pirate_party_every_ms` (lệch nửa nhịp), `pirate_party_wait_ms`, `pirate_party_outing_ms`, `pirate_rally_ms`. Các khóa này có tác
dụng với đội trùm cả khi `pirate_party` tắt. Mốc thời gian mỗi con vẫn là `hunt_max_kill_ms`.

File ghi đè cũ không phải sửa.

## Hủy nhiệm vụ Nghĩa Quân không làm được (KiemTheMobile#327, `x-version` 17)

Luật ở `src/gameplay/quest/AGENTS.md`, mục "Nghĩa Quân (contract B5)". Chỉnh được cho từng world, nhóm, bot, có hiệu lực ngay.

| Khóa | Nhóm | Kiểu | Mặc định | Lý do |
|---|---|---|---|---|
| `army_unfit` | nghia_quan | `cancel_any`, `cancel`, `skip` | `cancel_any` (trước là `cancel`) | Giữ nhiệm vụ không làm được thì chuỗi cũng không tăng và sang ngày về 0, nên dừng hủy để giữ chuỗi không được gì |
| `army_cancel_row_max` | nghia_quan | integer 1–100 lần | `10` | Khóa mới. Chặn hủy mãi khi mọi nhiệm vụ đều không làm được. Cấp 55 có 12 trong 33 nhiệm vụ là chế đồ, gặp liền 10 cái chỉ khoảng 4 phần 100.000 |

File ghi đè cũ không phải sửa. Bot đang ghi đè `army_unfit` là `cancel` hoặc `skip` thì giữ cách cũ.

## Nhận quà hằng ngày (KiemTheMobile#386, `x-version` 22)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên.

| Khóa | Nhóm | Kiểu | Mặc định | Lý do |
|---|---|---|---|---|
| `gift_claim` | hoat_dong | boolean | `true` | Khóa mới. Quà miễn phí, nhận tại chỗ, không làm bot bỏ việc đang làm |

Dùng lại `reply_ms`, `decision_ms`. Muốn túi hay có đủ 10 ô thì đặt `sell_free_slots` thành 10. File ghi đè cũ không cần chuyển.

## Bạch Hổ Đường (KiemTheMobile#394, `x-version` 26)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_bai_hu_tang` | `true` | Trong đó có người chơi khác đánh nhau; bot chỉ chạy, không đánh lại |
| `bai_hu_tang_stronger_percent` | `20` | Như `xoyo_stronger_percent` |

Không thành khóa: giờ báo danh, giờ từng tầng, cấp, cửa, quái, trùm đọc từ config server.

## Bí Cảnh (KiemTheMobile#392, `x-version` 24)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_mi_jing` | `true` | Mọi hoạt động mặc định bật; hoạt động nào chưa đủ điều kiện thì bot bỏ qua |
| `mi_jing_party_every_ms` | `14400000` | Một lượt 2 giờ, mỗi ngày 2 lượt: hẹn mỗi giờ là thừa |
| `mi_jing_party_offset_ms` | `10200000` | Phút 50–60 không trùng giờ hẹn nào; 6 mốc trong ngày cũng không trùng giờ báo danh Bạch Hổ Đường (08:50, 11:50, 14:50, 19:50) |
| `mi_jing_party_wait_ms` | `600000` | Như `xoyo_party_wait_ms` |

Không thành khóa: cấp, số lượt, thời gian, vật phẩm, quái đọc từ config server. Đánh được quái hay không theo `hunt_max_kill_ms`.

## Tiêu Dao Cốc (KiemTheMobile#387, `x-version` 21)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_xoyo` | `true` | Mọi hoạt động mặc định bật; hoạt động nào chưa đủ điều kiện thì bot bỏ qua |
| `xoyo_min_pass_percent` | `50` | Owner chốt: đi khi qua được ít nhất nửa số ải dễ |
| `xoyo_stronger_percent` | `20` | Như `pirate_stronger_percent`: lớn hơn dao động khi đo |
| `xoyo_second_round` | `rewarded` | Từ ải qua thứ sáu trong ngày server không cộng uy danh, danh vọng |
| `xoyo_party_every_ms` | `3600000` | Bằng `pirate_party_every_ms`, để hai giờ hẹn không trôi vào nhau |
| `xoyo_party_offset_ms` | `900000` | Hải Tặc hẹn phút 0–10 của mỗi nhịp, hạ trùm phút 30–40; Tiêu Dao Cốc phút 15–25 |
| `xoyo_party_wait_ms` | `600000` | Như `pirate_party_wait_ms` |

Không thành khóa: độ dễ, 6 người, 60 giây thêm của mỗi ải là luật server; cấp, số lượt, giờ mở, máu, thời gian ải đọc từ config server.

## Du Long Các (KiemTheMobile#389, `x-version` 23)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_you_long` | `true` | Hiện Chiến Thư chỉ mua được bằng đồng, nên bot thường không có và bỏ qua |

Mốc "đủ sức" dùng chung `hunt_max_kill_ms`. Cấp, số trận mỗi ngày, vật phẩm, máu đối thủ, số lần đánh lại đọc từ config server.

## Tống Kim (KiemTheMobile#390, `x-version` 25)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_song_jin` | `true` | Bot đánh người chơi khác, chỉ trong trận |
| `song_jin_per_day` | `1` | Một trận chiếm một giờ, đè cả ba giờ hẹn trong giờ đó |

Không thành khóa: cấp, ngày, giờ, thời gian, map, điểm tối thiểu đọc từ config server; mức lệch 3 người, 7 ô túi là luật trong mã server.

## Thi đấu môn phái (KiemTheMobile#391, `x-version` 27)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa và một mục cuối trong `activity_order`, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_faction_battle` | `true` | Bot đánh người chơi khác, chỉ trong trận. Phái chỉ có một người thì server hủy trận |

Không thành khóa: ngày, giờ, cấp, map đọc từ config server; đi trước 5 phút, mã NPC nhận thưởng là số trong code.

## Thương Hội (KiemTheMobile#388, `x-version` 33)

Luật ở `src/gameplay/quest/AGENTS.md`, mục cùng tên. Chỉ thêm một khóa, file ghi đè cũ không cần chuyển. `firm` đã có sẵn trong `activity_order` từ trước.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_firm` | `true` | Owner chốt 01/01/2027: làm và bật. Nhiệm vụ không tự làm được thì hủy, mất một lượt |

Không thành khóa: cấp, uy danh, số lượt mỗi tuần, mốc thưởng, nguồn của từng món đọc từ config server. Mức quá sức của con canh dùng lại `hunt_max_kill_ms`. Uy danh giữ lại khi đổi
bạc là số lớn hơn giữa `mount_exchange_prestige_keep` và mức vào của server. Thời gian tạm thôi, thời gian chờ một món là số trong code (`contract/firm.hpp`).

## Thiên Võ Đường (KiemTheMobile#517, `x-version` 39)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_dojo` | `true` | Bật sẵn như các hoạt động khác. Server không mở chuỗi thì bot chơi như cũ |

Không nằm trong `activity_order`: đang ở trong chuỗi thì đó là việc duy nhất. Không thành khóa: chặng, map, quái, số lượng, bộ chiêu đọc từ config server; phái và nhánh dùng lại `build_faction`,
`build_branch`, `build_branch_auto`. Thời gian chờ, số lần thử là số trong `contract/dojo.hpp`.

## Thương Hội trong Tống Kim (KiemTheMobile#466, `x-version` 38)

Luật ở `src/gameplay/quest/AGENTS.md` (giữ hay hủy) và `src/gameplay/activities/AGENTS.md`, mục "Tống Kim" (trong trận). Chỉ thêm khóa, file ghi đè cũ không cần chuyển. Cả hai ở nhóm `chien_truong`.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `song_jin_loot` | `true` | Đồ rơi trong trận trước nay bỏ phí, và lệnh bài Thương Hội chỉ rơi ở đó |
| `firm_song_jin` | `true` | Hủy thì mất một lượt và mất mốc thưởng 40 của tuần |

Không thành khóa: nhiệm vụ nào, món nào, quái nào, map nào, giờ nào đều đọc từ config server. Số trận mỗi ngày vẫn theo `song_jin_per_day`, không đi thêm vì Thương Hội. Khoảng cách an toàn, thời
gian hoãn là số trong code (`contract/song_jin.hpp`). Mức quái quá sức dùng lại `hunt_max_kill_ms`.

## Nhờ giúp, đi giúp qua chat (KiemTheMobile#468, `x-version` 37)

Luật ở `src/gameplay/social/AGENTS.md` (câu chữ), `src/gameplay/activities/AGENTS.md` (đi giúp), `src/gameplay/quest/AGENTS.md` (nhờ giúp). Chỉ thêm khóa, file ghi đè cũ không cần chuyển.
Cả bảy khóa ở nhóm `to_doi`.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `help_ask`, `help_go` | `true` | Bot có mặt để giúp người chơi |
| `help_wait_ms` | 5 phút | Đủ để người ở cách vài map đi tới; lâu hơn là đứng không |
| `help_people` | 2 | Người chơi thường không nói cần mấy người; nhiều hơn thì thành cả đám bot kéo tới |
| `help_max_hops` | 3 | Khoảng 5 phút đi đường |
| `help_max_ms` | 20 phút | Đủ hạ con 800.000 máu với năm bot, còn dư giờ để hái |
| `help_per_person_hour` | 2 | Không ai giữ được bot làm của riêng |

Không thành khóa: danh sách từ để hiểu câu nhờ, tổng bốn lần một giờ, một ngày không giúp lại người đã làm bot ngã: số và chữ trong `contract/help_chat.hpp`, `contract/help.hpp`.
Mức quái quá sức dùng lại `route_danger_margin`.

## Rao tìm tổ đội (KiemTheMobile#467, `x-version` 36)

Luật ở `src/gameplay/social/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển. Cả bốn khóa ở nhóm `to_doi`.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `party_shout` | `true` | Bot có mặt để người chơi có đội mà vào |
| `party_shout_again_ms` | 5 phút | Giờ gom mặc định 10 phút: câu hai rơi đúng giữa |
| `party_seats_kept` | 2 | Đội vẫn có bốn bot, đủ để đi nếu không ai tới |
| `party_hold_ms` | 2 phút | Đủ để bot đang đứng chờ vào nốt, không lùi giờ đi |

Không thành khóa: cấp 20 và 15 giây một câu là luật server; tối đa hai câu mỗi chuyến là số trong `contract/shout.hpp`.

## Tranh đoạt lãnh thổ (KiemTheMobile#398, `x-version` 35)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_guild_war` | `true` | Bật sẵn như các hoạt động khác. Bot chưa có bang hội thì tự bỏ qua |

Không thành khóa: ngày giờ, lãnh thổ, long trụ, Quan Lãnh Thổ đọc từ config server. Số trụ phải giữ, cấp nhận thưởng chỉ có trong code server nên là số trong `contract/guild_war.hpp`. Số lần ngã dùng lại
`revive_per_hour`.

## Quân doanh (KiemTheMobile#396, `x-version` 34)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển. `military_camp` đã có sẵn trong `activity_order` từ trước.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_military_camp` | `true` | Bật sẵn như các hoạt động khác. Bot chưa đủ cấp hoặc chưa đủ sức thì tự bỏ qua |
| `military_camp_party_every_ms`, `_offset_ms`, `_wait_ms` | 4 giờ, lệch 1 giờ 50 phút, chờ 10 phút | Mỗi ngày có 4 lượt chung ba phó bản, 6 giờ hẹn; xen giữa giờ hẹn Vượt ải gia tộc và Bí Cảnh |
| `military_camp_min_people` | `5` | Chủ dự án chọn ngày 1/1/2027. Giới hạn 1–6 vì đội của game tối đa 6 người; server cần nhiều hơn thì theo server (từ KiemTheMobile#459 là 4) |
| `military_camp_stronger_percent` | `20` | Như `xoyo_stronger_percent` |

Không thành khóa: cấp, số lượt, map, tầng, nhiệm vụ, vị trí đọc từ config server. Mốc quá sức của một quái thường dùng lại `hunt_max_kill_ms`. Mức đủ sức và lúc nào coi là kẹt tính theo phần của thời gian phó bản, là số trong code
(`contract/military_camp.hpp`).

## Vượt ải gia tộc (KiemTheMobile#395, `x-version` 32)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên; phần gia tộc ở `src/gameplay/social/AGENTS.md`. File ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_family_fuben` | `true` | Owner chốt 01/01/2027: làm và bật. Bot chưa đủ cấp, chưa có gia tộc hoặc chưa đủ sức thì tự bỏ qua |
| `family_fuben_max_level` | `99` | Từ cấp 100 mỗi trùm chỉ cho 1 kinh nghiệm. Là khóa để người vận hành mở cho bot cấp cao đi lấy Đồng Tiền Cổ |
| `family_fuben_kill_ms` | `600000` | Phó bản dài 2 giờ mà chỉ có hai trùm, nên mốc 2 phút của `hunt_max_kill_ms` quá chặt: sẽ đòi mỗi bot 1.000 máu mỗi giây |
| `family_fuben_stronger_percent` | `20` | Như `xoyo_stronger_percent`. Thua thì nghỉ tới hôm sau, mạnh hơn chừng này thì đi lại sớm hơn |
| `family_fuben_party_every_ms`, `_offset_ms`, `_wait_ms` | 4 giờ, lệch 50 phút, chờ 10 phút | Xen giữa các giờ hẹn Bí Cảnh |
| `family_mode` | `found` (trước là `off`) | Bot tự lập gia tộc. `family_name` rỗng thì vẫn không làm gì, nên chưa điền tên là như cũ |
| `family_member` | `[]` | Không duyệt ai cho tới khi người vận hành ghi tên |

Để năm bot đi được: ở mức world hoặc nhóm, đặt cùng một `family_name`, và ghi tên cả nhóm vào `family_member`.

Không thành khóa: cấp thấp nhất, lượt mỗi tuần, map, trùm, máu, cổng, NPC đọc từ config server. 5 người và bán kính 1.500 chỉ có trong code C# của server nên là hằng số trong
`contract/family_fuben.hpp`, có ghi nguồn.

## Tần Lăng (KiemTheMobile#397, `x-version` 31)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Thêm hai khóa. `emperor_tomb` đã có sẵn trong `activity_order` từ trước nhưng chưa ai cài đặt; mặc định nay đưa nó
xuống cuối. File ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_emperor_tomb` | `true` | Owner chốt 01/01/2027: làm và bật. Bot chưa đủ cấp hoặc chưa đủ sức thì tự bỏ qua |
| `emperor_tomb_minutes` | `0` | Dùng hết thời gian server cho. Đánh ở đây chậm hơn farm ngoài map nhiều lần, nên người vận hành cần chỗ để bớt |

Không thành khóa: cấp, giờ mở, thời lượng, NPC, map, chỗ quái, máu quái, khu an toàn, cổng lên tầng và số Dạ Minh Châu đọc từ config server. Mức quá sức dùng lại `hunt_max_kill_ms`, `hunt_kill_slack_percent`.

## Nhận thư có quà (KiemTheMobile#454, `x-version` 30)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Nhóm | Kiểu | Mặc định | Lý do |
|---|---|---|---|---|
| `mail_claim` | hoat_dong | boolean | `true` | Túi đầy thì server gửi quà qua thư. Không nhận thì món nằm đó mãi |

Dùng lại `reply_ms`, `decision_ms`. Không thành khóa: chu kỳ hỏi hộp thư là hằng trong `contract/mail.hpp`.

## Đoán hoa đăng (KiemTheMobile#393, `x-version` 29)

Luật ở `src/gameplay/activities/AGENTS.md`, mục cùng tên. Chỉ thêm khóa và một mục cuối trong `activity_order`, file ghi đè cũ không cần chuyển.

| Khóa | Mặc định | Lý do |
|---|---|---|
| `activity_lantern` | `true` | Không tốn gì, trả lời sai không bị phạt. Bot chưa đủ cấp thì tự bỏ qua |
| `lantern_random_answer` | `false` | Owner chốt 31/12/2026: bot biết trước đáp án. Bật khi muốn bot trả lời như người đoán mò |

Không thành khóa: ngày, giờ, cấp, số câu, thời gian chờ, làng và chỗ đứng của NPC đọc từ config server.

## Mở rương, dùng lệnh bài (KiemTheMobile#438, `x-version` 28)

Luật ở `src/gameplay/economy/AGENTS.md`, mục cùng tên. Chỉ thêm khóa, file ghi đè cũ không cần chuyển.

| Khóa | Nhóm | Kiểu | Mặc định | Lý do |
|---|---|---|---|---|
| `use_rewards` | mua_ban | boolean | `true` | Để trong túi thì chỉ chiếm ô, bán được 0 bạc |

Không thành khóa: rương nào mở được, số ô trống cần, số lượt mỗi ngày, mỗi tuần đọc từ `KT_ConfigRandomBox.xml` và script của vật phẩm.

## Bảng kỹ năng (KiemTheMobile#340, `x-version` 20)

Luật ở `src/gameplay/combat/AGENTS.md`, mục cùng tên; giao diện ở `scripts/dashboard/README.md`, mục cùng tên. Cả bốn khóa mặc định là
danh sách rỗng: bot tự chọn như mục "Dùng hết chiêu đã học".

| Khóa | Kiểu | Mỗi mục |
|---|---|---|
| `skill_off` | danh sách | mã kỹ năng |
| `skill_priority` | danh sách có thứ tự | mã kỹ năng |
| `skill_points` | danh sách có thứ tự | `mã:cấp muốn đạt` |
| `skill_bar` | danh sách | `ô:mã`, ô 1–10 |

Mã lặp trong `skill_points` hoặc ô lặp trong `skill_bar`: mục đứng trước có hiệu lực. File ghi đè cũ không cần chuyển.

## Dùng hết chiêu đã học (KiemTheMobile#336, `x-version` 19)

Luật ở `src/gameplay/combat/AGENTS.md`, mục cùng tên.

| Khóa | Nhóm | Kiểu | Mặc định | Lý do |
|---|---|---|---|---|
| `hunt_self_buffs` | san_quai | enum | `all` | Khóa mới: vòng sáng và chiêu bổ trợ đã tốn điểm học thì phải dùng |
| `skill_bar_auto` | san_quai | boolean | `true` | Khóa mới: người vào điều khiển bot có sẵn chiêu |
| `hunt_skill_order` | san_quai | enum | `measured` (trước là `strongest`) | Thêm lựa chọn `measured`: chiêu cấp cao ít điểm chưa chắc đánh đau hơn |
| `build_skill_order` | phat_trien | enum | `attack_first` (trước là `route_order`) | Điểm từ cấp 50 vào chiêu tấn công mới, không dồn vào kỹ năng cấp 40 |

File ghi đè cũ không cần chuyển.

## Farm quái, luyện nghề (KiemTheMobile#331, `x-version` 18)

Luật ở `src/gameplay/activities/AGENTS.md`, mục "Farm quái", và `src/gameplay/economy/AGENTS.md`, mục "Luyện nghề, chế đồ Nghĩa Quân".

| Khóa | Nhóm | Kiểu | Mặc định | Lý do |
|---|---|---|---|---|
| `activity_train` | hoat_dong | boolean | `true` | Mọi hoạt động mặc định bật; hoạt động nào chưa đủ điều kiện thì bot bỏ qua |

Không thêm khóa nào khác. Các khóa có sẵn được dùng lại:

| Khóa | Vai trò thêm |
|---|---|
| `army_craft` | Bật thì lúc rảnh bot còn uống bình, luyện nghề và chế sẵn món nộp. Mặc định `true` |
| `craft_allow_cost` | Tắt thì không luyện, không chế gì tốn điểm |
| `hunt_max_kill_ms` | Mốc 2 phút, áp cho cả Tinh Anh, Thủ Lĩnh |
| `trade_money`, `buy_max_spend`, `buy_gear_reserve` | Tiền mua nguyên liệu |
| `mount_exchange`, `mount_exchange_prestige_keep` | Đổi bạc khóa ra bạc thường, nay cho cả nguyên liệu chế |
| `sell_free_slots`, `sell_where` | Chừa ô túi, nơi bán rương thừa |

Số bình mỗi ngày, tỉ lệ rơi, điểm mỗi bình, số bình uống mỗi ngày là luật server: bot đọc `EliteEnergyDrop.xml`, `scriptitem.xml` và script của
vật phẩm lúc chạy, không có khóa. File ghi đè cũ không phải sửa.

## Thua một lần thì đổi hướng (KiemTheMobile#308, vẫn `x-version` 18)

Không thêm, bớt hay đổi kiểu khóa nên `x-version` giữ nguyên và file ghi đè cũ không cần chuyển. Luật ở `src/gameplay/quest/AGENTS.md`, mục "Quái quá sức",
`src/gameplay/combat/AGENTS.md`, mục "Bot chết là thua", và `src/gameplay/survival/AGENTS.md`, mục "Thức ăn tốt nhất, nghỉ khi chết nhiều".

Mặc định đổi, số liệu từ nhật ký 8 bot trên QA 175, 26/12 18:55 tới 27/12 16:35:

| Khóa | Cũ | Mới | Lý do |
|---|---|---|---|
| `enhance_targets` | `weapon_only` | `weapon_then_others` | Bot chết vì thiếu máu, thiếu kháng chứ không chỉ thiếu sát thương |
| `enhance_max` | `4` | `6` | Vũ khí của cả 8 bot đều đã lên +4, không còn gì để nâng, trong khi còn 45.104 đến 63.690 bạc khóa |

`supply_buy_choice`, `supply_use_choice` giữ giá trị, nay chỉ áp dụng cho bình: thức ăn luôn mua và ăn món tốt nhất cấp hiện tại dùng được.

`potion_mp_percent` giữ `0`: không uống bình nội lực, thức ăn đúng cấp là đủ (số đo ở `survival/AGENTS.md`). `revive_per_hour`, `revive_max` giữ số, đổi nghĩa như mô tả trong schema.

Chi phí cường hóa một món, tỉ lệ 100 %, tính từ `ItemEnhance.cs` và `List_Enhance_Value`. Thất bại không tụt cấp:

| Lên cấp | Vũ khí: bạc | Vũ khí: giá trị Huyền Tinh | Món khác: bạc | Món khác: giá trị Huyền Tinh |
|---|---|---|---|---|
| +1 đến +4 | 6.560 | 59.040 | 1.640 | 14.760 |
| +5 | 6.400 | 57.600 | 1.600 | 14.400 |
| +6 | 10.000 | 90.000 | 2.500 | 22.500 |
| +7 | 20.000 | 180.000 | 5.000 | 45.000 |
| +8 | 84.000 | 756.000 | 21.000 | 189.000 |

Một viên Huyền Tinh cấp 5 có giá trị 16.796, cấp 6 là 60.466. Huyền Tinh chỉ bán bằng đồng hoặc đồng khóa nên bot không mua, chỉ dùng đồ nhặt và đồ thưởng. Vì vậy
Huyền Tinh mới là giới hạn thật. Dừng ở +6 vì từ +7 chi phí gấp đôi rồi gấp tám.

## Hái vật (contract hái vật, `x-version` 5)

Chỉ thêm khóa nên file ghi đè cũ không cần chuyển; `behavior.migrate.json` chỉ lên `x-version` 5 cùng schema (3 là của nhat-ky-bot, 4 của B5, merge trước). Hành vi
đầy đủ ở `src/gameplay/loot/AGENTS.md` mục "Hái vật (contract hái vật)", phần nhiệm vụ ở `src/gameplay/quest/AGENTS.md`.

| Khóa | Nhóm | Mặc định | Lý do |
|---|---|---|---|
| `gather_reach` | thu_thap | `45` | Như client thật: đi tới chỗ cách điểm 45 rồi bấm, client không bấm khi xa hơn 50 (`GScene_Actions.cs:101, 129`). Server không kiểm khoảng cách nên đây là lựa chọn lối chơi, không phải luật server |
| `gather_fail_limit` | thu_thap | `10` | Client bấm lại mãi (`AutoQuest_CollectGrowPoint.cs:28-60`); bot cần trần để không lặp vô hạn khi bị quái đánh ngắt liên tục. 10 lần hỏng liên tiếp đủ cho map 55 có 8 điểm mọc lại sau 20 s |

Không thành khóa: thời gian thu thập, thời gian mọc lại, vị trí điểm (đọc `GrowPoints.xml` qua `GameData::grow_points`),
chờ server gửi điểm khi tới chỗ đặt trong config (`decision_ms`), chờ server trả lời một lần bấm (`reply_ms`).

## Trang bị theo cấp (contract trang-bi-theo-cap, `x-version` 7)

Chỉ thêm khóa nên file ghi đè cũ không cần chuyển; `behavior.migrate.json` chỉ lên `x-version` 7. Hành vi đầy đủ ở
`src/gameplay/economy/AGENTS.md` mục "Trang bị theo cấp (contract trang-bi-theo-cap)". PR contract đặt giá trị giữ
nguyên hành vi đang chạy (`buy_gear` tắt); PR mặc định riêng đặt giá trị dưới đây (owner duyệt):

| Khóa | Mặc định | Lý do |
|---|---|---|
| `buy_gear` | `true` | Bot cấp 27 còn mặc đồ cấp 1, ô thắt lưng, dây chuyền... trống; đồ cấp 1–5 ở cửa hàng chỉ 1 bạc mỗi món |
| `gear_slot_priority` | `weapon` `body` `head` `belt` `foot` `cuff` `amulet` `necklace` `ring` `pendant` | Vũ khí quyết định sát thương kỹ năng; áo, nón, thắt lưng, giày, hộ uyển là kháng (`damage_series_resist`), dây chuyền, phù, nhẫn, bội là phòng thủ (`adddefense_v`) nhỏ hơn |
| `buy_gear_max_hops` | `2` | Bot luyện ở map quái cạnh thôn, thành: 1–2 chặng cổng tới NPC Binh Khí, Phòng Cụ; xa hơn thì chờ lần về thôn sau |
| `buy_gear_reserve` | `1000` | Khoản giữ cho cường hóa, đồ danh vọng. Lý do cũ (Xa Phu, sửa chữa) không đúng với server, xem mục "Khoản giữ cho đồ cơ bản" |
| `trade_money` (đổi) | `bound_then_silver` | Cửa hàng trang bị cấp 1–5 và nguyên liệu chế chỉ bán bằng bạc thường; `bound` làm bot không mua được Triền Thủ, thắt lưng |
| `enhance` (đổi) | `true` | Huyền Tinh nhặt được đang nằm trong túi; bot chỉ cường hóa khi đủ Huyền Tinh cho `enhance_min_prob` 100 % (không mua được Huyền Tinh bằng bạc: chỉ có ở cửa hàng đồng), tiền công 10 % chi phí; là bước cuối, chỉ tiêu tiền dư |
| `enhance_targets` (đổi; nay đổi tiếp ở mục "Thua một lần thì đổi hướng") | `weapon_only` | Owner chốt cường hóa chỉ vũ khí: Huyền Tinh ít, vũ khí tăng sát thương trực tiếp; tiền công vũ khí tới +4 là 6560 bạc |
| `gear_steps` | `weapon` `bag` `empty_slot` `upgrade` `enhance` | Thứ tự owner chốt (đồ danh vọng thêm ở contract do-danh-vong) |
| `buy_gear_occasions` | `login` `level_up` `faction_join` `weak` `town` | Bốn dịp owner chốt, thêm `login` để bot vừa vào game với vũ khí sai loại hoặc ô trống vẫn mua được ngay |
| `buy_gear_town_map_types` | `village` `city` | Thôn, thành của `MapConfig.xml` (cùng giá trị `enhance_map_types`); phái không tính vì ít NPC bán trang bị |
| `weak_deaths` / `weak_deaths_window_ms` | `3` / `600000` | Chết 3 lần trong 10 phút: không phải chết lẻ do xui, mà quái mạnh hơn bot |
| `ready_gate` | `true` | Owner chốt: nâng sức mạnh tối đa trước khi đánh, nếu không thì đánh mãi |
| `ready_gate_checks` | `points` `weapon` `bag` `empty_slot` `upgrade` | Đủ năm tiêu chí owner nêu |

| Khóa | Nhóm | Kiểu | Ý nghĩa |
|---|---|---|---|
| `buy_gear` | trang_bi | boolean | Mua món mặc được cho vị trí trống hoặc món cấp cao hơn món đang có, ở cửa hàng gần, trong tầm tiền |
| `gear_slot_priority` | trang_bi | danh sách có thứ tự 0–11 vị trí (`weapon` `body` `head` `belt` `foot` `cuff` `amulet` `necklace` `ring` `pendant` `horse`) | Thứ tự ưu tiên vị trí khi mua; vị trí không có trong danh sách thì không mua; `weapon` còn cần `buy_weapon` |
| `buy_gear_max_hops` | trang_bi | integer 0–20 chặng | Cửa hàng cách map đang đứng tối đa số chặng cổng này |
| `buy_gear_reserve` | mua_ban | integer 0–100000000 bạc | Số dư loại tiền trả còn lại sau khi đổi đồ danh vọng, trả tiền cường hóa không dưới mức này. Vũ khí đúng loại, ô trống và nâng cấp dùng `buy_gear_basic_reserve` |
| `gear_steps` | trang_bi | danh sách có thứ tự 0–5 bước (`weapon` `bag` `empty_slot` `upgrade` `enhance`) | Thứ tự các bước lo trang bị; bước thiếu xếp sau theo thứ tự này |
| `buy_gear_occasions` | trang_bi | danh sách 0–5 dịp (`login` `level_up` `faction_join` `weak` `town`) | Chỉ mua, cường hóa vào các dịp này; ngoài dịp không bỏ hoạt động để đi tới NPC |
| `buy_gear_town_map_types` | trang_bi | danh sách `MapType` | Map tính là thành, thôn cho dịp `town` (chỉ NPC cùng map) |
| `weak_deaths` | trang_bi | integer 0–100 lần | Chết từng này lần trong `weak_deaths_window_ms` là bot yếu (dịp `weak`); 0 không xét |
| `weak_deaths_window_ms` | trang_bi | integer 1000–86400000 ms | Khoảng đếm số lần chết |
| `ready_gate` | trang_bi | boolean | Cổng sẵn sàng: trước khi bắt đầu nhiệm vụ săn, giết quái và mỗi lần lên cấp, nâng sức mạnh tối đa trong khả năng rồi mới đánh; ghi `main-outfit=READY` vào nhật ký |
| `ready_gate_checks` | trang_bi | danh sách 0–5 tiêu chí (`points` `weapon` `bag` `empty_slot` `upgrade`) | Tiêu chí của cổng sẵn sàng |

Owner chốt thứ tự ưu tiên tăng sức mạnh: vũ khí đúng cho kỹ năng chính, đồ tốt hơn trong túi, lấp ô trống, bậc cao nhất
ở cửa hàng thường, đồ danh vọng (contract do-danh-vong), cường hóa. Luật tiền: vũ khí đúng loại, ô trống và
nâng cấp giữ `buy_gear_basic_reserve`, đồ danh vọng và cường hóa giữ `buy_gear_reserve`, bạc khóa
trước rồi bạc thường (`trade_money`); đồ danh vọng và cường hóa chỉ tiêu tiền dư sau các bước mua và khi không thiếu
thức ăn, bình. Contract `libs/gametypes/src/contract/ports.hpp` thêm `OutfitSignals`, `Outfitter::set_signals`,
`Survival::supplies_short`, `Hunter::fight_ms`, `Builder::points_pending` (và `OutfitSignals::hunt_task` từ focus của
hoạt động) để Outfitter biết thiếu thức ăn, thời gian đánh một con, lúc bắt đầu săn và điểm chưa cộng.

Đổi nghĩa, không đổi kiểu: `equip` và `sell_kinds` (`worse`) dùng chung điểm so đồ mới (cấp món, rồi tài phú, rồi chỉ số
cơ bản thật); `worse` là "kém hơn hẳn" (bằng thì giữ); `buy_weapon` mua cả Triền Thủ cho nhánh có kỹ năng WeaponLimit 11
và tháo vũ khí sai loại khi không mua được. Mô tả của `trade_money` ghi rõ cửa hàng trang bị cấp 1–5 chỉ bán bằng bạc
thường.

Không thành khóa: so đồ theo cấp món trước (owner chốt trong yêu cầu), không bán đồ tặng phái và đồ nhiệm vụ, mỗi lần
mua một món (mặc xong mới mua món tiếp), chỉ mua khi túi còn ít nhất một ô trống (server từ chối khi túi đầy).

Mua gom ở cửa hàng đang đứng (KiemTheMobile#243, owner duyệt 26/12/2026): món kế tiếp theo thứ tự bán ở NPC khác thì
bot mua trước các món cho ô trống và món nâng cấp có ở NPC đang đứng, để không phải quay lại. Chỉ gom khi bạc và ô túi
đủ để thứ tự ưu tiên không mất món nào; thiếu thì mua đúng `gear_steps`, `gear_slot_priority` như cũ. Không thêm khóa,
chỉ đổi mô tả của `gear_steps`, `buy_gear`, `gear_slot_priority` nên `x-version` giữ nguyên. Luật đầy đủ ở
`src/gameplay/economy/AGENTS.md` mục "Mua gom ở cửa hàng đang đứng".

Tiêu chí xong (cờ `KTMBOT_GEAR_CRITERIA`, PR cài đặt bỏ cờ):

| Module | Test | Tiêu chí |
|---|---|---|
| `libs/gametypes` | `gamedata_gear` (`src/tests/gear_load_test.cpp`) | `ItemDef::basic` đọc `ListBasicProp` theo `Index`, thiếu thuộc tính là -1 |
| `src/gameplay/economy` | `module_gameplay_economy_gear_criteria` (`tests/gear_criteria_test.cpp`) | Tám ca trong `economy/AGENTS.md`: Cái Bang chọn Triền Thủ, bot cấp 27 thay đồ cấp 2–3, không bán đồ tốt, mua thắt lưng khi ô trống, thứ tự bước, dịp mua, luật tiền, cổng sẵn sàng; mỗi khóa mới có ca hành vi |
| `src/gameplay/survival`, `combat`, `build`, `gameplay` | test của PR cài đặt | `supplies_short`, `fight_ms`, `points_pending`, bộ não gọi `set_signals` kèm `hunt_task` (economy/AGENTS.md) |
| `src/gameplay/economy` | `module_gameplay_economy_gear_real_config` (`tests/gear_real_config_test.cpp`) | Cùng các ca trên config server thật (`KTMBOT_SERVER_CONFIG`, không có thì bỏ qua) |
| Ca 175 (agent điều phối) | | Bot Cái Bang Chưởng Cái cầm Triền Thủ và log dùng kỹ năng 128; bot cấp 27 thay đồ cấp 1 bằng đồ cấp 2–3 trong túi; ô trống được mua vào dịp (lên cấp, ở thôn); nhận nhiệm vụ giết quái thì ghé cửa hàng mua, thay đồ rồi mới đánh và nhật ký có `main-outfit=READY`; dashboard hiện mười hai khóa mới |

## Đồ danh vọng (contract do-danh-vong, `x-version` 8)

Chỉ thêm khóa và giá trị enum `repute` của `gear_steps`, nên file ghi đè cũ không cần chuyển; `behavior.migrate.json`
chỉ lên `x-version` 8. Hành vi đầy đủ ở `src/gameplay/economy/AGENTS.md` mục "Đồ danh vọng". PR contract đặt
`repute_gear` tắt (giữ hành vi đang chạy); PR mặc định riêng đặt giá trị dưới đây (owner duyệt):

| Khóa | Mặc định | Lý do |
|---|---|---|
| `repute_gear` | `true` | Bot làm nhiệm vụ Nghĩa Quân có danh vọng nhưng không đổi đồ; bước 5 của thứ tự owner chốt. Chỉ tiêu tiền dư (giữ `buy_gear_reserve`, không tiêu khi thiếu thức ăn, bình) |
| `repute_gear_kinds` | `101` | Nghĩa Quân trước (owner chốt): cửa hàng phái ở Quan Quân Nhu có ở các thôn, thành; thêm mã khác trên dashboard khi cần |
| `gear_steps` | `weapon` `bag` `empty_slot` `upgrade` `repute` `enhance` | Đồ danh vọng sau đồ thường, trước cường hóa (đã có từ contract) |

| Khóa | Nhóm | Kiểu | Ý nghĩa |
|---|---|---|---|
| `repute_gear` | trang_bi | boolean | Đủ mức danh vọng thì mua món tốt nhất mặc được ở cửa hàng cần danh vọng (kể cả cửa hàng phái ở NPC Quân Nhu); chỉ tiêu tiền dư |
| `repute_gear_kinds` | trang_bi | danh sách có thứ tự mã danh vọng (chuỗi số, DBID = phe * 100 + loại, ví dụ `101` Nghĩa Quân) | Rỗng: mọi loại; có mã: chỉ các loại đó, ngang điểm thì loại đứng trước |
| `gear_steps` (thêm giá trị) | trang_bi | thêm `repute` | Bước đổi đồ danh vọng; thiếu trong danh sách thì xếp sau `upgrade`, trước `enhance` |

Tiêu chí xong (cờ `KTMBOT_REPUTE_CRITERIA`, PR cài đặt bỏ cờ):

| Module | Test | Tiêu chí |
|---|---|---|
| `libs/gametypes` | `gamedata_repute` (`src/tests/repute_load_test.cpp`) | Dịch vụ shop theo nhánh `GetFactionID() == N`; `ShopOffer::repute`, `repute_level`, `faction`, `other_limits` |
| `src/gameplay/economy` | `module_gameplay_economy_repute_criteria` (`tests/repute_criteria_test.cpp`) | Bốn ca trong `economy/AGENTS.md`: quy tắc thuần, chọn món, Outfitter (khóa, dịp, thứ tự bước, luật tiền), Buyer |
| `src/gameplay/economy` | `module_gameplay_economy_repute_real_config` (`tests/repute_real_config_test.cpp`) | Quân Nhu có 12 cửa hàng phái; Cái Bang cấp 34 Nghĩa Quân 2 mua được bội trên config thật |
| Ca 175 (agent điều phối) | | Bot có Nghĩa Quân cấp 2 trở lên, cấp 34 trở lên ghé Quân Nhu mua bội; nhật ký có `main-outfit=REPUTE`; dashboard hiện hai khóa mới |

## Khoản giữ cho đồ cơ bản (KiemTheMobile#264, `x-version` 9)

Chỉ thêm khóa nên file ghi đè cũ không cần chuyển; `behavior.migrate.json` chỉ lên `x-version` 9. File ghi đè
đang đặt `buy_gear_reserve` vẫn giữ giá trị, nhưng giá trị đó chỉ còn áp cho `repute`, `enhance`.

| Khóa | Nhóm | Kiểu | Mặc định | Ý nghĩa |
|---|---|---|---|---|
| `buy_gear_basic_reserve` | mua_ban | integer 0–100000000 bạc | `20` | Khoản giữ của bước `weapon`, `empty_slot` và `upgrade`, tính riêng từng loại tiền |

Khoản giữ bảo vệ việc gì, xét từng loại tiền theo server:

| Chi tiêu của bot | Loại tiền | Căn cứ |
|---|---|---|
| Trang bị cấp 1–5 ở cửa hàng | bạc thường, 1 bạc mỗi món; đủ 10 vị trí là 10 bạc | `KT_Shop/ShopTab.xml` `MoneyType="1"`, `Price` của món; `ShopManager.cs:981` |
| Xa Phu (NPC 3698) | miễn phí | `LuaScripts/NPC/Common/XaPhu.lua` không gọi `CheckMoney`, `MinusMoney` |
| Sửa đồ | bạc khóa; bot chưa có bước sửa đồ | `KTLuaLib_Player.cs:684` (`MoneyType.BacKhoa`) |
| Thức ăn, bình | bạc khóa khi `food_money = bound` (mặc định) | `survival.cpp`, `restock` và `cheapest` |

Với mặc định hiện nay, không khoản nào ở trên cần bạc thường giữ lại. `20` chỉ còn ý nghĩa khi người vận hành đặt
`food_money = bound_then_silver`: đủ hai lần mua `food_batch` 5 phần thức ăn và `potion_stock` 5 bình loại 1 bạc
(2 × 10 = 20), không đủ cho loại thuốc, thức ăn đắt hơn (20 bạc trở lên mỗi phần, có từ cấp 2). Bot có 500 bạc thường mua đủ 10 món còn 490.

Tiêu chí xong (đã bỏ cờ, chạy ở mọi lần build): `module_gameplay_economy_gear_criteria`, ca 9 trong
`src/gameplay/economy/tests/gear_criteria_test.cpp`.

## Quái chắn đòn (KiemTheMobile#276, `x-version` 10)

Chỉ thêm khóa nên file ghi đè cũ không cần chuyển; `behavior.migrate.json` chỉ lên `x-version` 10. Hành vi đầy đủ ở
`src/gameplay/combat/AGENTS.md`, mục "Quái chắn đòn".

| Khóa | Nhóm | Kiểu | Mặc định | Ý nghĩa |
|---|---|---|---|---|
| `hunt_blocked_limit` | san_quai | integer 1–64 đòn | `3` | Bấy nhiêu đòn liên tiếp đều trúng con khác thì bot dời chỗ |

Vì sao là 3: một đòn trúng con khác thường do quái chạy ngang, đổi mục tiêu là đủ (#267). Ba đòn vào các mục tiêu khác
nhau mà vẫn trúng con khác thì con đó đứng sát bot và hứng mọi hướng. Mỗi đòn khoảng 2 giây nên bot mất khoảng 6 giây, còn
dưới trần 5 đòn của tiêu chí nghiệm thu. Đặt 1 thì bot dời chỗ cả khi quái chỉ chạy ngang qua.

Khoảng cách dời không phải khóa: quái đuổi trong tầm `SeekRange` của nó (`Monsters.xml`) quanh chỗ ở (`Monster_AI.cs:164-174`).
Bot đọc cùng cột đó lúc nạp (KiemTheMobile#322), thuộc loại "Luật server" trong bảng dưới.

Tiêu chí xong: `module_gameplay_combat_blocked_criteria` (`src/gameplay/combat/tests/blocked_criteria_test.cpp`).

## Số lần thử mặc, tháo, bán (KiemTheMobile#277, `x-version` 10)

Chỉ thêm khóa nên file ghi đè cũ không cần chuyển.

| Khóa | Nhóm | Kiểu | Mặc định | Ý nghĩa |
|---|---|---|---|---|
| `outfit_try_max` | trang_bi | integer 1–20 lần | `3` | Số lần gửi mặc, tháo, bán cho một món trong một phiên khi server không xác nhận mà món vẫn y nguyên |

Server bỏ gói mặc, bán tới quá sớm ("Thao tác quá nhanh!") mà không báo mã lỗi, nên bot chỉ biết qua việc hết giờ chờ.
`3`: một lần bị bỏ vì đường truyền chậm thì lần sau thường được; món server không cho mặc thật sự mất tối đa ba lần
`reply_ms` rồi thôi. Khoảng cách 1000/700/500 ms giữa các gói túi đồ là luật của server nên ở trong code (mục "Ranh giới").

Tiêu chí xong: `module_gameplay_economy_try_criteria`, chạy ở mọi lần build.

## Ranh giới: cái gì là hành vi

| Loại | Ví dụ | Ở đâu |
|---|---|---|
| Hành vi (`x-kind: behavior`) | bật tắt, ngưỡng máu, số lượng mua, loại map, trần tiền, bán kính, nhịp thao tác bot tự chọn | schema, dashboard nhóm thường |
| Kỹ thuật (`x-kind: technical`) | thời gian chờ server trả lời (`reply_ms`), chờ một đoạn đi, ngân sách tìm đường, sai số vị trí | schema, dashboard mục "Nâng cao" |
| Luật server, giao thức | `KTGlobal.ItemClickDelay` 500, `DialogClickDelay` 500, `LastPickUpDropItemTicks` 500, NPC xa quá 400 không mở hội thoại, nhặt ≤ 100, cường hóa 10–120 %, `forge < 8` | ở lại code thành hằng có trích dẫn dòng server; schema dùng làm `minimum` của khóa tương ứng |
| Đồng bộ quan sát gói tin | chờ server ghi lại túi (237) 7000/12000 ms, khóa click 500 ms sau 237, chờ kết quả đòn 2000 ms | ở lại code (kỹ thuật nội bộ, không phải lựa chọn lối chơi) |
| Vận hành worker, world | `max_sessions`, `max_online`, `max_auth_inflight`, `max_queued_bytes`, `heartbeat_grace_ms`, `decision_per_minute`, `memory_events`, `hard_deny`, `play_seconds`, `trace`, `profile`; env `KTM_BOT_MAX_AUTH`, `KTM_BOT_TRACE_MAX_MB` | bảng `settings` (scope world cho trần) hoặc env, như hiện nay |
| Giới hạn bộ đọc dữ liệu | số token Lua, độ sâu XML, `cell_size` 20, kích thước map 81920 | ở lại code |

Giới hạn giữ nhật ký hoạt động của bot (`journal_keep_days`, `journal_max_mb`, contract nhat-ky-bot) nằm trong schema,
là khóa kỹ thuật ở mục "Nâng cao". Nó không làm bot chơi khác, nhưng anh cần chỉnh được trên dashboard theo từng bot,
nhóm hoặc world. Hai khóa này khác `KTM_BOT_TRACE_MAX_MB` của trace: env đó vẫn để nguyên.

Phân loại: một giá trị là hành vi nếu đổi nó làm bot **chơi khác** (làm gì, khi nào, tốn bao nhiêu) trong khi server vẫn
chấp nhận cả hai cách. Giá trị chỉ đúng một cách vì server bắt buộc thì là luật server. Giá trị chỉ ảnh hưởng tới việc
chờ, đo và giới hạn tính toán thì là kỹ thuật.

## Kiểm kê hằng số

Khảo sát trên `feat/b4-ghep` (đã ghép B3 + B4, dòng code theo nhánh này) và `contract/di-an-toan`. Cột "Hiện tại" là chỗ code đọc hoặc viết cứng
giá trị hôm nay; cột "Giá trị" là giá trị đang dùng (mặc định trong code, hoặc file của lượt chạy thật
`ktmbot-qa/runs/s4-ghep1/knowledge/`).

| Khóa mới | Nhóm | Hiện tại | Giá trị |
|---|---|---|---|
| `activity_order` | hoat_dong | settings `activity_order`; thứ tự trong `activity.hpp:17` | thứ tự code |
| `build_faction` `build_branch` | phat_trien | `quest/main_quest.cpp:418` gọi `join_faction({0,0})`; Builder chọn ngẫu nhiên (`builder.cpp:685`) | 0, 0 (tự chọn) |
| `build_branch_auto` | phat_trien | `builder.cpp:256-257` `routes[role_id % n]` viết cứng | role_id |
| `build_join_via` | phat_trien | AGENTS build "Vào phái" bước 3: vật phẩm trong túi trước rồi NPC | item_then_npc |
| `potential_auto` `skill_auto` | phat_trien | luôn cộng khi có điểm (`builder.cpp:569,619`) | true, true |
| `potential_mode` `potential_single` `potential_manual_*` | phat_trien | luôn `split_potential` theo `FactionAttributes.xml` (`builder.cpp:41,569`) | weights; route_main; 25 × 4 (chỉ dùng khi manual) |
| `build_skill_order` | phat_trien | `plan_skill_points` duyệt `route.skills` theo thứ tự (`builder.cpp:60`) | attack_first |
| `activity_main_quest` | hoat_dong | settings `main_quest` (`activity.hpp:41`, thiếu là tắt) | tùy bot |
| `activity_army` `army_*` | hoat_dong, nghia_quan | chưa có (contract B5, mục "Nghĩa Quân") | true, 0, cancel_any, 5, 10, false, 3600000 |
| `activity_train` | hoat_dong | chưa có (mục "Farm quái, luyện nghề") | true |
| `activity_pirate` `pirate_*` | hoat_dong, hai_tac | chưa có (mục "Hải Tặc") | true, 0, cancel, 2, 3600000, 900000, 3600000, 20, 86400000; đội: true, 600000, 3600000, 600000, 3600000, 300000 |
| `boss_party` `boss_party_help_ms` | to_doi | chưa có (mục "Đội hạ trùm chính tuyến") | true, 7200000 |
| `quest_max_completed` | hoat_dong | `policy.txt` trường 8 (`quest/policy_values.hpp:38`, thiếu là 0) | 36 |
| `food_buy` `food_min` `food_batch` `food_money` `food_eat` | thuc_an | `behavior.hpp:12-16` | true, 2, 5, bound, true |
| `potion` | binh | `behavior.hpp:17` | true |
| `potion_hp_percent` | binh | `behavior.hpp:18` `potion_hp` (0 = theo policy) và `survival.cpp:51` | 50 |
| `potion_min` | binh | `survival.cpp:243` chỉ mua khi `held==0` | 1 |
| `potion_mp_percent` `potion_stock` `potion_max_uses` | binh | `survival.cpp:51-52` | 0, 5, 100 |
| `revive` `revive_per_hour` | song_sot | `behavior.hpp:19-20` | true, 6 |
| `revive_max` `sit_hp_percent` `sit_timeout_ms` | song_sot | `survival.cpp:49-50` | 16, 40, 180000 |
| `sit_map_types` | song_sot | `survival.cpp:60` `safe_map` viết cứng | village, city, faction |
| `supply_retry_ms` | song_sot | `survival.cpp:81` `supply_backoff_ms` viết cứng | 60000 |
| `supply_only_when_hunting` | song_sot | AGENTS survival: chỉ mua khi `set_focus` báo đang săn TaskType 1/2 chưa đủ | true |
| `supply_use_choice` | song_sot | `survival.cpp:156-158,177-178` chọn `per_tick` lớn nhất | strongest |
| `supply_buy_choice` | song_sot | `survival.cpp:197-208` món rẻ nhất | cheapest |
| `buy_weapon` | trang_bi | `outfitter.cpp` luôn mua vũ khí rẻ nhất khi thiếu (AGENTS economy) | true |
| `enhance_targets` | trang_bi | `outfitter.cpp` vũ khí trước rồi món khác | weapon_then_others |
| `equip` `enhance` `enhance_max` | trang_bi | `behavior.hpp:23-25` | true, false, 4 |
| `equip_gap_ms` `enhance_min_prob` `enhance_map_types` | trang_bi | `outfitter.cpp:469,472,474` | 1000, 100, village+city |
| `trade_money` | mua_ban | `behavior.hpp:26` `trade_silver` | bound |
| `buy_max_spend` | mua_ban | `buyer.cpp:159` (contract B4 chưa chốt) | 50000 |
| `sell` | mua_ban | `behavior.hpp:22` | true |
| `sell_free_slots` `sell_gap_ms` `sell_map_types` | mua_ban | `outfitter.cpp:470-473` | 5, 500, village+city+faction |
| `craft_allow_cost` | mua_ban | `crafter.cpp:106` (số 0/1) | 1 → true |
| `sell_where` | mua_ban | `outfitter.cpp:129` đi tới NPC cửa hàng gần nhất cùng map; server không kiểm NPC khi bán | npc_same_map |
| `sell_kinds` `sell_forged` | mua_ban | `surplus_equipment` (contract economy): không mặc được hoặc không hơn đồ đang mặc, kể cả đồ đã cường hóa dưới 8 | cả hai loại, true |
| `route_travel` `route_danger_margin` `route_travel_max_price` | duong_di | `movement/contract/movement.hpp:29-31` (#72) | true, 5, 0 |
| `stuck_recovery` `stuck_max_repaths` `stuck_retry_ms` | duong_di | file `movement-recovery.txt` (`mover.cpp:396`, `journey_policy.hpp`) | có file, 2, 250 |
| `hunt_reject_limit` | san_quai | file `hunt-policy.txt` (`hunter.cpp:295`, thiếu là 0) | 8 |
| `hunt_target_radius` | san_quai | `hunter.cpp:355` viết cứng | 6000 |
| `hunt_max_kill_ms` `hunt_probe_ms` `hunt_kill_slack_percent` | san_quai | chưa có (thay trần 1024 thao tác viết cứng, KiemTheMobile#298) | 120000, 10000, 10 |
| `hunt_blocked_limit` | san_quai | chưa có: bot đứng yên đánh trượt mãi (KiemTheMobile#276) | 3 |
| `hunt_skill_order` | san_quai | `attack_skills` (contract combat): RequireLevel lớn trước | measured |
| `hunt_self_buffs` | san_quai | chưa có: vòng sáng và chiêu bổ trợ đã học mà không dùng | all |
| `skill_bar_auto` | san_quai | chưa có: thanh kỹ năng trên server luôn trống | bật |
| `loot` | nhat_do | chưa có công tắc (luôn nhặt khi có GameData) | bật |
| `loot_radius` `loot_gap_ms` `loot_max_requests` | nhat_do | `looter.cpp:21-22` | 1200, 500, 1024 |
| `gather_reach` `gather_fail_limit` | thu_thap | chưa có (contract hái vật, mục "Hái vật") | 45, 10 |
| `npc_probe_attempts` `npc_probe_radius` | tim_npc | file `npc-probe.txt` (`main_quest.cpp:340`, thiếu là không dò) | 4, 200 |
| `decision_ms` | nhip | `policy.txt` trường 1 | 750 |
| `item_click_ms` | nhip | `brain.cpp:76`, `survival.cpp:52` | 500 |
| `activity_check_ms` | nhip | `brain.cpp:204` viết cứng | 1000 |
| `reply_ms` `move_wait_ms` `search_limit` `max_waypoints` `origin_tolerance` `arrival_tolerance` | ky_thuat | `policy.txt` trường 2–7 | 15000, 120000, 100000, 128, 2, 40 |
| `potion_reply_ms` `loot_reply_ms` | ky_thuat | `survival.cpp:52`, `looter.cpp:21` (thiếu là `reply_ms`) | 15000 |
| `sit_entry_settle_ms` | ky_thuat | `survival.cpp:50` | 1000 |
| `stuck_reload_timeout_ms` | ky_thuat | `movement-recovery.txt` | 15000 |
| `journal_keep_days` `journal_max_mb` | ky_thuat | chưa có: contract nhat-ky-bot thêm nhật ký từng bot (`libs/gametypes/src/contract/journal.hpp`), `x-version` 3 | 14, 64 |
| `party_mode` | to_doi | `party.mode` của `PolicyValues` (`social/party_capability.cpp:55`); bộ não chưa dựng tổ đội nên thực tế không tổ đội | off (bước 8) |
| `party_partner` | to_doi | `party.partner` của `PolicyValues` (`party_capability.cpp:56`) | [] (bước 8); B6 cho tối đa 5 |
| `follow_leader` `follow_distance` `follow_cross_map` | to_doi | chưa có (B6); `social::Policy::follow_*` của `engine.hpp` không ai dựng | false, 300, true |
| `social_retry_ms` | to_doi | chưa có (B6) | 60000 |
| `family_mode` `family_name` `guild_mode` `guild_name` | gia_toc_bang | chưa có (B6); `social::Policy::family_*`, `guild_*` của `engine.hpp` không ai dựng | off, [], off, [] |

Không đưa vào schema:

- Khóa bảng `settings` chưa có code đọc: `pvp`, `trading`, `boss_contest`, `party`, `chat_mode`, `schedule`. Thêm
  vào schema khi module cài hành vi đó (đổi schema). `party_partner` của bảng `settings` trùng tên khóa schema mới
  (bước 8) nên `behavior-migrate` chuyển như khóa cùng tên. `llm_tokens_per_day` trái §1.1 (không dùng LLM),
  đề xuất xóa khỏi bảng `settings`.
- Thư mục luật tổ đội QA (`party.txt`, `chat.txt`, `party-leave.txt`, trước đây khóa `party.resources_dir`): dữ liệu
  triển khai của lượt chạy QA cô lập, truyền qua `social::Ports::rules_dir`, không phải khóa hành vi. `party_mode`,
  `party_partner` (bước 8) thay `party.mode`, `party.partner`.
- Hằng luật server, đồng bộ gói tin, vận hành và giới hạn bộ đọc ở bảng "Ranh giới".

## Contract C++ (`libs/gametypes/src/contract/behavior_config.hpp`)

- `BehaviorSchema`, `parse_behavior_schema`: đọc schema theo tập con ở trên.
- `BehaviorConfig`: bản hiệu lực đủ mọi khóa, chỉ đọc, `flag`/`integer`/`number`/`choice`/`list`/`origin`/`sha`/`json`.
  Không có giá trị mặc định; đọc khóa lạ hay sai kiểu ném `std::logic_error`.
- `check_behavior_layer`, `merge_behavior`, `patch_behavior_layer`: hàm thuần, dùng chung cho worker, manager và test.
- `BehaviorFiles` (`open_behavior_files(dir)`): `load(bot)`, `stamp(bot)`, `read(scope, subject)`,
  `write(scope, subject, patch, base_sha, bot, dry_run)`, `defaults()` (nội dung `behavior.default.json`).
  `BehaviorSchema::text` giữ nguyên văn file schema. Manager trả nguyên văn hai file ở `GET /behavior/schema` và
  `GET /behavior/default` (không dựng lại từ `BehaviorKey`, để không mất `x-suggest`, `x-enum-labels`).
- `Capability::set_behavior_config(std::shared_ptr<const BehaviorConfig>)` trong `game_io.hpp`: thân rỗng để code cũ còn
  build; Brain và từng module override khi chuyển.
- `worker::WorkerPorts::behavior` (`BehaviorFiles*`), `manager::handle_request`/`serve` có thêm `BehaviorFiles&`.
- `Store` (`store.hpp`) có thêm `audit`, `audits`, `audit_row` (kiểu `AuditRow`) và `settings()` (kiểu `SettingRow`,
  mọi dòng bảng `settings` chưa hợp nhất). Thân mặc định ném `std::logic_error` để Store giả trong test cũ còn build;
  persistence cài cả bốn hàm.
- Bộ đọc JSON nằm trong phần cài đặt của `libs/gametypes` (không thêm thư viện ngoài, không include thư viện khác).

## API manager

Bearer token như các API khác. Lỗi kiểm trả 422 với `{"problems":[{"origin","key","reason"}]}`, lý do tiếng Việt.
Kho bận quá 1 giây thì trả 503 (`src/manager/AGENTS.md`, mục "Kho bận").

| Lệnh | Việc |
|---|---|
| `GET /behavior/schema` | Nội dung `behavior.schema.json` và `sha` |
| `GET /behavior/default` | Nội dung `behavior.default.json` (chỉ đọc) |
| `GET /behavior?scope=world\|group\|bot&subject=<tên>` | `{"json": {...}, "sha": "..."}` của file ghi đè (`{}` nếu chưa có) |
| `GET /behavior/effective?id=<bot>` | `{"values": {"<khóa>": {"value", "origin"}}, "sha", "problems": [...]}` |
| `POST /behavior?scope=&subject=&base=<sha>&actor=&dry_run=0\|1` | Thân là JSON merge patch. 200 kèm file mới, 409 khi `base` cũ, 422 khi sai |
| `GET /behavior/history?scope=&subject=` | Các dòng audit `behavior_set` |
| `POST /behavior/rollback?scope=&subject=&audit=<id>` | Ghi lại nội dung trước của dòng audit đó, cùng luật kiểm |

Sau khi chuyển, `POST /config` và `/config-reset` từ chối mọi khóa có trong schema với lý do "khóa hành vi sửa qua
/behavior". Manager kiểm bằng `behavior.schema().find(key)` trước khi gọi `Store`; persistence không biết schema.

## Dashboard

Contract ở `scripts/dashboard/README.md`, mục "Hành vi từng bot (config JSON)": form sinh từ schema lấy qua manager,
không có danh sách khóa hay mặc định riêng trong Python/JS.

## Chuyển đổi

Mỗi bước là một PR riêng vào nhánh tích hợp; đường cũ chạy tới bước 7.

1. PR này (contract). Owner duyệt.
2. PR mặc định `config/behavior.default.json` (owner duyệt từng giá trị).
3. `libs/gametypes`: bộ đọc JSON, `merge_behavior`, `BehaviorFiles`; bỏ cờ `KTMBOT_BEHAVIOR_CRITERIA` cho
   `lib_gametypes_behavior_config`.
4. `persistence` + `manager`: API `/behavior*`; lệnh một lần
   `ktmbot-manager behavior-migrate <botstore> <dir> [<knowledge_dir> <world>]`:
   - đọc mọi dòng `settings` (`Store::settings()`), lấy dòng có khóa hành vi theo scope (world → `worlds/`, group →
     `groups/`, bot → `bots/`), đổi tên và kiểu theo bảng dưới, ghi qua `BehaviorFiles::write` (actor `migrate`, mỗi
     file một dòng audit), rồi xóa các dòng đó khỏi `settings` (`Store::config_unset`, actor `migrate`);
   - tên khóa cũ, tên file ngưỡng và cách đọc từng file lấy từ `<dir>/behavior.migrate.json` (bản cài từ
     `config/behavior.migrate.json`), không viết trong code; khóa cũ trùng tên khóa schema giữ tên, đổi kiểu theo
     schema (`enabled`/`disabled`/`0`/`1` → boolean, chuỗi số → số, `"a,b"` → danh sách);
   - code ở `manager::behavior_migrate` (contract của manager), chương trình `ktmbot-manager` mở store và thư mục rồi gọi;
   - có `<knowledge_dir> <world>` thì đọc thêm `policy.txt`, `movement-recovery.txt`, `hunt-policy.txt`,
     `npc-probe.txt` trong thư mục đó (file nào không có thì bỏ qua) và gộp vào `worlds/<world>.json`, chỉ giữ khóa
     khác `behavior.default.json`; dòng `settings` scope world của cùng world đè giá trị lấy từ file;
   - kiểm hết (dry run) trước khi ghi: khóa không chuyển được (giá trị sai, file ngưỡng sai dạng) thì in ra và dừng,
     không ghi file nào, không xóa dòng nào;
   - manager từ chối khóa có trong schema ở `/config`, `/config-reset` (mục "API manager"); `policy_value` của
     persistence bỏ nhánh `Behavior::known` nên `config_set` không nhận khóa hành vi cũ nữa; `config_unset` vẫn xóa
     được các dòng cũ để lệnh migrate dọn bảng `settings`.
5. Worker và gốc `worker_app.cpp`: `WorkerPorts::behavior`, nạp, nạp lại, từ chối config sai; bỏ `expand()` và
   `resources_dir`. Worker chỉ đọc JSON: `policy.txt` và các file ngưỡng của lượt chạy QA đã chuyển thành
   `worlds/qa.json` bằng `behavior-migrate ... <knowledge_dir> qa` ở bước 4, worker không đọc các file đó nữa.
6. Từng module gameplay (quest, combat, movement, survival, economy, loot, build) và brain: đọc khóa từ
   `BehaviorConfig`, xóa bản chép `policy_values.hpp`, xóa giá trị dự phòng và hằng viết cứng trong bảng "Kiểm kê".
7. Dashboard: form sinh từ schema, gọi `/behavior*`.
8. PR contract cuối: xóa `PolicyValues`, `set_behavior(const Behavior&)` của Brain, Survival, Outfitter,
   `Brain::set_activities`, tham số `policy` của các `make_*` (kể cả `BrainConfig::policy`), `enabled_activities` và
   `activity_order(map)`, `movement::route_rules(PolicyValues)`; xóa giá trị mặc định thành viên của `RouteRules`; thêm
   `party_mode`, `party_partner` (`x-version` 2, chỉ thêm khóa nên file ghi đè cũ không cần chuyển). `game_io.hpp`
   không include `behavior.hpp` nữa; xóa `behavior.hpp` (`struct Behavior`), vì PR cài đặt Store (bước 4) đã bỏ
   `Behavior::known` khỏi persistence/manager. CTest `behavior_hardcode` bỏ cờ, chạy ở mọi lần build cho mọi module
   trong bảng "Tiêu chí xong".

| Khóa cũ (settings) | Khóa mới | Đổi giá trị |
|---|---|---|
| `food_buy` `food_eat` `potion` `revive` `sell` `equip` `enhance` | cùng tên | `enabled`/`disabled` → `true`/`false` |
| `food_min` `food_batch` `revive_per_hour` `enhance_max` | cùng tên | chuỗi số → số |
| `potion_hp` | `potion_hp_percent` | chuỗi số → số |
| `food_money` `trade_money` | cùng tên | giữ nguyên |
| `main_quest` | `activity_main_quest` | `enabled`/`disabled` → `true`/`false` |
| `activity_order` | cùng tên | `"a,b,c"` → `["a","b","c"]` |
| `craft_allow_cost` (PolicyValues) | cùng tên | `0`/`1` → `false`/`true` |
| `movement-recovery` `limit R T D` | `stuck_recovery` true, `stuck_max_repaths` R, `stuck_reload_timeout_ms` T, `stuck_retry_ms` D | |
| `hunt-policy` `N` | `hunt_reject_limit` N | |
| `npc-probe` `N R` | `npc_probe_attempts` N, `npc_probe_radius` R | |
| `policy.txt` 8 trường | `decision_ms` … `quest_max_completed` | theo thứ tự trong bảng "Kiểm kê" |

## Đổi schema

`x-version` 3 (contract nhat-ky-bot) chỉ thêm `journal_keep_days` và `journal_max_mb`, nên file ghi đè cũ không cần
chuyển. Bước cài đặt chép lại `behavior.schema.json` và `behavior.default.json` của bản build vào `<dir>`. Worker và
manager cũ (phiên bản 2) không nạp schema 3, nên phải thay cả hai cùng lúc.

Thêm, bớt, đổi tên hoặc đổi kiểu khóa là đổi contract: PR riêng sửa schema, tăng `x-version` và
`kBehaviorSchemaVersion`, cập nhật `behavior.default.json` (owner duyệt giá trị mới), kèm bước chuyển file ghi đè cũ
trong `behavior-migrate`. Đổi mô tả, nhãn hay khoảng hẹp lại thì không tăng phiên bản, nhưng vẫn là PR contract.

## Contract B6: đi theo đội trưởng, gia tộc, bang hội (`x-version` 6)

Chi tiết hành vi ở `src/gameplay/social/AGENTS.md` (mục "Contract B6") và `src/gameplay/AGENTS.md` (bộ não). Khóa mới
(chỉ thêm khóa và nới `maxItems` của `party_partner`, file ghi đè cũ không cần chuyển; `behavior.migrate.json` chỉ lên
`x-version` 6; 3, 4, 5 là của nhat-ky-bot, B5, hái vật merge trước):

| Khóa | Kiểu | Ý nghĩa |
|---|---|---|
| `follow_leader` | boolean | Ở trong đội và không phải đội trưởng thì đi theo đội trưởng, tạm dừng hoạt động |
| `follow_distance` | integer 100–1900 | Xa hơn thì đi lại gần; `x-checks`: lớn hơn 2 × `arrival_tolerance` |
| `follow_cross_map` | boolean | Theo sang map khác bằng đường đi an toàn (`route_*`) |
| `social_retry_ms` | integer 5000–3600000 | Chờ trước khi mời lại, xin vào gia tộc lại, tìm đường tới đội trưởng lại |
| `family_mode` | `off` `join` `leave` | Xin vào `family_name` hoặc rời gia tộc; không tạo, không giải tán |
| `family_name` | danh sách 0–1 tên | Tên gia tộc, bot tra mã theo tên trong danh sách của server lúc chạy |
| `guild_mode` | `off` `accept` `leave` | Tộc trưởng nhận lời chiêu mộ của `guild_name` hoặc đưa gia tộc rời bang |
| `guild_name` | danh sách 0–1 tên | Tên bang được nhận lời chiêu mộ |

`party_mode` đổi nghĩa khi không có thư mục luật QA (bộ não dựng như vậy): lập đội, mời, nhận lời theo quyền đội của
map trong `MapSetting.xml` (`GameData::map(id)->team`), không chat, không tự rời đội.

Phiên bản: #94 (B5) và #97 (hái vật) cùng nâng lên 3. Thứ tự merge đề xuất #94 (3) → #97 (4) → B6 (5); PR nào merge
lệch thứ tự thì lấy bản tiếp theo của bản đang có trên nhánh tích hợp, gộp ghi chú phiên bản trong `behavior_config.hpp`.

Tiêu chí xong (ba test đạt, chạy ở mọi lần build):

| Module | Test | Tiêu chí |
|---|---|---|
| `libs/gametypes` | `gamedata_team_map` (`src/tests/team_map_load_test.cpp`) | Bảy cờ `<Team>` của MapSetting.xml; thiếu thẻ thì false; đổi config nạp lại thấy ngay |
| `src/gameplay/social` | `module_gameplay_social_b6_criteria` (`tests/b6_criteria_test.cpp`) | Tổ đội thật, Follower, gia tộc, bang hội như `social/AGENTS.md` |
| `src/gameplay` (bộ não) | `module_gameplay_b6_criteria` (`tests/b6_criteria_test.cpp`) | Dựng ba con, theo đội trưởng thì dừng hoạt động và Outfitter, `entry` theo `plan_route` |
| Ca 175 (agent điều phối) | | Hai bot (hoặc một người chơi client thật làm đội trưởng): bật `party_mode` và `follow_leader` trên dashboard, đội trưởng đi trong map rồi qua cổng; ảnh trang xem live lúc thành viên đi theo và sau khi sang map mới; log `party=CONFIRMED`, `follow=MOVE`, `follow=MAP`. Gia tộc: bot xin vào gia tộc có sẵn, tộc trưởng duyệt trên client, log `family=JOINED` |

## Tiêu chí xong

`tests/behavior_hardcode_test.py` (CTest `behavior_hardcode`, chạy ở mọi lần build từ bước 8) in bảng PASS/FAIL
theo module: không còn `PolicyValues`, bản chép `policy_values.hpp`, đọc `policy.txt`/file ngưỡng, `Behavior` cứng, khóa
của schema đọc kèm giá trị dự phòng, và các hằng viết cứng trong bảng "Kiểm kê". Chạy riêng một module:
`python3 tests/behavior_hardcode_test.py . src/gameplay/survival`.

| Module | Tiêu chí xong |
|---|---|
| `libs/gametypes` | `lib_gametypes_behavior_config` đạt (bỏ cờ); `behavior_hardcode` PASS (bước 8 xóa `behavior.hpp`) |
| `src/persistence`, `src/manager` | API `/behavior*` như bảng trên; `Store::audit`/`audits`/`audit_row`/`settings` cài trong persistence; `behavior-migrate` chuyển đủ settings của DB QA và `policy.txt`/file ngưỡng khi có `<knowledge_dir> <world>`; `/config` từ chối khóa hành vi; test HTTP: 200, 409, 422 |
| `src/worker`, `src/worker_app.cpp` | test `run()`: config sai thì bot `config_invalid`, không xin lease; đổi file thì `set_behavior_config` trong ≤ 2 s; file sai lúc chạy giữ bản cũ và log `INVALID`; không còn `KTM_BOT_MAIN_QUEST_DIR` |
| `src/gameplay` (brain) | chuyển `set_behavior_config` cho mọi con; `activity_check_ms` từ config; không còn `expand()` |
| `quest` | `quest_max_completed`, `npc_probe_*`, `decision_ms`, khóa kỹ thuật từ config; `behavior_hardcode` PASS |
| `combat` | `hunt_reject_limit`, `hunt_target_radius`, `hunt_skill_order` từ config; PASS |
| `movement` | `route_*`, `stuck_*` từ config; `RouteRules` không có mặc định; PASS |
| `survival` | `food_*`, `potion_*`, `revive*`, `sit_*`, `supply_*`, `item_click_ms` từ config; không còn `safe_map`, `held==0`; PASS |
| `economy` | `equip*`, `buy_weapon`, `enhance*`, `sell*` (cả `sell_where`, `sell_kinds`, `sell_forged`), `buy_max_spend`, `trade_money` (Buyer, Outfitter và Crafter cùng dùng; Crafter hiện chỉ bạc khóa), `craft_allow_cost` từ config; `buy_gear`, `gear_slot_priority`, `buy_gear_max_hops`, `buy_gear_reserve`, `gear_steps`, `buy_gear_occasions`, `buy_gear_town_map_types`, `weak_*`, `ready_gate*` từ config (mục "Trang bị theo cấp"); PASS |
| `loot` | `loot`, `loot_*` từ config; `loot = false` thì không nhặt; Gatherer đọc `gather_*`, `decision_ms`, `reply_ms` từ config; PASS |
| `build` | `build_*`, `potential_*`, `skill_auto`, `decision_ms`, `reply_ms` từ config; `split_potential`/`plan_skill_points` nhận cách chia, thứ tự từ config; không còn `role_ % n` cố định; PASS |
| `social` | `party_mode`, `party_partner` từ config; `party_mode = off` thì không gửi gì; không dùng `PolicyValues`; PASS. B6: `follow_*`, `social_retry_ms`, `family_*`, `guild_*` từ config, `module_gameplay_social_b6_criteria` đạt (mục "Contract B6" bên dưới) |
| dashboard | form sinh từ schema (thêm khóa vào schema là hiện trên form, không sửa Python/JS); test `dashboard` sửa, về mặc định, 409, 422; PASS |
| Ca 175 (agent điều phối) | đổi `potion_hp_percent` của một bot trên dashboard thì log `behavior-config=APPLIED` và bot uống theo ngưỡng mới, không vào lại game |
