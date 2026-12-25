# Module `src/viewer`

Trạng thái: mới (#228). Module riêng, có contract trước khi cài đặt.

## Làm gì

Kênh xem live cho client Godot ở chế độ khán giả. Gốc `src/` nối port `worker::FrameTap` vào `FeedHub` (worker không biết viewer, viewer không biết worker), nên mọi khung đi qua kết nối của bot tới `BotFeed`. `FeedHub` làm ba việc:

- giữ ảnh chụp: 104 của phiên, khung trạng thái nhân vật của cả phiên (#237) và các khung từ lần vào map gần nhất;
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

### Nhiệm vụ (#242)

Gói nhiệm vụ cộng dồn: mỗi gói chỉ nói về một nhiệm vụ, nên gộp theo db id của nhiệm vụ, không theo command.

- 125 (nhận; `TaskData`: trường 1 db id, trường 2 id nhiệm vụ): giữ một bản. db id âm là nhận thất bại, không giữ.
- 139 (`db:nhiệm vụ:giá trị 1:giá trị 2:theo dõi`): giữ bản mới nhất theo db id. Vị trí của 125 không đổi.
- Đã trả (139 giá trị 1 = -2): giữ 125 và 139 của nhiệm vụ đó, vì client tính lịch sử đã trả và nhiệm vụ kế tiếp từ
  cặp này. Nhiệm vụ lặp lại (cùng id nhiệm vụ) chỉ giữ cặp của lần trả mới nhất.
- Hủy (139 giá trị 1 = -1, hoặc 156): nhiệm vụ nhận trong phiên thì mọi khung của nó rời ảnh chụp; nhiệm vụ có từ
  104 thì giữ khung hủy.

## Contract cung cấp

`contract/viewer.hpp`: `FeedOptions`, `BotFeed`, `FeedHub`, `make_feed_hub`, giao thức bản ghi loopback.

## Contract dùng

Không dùng module nào khác. Chỉ dùng thư viện chuẩn và socket POSIX. Riêng test `viewer_quest_forge_criteria` dùng
ktmcore để đọc nhiệm vụ và cường hóa bằng đúng luật của client.

## Build và test

- Target `ktmbot_viewer`, test contract `viewer_contract`, test cài đặt trong `tests/`.
- Test cài đặt phải có:
  - khung trước 104 không lọt ra;
  - người xem vào sau khi bot đã đổi map nhiều lần và ảnh chụp đã bị cắt vẫn nhận đủ khung trạng thái
    (bản mới nhất, trước khung vào map), không nhận bản cũ đã bị thay (#237, test `viewer_state_criteria`);
  - phát lại ảnh chụp cho đúng nhiệm vụ đang làm, tiến độ, lịch sử đã trả và cấp cường hóa như phát lại cả phiên, và
    số khung không tăng theo số lần cập nhật (#242, #237, test `viewer_quest_forge_criteria`, cờ
    `KTMBOT_VIEWER_QUEST_FORGE_CRITERIA`);
  - không lọt chuỗi bí mật (tên đăng nhập, mật khẩu, token đưa vào test);
  - ảnh chụp giữ đúng giới hạn byte;
  - người xem chậm bị ngắt mà bot không chậm;
  - `WATCH` bot khác hoặc bot không online thì nhận bản ghi kết thúc;
  - `disconnected("bot dừng")` kết thúc người xem ngay; lý do khác giữ người xem, phiên mới (104) phát live tiếp, quá 120 giây thì kết thúc.

## Điều cấm

- Không gửi gì lên server game.
- Không nghe ngoài loopback.
- Không ghi khung hay ảnh chụp ra đĩa.
- Không chặn vòng lặp của worker.

Đổi `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
