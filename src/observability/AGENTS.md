# Module `src/observability`

Trạng thái: đã chuyển

## Làm gì

- Log trace theo từng bot: file có giới hạn dung lượng, bật tắt riêng từng bot.
- Nhật ký hoạt động theo từng bot: luôn ghi, giữ theo ngày và dung lượng.

## Contract cung cấp

- `make_trace_book(options)` trả `contracts::TraceBook` (`libs/gametypes/src/contract/trace.hpp`).
- `make_journal_book(JournalOptions)` trả `contracts::JournalBook` (`libs/gametypes/src/contract/journal.hpp`).

## Contract dùng

`libs/gametypes/src/contract/trace.hpp`, `libs/gametypes/src/contract/journal.hpp`.

## Nhật ký (contract nhat-ky-bot)

Cách xếp file:

- Mỗi bot một thư mục `<dir>/<bot_id>/` (quyền 0700). File `<YYYY-MM-DD>.<n>.log` (quyền 0600, mở bằng `O_NOFOLLOW`),
  với ngày theo giờ địa phương của dòng đầu và `n` đếm từ 1.
- Ghi nối vào file mới nhất. Mở file mới khi:
  - sang ngày mới;
  - hoặc file đang ghi đạt `max_bytes / 8` (ít nhất 64 KiB).
- Định dạng dòng theo `journal.hpp`: `<giờ> <loại> <sự kiện> <nội dung>`, mỗi dòng kết thúc bằng `\n`, UTF-8.
- `bot_id` chỉ gồm `[A-Za-z0-9_.-]` (luật tên của config hành vi). Id khác thì không ghi gì và báo lỗi một lần.

Giữ và dọn:

- Dọn khi `limits()` được gọi, khi mở file mới, và ít nhất mỗi phút một lần trong `flush()`.
- Xóa file có ngày cũ hơn `keep_days` ngày gần nhất, tính cả hôm nay.
- Sau đó, còn vượt `max_bytes` thì xóa file cũ nhất trước. Không xóa file đang ghi.
- Chưa có `limits()` thì vẫn ghi nhưng không dọn.
- Chỉ xóa file đúng mẫu tên trong thư mục của chính bot đó. Không xóa thư mục hay file khác.

Che bí mật:

- `record` chạy `redact_journal_text` rồi thay mọi chuỗi đã `hide()` bằng `***`, trước khi dòng vào bộ đệm.
- Không có đường nào ghi text chưa qua bước che.

Lỗi đĩa:

- Không mở hay ghi được thì nhật ký bot đó ngừng ghi. Bot vẫn chơi.
- Stdout có đúng một dòng `journal=FAIL bot=<id> reason=<lý do>` cho tới khi ghi lại được.
- `limits()` lần sau thử mở lại.

Đẩy xuống đĩa:

- Dòng `error` được ghi ngay.
- Các loại khác nằm trong bộ đệm tới `flush()` (worker gọi mỗi giây và khi dừng) hoặc khi bộ đệm đạt 64 KiB.

Tiêu chí xong của PR cài đặt:

- `tests/journal_criteria_test.cpp` (CTest `module_observability_journal_criteria`, chạy ở mọi lần build) đạt.
  Test kiểm: định dạng dòng, che theo tên và theo `hide`, ghi khi chưa có `limits`, dọn theo ngày và theo dung lượng,
  không xóa file lạ, quyền file, lỗi thư mục không ném ra ngoài.
- PR cài đặt `feat/nhat-ky-bot` đã bỏ cờ `KTMBOT_JOURNAL_CRITERIA`.

## Code chuyển về đây

- src/observability/trace.hpp

## Build và test riêng

- Target `ktmbot_observability` (contract là public, phần cài đặt private).
- `ctest -R module_observability` chạy test trong `tests/` của module.

## Điều cấm

Không đọc store. Không ghi thông tin đăng nhập.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
