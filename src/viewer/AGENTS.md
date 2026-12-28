# Module `src/viewer`

Trạng thái: mới (#228). Module riêng, có contract trước khi cài đặt.

## Làm gì

Kênh xem live cho client Godot ở chế độ khán giả. Gốc `src/` nối port `worker::FrameTap` vào `FeedHub` (worker không biết viewer, viewer không biết worker), nên mọi khung đi qua kết nối của bot tới `BotFeed`. `FeedHub` làm ba việc:

- giữ ảnh chụp: 104 của phiên, khung trạng thái nhân vật của cả phiên (#237) và các khung từ lần vào map gần nhất (123 bị cổng từ chối, `ErrorCode` khác -1, không phải vào map: ảnh chụp giữ nguyên, người đang xem vẫn nhận gói);
- lọc bỏ mọi khung trước 104 của phiên;
- phát cho người xem qua socket loopback.

Dashboard (`scripts/dashboard`) nối vào hub, kiểm ticket rồi chuyển sang WebSocket cho trình duyệt.

## Trạng thái nhân vật cho người xem vào sau (#237)

Khung trong `FeedOptions::state_commands` (trang bị, túi, tiền, cấp, kỹ năng, chỉ số, tiềm năng, phái,
danh vọng, uy danh, tinh lực) nằm ở phần 2 của ảnh chụp cho cả phiên, không xóa khi vào map. Gộp để
không phình theo thời gian online, đọc khóa như client ktmcli:

- 138, 170, 141, 45000, 50001, 50056, 50133: giá trị tuyệt đối, giữ bản mới nhất theo command.
- 50003: giữ bản mới nhất theo role (trường 1). 50069: theo loại danh vọng (trường 1).
- Đồ theo id món: 130 (thêm, trường 2 của add_goods_data), 131 (trường 3 của SCModGoods) và 428 (trường 1
  của GoodsData) mỗi loại giữ bản mới nhất. Món rời túi (174 `role:id`, hoặc 131 vứt/hủy/bán, ModType 0, 4, 5)
  xóa mọi khung của món đó; nếu món có 130 trong ảnh chụp thì bỏ luôn khung rời túi, nếu không thì giữ nó.
- 163 (`kết quả:role:món:cấp cường hóa:khóa`): theo id món (trường thứ ba), giữ bản mới nhất, rời ảnh chụp cùng món.
- 237 (cả túi) xóa mọi khung đồ trước nó (130, 131, 163, 174, 428, 237 cũ).
- 45002 (thanh kỹ năng, bot hoặc người điều khiển gửi lên): server không báo lại, nên thân gói được ghi vào trường 30 của 104
  trong ảnh chụp (#336). Gói này không phát cho người xem.

### Nhiệm vụ (#242)

Gói nhiệm vụ cộng dồn: mỗi gói chỉ nói về một nhiệm vụ, nên gộp theo db id của nhiệm vụ, không theo command.

- 125 (nhận; `TaskData`: trường 1 db id, trường 2 id nhiệm vụ): giữ một bản. db id âm là nhận thất bại, không giữ.
- 139 (`db:nhiệm vụ:giá trị 1:giá trị 2:theo dõi`): giữ bản mới nhất theo db id. Vị trí của 125 không đổi.
- Đã trả (139 giá trị 1 = -2): giữ 125 và 139 của nhiệm vụ đó, vì client tính lịch sử đã trả và nhiệm vụ kế tiếp từ
  cặp này. Nhiệm vụ lặp lại (cùng id nhiệm vụ) chỉ giữ cặp của lần trả mới nhất.
- Hủy (139 giá trị 1 = -1, hoặc 156): nhiệm vụ nhận trong phiên thì mọi khung của nó rời ảnh chụp; nhiệm vụ có từ
  104 thì giữ khung hủy.

## Người điều khiển bot (KiemTheMobile#294)

Dùng lại kết nối xem, không mở cổng hay hub mới. Hub chỉ chuyển yêu cầu: worker quyết định ai được điều khiển, session quyết định gói nào được
gửi. Luật bản ghi ở cuối `contract/viewer.hpp`, máy trạng thái ở `src/worker/AGENTS.md`.

### Trạng thái thêm cho người điều khiển

Người bấm Điều khiển giữ nguyên kết nối đang xem nên đã có mọi thứ từ lúc mở trang. Ảnh chụp chỉ thiếu phần xảy ra trước lần vào map gần nhất:

| Thứ cần có | Hôm nay | Cách bổ sung |
|---|---|---|
| Vị trí, hướng | Có: 107, 413, 112 của bot. Lúc nhường bot dừng bằng 413 nên hai bên cùng một chỗ | Thông báo loại 4 kèm `map`, `x`, `y` để client đối chiếu |
| Đang vào map dở (123, 106, 124) | Có: 123 mở phần 3. Worker không giao quyền lúc này | Không cần |
| Hội thoại, cửa hàng, bảng hồi sinh đang mở | Có: chúng luôn đến sau lần vào map, nằm ở phần 3 | Không cần |
| Hồi chiêu | Thiếu nếu dùng chiêu trước khi đổi map | 45011 giữ bản mới nhất theo kỹ năng; 45024 xóa mọi 45011 trừ các mã nó liệt kê, và giữ bản 45024 mới nhất vì nó còn xóa hồi chiêu có sẵn trong 104 |
| Hiệu ứng (buff) của nhân vật | Thiếu nếu nhận trước khi đổi map | 45015 của chính role: giữ bản mới nhất theo kỹ năng, PacketType 1 (thêm) hay 0 (xóa) thay nhau; bản xóa cũng giữ vì hiệu ứng có thể có sẵn trong 104 |
| Chế độ PK, trị PK, đang cưỡi ngựa | Thiếu nếu đổi trước khi đổi map | 151, 152, 50046 của chính role: giữ bản mới nhất theo lệnh |
| Tổ đội | Thiếu nếu đội đổi trước khi đổi map | Client hỏi lại bằng 50020 ngay khi được điều khiển; server trả đủ đội |
| Giờ máy chủ (hồi chiêu và buff tính theo giờ này) | Người xem không đồng bộ | Client gửi 831 ngay khi được điều khiển |

Khung của người khác trong 45015, 151, 152, 50046 vẫn ở phần 3 như hôm nay.

### Thứ tự trên luồng

Mỗi người xem có đúng một hàng đợi trong hub, và dashboard chuyển từng bản ghi theo thứ tự nhận. Loại 4 nằm trong cùng hàng đợi với
loại 0, 1, 2, theo thứ tự worker gọi `frame()` và `control_notice()`:

- Lúc giao: mọi khung server và gói cuối của bot (413 dừng lại, gói của thao tác vừa xong) nằm **trước** bản ghi `human`.
- Lúc trả: loại 1 chỉ đến lại **sau** bản ghi rời `human` (`returning`, hoặc `bot` khi phiên hết). Gói 413 worker gửi để dừng nhân vật nằm sau
  `returning`, nên client đang vẽ nhân vật chạy sẽ thấy nó dừng.
- Người xem đọc chậm vẫn nhận đúng thứ tự đó. Đầy hàng đợi thì bị ngắt với lý do "chậm", không bao giờ bị bỏ lẻ hay đảo bản ghi.

### Giao thức cho client

Phần này đủ để làm phía ktmcli mà không đọc code của ktmbot. Kết nối là WebSocket `/watch/<bot>`, subprotocol `ktm-watch` như chế độ xem.
Mỗi bản ghi: `[u8 loại][u32 LE độ dài nội dung][nội dung]`. Client gửi mỗi bản ghi trong đúng một message nhị phân, tối đa 65536 byte.

**Client gửi**

| Loại | Tên | Nội dung | Khi nào |
|---|---|---|---|
| 16 | HELLO | rỗng | Ngay sau khi mở kết nối. Không gửi thì không bao giờ nhận loại 4. Hub trả ngay trạng thái lúc đó, `code` và `text` rỗng |
| 17 | TAKE | vé điều khiển (ASCII) | Người chơi bấm **Điều khiển**, hoặc nối lại |
| 18 | PACKET | `[u16 LE command][body]`, tối đa 16384 byte | Mỗi gói game khi đang điều khiển. Body như trước khi client đóng gói: không độ dài, checksum, ticks, XOR |
| 19 | RETURN | rỗng | Người chơi bấm **Trả lại cho bot**, hoặc hủy lúc đang chờ |

**Xử lý theo thứ tự luồng.** Loại 4 nằm đúng chỗ giữa các loại khác (mục "Thứ tự trên luồng"). Client đang bận tải map thì để nguyên hàng đợi
và xử lý lần lượt sau đó, không đọc trước loại 4. Khi xử lý tới `human` là đã thấy hết những gì bot làm trước đó.

**Client nhận thêm** loại 4 CONTROL, JSON UTF-8 tối đa 1024 byte. Bỏ qua trường lạ. Hai dạng:

```json
{"event":"state","state":"human","mine":true,"linked":true,"by":"100.64.0.5","code":"","text":"",
 "map":38,"x":4254,"y":4307,"yield_ms":15000,"link_grace_ms":30000,"idle_ms":300000}
{"event":"dropped","command":1141,"code":"forbidden","text":"Không dùng được lệnh này khi đang điều khiển bot."}
```

- `state`: `bot`, `yielding`, `human`, `returning`. `mine`: người đang giữ hoặc đang xin là chính kết nối này.
- `text` là câu tiếng Việt hiện nguyên văn cho người chơi; rỗng thì không hiện. `code` để client rẽ nhánh. Gặp `code` lạ thì chỉ hiện `text`.
- Yêu cầu bị từ chối: chỉ người xin nhận, `mine` là false, `state` là trạng thái thật lúc đó, `code` là lý do.
- Chờ kết quả TAKE: `mine` là true và `state = human` là được giao; chỉ `code` thuộc nhóm "Từ chối" với `mine` là false mới là bị từ chối.
  Bản ghi khác (trả lời HELLO, hết lượt của người trước) thì chờ tiếp.

| `code` | Khi nào | `text` |
|---|---|---|
| `taken` | Từ chối | Người khác đang điều khiển nhân vật này. |
| `busy` | Từ chối | Bot chưa làm xong việc đang dở. Hãy bấm Điều khiển lại sau ít giây. |
| `stopping` | Từ chối | Bot đang được cho dừng. |
| `not_in_game` | Từ chối | Nhân vật chưa vào game. |
| `quarantined` | Từ chối | Bot còn thao tác chưa rõ kết quả. Hãy gỡ trên dashboard trước. |
| `invalid_ticket` | Từ chối | Yêu cầu điều khiển đã hết hạn. Hãy bấm Điều khiển lại. |
| `disabled` | Từ chối | Bot này chưa bật tính năng điều khiển. |
| `released` | Hết lượt | Đã trả nhân vật lại cho bot. |
| `idle` | Hết lượt | Đã trả lại cho bot vì lâu không có thao tác. |
| `link_lost` | Hết lượt | Đã trả lại cho bot vì mất kết nối quá lâu. |
| `stopped` | Hết lượt | Bot đã được cho dừng nên lượt điều khiển kết thúc. |
| `session_ended` | Hết lượt | Nhân vật đã mất kết nối với game. |
| `forbidden` | Bỏ một gói | Không dùng được lệnh này khi đang điều khiển bot. |
| `malformed` | Bỏ một gói | Lệnh vừa rồi không hợp lệ nên không được gửi. |
| `changing_map` | Bỏ một gói | Đang chuyển bản đồ, hãy đợi một chút. |
| `too_fast` | Bỏ một gói | Thao tác quá nhanh, một số lệnh không được gửi. |
| `not_controller` | Bỏ một gói | Bạn đang chỉ xem. Hãy bấm Điều khiển trước. |

**Nút và chữ**

| Tình huống | Hiện |
|---|---|
| Chưa nhận loại 4 nào trong 3 giây sau HELLO | Không hiện nút: dashboard hoặc worker bản cũ, hoặc trang không có `window.watchControl` |
| `state = bot` | Nút **Điều khiển** |
| `yielding`, `mine` | "Đang chờ bot dừng tay…", nút **Hủy** (gửi RETURN) |
| `human`, `mine` | "Bạn đang điều khiển", nút **Trả lại cho bot** |
| `yielding` hoặc `human`, không `mine` | "Người khác đang điều khiển", không có nút |
| `returning` | "Đang trả lại cho bot…" |

**Xin quyền**

1. Trang host đặt `window.watchControl`. Client gọi `window.watchControl.request()`, rồi đọc `window.watchControl.state` mỗi khung hình:
   `"idle"`, `"pending"`, `"ready"` (có `ticket`), `"error"` (có `error`, câu tiếng Việt để hiện).
2. Có `ticket` thì gửi TAKE với đúng chuỗi đó và quên nó đi. Vé dùng một lần, sống 60 giây.
3. Chờ `state = human` với `mine = true` rồi mới cho người chơi thao tác. Trước đó mọi nút, phím và gói tự động vẫn bị chặn như chế độ xem.

**Lúc được điều khiển** (khi xử lý tới bản ghi `human` có `mine = true`)

1. Trên kết nối đang xem sẵn: không nạp lại nhân vật, map hay giao diện, trạng thái đang có là đúng. Kết nối mới thì xem "Mất kết nối".
2. Đặt nhân vật về `x`, `y` nếu đang lệch quá 100 và `map` trùng map hiện tại. Server chỉ chấp nhận điểm xuất phát lệch dưới 200.
3. Gửi 831 để đồng bộ giờ, rồi 50020 nếu nhân vật đang có đội. Không gửi các gói lúc đăng nhập (688, 675, 50015, 50071).
4. Từ đây chơi như client thường, gửi gói qua PACKET. Client phải tự gửi 112 mỗi 800 ms như lúc chơi thường. 613 được gửi và server trả lời.

**Khác với chơi thường**

- Không gửi 23, 106, 124, 105. Có gửi thì bị bỏ im lặng.
- Đổi map: gửi 123 như thường, kể cả để trả lời 162. Nhận 123 thành công thì tải map theo đường của chế độ xem, không chờ gói 106. Trong lúc đó
  gói khác nhận `changing_map`.
- Không nhận lại loại 1 cho gói của chính mình, nên client vẽ chuyển động và chiêu của mình như chơi thường, không cần lọc.
- Nhận lệnh chuyển máy chủ (14000): bỏ qua, không mở kết nối khác. Nút thoát game và đổi nhân vật ẩn đi.
- Các gói tự động mà chế độ xem đang chặn (nhận lời mời đội, danh sách gia tộc, 211...) được mở lại, vì lúc này client là người chơi.

**Gói làm server cắt phiên.** Server đóng kết nối khi handler trả `RESULT_FAILED`. Nhân vật rời game và bot không tự vào lại, nên client phải tự
chặn trước khi gửi:

| Gói | Server cắt khi | Client phải làm |
|---|---|---|
| 45009 dùng chiêu | Chiêu không có trong bảng kỹ năng, hoặc **chưa học (cấp 0)** (`KT_TCPHandler_Skill.cs`, `ResponseUseSkill`). Bảng kỹ năng của 104 và 45000 có cả chiêu chưa học | Chỉ cho dùng chiêu có `SkillLevel` > 0 |
| 50006 trả lời hội thoại | NPC không còn ở map của nhân vật, trừ hội thoại có NPC là -1 (`KT_TCPHandler_NPCAndItem.cs`, `ResponseNPCDialog`) | Đóng hội thoại ngay khi gửi 123 và khi NPC đó biến mất (409) |
| 123 đổi map | `TeleportID` âm mà server không đòi đổi map (session chặn sẵn, trả `forbidden`); hoặc qua cổng mà map, tọa độ đích khác config cổng (`KT_TCPHandler_Map.cs`) | Lấy đích đúng từ config cổng; trả lời mỗi gói 162 một lần |
| 128 mua | Không đủ 5 trường, hoặc số vượt kiểu int (`KT_TCPHandler_Shop.cs`) | Số lượng 1 đến 9999 |
| 107, 112, 413, 128, 831 | Mã nhân vật khác nhân vật của phiên | Lấy mã từ 104 |

Từ lúc gửi 123 tới lúc nhận 123, không gửi gói nào khác: server có thể đã ở map mới.

**Hết lượt**

Người chơi bấm trả thì client gửi RETURN và chặn mọi gói của mình ngay, không chờ trả lời. Hết lượt vì lý do khác thì client không gửi gì.
Cả hai trường hợp xử lý như nhau khi tới bản ghi rời `human` (hoặc `mine = false`):

| `code` | Ai kết thúc | Bản ghi nhận được | Phiên game |
|---|---|---|---|
| `released` | Người chơi bấm trả | `returning`, rồi `bot` | Còn |
| `idle` | Worker, sau `idle_ms` | `returning`, rồi `bot` | Còn |
| `link_lost` | Worker, sau `link_grace_ms` | Kết nối đã mất nên không nhận; người xem khác nhận `returning`, rồi `bot` | Còn |
| `stopped` | Người vận hành dừng bot, worker thoát hoặc mất quyền | Chỉ `bot`, rồi loại 3 "bot dừng" | Đóng luôn, không có trường hợp `stopped` mà phiên còn |
| `session_ended` | Server hoặc mạng | Chỉ `bot` | Đã đóng |

1. **Client không phải dọn gì trên server.** Khi phiên còn, worker tự gửi 413 cho nhân vật đứng lại, hủy giao dịch và gian hàng đang mở, trả lời
   162 đang chờ (`GameConnection::settle_control`), xong mới để bot chơi. Client không gửi 413, 172, 175 vì hết lượt.
2. Bỏ gói đang chờ gửi, chặn mọi gói mới, đóng các cửa sổ giao dịch, gian hàng, cửa hàng, hội thoại trên màn hình.
3. Quay về chế độ xem trên cùng kết nối, không nạp lại gì. Loại 1 lại đến, gồm cả 413 của bước 1.
4. Hiện `text`.

**Mất kết nối, nối lại**

1. Gọi `window.watchControl.request()` lần nữa: trang tự kèm khóa lượt cũ, trả `ticket` và `watchTicket` mới.
2. Mở kết nối xem mới bằng `watchTicket`, rồi gửi HELLO và TAKE **liền nhau, ngay khi kết nối mở**. Không chờ ảnh chụp, không chờ tải map. Worker
   nhận TAKE đúng khóa là coi như đã nối lại, nên `link_grace_ms` (30 giây) và hạn vé (60 giây) chỉ tính tới lúc này. Tải map lâu bao nhiêu
   cũng không mất lượt vì hạn giữ chỗ.
3. Kết nối mới gửi lại ảnh chụp từ đầu, nên client nạp như một người xem mới: 104, trạng thái, map, rồi LIVE (loại 2). Bản ghi loại 4 `human`,
   `mine = true` luôn nằm **sau** LIVE. Xử lý lần lượt tới bản ghi đó mới cho người chơi thao tác. Map giống map cũ thì client được dùng lại dữ liệu
   map đã tải.
4. Suốt lúc mất kết nối và lúc đang tải, lượt cũ vẫn là `human`: bộ não không gửi gói nào, worker giữ nhân vật đứng yên và gửi vị trí thay cho tới
   gói đầu tiên của client. `idle_ms` vẫn chạy: tải quá 5 phút thì trả cho bot với `idle`.
5. Quá `link_grace_ms` mới TAKE thì là một yêu cầu mới, theo luật "Xin quyền".

## Contract cung cấp

`contract/viewer.hpp`: `FeedOptions`, `BotFeed`, `FeedHub`, `make_feed_hub`, giao thức bản ghi loopback và đường điều khiển.

## Contract dùng

Không dùng module nào khác. Chỉ dùng thư viện chuẩn, socket POSIX và header `libs/gametypes/src/contract/control.hpp` (cũng chỉ dùng thư viện
chuẩn, không phải link thêm). Riêng test `viewer_quest_forge_criteria` dùng
ktmcore để đọc nhiệm vụ và cường hóa bằng đúng luật của client.

## Build và test

- Target `ktmbot_viewer`, test contract `viewer_contract`, test cài đặt trong `tests/`.
- Test cài đặt phải có:
  - khung trước 104 không lọt ra;
  - người xem vào sau khi bot đã đổi map nhiều lần và ảnh chụp đã bị cắt vẫn nhận đủ khung trạng thái
    (bản mới nhất, trước khung vào map), không nhận bản cũ đã bị thay (#237, test `viewer_state_criteria`);
  - phát lại ảnh chụp cho đúng nhiệm vụ đang làm, tiến độ, lịch sử đã trả và cấp cường hóa như phát lại cả phiên, và
    số khung không tăng theo số lần cập nhật (#242, #237, test `viewer_quest_forge_criteria`);
  - không lọt chuỗi bí mật (tên đăng nhập, mật khẩu, token đưa vào test);
  - ảnh chụp giữ đúng giới hạn byte;
  - người xem chậm bị ngắt mà bot không chậm;
  - `WATCH` bot khác hoặc bot không online thì nhận bản ghi kết thúc;
  - đường điều khiển (`viewer_control_criteria`, #294): client không HELLO không bao giờ nhận loại 4; chỉ xem thì gói không tới worker; sai
    `control_key` thì `disabled`; người điều khiển không nhận loại 1 trong lúc giữ quyền, người xem khác thì có;
  - `disconnected("bot dừng")` kết thúc người xem ngay; lý do khác giữ người xem, phiên mới (104) phát live tiếp, quá 120 giây thì kết thúc.

## Điều cấm

- Không gửi gì lên server game. Gói của người điều khiển chỉ được đưa cho worker qua `take_control_requests`.
- Không tự quyết định ai được điều khiển, không ghi key, vé hay `control_key` ra log.
- Không nghe ngoài loopback.
- Không ghi khung hay ảnh chụp ra đĩa.
- Không chặn vòng lặp của worker.

Đổi `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
