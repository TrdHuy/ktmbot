# Thư viện `libs/gametypes`

Trạng thái: đã chuyển (refactor/libs).

## Làm gì

Thư viện độc lập hoàn toàn (architecture §8 quy tắc 9), chứa mọi kiểu, interface và phần đọc dữ liệu game dùng chung cho nhiều module trong `src/`:

- dữ liệu game đọc từ config server (`GameData`, `QuestDef`, `MapInfo`, `Point`...) và bộ đọc `load_game_data`, nạp mọi thứ có trong config, không lọc theo danh sách nào (§7);
- gói tin, trạng thái quan sát, ngân sách gửi (`ProtocolRequest`, `ObservedStateView`, `WorkerBudget`);
- năng lực và bộ não (`Capability`, `Brain`, `GameIo`), config hành vi và hoạt động (`BehaviorConfig`, `Activity`);
- interface dịch vụ nền (`GameConnection`, `ConnectionPool`, `Store`, `BotTracer`, `TraceBook`), do `session`, `persistence`, `observability` cài đặt;
- năng lực gameplay dùng chung (`Mover`, `Hunter`, `Buyer`, `Survival`, `Looter`, `Gatherer`, `Builder`, `Activity`), do các module con của `gameplay` cài đặt.

Các phần này gộp chung một thư viện vì chúng dùng kiểu của nhau, mà thư viện không được dùng thư viện khác.

## Bộ đọc Lua chung

Mọi bộ đọc tĩnh script Lua dùng chung `lua_syntax.*`: tách từ (chú thích, chuỗi dài, số hệ 10/16), cây câu lệnh tối
thiểu (`if`/`elseif`/`else`, `for`, `while`, `do`, `function`, `return`) và bảng hằng cấp file
`Ten = { [số] = { Trường = số, ... } }` (`lua::tables`) hoặc `Ten = { Trường = số, ... }` (`lua::records`). Trên đó có hai bộ phân tích: `lua.*` (vào phái, cửa hàng,
sửa đồ, dã luyện, dùng vật phẩm) và `travel.*` (dịch chuyển bằng `ChangeScene`; NPC mở sự kiện bằng `EventManager`). `load_services` đọc
`ScriptIndex.xml`, `ScriptGlobal.lua` và mỗi file Lua một lần cho cả hai; `faction_by_map` và bảng đích Xa Phu cùng
lấy từ bảng hằng của `ScriptGlobal.lua`.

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
  - Cài đặt (`lua.cpp`) nhận thêm, vì đều chắc chắn: chuỗi `if ... elseif selectionID == N`, `AddSelection` gọi bằng
    `.` hoặc `:`, hội thoại con (nhánh N thêm `AddSelection(M, ...)` thì `selections = {N, M}`, tối đa 4 bước), phái là
    số cố định truyền qua nhiều tầng `self:F(...)`. Hành động phải là lời gọi duy nhất cùng loại trong nhánh và không
    nằm trong khối con (`if`, vòng lặp): ví dụ lựa chọn 6 của `ChuongMon.lua` mở cửa hàng theo phái nên bị bỏ.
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
  Contract trang-bi-theo-cap: thêm `ListBasicProp` thành `ItemDef::basic` theo `Index` tăng (`BasicPropType`,
  `BasicPropPA{1,2,3}Min`/`Max`, thiếu thuộc tính thì -1), để module economy tính chỉ số cơ bản thật của từng món
  (Min + độ lệch server ghi trong `GoodsData.Props`, `ItemManager.cs:1146-1197`). Tiêu chí xong: `gamedata_gear`
  (`src/tests/gear_load_test.cpp`, đã bỏ cờ `KTMBOT_GEAR_CRITERIA`).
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
- Hằng số chỉ có trong code server (không có trong config) không đưa vào GameData; module đọc từ config hành vi
  (ví dụ `item_click_ms`, `minimum` 500 trong schema theo `KTGlobal.ItemClickDelay`, `KTGlobal.cs:305`).
- Tiêu chí xong: `src/tests/b4_load_test.cpp` (test `gamedata_b4`) đạt và bỏ điều kiện `KTMBOT_B4_CRITERIA`;
  `real_config_probe` in thêm số vật phẩm, số món bán, số công thức, số điểm hồi sinh và `item(128)`, `offers(128)`.
  Với config server hiện tại mong đợi `revive_points()` chỉ có map 6 (7800, 3400), map 38 có `type == "fight"`.
- Cài đặt (`load.cpp`, `lua.cpp`) chốt thêm, đều theo code server:
  - Vật phẩm đọc đúng 33 file `ItemManager.ItemSetup` gọi `LoadItemFromPath`, theo đúng thứ tự (không đọc file lạ như
    `BasicItem/horse_.xml`, `BasicItem/mask.xml`). Thuộc tính thiếu lấy mặc định của XmlSerializer (số 0, `Series` 0),
    riêng `Stack` thiếu giữ 1; số có khoảng trắng hai đầu vẫn đọc như `XmlConvert` (config thật có `ScriptID=" 200060"`).
  - Món bán chỉ lấy từ dịch vụ shop mở bằng NPC (món bán gắn với `map`, `npc`). ShopTab, ShopItem trùng mã thì giữ mục
    đầu (`FirstOrDefault`); món không có `ItemDef` thì bỏ. Cùng NPC, cùng ShopTab mà nhiều đường hội thoại thì giữ đường
    ngắn nhất. `GoodsIndex` khác -1 thì `barter_item = GoodsIndex`, `barter_count = GoodsPrice`. `TimeSaleEnd` khác rỗng
    cũng là `restricted`. MoneyType 4, 5 ghi `guild_money`, `store_money`.
  - `enhance`: lời gọi `Player.SetLastEquipMasterNPC(` phải ở mức ngoài cùng của `:OnOpen` (luôn chạy). `consume`: nhánh
    có `Player.RemoveItem(<player>, <item>:GetID())` với `<item>` là tham số vật phẩm của `:OnSelection` (kể cả truyền
    qua `self:F(item)`); nhận cả khi lời gọi nằm trong điều kiện (ví dụ `PhaoHoa.lua` chỉ xóa khi `UseSkill` thành công).
  - `EquipType` không có trong `KE_ITEM_EQUIP_DETAILTYPE` là lỗi nạp như XmlSerializer của server. Mục trùng khóa trong
    `ItemValueCaculation.xml`, `MagicAttribLevel.xml`, `LifeSkill.xml` giữ mục đầu.
  - `SystemTasks.xml` vẫn bắt buộc nhưng `<Tasks />` rỗng nạp được (config thu nhỏ của `gamedata_b4`).
  - Parser XML giữ chữ trực tiếp trong thẻ (`<ShopItem>821</ShopItem>` của ShopTab.xml).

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
- Cài đặt (`travel.cpp` trên `lua_syntax.*`, `load.cpp`): đọc tĩnh `OnOpen`/`OnSelection` với `scene` là map đặt NPC và `selectionID` là
  lựa chọn đang thử; tính được hằng số, `selectionID`, `scene:GetID()`, biến vòng lặp `for k, v in pairs(T)` và bảng
  hằng `[số] = { Trường = số, ... }` của `ScriptGlobal.lua` hoặc bảng `local` cấp file (che bảng global cùng tên, ví
  dụ `IDMapTele` của `NPC/AllCity/Xaphu.lua`), và bảng phẳng `{ Trường = số, ... }` cấp file của chính script (`EnterSceneInfo` của Tiêu Dao Cốc). Bảng gán hơn một lần hoặc sai dạng thì không dùng. `AddSelection` gọi
  bằng `.` hay `:` đều nhận; hội thoại con tối đa 3 bước. Trong `OnSelection`, điều kiện không tính được mà nhánh có
  `ChangeScene`/`AddSelection`/`MinusMoney`/`return` thì bỏ cả lựa chọn đó; trong `OnOpen` thì chỉ bỏ câu `if` đó.
  File có `repeat ... until` hoặc không tách được câu lệnh thì bỏ cả file. Mỗi (NPC, map) mỗi đích một phần tử (lựa
  chọn gặp trước theo thứ tự hội thoại). Chưa đọc travel mở bằng vật phẩm (Truyền Tống Phù): nhánh này chưa có danh
  mục vật phẩm; Mover cũng chưa dùng.
- Tiêu chí xong: `src/tests/travel_load_test.cpp` (test `gamedata_travel`) đạt, chạy ở mọi lần build;
  `real_config_probe` in số dịch vụ `travel` và các dịch vụ của map 6. Với config server hiện tại mong đợi Xa Phu
  3698 ở map 6 có `selections = {102, 1}`, `to_map = 1`, `arrive = (8242, 675)`, `price = 0`, không có đích map 6;
  `map_spawns(6)` và `map_spawns(1)` rỗng; `map_spawns(38)` có quái 2204.

## Chi phí kỹ năng (contract nội lực)

Ca chạy thật (PR #81, nghiệm thu config hành vi): nội lực còn 23/203 mà Hunter vẫn ra đòn 194, server từ chối
`ack=3` (`UseSkillResult.Not_Enough_Mana`, `KTSkillManager.cs:68-71`) 8 lần trong 2 phút. Bot không biết kỹ năng tốn bao
nhiêu vì `SkillDef` chưa có chi phí. `load_game_data` điền thêm hai trường cuối của `SkillDef`:

- `cost_type` = `SkillCostType` của `<Skill>` trong `Config/KT_Skill/SkillData.xml` (đọc như server,
  `SkillDataEx.cs:400`); thiếu thuộc tính thì -1.
- `cost`: mảng 50 phần tử (`SkillDataEx.SystemMaxLevel`, `SkillDataEx.cs:20`) lấy từ `<Skill Name="<Properties>">` của
  `Config/KT_Skill/SkillPropertiesLua.xml` (file `load_attack` đã đọc), `<Symbol Name="skill_cost_v">`, `<Value ID="1">`,
  các `<SkillLevelValue Level Value>`. Tính đúng như server (`SkillConfigAttribute.cs:110-159`, `SkillDataEx.cs:407-455`):
  sắp mốc theo `Level`; mốc đầu giữ giá trị; giữa hai mốc `v0 + (v1 - v0) / (L1 - L0) * (j - L0)` tính bằng `float`;
  sau mốc cuối kéo tiếp bằng độ dốc của đoạn cuối (một mốc thì độ dốc 0); cấp dưới mốc đầu là 0; mỗi cấp lấy
  `(int)` của giá trị (cắt phần lẻ). Server kiểm `skillPd.ContainsKey(magic_skill_cost_v)` nên kỹ năng không có symbol
  này, hoặc `Properties` không có trong file, thì `cost` rỗng (không tốn gì).
- Không có ngưỡng hay danh sách kỹ năng viết tay: server đổi `SkillPropertiesLua.xml` thì nạp lại là chi phí đổi theo.
- Tiêu chí xong: `src/tests/skill_cost_load_test.cpp` (test `gamedata_skill_cost`) đạt và bỏ điều kiện
  `KTMBOT_MANA_CRITERIA` cho test này trong `CMakeLists.txt`; `real_config_probe` in thêm `cost_type` và `cost` của
  194, 199, 205. Với config server hiện tại mong đợi 194 (`kaitianshi`): `cost_type` 1, cấp 1 là 2, cấp 10 là 10, cấp
  20–50 là 20; 199 (`kunhuyunxiao`): cấp 1 là 10, cấp 4 là 23, cấp 10–50 là 50; đòn thường 1..6 (`normalattack`) rỗng.

## Điểm thu thập (contract hái vật)

Ca chạy thật: bot dừng ở chính tuyến 199 "Địa Căn Thảo 2/2" (TaskType 7, hái 5 Địa Căn Thảo 2504 ở điểm Code 1552
map 55) vì bot không biết điểm thu thập ở đâu. `load_game_data` override `grow_points(code)`:

- Với mỗi map đã nạp (đủ `map_files`), đọc thêm `MapConfig/<MapCode>/GrowPoints.xml` nếu có, đúng như server
  (`KTGrowPointManager.cs:30-55`: thiếu file thì map không có điểm, không phải lỗi). Mỗi `<GrowPoint>` trong `<GrowPoints>`
  thành `GrowPointDef`: `Code`, `Name`, `PosX`, `PosY`, `CollectTick` (ms), `RespawnTime` (ms, giữ nguyên -1, -100),
  `ScriptID` (-1 thành 0), `InteruptIfTakeDamage` (`true`/`false` như `bool.Parse`). Thuộc tính bắt buộc thiếu hoặc sai
  kiểu là lỗi nạp, như `GrowPointXML.Parse` của server ném lỗi (`GrowPointXML.cs:49-60`).
- `grow_points(code)`: theo map tăng dần, trong một map theo thứ tự trong file. Không lọc theo nhiệm vụ, script hay danh
  sách nào. File đã đọc tính vào `source_sha()`.
- Không đọc bảng `ProductID` của `GrowPoint_Default.lua`: tiến độ do server tính bằng số món `PropsName` trong túi; điểm
  cho sai vật phẩm thì Gatherer thấy túi không tăng và báo rõ.
- Tiêu chí xong: `src/tests/gather_load_test.cpp` (CTest `gamedata_gather`) với config thu nhỏ; ca config thật
  `gamedata_gather_real_config` (chạy với
  `-DKTMBOT_SERVER_CONFIG=<resources/Config>`, không đặt thì bỏ qua): nhiệm vụ 199 là `collect`, `target_id` 1552,
  `target_map` 55, `target_items` {2504, 5}; `grow_points(1552)` có 8 điểm ở map 55, mỗi điểm `collect_ms` 5000,
  `respawn_ms` 20000, `script` 300001, `interrupt_on_damage`; mọi nhiệm vụ `collect` trong `main_line()` có ít nhất một
  điểm `target_id` trên `target_map`, vị trí đi được.

## Quyền tổ đội của map (contract B6)

Thay bảng map viết tay trong `party.txt` của lượt chạy QA (quyền tạo, mời, vào, rời đội theo map):

- `MapInfo::team` (`TeamRules`): thẻ `<Team>` của `MapConfig/<map>/MapSetting.xml`, đúng bảy thuộc tính server đọc
  (`AllowTeam`, `AllowCreateTeam`, `AllowInviteToTeam`, `AllowJoinTeam`, `AllowLeaveTeam`, `AllowKickFromTeam`,
  `AllowChangeTeamLeader`; `GameServer KiemThe/Logic/Map/GameMap.cs:375-381`). Giá trị `"true"`/`"false"` không phân
  biệt hoa thường như `bool.Parse`. Thiếu thẻ hoặc thuộc tính thì cờ đó `false`, nạp vẫn được (server sẽ hỏng ở map đó,
  bot không thao tác đội). 292/292 MapSetting.xml của config QA có thẻ này.
- Đội tối đa 6 người là hằng của server (`KTTeamManager.MaxTeamSize`, `Logic/Manager/Player/Features/KTTeamManager.cs:17`),
  không có trong config: module tổ đội ghi hằng kèm dòng trích dẫn, không đặt ở đây.
- Tiêu chí xong: `src/tests/team_map_load_test.cpp` (test `gamedata_team_map`) đạt, chạy ở mọi lần build; `real_config_probe` in thêm `team` của map 6 và một map `AllowTeam = false`.

## Config hành vi (contract config-hanh-vi)

Thay `Behavior` cứng và `PolicyValues` (đã xóa ở bước 8) bằng config JSON theo schema, mỗi bot một file (chi tiết ở
`config/README.md`).

- `src/contract/behavior_config.hpp`: `BehaviorSchema`, `BehaviorConfig`, `parse_behavior_schema`,
  `check_behavior_layer`, `merge_behavior`, `patch_behavior_layer`, `BehaviorFiles`, `open_behavior_files`.
- `game_io.hpp`: `Capability::set_behavior_config` (thân rỗng cho module không có khóa); `Brain` không còn
  `set_behavior`, `set_activities`: hành vi và hoạt động chỉ tới qua config.
- Thư viện không chứa khóa hay giá trị mặc định nào: khóa nằm trong `config/behavior.schema.json`, giá trị trong
  `config/behavior.default.json`. Bộ đọc JSON viết trong phần cài đặt (không thêm thư viện ngoài).
- Cài đặt: `behavior_config.cpp` (schema, kiểm lớp, hợp nhất, `x-checks`, merge patch, `BehaviorFiles` ghi nguyên tử)
  và `json.*` (bộ đọc JSON giữ thứ tự khóa, từ chối khóa trùng). Lý do lỗi tiếng Việt cùng luật với
  `tests/behavior_schema_test.py`. Lỗi `x-checks` mang nguồn của lớp cuối đặt một trong các khóa liên quan (kể cả khóa
  `when`), khóa là phần tử đầu của `left`. `stamp` gồm đường dẫn, mtime ns, kích thước, inode của file ghi đè;
  schema và default đọc một lần lúc `open_behavior_files`.
- Tiêu chí xong: `src/tests/behavior_config_test.cpp` (test `lib_gametypes_behavior_config`) đạt; đã bỏ cờ, chạy ở mọi
  lần build. Bước 8 đã xóa `PolicyValues`, `enabled_activities` và `behavior.hpp` (`struct Behavior`).

## Nhật ký hoạt động từng bot (contract nhat-ky-bot)

- `src/contract/journal.hpp`:
  - `JournalKind` gồm `session`, `decision`, `intent`, `result`, `error`, `config`; `journal_kind_name` cho tên.
  - `classify_journal_line` phân loại dòng log của bot theo bảng `kJournalPrefixes` và `kJournalErrorValues`.
  - `redact_journal_text` che giá trị các trường `kJournalSecretFields`.
  - `JournalLimits` gồm `journal_keep_days` và `journal_max_mb` của config hành vi.
  - Hai interface `BotJournal` và `JournalBook`.
- Các hàm thuần viết inline trong header, không có phần cài đặt ở thư viện. Ghi file là việc của
  `src/observability`; ai ghi dòng nào do `src/worker` quyết.
- Tiêu chí của contract: `src/tests/contract_test.cpp` (CTest `lib_gametypes_contract`) kiểm phân loại và che bí mật,
  và chạy ở mọi lần build.

## Luôn ở trong game (contract `contract/luon-trong-game`)

Owner chốt 24/12/2026: bot ở trong game như client thật, không tự đăng nhập lại vì bất kỳ lý do gì; chỉ vào lại khi
người vận hành tắt rồi bật bot trên dashboard.

- `game_io.hpp`: `TickResult` chỉ còn `idle`, `working`, `done`, `failed`; `RegionEntry::cause` (`portal`, `travel`,
  `revive`); `Brain::region_entered` true/false đều giữ phiên; mỗi Brain sống đúng một phiên.
- `ports.hpp`: `Mover`/`Survival::region_entered` xác nhận ngay trong phiên bằng map, tọa độ của 123.
- `connection.hpp`: `SessionEndCause`, `SessionEnd`, `session_end_cause_name`; hook `on_online`, `on_map_change`,
  `on_ended`; `GameConnection::end`, `ended`; pha `ended`. Bỏ `reload`, `suspend`, `approve_region_entry`,
  `on_disconnect`, `reconnect_budget`, `retry_backoff_ms`, `reconnects`, `backoff`, `failed`.
- `store.hpp`: trạng thái `disconnected`, bỏ `recovering`.
- Các phần bỏ đã xóa hết ở PR cài đặt `feat/luon-trong-game`; test bảo vệ `tests/in_game_guard_test.py` (CTest
  `in_game_guard`, chạy luôn) kiểm không còn đường nào tự đăng nhập lại.
- `tests/contract_test.cpp` kiểm tên ổn định của `SessionEndCause` và giá trị mặc định của `SessionEnd`.

## Tầm đuổi của quái (contract KiemTheMobile#322)

`load_game_data` override `seek_range(monster)`: thuộc tính `SeekRange` của **mọi** `<Monster>` trong `Config/KT_Monster/Monsters.xml`, cùng số server
đọc (GameServer#61), kể cả quái không đặt ở map nào (quái sinh lúc đang chơi cũng lấy số từ đây).

- Thiếu, để trống, không phải số nguyên 32 bit: lỗi nạp, nêu mã quái và tên cột. Số âm trả 0. Không có trần.
- Mã không có trong danh mục: `nullopt`. Cách bot xử lý ở `src/gameplay/combat/AGENTS.md`, "Tầm đuổi của từng con".
- `real_config_probe` in số quái theo từng giá trị, để kiểm Config trước khi lên bản. Với Config mới: `600: 3344`.
- Tiêu chí xong (chạy ở mọi lần build): phần #322 trong `src/tests/monster_hp_load_test.cpp` (CTest `gamedata_monster_hp`).

## Thiên Võ Đường (contract KiemTheMobile#517)

Chưa cài đặt. `load_dojo` đọc `Config/KT_Activity/Dojo.xml` thành `DojoDef`. `Targets` trải ra từng con rồi ghép với `Points` theo thứ tự. Thiếu file hoặc `Enable="false"` thì rỗng, không cảnh báo.
Số con khác số điểm, `Type` lạ, hoặc chặng không có bước nào thì ghi `gamedata=WARN` và cũng rỗng.

## Contract cung cấp

`src/contract/`: `common`, `protocol`, `state`, `dojo`, `budget`, `behavior`, `behavior_config`, `activity`, `capability`, `game_io`, `game_data`, `gamedata` (`load_game_data`), `connection`, `store`, `trace`, `journal`, `ports`. Namespace `ktmbot::contracts`, riêng `gamedata.hpp` là `ktmbot::gamedata` và `ports.hpp` là `ktmbot::gameplay`.

Include bằng đường tương đối tới `libs/gametypes/src/contract/<file>`.

## Build và test riêng

- Target `ktmbot_lib_gametypes` (STATIC, chỉ `src/contract/` public; `load.cpp`, `xml.*`, `lua_syntax.*`, `lua.*`, `travel.*`, `json.*`, `behavior_config.cpp` là phần cài đặt). Chỉ link ktmcore và OpenSSL.
- `ctest -R lib_gametypes`: test contract trong `src/tests/` (header biên dịch độc lập, chữ ký `load_game_data`).
- `ctest -R gamedata_load`: config thu nhỏ, ca đổi mã quái "Gấu Bố", thiếu file bắt buộc.
- `ctest -R lib_gametypes_behavior_config`: config hành vi (chạy ở mọi lần build). `behavior_hardcode` ở gốc cũng chạy
  ở mọi lần build, gồm `libs/gametypes`.
- `gamedata_real_config`: chạy với `-DKTMBOT_SERVER_CONFIG=<resources/Config>`; không đặt thì bỏ qua.
- `ctest -R gamedata_b3`: phái, nhánh, kỹ năng và dịch vụ từ LuaScripts thu nhỏ (tiêu chí xong B3, chạy ở mọi lần build).
- `ctest -R gamedata_lua`: bộ đọc tĩnh Lua với mẫu của LuaScripts thật và các mẫu phải bỏ.
- `ctest -R gamedata_b4`: vật phẩm, cửa hàng, cường hóa, chế đồ, hồi sinh (tiêu chí xong B4, chạy ở mọi lần build).
- `ctest -R gamedata_travel`: `map_spawns` và dịch vụ `travel` từ Lua (tiêu chí xong đi đường an toàn, chạy ở mọi lần build).
- `ctest -R gamedata_gather`: điểm thu thập từ `GrowPoints.xml` (tiêu chí xong contract hái vật).
- `ctest -R gamedata_skill_cost`: tiêu chí xong contract nội lực (`cost_type`, `cost` nội suy như server), chạy ở mọi
  lần build.
- `gamedata_real_config`: chạy với `-DKTMBOT_SERVER_CONFIG=<resources/Config>`; không đặt thì bỏ qua. In thêm phái,
  nhánh nội/ngoại, dịch vụ vào phái, số vật phẩm, món bán, công thức, điểm hồi sinh, MapType của map 38, kỹ năng tấn
  công từng nhánh kèm `WeaponLimit`, dịch vụ travel của map 6, `map_spawns` của map 6, 1, 38 và thời gian nạp.

- `gamedata_xoyo_real_config`: Tiêu Dao Cốc trên config thật, cũng cần `KTMBOT_SERVER_CONFIG`.

## Tiêu Dao Cốc (contract KiemTheMobile#387)

`GameData::xoyo()` đọc hai nguồn:

- `Config/KT_CopyScenes/XoYo.xml` (`load_xoyo`): cấp, lượt, số ải, hai map, thưởng, mọi dòng `<Map>` đúng thứ tự. `foes` gồm `Monster`, `Guardian`, `Boss`.
  Thiếu file thì rỗng. File sai thì ghi `gamedata=WARN` và cũng rỗng, để bot vẫn làm việc khác.
- Script của NPC đứng ở map báo danh (`travel::event_entry`): NPC đầu tiên có lựa chọn dẫn tới `EventManager.XoYo_Begin(player, độ khó)`.
  Điều kiện không đọc được (cấp, đội) thì vẫn coi là có thể tới. Một lựa chọn dẫn tới hai độ khó thì bỏ.
- Giờ mở: thử `OnOpen` với `System.GetHour()` từ 0 tới 23, tính cả hàm `self:Ham()` không tham số. Giờ mở là giờ mọi lựa chọn trên đều hiện.
  Chỉ một giờ không đọc chắc chắn thì `open_hours` rỗng. Không có cổng giờ thì là `0–24`.

Ca kiểm: `gamedata_travel` (config thu nhỏ), `gamedata_lua` (bảng phẳng, giờ mở), `gamedata_xoyo_real_config`.

## Điều cấm

- Không include gì trong `src/`, `app/` hay thư viện khác trong `libs/`; CMake không link `ktmbot_lib_*` khác.
- Không chứa chính sách bot, không phụ thuộc file do script test sinh ra, không có danh sách quái, NPC, map, cổng duyệt tay.

Đổi bất kỳ file nào trong `contract/` phải qua PR chỉ chứa contract và được owner duyệt (architecture §9).

## Nhiệm vụ theo loại (contract B5)

- `QuestKind`: enum `TaskClasses` của server (`GameServer/Logic/Enumeration.cs:148-156`); `QuestDef::kind` giữ nguyên
  `TaskClass` của `SystemTasks.xml`.
- `GameData::quests_of_kind(kind)`: mọi nhiệm vụ có `TaskClass = kind`, ID tăng dần, không lọc. `load_game_data`
  override bằng chỉ mục dựng lúc nạp `SystemTasks.xml` (cùng bảng `quests`). Kind không có nhiệm vụ nào thì rỗng.
- Tiêu chí xong (cờ `KTMBOT_B5_CRITERIA`, PR cài đặt bỏ điều kiện): `src/tests/army_load_test.cpp` (CTest
  `gamedata_army`) với config thu nhỏ: chỉ nhiệm vụ đúng loại, đúng thứ tự, `quest(id)` của từng ID có `kind` đó;
  kind không có nhiệm vụ thì rỗng; server thêm nhiệm vụ Nghĩa Quân thì nạp lại thấy ngay. `real_config_probe` in số
  nhiệm vụ mỗi loại; với config server hiện tại mong đợi 151 nhiệm vụ loại 2, mọi `accept_npc = finish_npc = 3573`.

## Contract trang-bi-theo-cap: tín hiệu cho Outfitter (`ports.hpp`)

- `OutfitSignals{supplies_short, fight_ms}` và `Outfitter::set_signals`: bộ não điền mỗi nhịp trước `wants_turn`,
  `tick` của Outfitter, để economy biết điều của module khác mà không include module anh em.
- `Survival::supplies_short(io)`: thức ăn hoặc bình dùng được dưới ngưỡng mua lại của config, kể cả khi chưa tới lúc
  đi mua; Outfitter không tiêu tiền dư cho đồ danh vọng, cường hóa khi true.
- `Hunter::fight_ms(now)`: đã đánh mục tiêu hiện tại bao lâu từ đòn đầu server nhận; 0 khi không đánh. Từ
  KiemTheMobile#298 không còn mở dịp `weak`; quái đánh quá lâu báo bằng `TooStrong` và `OutfitSignals::power_need`.
- KiemTheMobile#318, đánh trùm theo đội: `HuntGoal::party`, `TooStrong::party`, `Hunter::team_rate`, `Squad::promote`, `Activity::meeting`. Đều có mặc định là "một mình", nên năng
  lực và bản giả cũ không phải đổi. Luật ở `src/gameplay/quest/AGENTS.md`.
- PR contract chỉ có khai báo và bản giữ chỗ trong cài đặt (`fight_ms` 0, `supplies_short` true, `set_signals` bỏ qua);
  PR cài đặt điền. Tiêu chí ở `src/gameplay/economy/AGENTS.md` mục "Thứ tự bước, dịp mua, luật tiền".
- Cổng sẵn sàng (`ready_gate`): `OutfitSignals::hunt_task`, `OutfitSignals::points_pending` và
  `Builder::points_pending(io)` (còn điểm tiềm năng, kỹ năng Builder sẽ tự cộng, hoặc đang chờ xác nhận). Bản giữ chỗ
  của PR contract trả false.

## Contract do-danh-vong: món cần danh vọng, cửa hàng của phái

- `ShopOffer::repute`, `repute_level` (ShopItem `ReputeDBID`, `ReputeLevel`, -1 khi không cần), `faction` (phái mà dịch
  vụ shop đòi, 0 = mọi phái), `other_limits` (`OfficialLevel`, `Honor`, `TongFund` khác -1 hoặc ShopTab có
  `TimeSaleStart`/`TimeSaleEnd`). `restricted = other_limits || repute != -1 || faction != 0`, giữ nghĩa cũ cho chỗ chưa
  xét danh vọng, phái.
- Dịch vụ shop từ Lua: lời gọi `Player.OpenShop(npc, player, N)` nằm trong nhánh `player:GetFactionID() == F` (chuỗi
  if/elseif, như `NPC/Common/QuanQuanNhu.lua`) là một dịch vụ với `NpcService::faction` F và `ShopOffer::faction` F; mỗi
  lời gọi một dịch vụ, cùng đường lựa chọn. Nhánh không gọi OpenShop thì không có dịch vụ. Lời gọi trong điều kiện khác
  vẫn bỏ như trước (không đoán).
- Test tiêu chí: `gamedata_repute` (`src/tests/repute_load_test.cpp`, đã bỏ cờ `KTMBOT_REPUTE_CRITERIA`).

## Dùng vật phẩm tại chỗ (contract `contract/dung-vat-pham-tai-cho`)

Ca chạy thật (KiemTheMobile#238): bot dừng ở chính tuyến 236 "Tâm Pháp Mật Tịch 3/9" (TaskType 4, dùng Trang Sách 1702
ở map 63) với `main-quest=BLOCKED reason=no consume service for item 1702`. `Item/Common/TrangSach.lua` (ScriptID 200075)
không mở hội thoại: `:OnUse` gọi thẳng `Player.RemoveItem(player, item:GetID())`, nên bộ đọc B4 (chỉ xét nhánh của
`:OnSelection`) không thấy dịch vụ nào.

- `lua::analyze(source, "OnUse")` thêm một `consume` với `selections` rỗng khi thân `:OnUse` có
  `Player.RemoveItem(<player>, <item>:GetID())` với `<item>` là tham số vật phẩm của `:OnUse` (tham số thứ hai, kể cả
  truyền qua `self:F(item)`), lời gọi ở mức ngoài cùng của `:OnUse` (không nằm trong `if`, vòng lặp; câu `if ... then
  return end` đứng trước vẫn được). Lời gọi trong điều kiện thì bỏ, không đoán. Không cần `:OnSelection`.
- Nhánh `:OnSelection` vẫn đọc như B4; một script có cả hai thì có cả hai dịch vụ (rỗng và theo lựa chọn).
- `load_game_data` không đổi: mỗi vật phẩm có `ItemDef::script` trỏ tới script đó có một `NpcService` `consume`,
  `item` là vật phẩm, `npc = map = 0`, `selections` rỗng, `min_level` từ `player:GetLevel() < N` như B4.
- Điều kiện khác trong `:OnUse` (ví dụ `player:GetFactionID() == 0` của `TrangSach.lua`) không mô hình hóa; quest chỉ xác
  nhận bằng tiến độ server gửi.
- Tiêu chí xong (đã cài đặt, đã bỏ cờ `KTMBOT_USE_ITEM_CRITERIA`, chạy ở mọi lần build):
  - `src/tests/use_item_load_test.cpp` (CTest `gamedata_use_item`): `TrangSach.lua` chép nguyên văn từ config QA ra một
    `consume` rỗng; `RemoveItem` trong `if` của `:OnUse`, xóa vật phẩm khác, hoặc chỉ có trong hàm không ai gọi thì không;
    `PhaoHoa` kiểu B4 (lựa chọn 1) vẫn ra `{1}`.
  - `src/tests/use_item_real_config_test.cpp` (CTest `gamedata_use_item_real_config`, chạy với
    `-DKTMBOT_SERVER_CONFIG=<resources/Config>`, không đặt thì bỏ qua): nhiệm vụ 236 là `use_item`, `target_items`
    {1702, 1}, `target_map` 63, không có `target_pos`, `finish_npc` 493; `item(1702)` có `script` 200075;
    `services(consume)` có đúng một dịch vụ cho 1702 với `selections` rỗng; Đường Phi 493 đặt ở (6399, 5149) map 63, ô đi
    được. Độ phủ: mọi nhiệm vụ `use_item` trong `main_line()` (hiện 112 và 236, danh sách chỉ để đối chiếu) có dịch vụ
    `consume` cho vật phẩm của nó và có chỗ dùng (target_pos hoặc NPC trả) đi được.

## Máu quái (contract đội Hải Tặc)

`MonsterSpawn::max_hp` là `MaxHP` của quái trong `KT_Monster/Monsters.xml`, cho mọi loại quái; thiếu hoặc hỏng thì 0 (chưa biết), không
làm hỏng việc nạp. Hải Tặc dùng để ước lượng số người cần. Tiêu chí xong:
`src/tests/monster_hp_load_test.cpp` (CTest `gamedata_monster_hp`).

## Chỗ quái không thường hiện ra (KiemTheMobile#363)

`Monsters.xml` có thể đặt tâm vùng ở ô bị chặn. Server chọn đều một ô trong hình vuông nửa cạnh `Radius`, ô bị chặn thì lấy ô đi được đầu
tiên theo 8 hướng, xa dần (`Global.GetMapPointByGridXY`, `GetAGridPointIn4Direction`, `Logic/Global/Global.cs:827-1005`; server Linux biên dịch cây
`KiemThe/`, không phải `VLTK/`). Vì vậy quái luôn đứng ở ô đi được, có khi cách tâm vài trăm đơn vị.

- Quái không thường (`ordinary` sai) có tâm bị chặn: `landings` (`load.cpp`) tính lại như server. Mỗi cụm chỗ hiện ra thành một `SpawnArea`, cụm hay
  gặp nhất trước, `at` là ô đi được, `radius` phủ hết cụm. `count` giữ số của `Monsters.xml`, nên không cộng `count` của các cụm.
- Tâm đi được, hoặc không ô nào trong map đi được: giữ nguyên dòng của `Monsters.xml`.
- Quái thường giữ nguyên, kể cả bãi có tâm bị chặn, vì `HuntGoal::area` là số thứ tự bãi; Hunter bỏ các bãi đó như cũ.
- Test: `gamedata_monster_hp`; config thật: `module_gameplay_quest_pirate_real_config` (in ra con nào có tâm bị chặn, trượt khi hải tặc nào không có
  bãi đi bộ tới được) và `module_gameplay_combat_pirate_real_config`.

## Bình tinh lực, hoạt lực và rương (KiemTheMobile#331)

`src/item_use.hpp` đọc script của vật phẩm, `load_item_use` (`load.cpp`) ghép với `ListExtPram` rồi đặt vào `ItemDef::energy`, `ItemDef::opens`. Hiểu ba dạng:

- Bình, điểm trong `ListExtPram`: `:OnUse` gọi `Player.AddCurGatherPoint` (tinh lực), `Player.AddMakePoint` (hoạt lực) với `item:GetExtParam(n)`.
- Bình, điểm theo cấp vật phẩm: số điểm là `<bảng>[item:GetItemLevel()]`, bảng là hằng ở đầu file. Trần mỗi ngày là số so với `Player.GetValueOfDailyRecore`.
- Rương: `:OnSelection` gọi `Player.FindItemID(...)` rồi `Player.AddItemLua(...)` với bốn số và số lượng đều từ `item:GetExtParam(n)`.

Bình và rương phải tự mất khi dùng (`Player.RemoveItem` của chính nó). Dạng khác thì để 0, không đoán: cộng trong vòng lặp hay điều kiện lạ, điểm là biểu thức,
có đếm trong ngày mà không đọc được trần, hằng bị gán lại. Món trong rương là món **đầu tiên theo thứ tự server nạp file** khớp cả bốn số, như
`ItemManager.TotalItem`; thiếu tham số thì là -1 như `GetExtParam`.

Test: `gamedata_item_use_script` (các dạng script), `gamedata_b4` (nạp cả bộ config nhỏ), `gamedata_energy_real_config` (config thật).
