# Thư viện `libs/gametypes`

Trạng thái: đã chuyển (refactor/libs).

## Làm gì

Thư viện độc lập hoàn toàn (architecture §8 quy tắc 9), chứa mọi kiểu, interface và phần đọc dữ liệu game dùng chung cho nhiều module trong `src/`:

- dữ liệu game đọc từ config server (`GameData`, `QuestDef`, `MapInfo`, `Point`...) và bộ đọc `load_game_data`, nạp mọi thứ có trong config, không lọc theo danh sách nào (§7);
- gói tin, trạng thái quan sát, ngân sách gửi (`ProtocolRequest`, `ObservedStateView`, `WorkerBudget`);
- năng lực và bộ não (`Capability`, `Brain`, `GameIo`), hành vi và hoạt động (`Behavior`, `Activity`);
- interface dịch vụ nền (`GameConnection`, `ConnectionPool`, `Store`, `BotTracer`, `TraceBook`), do `session`, `persistence`, `observability` cài đặt;
- năng lực gameplay dùng chung (`Mover`, `Hunter`, `Buyer`, `Survival`, `Looter`, `Builder`, `Activity`), do các module con của `gameplay` cài đặt.

Các phần này gộp chung một thư viện vì chúng dùng kiểu của nhau, mà thư viện không được dùng thư viện khác.

## Bộ đọc phái, kỹ năng và dịch vụ Lua (contract B3)

`load_game_data` override `factions()`, `skill()`, `services()` của `GameData`:

- `Config/KT_Faction/Faction.xml`: mỗi `<Faction>` thành `FactionDef` (`ID`, `Name`, `Elemental`, `Gender` thành
  `sex_limit`), mỗi `<Sub>` thành `FactionRoute` (`ID`, `Name`, `IsPhysical`, `<Skill ID>` đúng thứ tự).
- `Config/KT_Faction/FactionAttributes.xml`: dòng cùng `FactionID` và `SubID` cho `potential_weights`
  (`StrPerLevel`, `DexPerLevel`, `StaPerLevel`, `IntPerLevel`). Thiếu dòng thì bốn số 0. Thiếu hai file này thì
  `factions()` rỗng, không phải lỗi nạp (config cũ của test vẫn nạp được).
- `Config/KT_Skill/SkillData.xml` (đã đọc cho đòn đánh thường): thêm `SkillDef` cho mọi `<Skill>` (`FactionID`,
  `SubID`, `RequireLevel`, `MaxSkillLevel`, `IsPhysical`, `IsDamageSkill`).
- Dịch vụ: thư mục `LuaScripts` cạnh `config_root` (`config_root/../LuaScripts`). Không có thì `services()` rỗng.
  - `ScriptIndex.xml`: `<Script ID Dir>`; ID đọc như số (`000152` là 152), ID 0 bỏ qua.
  - Nguồn mở script: `npcs.xml` của mọi map đã nạp (`ScriptID` > 0, mỗi map một dịch vụ) và `ItemData@ScriptID` > 0
    trong mọi `*.xml` dưới `Config/KT_Item/TotalItem` (đúng thư mục server nạp, `Item_Manager.cs:526,820`).
  - Trong file Lua: lựa chọn mở đầu là `AddSelection(N, ...)` trong `:OnOpen` (NPC) hoặc `:OnUse` (vật phẩm). Nhánh
    `if selectionID == N then ... end` trong `:OnSelection` dẫn tới hành động nếu trong nhánh có lời gọi hành động
    trực tiếp, hoặc gọi `self:F(`/`<Tên>:F(` mà thân hàm `F` có lời gọi đó. Hành động: `player:JoinFaction(`
    (join_faction), `Player.OpenShop(npc, player, S)` (shop, `shop = S`), `Player.RepairAllItem(` (repair).
  - Nhánh mở danh sách: `AddSelection(B + key, ...)` trong vòng lặp, và nhánh `selectionID >= B` gọi
    `JoinFaction(..., selectionID - B)` thì `faction = 0`, `faction_selection_base = B`, `selections = {N}`.
  - `JoinFaction(..., factionInfo.FactionID)` với `factionInfo = Global_NameMapItemPhaiID[scene:GetID()]`: phái là
    `FactionID` của khóa bằng map của NPC trong bảng `Global_NameMapItemPhaiID` của `ScriptGlobal.lua`; map không có
    trong bảng thì không phải dịch vụ.
  - Điều kiện trong nhánh trước hành động: `player:GetLevel() < N` thành `min_level`,
    `Player.HasFreeBagSpaces(player, N)` thành `free_slots`. Điều kiện khác không mô hình hóa (server vẫn kiểm
    giới tính trong `JoinFaction`).
  - Hàm có hành động mà không nhánh hội thoại nào gọi tới (code chết, ví dụ `NPC/Common/TrinhBatCo.lua`) không
    tính. Mẫu không đọc được chắc chắn thì bỏ, không đoán.
  - Mọi file Lua đã đọc tính vào `source_sha()`.
  - Cài đặt (`lua.cpp`) nhận thêm, vì đều chắc chắn: chuỗi `if ... elseif selectionID == N`, `AddSelection` gọi bằng
    `.` hoặc `:`, hội thoại con (nhánh N thêm `AddSelection(M, ...)` thì `selections = {N, M}`, tối đa 4 bước), phái là
    số cố định truyền qua nhiều tầng `self:F(...)`. Hành động phải là lời gọi duy nhất cùng loại trong nhánh và không
    nằm trong khối con (`if`, vòng lặp): ví dụ lựa chọn 6 của `ChuongMon.lua` mở cửa hàng theo phái nên bị bỏ.
- Tiêu chí xong: `src/tests/b3_load_test.cpp` (test `gamedata_b3`) đạt và bỏ điều kiện `KTMBOT_B3_CRITERIA`
  trong `CMakeLists.txt`; `real_config_probe` in số phái, số dịch vụ từng loại và các dịch vụ vào phái. Với config
  server hiện tại mong đợi 13 phái (0–12), 12 dịch vụ Chưởng Môn (script 152) ở 12 map trong
  `Global_NameMapItemPhaiID`, không có dịch vụ ở `HoaSonPhai` hay `TrinhBatCo`.

## Contract cung cấp

`src/contract/`: `common`, `protocol`, `state`, `budget`, `behavior`, `activity`, `capability`, `game_io`, `game_data`, `gamedata` (`load_game_data`), `connection`, `store`, `trace`, `ports`. Namespace `ktmbot::contracts`, riêng `gamedata.hpp` là `ktmbot::gamedata` và `ports.hpp` là `ktmbot::gameplay`.

Include bằng đường tương đối tới `libs/gametypes/src/contract/<file>`.

## Build và test riêng

- Target `ktmbot_lib_gametypes` (STATIC, chỉ `src/contract/` public; `load.cpp`, `xml.*`, `lua.*` là phần cài đặt). Chỉ link ktmcore và OpenSSL.
- `ctest -R lib_gametypes`: test contract trong `src/tests/` (header biên dịch độc lập, chữ ký `load_game_data`).
- `ctest -R gamedata_load`: config thu nhỏ, ca đổi mã quái "Gấu Bố", thiếu file bắt buộc.
- `ctest -R gamedata_b3`: phái, nhánh, kỹ năng và dịch vụ từ LuaScripts thu nhỏ (tiêu chí xong B3, chạy ở mọi lần build).
- `ctest -R gamedata_lua`: bộ đọc tĩnh Lua với mẫu của LuaScripts thật và các mẫu phải bỏ.
- `gamedata_real_config`: chạy với `-DKTMBOT_SERVER_CONFIG=<resources/Config>`; không đặt thì bỏ qua. In thêm phái,
  nhánh nội/ngoại, dịch vụ vào phái và thời gian nạp (bản Release khoảng 0,2 giây với config hiện tại, gồm 9 MB `TotalItem`).

## Điều cấm

- Không include gì trong `src/`, `app/` hay thư viện khác trong `libs/`; CMake không link `ktmbot_lib_*` khác.
- Không chứa chính sách bot, không phụ thuộc file do script test sinh ra, không có danh sách quái, NPC, map, cổng duyệt tay.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
