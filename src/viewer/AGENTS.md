# Module `src/viewer`

Trạng thái: mới (#228). Module riêng, có contract trước khi cài đặt.

## Làm gì

Kênh xem live cho client Godot ở chế độ khán giả. Gốc `src/` nối port `worker::FrameTap` vào `FeedHub` (worker không biết viewer, viewer không biết worker), nên mọi khung đi qua kết nối của bot tới `BotFeed`. `FeedHub` làm ba việc:

- giữ ảnh chụp từ lần vào map gần nhất;
- lọc bỏ mọi khung trước 104 của phiên;
- phát cho người xem qua socket loopback.

Dashboard (`scripts/dashboard`) nối vào hub, kiểm ticket rồi chuyển sang WebSocket cho trình duyệt.

## Contract cung cấp

`contract/viewer.hpp`: `FeedOptions`, `BotFeed`, `FeedHub`, `make_feed_hub`, giao thức bản ghi loopback.

## Contract dùng

Không dùng module nào khác. Chỉ dùng thư viện chuẩn và socket POSIX.

## Build và test

- Target `ktmbot_viewer`, test contract `viewer_contract`, test cài đặt trong `tests/`.
- Test cài đặt phải có:
  - khung trước 104 không lọt ra;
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
