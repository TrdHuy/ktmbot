# Thư viện `libs/services`

Trạng thái: contract đã dời (refactor/libs). Module trong `src/` còn include qua file chuyển tiếp `src/contract/*.hpp`.

## Làm gì

Interface của các dịch vụ chạy nền mà nhiều module cùng dùng: kết nối game (`GameConnection`, `ConnectionPool`), lưu trữ bot và cấu hình (`Store`), ghi vết (`BotTracer`, `TraceBook`). Module trong `src/` cài đặt các interface này (`session`, `persistence`, `observability`); module khác chỉ dùng interface.

Thư viện chỉ có contract, không có phần cài đặt.

Dùng thư viện: gametypes

## Contract cung cấp

`src/contract/`: `connection.hpp`, `store.hpp`, `trace.hpp`. Namespace giữ là `ktmbot::contracts`.

## Build và test riêng

- Target `ktmbot_lib_services` (INTERFACE, chỉ `src/contract/` public), phụ thuộc `ktmbot_lib_gametypes`.
- `ctest -R lib_services`: `src/tests/contract_test.cpp`.

## Điều cấm

- Không include gì trong `src/` hay `app/` của dự án; chỉ dùng `libs/gametypes`.
- Không đặt phần cài đặt của dịch vụ ở đây; cài đặt nằm trong module của `src/`.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
