# Thư viện `libs/capabilities`

Trạng thái: đã chuyển (refactor/libs).

## Làm gì

Interface năng lực gameplay mà nhiều module gameplay con cùng cài đặt hoặc cùng dùng (architecture §8 quy tắc 5, 9): `Mover` (đi, qua cổng), `Hunter` (đánh quái tới đủ số hoặc đủ đồ rơi), `Buyer` (mua ở NPC), `Survival` (hồi sinh, ăn, uống bình), `Looter` (nhặt đồ), `Builder` (tiềm năng, phái, nhánh, kỹ năng), `Activity` (một hoạt động game), cùng các goal và `PolicyValues`.

Module con không gọi nhau trực tiếp: `gameplay` dựng từng con rồi đưa con trỏ interface này cho con cần dùng. Thư viện chỉ có contract, không có phần cài đặt.

Dùng thư viện: gametypes

## Contract cung cấp

`src/contract/ports.hpp`, namespace `ktmbot::gameplay`.

## Build và test riêng

- Target `ktmbot_lib_capabilities` (INTERFACE, chỉ `src/contract/` public), phụ thuộc `ktmbot_lib_gametypes`.
- `ctest -R lib_capabilities`: `src/tests/contract_test.cpp`.

## Điều cấm

- Không include gì trong `src/` hay `app/`; chỉ dùng `libs/gametypes`.
- Không có phần cài đặt, chính sách bot hay danh sách thực thể game.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
