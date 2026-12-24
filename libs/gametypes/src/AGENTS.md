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
  - Nguồn mở script: `npcs.xml` của mọi map đã nạp (`ScriptID` > 0, mỗi map một dịch vụ) và `ItemDef::script` > 0
    của mọi vật phẩm trong danh mục server nạp (xem phần B4; sửa ở contract B4: server Linux biên dịch cây
    `KiemThe/`, không nạp `TotalItem` như cây `VLTK/`).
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
- Tiêu chí xong: `src/tests/b3_load_test.cpp` (test `gamedata_b3`) đạt và bỏ điều kiện `KTMBOT_B3_CRITERIA`
  trong `CMakeLists.txt`; `real_config_probe` in số phái, số dịch vụ từng loại và các dịch vụ vào phái. Với config
  server hiện tại mong đợi 13 phái (0–12), 12 dịch vụ Chưởng Môn (script 152) ở 12 map trong
  `Global_NameMapItemPhaiID`, không có dịch vụ ở `HoaSonPhai` hay `TrinhBatCo`.

## Bộ đọc vật phẩm, cửa hàng, cường hóa, chế đồ, hồi sinh (contract B4)

Thay các file luật ghim `config_sha` (`quest-shop`, `food-shop`, `item-use`, `combat-potions`, `hunt-food`,
`hunt-recovery`, `ground-loot`): module tra các hàm dưới đây lúc chạy. Server chạy thật build bằng
`GameServer.Linux.csproj`, chỉ biên dịch cây `KiemThe/` (cây `VLTK/` không được biên dịch, xem
`tests/GameplayMath/README.md:21` của server), nên mọi dẫn chứng dưới đây là `KiemThe/...`.

- Vật phẩm (`item()`, `items()`): đúng danh mục `ItemManager.ItemSetup` nạp (`KiemThe/Core/Item/ItemManager.cs:674-760`):
  `Config/KT_Item/BasicItem/*.xml`, `Crafting/*.xml`, `SetItem/greenequip.xml`, `Other/{medicine,scriptitem,stuffitem,taskquest}.xml`.
  Không đọc `TotalItem/`. Mỗi `<ItemData>` thành `ItemDef`: `ItemID`, `Name`, `Genre`, `DetailType`, `Category`,
  `ParticularType`, `Level`, `Stack`, `Price`, `ItemValue`, `Series`, `BindType`, `ReqLevel`, `ListReqProp`
  (`ReqPropType`, `ReqPropValue`), `BuffID` (-1 thành 0), `DeductOnUse`, `ScriptID` (-1 thành 0), `IsArtifact`,
  `MedicineProp` (`MagicName`, `Value`, `Time * 1000 / 18`), `GreenProp` rồi `HiddenProp` (`MagicName`, `MagicLevel`).
  ItemID trùng giữa các file là lỗi nạp như server (`ToDictionary`, `ItemManager.cs:780`). `items()` theo ItemID tăng.
- Cửa hàng (`offers(item)`): `Config/KT_Shop/ShopTab.xml` (`ShopID`, `MoneyType` 0/1/2/3 thành
  `bound_silver`/`silver`/`coin`/`bound_coin`, `Discount`, danh sách `<ShopItem>`) nối `ShopItem.xml` (`ID`, `ItemID`,
  `Bind`, `GoodsIndex`/`GoodsPrice` đổi vật phẩm, `LimitType`, `LimitValue`), nối dịch vụ `shop` (B3) có
  `shop == ShopID` để ra `map`, `npc`, `selections`. ShopTab không dịch vụ nào mở thì không có món. Giá:
  `MoneyType` 2/3 dùng `GoodsPrice`, loại khác dùng `ItemDef::price` (`ShopManager.cs:233-318`).
  `restricted = true` khi có `ReputeDBID`, `OfficialLevel`, `Honor`, `TongFund` khác -1 hoặc `TimeSaleStart` khác rỗng.
  Sắp theo `(map, npc, shop, offer)`.
- Dịch vụ thêm (`services()`): `enhance` khi `:OnOpen` gọi `Player.SetLastEquipMasterNPC(player, npc)` (server đòi
  NPC này cho gói 50047, `KT_TCPHandler_Equip.cs:74-170`), `selections` rỗng; `consume` khi nhánh lựa chọn của vật
  phẩm script có `Player.RemoveItem(player, item:GetID())`.
- `MapInfo`: `MapType` trong `MapConfig.xml` thành `type`; `MapSetting.xml` `<Base AllowPK SitHealHP>`,
  `<Item AllowUseItem BanItems>` (thiếu thẻ thì cho dùng, `BanItems` cách nhau bằng `;`), `<Revive AllowReviveAtPos>`.
- `equip_values()`: `Config/KT_Item/ItemValueCaculation.xml` (tên `EquipType` đổi ra DetailType theo
  `KE_ITEM_EQUIP_DETAILTYPE`) và `Config/KT_Item/MagicAttribLevel.xml`.
- `life_skills()`, `recipes()`: `Config/KT_Item/LifeSkill.xml` (`TotalSkill`, `TotalRecipe` có `ListStuffRequest`,
  `ListProduceOut`; `MakeTime * 1000 / 18`), theo ID tăng.
- `revive_points()`: `<Village ID PosX PosY>` không bị comment trong `Config/KT_Setting/NewbieVillages.xml`
  (`KTGlobal.cs:2183`). Lựa chọn hồi sinh "về thành" ở map thường đưa về ngẫu nhiên một điểm này, với mọi map chết
  (`KT_TCPHandler_Revive.cs:283-289`).
- `SkillDef` thêm `Type`, `TargetType == "enemy"`, `AttackRadius`, `IsMelee`, `IsArua`, `WeaponLimit`, `HorseLimit`.
- Thiếu file B4 nào thì phần đó rỗng, không phải lỗi nạp. Mọi file đã đọc tính vào `source_sha()`.
- Hằng số chỉ có trong code server (không có trong config) không đưa vào GameData; module đọc từ `PolicyValues`
  (ví dụ `item_click_ms` 500 theo `KTGlobal.ItemClickDelay`, `KTGlobal.cs:305`).
- Tiêu chí xong: `src/tests/b4_load_test.cpp` (test `gamedata_b4`) đạt và bỏ điều kiện `KTMBOT_B4_CRITERIA`;
  `real_config_probe` in thêm số vật phẩm, số món bán, số công thức, số điểm hồi sinh và `item(128)`, `offers(128)`.
  Với config server hiện tại mong đợi `revive_points()` chỉ có map 6 (7800, 3400), map 38 có `type == "fight"`.

## Quái theo map và dịch chuyển bằng NPC (contract đi đường an toàn)

`load_game_data` override thêm `map_spawns()` và đọc thêm dịch vụ `travel` cho `services()`:

- `map_spawns(map)`: chính các `MonsterSpawn` đã dựng cho `spawns(monster)`, gom theo map, theo mã quái tăng dần.
  Không đọc thêm file nào.
- `travel` (nguồn mở script như B3: `npcs.xml` và `ItemDef::script`):
  - Hành động là `player:ChangeScene(A, B, C)` trong nhánh của `:OnSelection`. Nhánh lồng hai cấp như Xa Phu
    (`NPC/Common/XaPhu.lua`): lựa chọn `N` ở `:OnOpen`/`:OnUse` mở hộp thoại con
    `for key, value in pairs(T) do ... AddSelection(key, ...)`; nhánh `T[selectionID] ~= nil` gọi
    `ChangeScene(T[selectionID].ID, T[selectionID].PosX, T[selectionID].PosY)`. Mỗi khóa `k` của bảng `T` trong
    `ScriptGlobal.lua` thành một dịch vụ `selections = {N, k}`, `to_map = T[k].ID`, `arrive = (T[k].PosX, T[k].PosY)`.
  - `ChangeScene` với ba hằng số trong nhánh của lựa chọn mở đầu `N` (ví dụ `10011` → map 1616) thành
    `selections = {N}`.
  - Theo đúng thứ tự `if`/`elseif`: khóa có trong nhiều bảng thì lấy bảng server kiểm trước.
  - `:OnOpen` rẽ theo `scene:GetID() == M`: NPC đặt ở map `M` chỉ có các lựa chọn của nhánh đó; map khác lấy nhánh
    `else`. Bộ lọc trong vòng lặp (`key ~= scene:GetID()`, `value.ID ~= scene:GetID()`) áp với map đặt NPC.
  - Bỏ: nhánh phụ thuộc trạng thái người chơi (`player:GetFactionID()`...), bảng hay hằng số không đọc chắc chắn,
    `to_map` không có trong `MapConfig.xml` hoặc là phụ bản, lựa chọn bị comment (`-- dialog:AddSelection`).
  - `Player.MinusMoney(player, T, N)` trên cùng nhánh trước `ChangeScene` thành `price = N`, `currency` theo `T`.
    Nhánh có `Player.CheckMoney` hay điều kiện khác không mô hình hóa thì bỏ dịch vụ đó.
- Tiêu chí xong: `src/tests/travel_load_test.cpp` (test `gamedata_travel`, cờ `KTMBOT_TRAVEL_CRITERIA`) đạt rồi bỏ
  cờ; `real_config_probe` in số dịch vụ `travel` và các dịch vụ của map 6. Với config server hiện tại mong đợi Xa Phu
  3698 ở map 6 có `selections = {102, 1}`, `to_map = 1`, `arrive = (8242, 675)`, `price = 0`, không có đích map 6;
  `map_spawns(6)` và `map_spawns(1)` rỗng; `map_spawns(38)` có quái 2204.

## Config hành vi (contract config-hanh-vi)

Thay `Behavior` cứng và phần hành vi của `PolicyValues` bằng config JSON theo schema, mỗi bot một file (chi tiết ở
`config/README.md`).

- `src/contract/behavior_config.hpp`: `BehaviorSchema`, `BehaviorConfig`, `parse_behavior_schema`,
  `check_behavior_layer`, `merge_behavior`, `patch_behavior_layer`, `BehaviorFiles`, `open_behavior_files`.
- `game_io.hpp`: `Capability::set_behavior_config` (thân rỗng tới khi module chuyển).
- Thư viện không chứa khóa hay giá trị mặc định nào: khóa nằm trong `config/behavior.schema.json`, giá trị trong
  `config/behavior.default.json`. Bộ đọc JSON viết trong phần cài đặt (không thêm thư viện ngoài).
- Tiêu chí xong: `src/tests/behavior_config_test.cpp` (test `lib_gametypes_behavior_config`, cờ
  `KTMBOT_BEHAVIOR_CRITERIA`) đạt rồi bỏ cờ. `behavior.hpp`, `PolicyValues`, `enabled_activities` xóa ở PR contract
  cuối (bước 8 của `config/README.md`).

## Contract cung cấp

`src/contract/`: `common`, `protocol`, `state`, `budget`, `behavior`, `behavior_config`, `activity`, `capability`, `game_io`, `game_data`, `gamedata` (`load_game_data`), `connection`, `store`, `trace`, `ports`. Namespace `ktmbot::contracts`, riêng `gamedata.hpp` là `ktmbot::gamedata` và `ports.hpp` là `ktmbot::gameplay`.

Include bằng đường tương đối tới `libs/gametypes/src/contract/<file>`.

## Build và test riêng

- Target `ktmbot_lib_gametypes` (STATIC, chỉ `src/contract/` public; `load.cpp`, `xml.cpp`, `xml.hpp` là phần cài đặt). Chỉ link ktmcore và OpenSSL.
- `ctest -R lib_gametypes`: test contract trong `src/tests/` (header biên dịch độc lập, chữ ký `load_game_data`).
- `ctest -R gamedata_load`: config thu nhỏ, ca đổi mã quái "Gấu Bố", thiếu file bắt buộc.
- `-DKTMBOT_B3_CRITERIA=ON` thêm `gamedata_b3`: phái, nhánh, kỹ năng và dịch vụ từ LuaScripts thu nhỏ (tiêu chí xong B3).
- `-DKTMBOT_B4_CRITERIA=ON` thêm `gamedata_b4`: vật phẩm, cửa hàng, cường hóa, chế đồ, hồi sinh (tiêu chí xong B4).
- `-DKTMBOT_BEHAVIOR_CRITERIA=ON` thêm `lib_gametypes_behavior_config` (config hành vi) và `behavior_hardcode` ở gốc.
- `-DKTMBOT_TRAVEL_CRITERIA=ON` thêm `gamedata_travel`: `map_spawns` và dịch vụ `travel` từ Lua (tiêu chí xong đi đường an toàn).
- `gamedata_real_config`: chạy với `-DKTMBOT_SERVER_CONFIG=<resources/Config>`; không đặt thì bỏ qua.

## Điều cấm

- Không include gì trong `src/`, `app/` hay thư viện khác trong `libs/`; CMake không link `ktmbot_lib_*` khác.
- Không chứa chính sách bot, không phụ thuộc file do script test sinh ra, không có danh sách quái, NPC, map, cổng duyệt tay.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).
