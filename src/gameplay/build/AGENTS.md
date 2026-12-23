# Module `src/gameplay/build`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Phát triển nhân vật: cộng điểm tiềm năng, vào phái, chọn nhánh, học và nâng kỹ năng theo build cấu hình.

## Contract cung cấp

`make_builder(policy, data, ports)` trả `Builder`.

Cài đặt `builder.cpp`: `faction()` đọc từ trạng thái server; `join_faction` trả false với lý do `chưa hỗ trợ vào phái` (B3 làm sau).

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/build/*
- src/gameplay/skills/* (đã dời sang `plan.hpp`, `core_plan.hpp`)
- src/gameplay/progression/* (đã dời sang `model.hpp`, `journal.hpp`, `core_snapshot.hpp`, `README.md`)
- src/worker/attribute_session.hpp
- logic vào phái và cộng điểm kỹ năng của PR #17 (chưa merge)

## Build và test riêng

- Target `ktmbot_gameplay_build` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_build` chạy test trong `tests/` của module (gồm `module_gameplay_build_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
