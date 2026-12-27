# Module `src/gameplay/mount`

Trạng thái: đã chuyển.

## Làm gì

Cho bot cưỡi ngựa khi đi xa, xuống ngựa khi cần đánh hoặc ngồi (KiemTheMobile#287). Module là chủ duy nhất của trạng thái
cưỡi: chỉ ở đây gửi 50046. Đi đường vẫn là việc của Mover, đánh là việc của Hunter, mua và mặc Mã bài là việc của Outfitter
(`src/gameplay/economy/AGENTS.md`, mục "Mã bài").

## Contract cung cấp

`make_rider(data, ports)` trả `Rider` (`ports.hpp`). Quy tắc thuần: `riding` (thẻ 54, kiểu bool), `worn_horse`, `ride_pays`.

Khóa config hành vi: `mount_use`, `mount_min_gain_ms`, `mount_calm_ms`, `mount_reply_ms` (`config/README.md`, mục "Thú cưỡi").
Chưa nhận config thì không gửi gì.

## Luật server (cây `KiemThe/`)

| Việc | Dẫn chứng |
|---|---|
| Lên, xuống dùng chung gói 50046 thân rỗng; thành công thì gửi `"RoleID:0\|1"` cho mọi người quanh đó kể cả mình | `Network/KT_TCPHandler_Action.cs:220-307, 311` |
| Từ chối chỉ bằng dòng thông báo: đang bị khống chế, không mặc Mã bài, chưa đủ 15 giây | `KT_TCPHandler_Action.cs:220-307`, `KTGlobal.cs:273` |
| Mốc 15 giây chỉ ở RAM, bằng 0 khi vào game: vào lại là đổi được ngay | `LastTickToggleHorseState` của `KPlayer` |
| Trạng thái cưỡi được lưu (`HorseToggleOn`), vào lại vẫn cưỡi; nằm ở RoleData thẻ 54 | `Logic/Core/KTLogic.cs:506`, `KT_TCPHandler_Core.cs:722-728` |
| Tháo Mã bài khi đang cưỡi thì server cho xuống và ghi mốc 15 giây; mặc Mã bài thì không | `Core/Item/KPlayerEquipBody.cs:294-308` |
| Bị đánh, chết, hồi sinh, qua cổng, đi Xa Phu không làm rớt ngựa; ngựa không mòn, không cần cho ăn | không có đường code nào đổi `IsRiding` ở các chỗ đó; `KPlayerEquipBody.cs:96` |
| Không map nào cấm cưỡi. Nói chuyện NPC, hái vật, qua cổng không xét trạng thái cưỡi | chỉ sạp (`KT_TCPHandler_Stall.cs:109, 147`) và chiêu kiểm `IsRiding` |
| Chiêu có `HorseLimit` bị từ chối khi đang cưỡi | `Logic/Manager/Skill/KTSkillManager.cs:371` |
| Tốc chạy = gốc + gốc × tổng phần trăm / 100 + cộng thẳng / 10; ngựa cộng `fastwalkrun_p` | `Core/GameObject/GameObject_BaseProperties.cs:1501` |

Đo theo công thức đó: gốc 10, đang đi bộ 12. Ngựa 30 % lên 15 (nhanh 1,25 lần), 50 % lên 17 (1,42), 65 % lên 18 (1,5).

Client thật: tự tìm đường thì lên ngựa khi quãng đường từ 1000 px (`KTGlobal_Quest.cs:2127-2133`); tự đánh chỉ xuống khi
chiêu có `HorseLimit` (`KTAutoFightManager_Logic.cs:349`); đang cưỡi thì không cho ngồi (`PlayZone_UI_Control.cs:222`).

## Luật lên (`worth_mounting`)

True khi mọi điều sau đúng, hỏi từ rẻ tới đắt:

1. `mount_use` bật; đang đứng dưới đất, còn sống; không có lệnh đang chờ; đã hết khóa (dưới).
2. Đang mặc Mã bài có `ride_speed` > 0.
3. `ride_pays` với vận tốc đi bộ là tốc chạy server báo (thẻ 50, chia 2 khi cạn thể lực, như `Motion::velocity`) và vận tốc cưỡi:
   lần đầu ước bằng đi bộ × (1 + `ride_speed` / 100); đã cưỡi con đó trong phiên thì dùng tỉ lệ đo được. Ước lượng hơi cao
   (15,6 thay cho 15) vì phần trăm của ngựa cộng trên tốc gốc.
4. Bot cần đứng dưới đất để đánh (`needs_foot`): không mất máu trong `mount_calm_ms` vừa qua. Bot đánh được trên ngựa thì bỏ
   qua điều này.
5. `can_act`.

Người gọi truyền **toàn bộ** quãng còn lại, kể cả các map sau, vì cưỡi qua cổng vẫn giữ nguyên.

## Lên, xuống và chờ server

- `mount`, `dismount`: ghi một ý định `mount.toggle` (`before_state` có `want=1|0`, `riding`, `item`, `speed`), hạn `mount_reply_ms`,
  rồi gửi 50046. `dismount` không xét `mount_use`.
- `tick` khi đang chờ: thẻ 54 bằng `want` thì đóng `confirmed`, log `main-mount=ON|OFF`. Hết hạn thì đóng `indeterminate`; bộ não đối
  chiếu ngay bằng thẻ 54 (`src/gameplay/AGENTS.md`, "Hết giờ chờ trong phiên"). Không bao giờ trả `failed`: không lên được ngựa thì
  bot đi bộ, không xuống được thì đánh bằng chiêu dùng được lúc cưỡi.
- Khóa: `toggle_gap_ms + slack_ms` từ lúc thẻ 54 đổi (kể cả server tự cho xuống). Lần đọc trạng thái đầu phiên không tính. Bị từ
  chối hoặc im lặng thì khóa từ lúc gửi, gấp đôi sau mỗi lần liên tiếp, tối đa 16 lần, để không đứng chờ `mount_reply_ms` mỗi 15 giây.
- `interrupted`: đóng `indeterminate`. Vào lại game thì phán quyết là hết hiệu lực cùng phiên (không động tới tài sản).

## Contract dùng

`libs/gametypes/src/contract/` (`ports.hpp`, `game_data.hpp`, `behavior_config.hpp`), ktmcore (`World`, `PlayAction::mount`, `Motion`).

## Build và test riêng

Target `ktmbot_gameplay_mount`; `ctest -R mount`. Tiêu chí xong chạy ở mọi lần build. `gear_real_config` với config
server thật kiểm có tiệm bán Mã bài bằng bạc.

## Điều cấm

- Module khác không gửi 50046. Không viết tên hay mã ngựa, mã map trong code.
- Không dùng quà của Túi Tân Thủ (nó đặt cấp 119) hay cửa hàng đồng để có ngựa.
- Đổi file trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
