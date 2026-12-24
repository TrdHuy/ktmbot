# Module `src/gameplay/combat`

Trạng thái: đang chuyển (refactor/module). Khi đổi thành `đã chuyển`, test ranh giới bắt đầu ép quy tắc cho module này.

## Làm gì

Chọn quái, đánh bằng kỹ năng có thời gian hồi, đếm số quái chết và vật phẩm rơi theo xác nhận của server.

## Contract cung cấp

`make_hunter(policy, data, ports)` trả `Hunter`.

Khóa chính sách chung (giới hạn như `policy.txt` của đường cũ): `decision_ms`, `move_wait_ms`, `reply_ms`, `search_limit`, `max_waypoints`, `origin_tolerance`, `arrival_tolerance`, tùy chọn `max_completed`. Thiếu hoặc ngoài khoảng thì `tick` trả `failed` và `status().reason` nêu rõ.

Khóa: chung + tùy chọn `hunt-policy` (giới hạn lần bị từ chối). Cài đặt `hunter.cpp` (`BasicHunter`): quái, vùng xuất hiện lấy từ GameData; kỹ năng mỗi đòn theo `attack_skills` (`skills.cpp`), thêm đòn thường đúng loại vũ khí đã học (SkillData 1..6) trước đòn thường GameData; server từ chối kỹ năng (mã 3, 4, 5, 6, 13–18) thì bỏ qua kỹ năng đó một lúc (1 s hồi chiêu, 5 s thiếu nội lực/sinh lực/thể lực, 60 s lỗi khác) và thử kỹ năng kế; quái ở map khác thì nhờ Mover đi tới; log `main-hunt=HIT skill=<id> task=...`, `main-hunt=SKIP skill=<id> ack=<mã>`; vết `hit`, `cast`, `hunt` qua `GameIo::trace`. `HuntGoal.why` là mã nhiệm vụ.

Role chết (thẻ 16 `<= 0`) khi đang săn hoặc đang tới map săn: Hunter giữ mục tiêu nhưng không đánh, không đi, không
bận, lý do `role dead; survival owns revival`; đòn đang chờ chưa có trúng (hoặc server trả `Caster_Is_Dead`, mã 10)
đóng `rejected` bằng snapshot (`role-dead=1`). Survival hồi sinh, rồi Hunter săn tiếp (đi lại qua Mover nếu cần).

## Đánh bằng kỹ năng phái đã học (contract B4)

Ca chạy thật: bot cấp 12 Minh Giáo săn quái 2204 ở map 38 chỉ đánh thường 15 sát thương mỗi đòn với quái hơn 300
máu. Nguyên nhân: Hunter chỉ dùng `basic_attack()`, và kỹ năng nhánh chùy (194) đòi cầm chùy (`WeaponLimit=16`,
`KTSkillManager.cs:283-360`).

- Nguồn dữ liệu: `GameData::factions()` (kỹ năng của nhánh theo `FactionRoute::skills`, vì `SkillData.xml` ghi
  `FactionID=0` cho kỹ năng phái) và `GameData::skill()` (B3, thêm `type`, `target_enemy`, `range`, `aura`,
  `weapon_limit`, `horse_limit` ở B4). Cấp đã học lấy từ danh sách kỹ năng server gửi (45000, như Builder B3); phái,
  nhánh từ trạng thái nhân vật; Category vũ khí đang mặc tra `GameData::item()`.
- Mỗi đòn: `attack_skills(data, ctx)`; dùng kỹ năng đầu tiên không đang hồi chiêu và quái trong `range`; server từ
  chối (hồi chiêu, thiếu nội lực) thì thử kỹ năng kế, cuối cùng là đòn thường. Log `main-hunt=HIT skill=<id>`.
- Vũ khí đúng loại do Outfitter (economy) mặc; Hunter không tự mặc đồ.
- Tiêu chí xong của PR cài đặt:
  - `tests/b4_criteria_test.cpp` (`module_gameplay_combat_b4_criteria`) đạt, bỏ điều kiện `KTMBOT_B4_CRITERIA`.
  - Test cài đặt: Minh Giáo nhánh 1 đã học 194, cầm chùy thì gói đánh dùng 194; không cầm vũ khí thì dùng kỹ năng
    `weapon_limit` 11 hoặc đòn thường; kỹ năng bị từ chối thì đòn sau dùng kỹ năng kế.
  - Chạy thật (agent điều phối): cùng nhân vật ở map 38 có `main-hunt=HIT skill=` khác đòn thường và sát thương mỗi
    đòn lớn hơn 15.

## Contract dùng

`libs/gametypes/src/contract/ports.hpp`, `libs/gametypes/src/contract/game_io.hpp`, `libs/gametypes/src/contract/game_data.hpp`.

## Code chuyển về đây

- src/gameplay/combat/{planner,hunt_cooldown,evidence,quest_hunt}.hpp

## Build và test riêng

- Target `ktmbot_gameplay_combat` (contract là public, phần cài đặt private).
- `ctest -R module_gameplay_combat` chạy test trong `tests/` của module (gồm `module_gameplay_combat_impl` thử factory với cổng giả).

## Điều cấm

Không include module gameplay anh em; cần gì thì nhận giao diện qua tham số.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
