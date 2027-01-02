#pragma once
// Dữ liệu game lấy từ config của chính server (data-driven, architecture §7).
// Bot chỉ được dựa vào dữ liệu này, không dựa vào file do script test sinh ra hay danh sách
// duyệt tay (quái, NPC, map, cổng, cửa hàng). Server đổi config thì nạp lại là bot chạy theo.
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ktmbot::contracts {

struct Point { int x = 0; int y = 0; };

// Một loại vật phẩm và số lượng (PropsName, Taskaward...).
struct ItemCount { int item = 0; std::int64_t count = 0; };

struct MapInfo {
    int id = 0;
    int level = 0;                        // MapLevel: cấp tối thiểu để vào
    bool copy_scene = false;              // phụ bản: cổng và NPC thường không đưa vào được
    bool allow_attack = false;            // MapSetting cho dùng kỹ năng tấn công
    int width = 0, height = 0;            // kích thước map, đơn vị toạ độ game
    int cell = 20;                        // cạnh một ô lưới, đơn vị toạ độ game
    int cols = 0, rows = 0;               // số ô theo x và y (Obs.txt)
    std::vector<std::uint8_t> walkable;   // 1 = đi được; ô (x/cell, y/cell) ở chỉ số col*rows+row (theo cột, như Obs.txt)
    // B4. Thêm cuối struct để khởi tạo kiểu aggregate đang có vẫn đúng.
    std::string type;                     // MapType trong MapConfig.xml ("village", "city", "fight"...), như server
                                          // so chuỗi (bán đồ, cường hóa chỉ ở một số loại map; xem AGENTS economy)
    bool allow_use_item = true;           // MapSetting.xml <Item AllowUseItem>; thiếu thẻ thì true
    std::vector<int> banned_items;        // MapSetting.xml <Item BanItems> (ItemID, ngăn bởi ';')
    bool allow_pk = false;                // MapSetting.xml <Base AllowPK>
    int sit_heal_hp = 0;                  // MapSetting.xml <Base SitHealHP>: máu hồi mỗi nửa giây khi ngồi
    bool allow_revive_at_pos = false;     // MapSetting.xml <Revive AllowReviveAtPos> (hồi sinh tại chỗ, lựa chọn 2)
    // B6. Quyền tổ đội của map: MapSetting.xml <Team ...>, server đọc ở GameMap.cs:375-381 và chặn từng gói đội theo
    // đúng cờ (KT_TCPHandler_Team.cs:68, 154, 276, 457, 535, 774, 883). Vào map AllowTeam = false thì server tự cho
    // rời đội (KPlayer_Events.cs:855-858). Thiếu thẻ <Team> hay thuộc tính thì cờ đó false: không thao tác đội ở map
    // không rõ quyền.
    struct TeamRules {
        bool allow = false;               // AllowTeam
        bool create = false;              // AllowCreateTeam (50017)
        bool invite = false;              // AllowInviteToTeam (50016)
        bool join = false;                // AllowJoinTeam (50018 nhận lời, 50027 xin vào)
        bool leave = false;               // AllowLeaveTeam (50025)
        bool kick = false;                // AllowKickFromTeam (50021)
        bool change_leader = false;       // AllowChangeTeamLeader (50022)
    };
    TeamRules team;
};

struct NpcSpot { int map = 0; int npc = 0; Point at; };

// Một cổng trong teleports.xml. Đứng trong radius quanh at thì được đưa tới arrive ở to_map.
struct Gate { int from_map = 0; int code = 0; Point at; int radius = 0; int to_map = 0; Point arrive; };

// Một vùng quái trong Monsters.xml của map: count con xuất hiện trong radius quanh at.
struct SpawnArea { Point at; int radius = 0; int count = 0; };

struct MonsterSpawn {
    int map = 0; int monster = 0; int level = 0;
    std::string name;                     // tên trong config, chỉ để ghi log và bằng chứng
    bool ordinary = false;                // quái thường (MonsterType 0), không phải boss hay quái đặc biệt
    std::vector<SpawnArea> areas;
    std::int64_t max_hp = 0;              // MaxHP trong KT_Monster/Monsters.xml; 0 là chưa biết (contract đội Hải Tặc)
    std::uint64_t respawn_ms = 0;         // Timeslot nhỏ nhất của quái này trên map, đổi ra ms; 0 là không có (KiemTheMobile#388)
};

// Đòn đánh thường không cần vũ khí, chọn theo thuộc tính trong SkillData (không theo ID cố định).
struct AttackSkill { int id = 0; int range = 0; int min_level = 0; };

// Một món bán ở một NPC: dịch vụ shop (NpcService) x ShopTab.xml x ShopItem.xml x ItemDef (B4).
// Server chỉ nhận mua khi ShopTab có ShopItem này và vật phẩm có trong danh mục vật phẩm (ShopManager.BuyItem,
// KiemThe/Core/Shop/ShopManager.cs:233-330). Gói mua 128 "roleID:offer:count:shop:coupon".
struct ShopOffer {
    int map = 0, npc = 0;                 // nơi đặt NPC của dịch vụ shop
    int shop = 0;                         // ShopID của ShopTab, cũng là tham số Player.OpenShop(npc, player, shop)
    int tab = 0;                          // giữ cho code cũ; bộ đọc đặt tab = shop
    int offer = 0;                        // ShopItem ID (goodsID trong gói 128)
    int item = 0;                         // ItemID nhận được
    // Đơn giá trước giảm, đúng như server tính: MoneyType 2, 3 (đồng, đồng khóa) dùng ShopItem.GoodsPrice, loại khác
    // dùng ItemDef.price (ShopManager.cs:270-318). Tổng phải trả cho n món: t = n * price; t -= discount * t / 100.
    int price = 0;
    // MoneyType của ShopTab: 0 "bound_silver", 1 "silver", 2 "coin", 3 "bound_coin".
    std::string currency;
    // B4. Thêm cuối struct để khởi tạo kiểu aggregate đang có vẫn đúng.
    std::vector<int> selections;          // lựa chọn hội thoại mở cửa hàng, lấy từ NpcService shop
    int discount = 0;                     // ShopTab.Discount (%)
    int bind = 0;                         // ShopItem.Bind
    // ShopItem.GoodsIndex != -1: đổi vật phẩm, không trừ tiền: mất barter_count * n vật phẩm barter_item.
    int barter_item = 0, barter_count = 0;
    int limit_kind = -1, limit = -1;      // ShopItem.LimitType (0 ngày, 1 tuần, 2 trọn đời), LimitValue
    // Cần điều kiện: ReputeDBID, OfficialLevel, Honor hoặc TongFund khác -1, ShopTab có TimeSaleStart/TimeSaleEnd, hoặc
    // (contract do-danh-vong) dịch vụ shop chỉ mở cho một phái. Nghĩa là restricted = other_limits || repute != -1 ||
    // faction != 0. Chỗ không xét danh vọng, phái thì bỏ món restricted như cũ; Buyer và Outfitter xét bằng offer_open
    // (economy/contract/economy.hpp).
    bool restricted = false;
    // Contract do-danh-vong. Thêm cuối struct để khởi tạo aggregate cũ vẫn đúng.
    // ShopItem.ReputeDBID, ReputeLevel (-1 khi không cần danh vọng). Server (ShopManager.cs:342-349) tìm mục
    // RoleData.Repute có DBID == repute; Level < repute_level thì báo "Danh vọng không đủ". DBID = phe * 100 + loại
    // (KT_Repute/repute.xml, ví dụ 101 Nghĩa Quân).
    int repute = -1, repute_level = -1;
    // Phái nhánh script mở cửa hàng đòi (NpcService::faction của dịch vụ shop); 0 = mọi phái.
    int faction = 0;
    // Điều kiện bot chưa mô hình hóa: OfficialLevel, Honor, TongFund khác -1, hoặc ShopTab có TimeSaleStart/TimeSaleEnd.
    bool other_limits = false;
};

// Mục tiêu của một nhiệm vụ, giữ nguyên TaskType của server (GameServer/Logic/Enumeration.cs).
enum class QuestTarget : int {
    none = -1, talk = 0, kill_monster = 1, monster_drop = 2, buy = 3, use_item = 4, transfer_item = 5,
    get_item = 6, collect = 7, answer = 8, join_faction = 9, crafting = 10, enhance = 11, join_event = 12
};

// Loại nhiệm vụ: TaskClass trong SystemTasks.xml, giữ nguyên enum TaskClasses của server
// (GameServer/Logic/Enumeration.cs:148-156). Server chia việc theo loại: TaskManager.cs:374-393 đưa mỗi loại cho một bộ
// xử lý riêng (army: TaskDailyArmyManager).
enum class QuestKind : int { main = 0, faction = 1, army = 2, firm = 3, pirate = 4, world = 5 };

struct QuestDef {
    int id = 0;
    int kind = 0;                          // TaskClass (QuestKind): chính tuyến, Nghĩa Quân... theo config
    int min_level = 0;
    int accept_npc = 0, accept_map = 0;
    int finish_npc = 0, finish_map = 0;
    int next = 0;                          // nhiệm vụ kế tiếp trong chuỗi, 0 nếu hết
    QuestTarget target = QuestTarget::none;
    // NPC, quái, vật phẩm... tùy target. target_map <= 0 nghĩa là không chỉ định map (TargetMapCode -1, -4, 0):
    // bot tìm map có target_id qua npcs()/spawns().
    int target_map = 0, target_id = 0, target_count = 0;
    // monster_drop: đánh target_id tới khi đủ target_count vật phẩm target_item (PropsName), mỗi con rơi
    // với tỉ lệ drop_percent (FallPercent). Loại khác để 0.
    int target_item = 0, drop_percent = 0;
    // collect (TaskType 7, contract hái vật): target_id là Code của điểm thu thập (grow_points), target_map là map có
    // điểm, target_items đúng một món PropsName với số target_count. Server đặt tiến độ bằng số món đó trong túi mỗi lần
    // hái xong một điểm có Code == target_id (ProcessTask.cs:856-893) và xóa target_count món khi trả (:1626-1640).
    std::vector<int> answers;              // lựa chọn hội thoại nếu có
    // Điều kiện nhận (SystemTasks.xml). 0 hoặc -1 trong config nghĩa là không ràng buộc.
    int max_level = 0;                     // MaxLevel; 0 = không giới hạn
    int sex = 0;                           // SexCondition; 0 = mọi giới tính
    int faction = 0;                       // OccupCondition; 0 = mọi phái
    int prev = 0;                          // PrevTask; 0 = không có (config ghi -1)
    // Vật phẩm mục tiêu (PropsName, có thể nhiều món) cho mua (3), dùng (4), chuyển (5), thu thập (7), chế (10).
    // monster_drop vẫn dùng target_item/drop_percent ở trên; target_items khi đó chứa đúng món đó.
    std::vector<ItemCount> target_items;
    std::optional<Point> target_pos;       // TargetPos "x|y"; "-1|-1" hoặc "0|0" = không có
    // use_item (TaskType 4, contract dùng vật phẩm tại chỗ): dùng target_count lần vật phẩm target_items[0] (PropsName).
    // Chỗ dùng như client (KTGlobal_Quest.cs:913-1140): target_pos ở target_map nếu có, không thì chỗ đặt finish_npc
    // (client hiện "Sử dụng [vật phẩm] tại <map> (x, y)" với x, y là ô lưới của NPC trả, ví dụ nhiệm vụ 236 hiện (319, 257)
    // là Đường Phi 493 ở (6399, 5149) map 63). Server tăng tiến độ khi script của vật phẩm gọi Player.RemoveItem
    // (KTLuaLib_Player.cs:589-604 -> ProcessTask.cs:1225-1342); tính ô gần TargetPos nhưng không dùng kết quả (:1283-1287),
    // không kiểm map.
    std::string question;                  // QuestionTable nguyên văn (câu hỏi|đáp án, '#' đánh dấu đáp án đúng)
    // Thưởng khi trả: dùng để kiểm túi đủ chỗ trước khi trả và xác nhận server đã trả đúng.
    struct Reward {
        std::int64_t exp = 0;              // Experienceaward
        std::int64_t silver = 0;           // Bac
        std::int64_t bound_silver = 0;     // BacKhoa
        std::int64_t bound_coins = 0;      // DongKhoa
        std::vector<ItemCount> items;      // Taskaward "id,count#id,count"
        bool other = false;                // OtherTaskaward hoặc RandomTaskaward khác rỗng (không biết trước)
    } reward;
};

// Một nhánh tu luyện của phái: <Sub> trong Config/KT_Faction/Faction.xml.
struct FactionRoute {
    int id = 0;                            // Sub ID (1, 2...)
    std::string name;                      // tên trong config, chỉ để ghi log và bằng chứng
    bool physical = false;                 // IsPhysical: true là nhánh ngoại công, false là nhánh nội công
    std::vector<int> skills;               // <Skill ID> của nhánh, giữ đúng thứ tự trong Faction.xml
    // Trọng số cộng điểm tiềm năng theo thứ tự Sức mạnh, Thân pháp, Ngoại công, Nội công (Str, Dex, Sta, Int):
    // StrPerLevel, DexPerLevel, StaPerLevel, IntPerLevel của dòng FactionAttributes.xml cùng FactionID và SubID.
    // Nhánh nội công có Str = Dex = 0, nhánh ngoại công có Int = 0. Thiếu dòng thì cả bốn là 0 (không cộng).
    std::array<int, 4> potential_weights{};
};

// Một phái trong Faction.xml. Phái 0 ("Tân thủ") là trạng thái chưa vào phái, không phải phái để chọn.
struct FactionDef {
    int id = 0;
    std::string name;                      // chỉ để ghi log và bằng chứng
    int element = 0;                       // Elemental (ngũ hành)
    int sex_limit = -1;                    // Gender, như KFaction.nSexLimit: -1 mọi giới tính, 0 chỉ nam, 1 chỉ nữ
    std::vector<FactionRoute> routes;
};

// Một kỹ năng trong Config/KT_Skill/SkillData.xml, đủ để cộng điểm kỹ năng đúng như server kiểm (45001).
struct SkillDef {
    int id = 0;
    int faction = 0, route = 0;            // FactionID, SubID
    int require_level = 0;                 // RequireLevel
    int max_level = 0;                     // MaxSkillLevel; trần ở cấp L là min(max_level, L - require_level + 1)
    bool physical = false;                 // IsPhysical
    bool damage = false;                   // IsDamageSkill
    // B4 (đánh bằng kỹ năng phái). Thêm cuối struct. Lưu ý: kỹ năng phái trong SkillData.xml thật ghi FactionID="0"
    // SubID="0" (ví dụ 194, 205 của Minh Giáo), nên kỹ năng thuộc nhánh nào phải tra FactionRoute::skills, không
    // tra faction/route ở đây. Server kiểm khi đánh ở KTSkillManager.cs:283-360.
    int type = 0;                          // Type: 3 bị động (server từ chối dùng), -1 không dùng được
    bool target_enemy = false;             // TargetType == "enemy"
    int range = 0;                         // AttackRadius
    bool melee = false;                    // IsMelee
    bool aura = false;                     // IsArua
    // WeaponLimit = Category của vũ khí đang mặc (KE_EQUIP_WEAPON_CATEGORY): 0 mọi vũ khí; 11 tay không hoặc vũ khí
    // Category 11; số khác bắt buộc cầm vũ khí đúng Category đó.
    int weapon_limit = 0;
    bool horse_limit = false;              // HorseLimit: không dùng khi đang cưỡi
    // Contract nội lực (kiểm tài nguyên trước khi ra đòn). Thêm cuối struct. Server kiểm trước khi cho đánh ở
    // KTSkillManager.cs:383-402 (thiếu thì UseSkillResult 17 Not_Enough_Life, 3 Not_Enough_Mana, 18 Not_Enough_Stamina)
    // và trừ ở UseSkill_DoSkillCost (KTSkillManager.cs:456-493).
    int cost_type = -1;                    // SkillCostType: 0 sinh lực, 1 nội lực, 2 thể lực; -1 khi config không ghi
    // cost[L - 1] là số điểm mất mỗi lần dùng ở cấp hiệu lực L = 1..50 (SkillDataEx.SystemMaxLevel): giá trị
    // <Symbol Name="skill_cost_v"><Value ID="1"> của <Skill Name> bằng thuộc tính Properties trong
    // Config/KT_Skill/SkillPropertiesLua.xml, nội suy đúng như server (SkillConfigAttribute.MakeChildLevel,
    // SkillConfigAttribute.cs:110-159; SkillDataEx.cs:407-455): giữa hai mốc là nội suy tuyến tính bằng float, sau mốc
    // cuối kéo tiếp theo độ dốc của đoạn cuối, cấp dưới mốc đầu là 0; giá trị lấy phần nguyên ((int), cắt phần lẻ).
    // Rỗng khi kỹ năng không có skill_cost_v hoặc Properties không có trong file: server không trừ gì (ví dụ đòn đánh
    // thường 1..6, Properties="normalattack"). Ví dụ 194 Khai Thiên Thức (mốc 1:2, 20:20, 21:20): cấp 1 là 2, cấp 10
    // là 10, cấp 20 trở lên là 20.
    std::vector<int> cost;
    // Dùng hết chiêu đã học (contract combat). Thêm cuối struct.
    bool target_self = false;              // TargetType == "self"
};

// Việc một script Lua của server làm khi người chơi chọn đúng nhánh hội thoại.
enum class NpcServiceKind : int {
    join_faction = 0,                      // gọi player:JoinFaction(...)
    shop = 1,                              // gọi Player.OpenShop(npc, player, shop)
    repair = 2,                            // gọi Player.RepairAllItem(player)
    // B4. Dã Luyện Đại Sư: :OnOpen gọi Player.SetLastEquipMasterNPC(player, npc), server chỉ nhận cường hóa (50047)
    // khi đã mở đúng NPC này, cùng map, cách không quá 100 (KT_TCPHandler_Equip.cs:108-133). selections rỗng.
    enhance = 3,
    // B4. Vật phẩm có script: nhánh hội thoại của :OnSelection gọi Player.RemoveItem(player, item:GetID()), tức là
    // nhánh thật sự dùng vật phẩm (ví dụ Item/Common/PhaoHoa.lua lựa chọn 1). Chỉ có dịch vụ mở bằng vật phẩm.
    // Contract dùng vật phẩm tại chỗ: :OnUse gọi thẳng Player.RemoveItem(player, item:GetID()) ở mức ngoài cùng (không
    // nằm trong if, vòng lặp) thì cũng là consume, selections rỗng: gửi gói dùng vật phẩm là xong, server không mở hội
    // thoại (ví dụ Item/Common/TrangSach.lua, ScriptID 200075, vật phẩm 1702 của nhiệm vụ 236).
    consume = 4,
    // Đi đường an toàn. Nhánh hội thoại gọi player:ChangeScene(map, x, y) (LuaSystem/Entities/Object/Lua_Player.cs:384),
    // ví dụ Xa Phu NPC/Common/XaPhu.lua (ScriptID 13): OnOpen thêm 101 Thành Thị, 102 Tân Thủ Thôn, 103 Môn Phái;
    // OnSelection của lựa chọn con (khóa của Global_NameMapThanhID, Global_NameMapThonID, Global_NameMapPhaiID trong
    // ScriptGlobal.lua) đổi map tới ID, PosX, PosY của phần tử đó. Mỗi đích một phần tử, xem NpcService::to_map.
    // Vật phẩm Truyền Tống Phù (Item/Common/TruyenThongPhu*.lua, ví dụ ItemID 496 script 200005) cũng là travel, khi
    // đó item khác 0; Mover hiện chỉ dùng travel mở bằng NPC (item == 0), xem AGENTS của movement.
    travel = 5
};

// Một dịch vụ đọc từ LuaScripts của server, mở bằng NPC hoặc bằng vật phẩm trong túi:
//   NPC: npcs.xml@ScriptID của map -> LuaScripts/ScriptIndex.xml (ID -> Dir) -> file Lua;
//   vật phẩm: ItemDef::script (đúng danh mục vật phẩm server nạp, xem items()) -> ScriptIndex.xml -> file Lua.
// Sửa ở B4: server chạy thật (GameServer.Linux.csproj) biên dịch cây KiemThe/, không biên dịch VLTK/, nên vật phẩm
// đọc theo KiemThe/Core/Item/ItemManager.cs:674-760 (BasicItem, Crafting, SetItem, Other), không phải TotalItem.
// Chỉ gồm nhánh hội thoại thực sự dẫn tới hành động (OnOpen/OnUse thêm lựa chọn, OnSelection của đúng lựa chọn
// đó gọi hành động). Hàm có trong file mà không nhánh nào gọi tới (code chết) thì không tính. Mẫu Lua không đọc
// được chắc chắn thì bỏ, không đoán. Không có danh sách NPC hay vật phẩm duyệt tay (§7).
struct NpcService {
    NpcServiceKind kind = NpcServiceKind::join_faction;
    int script = 0;                        // ScriptID trong ScriptIndex.xml
    int npc = 0, map = 0;                  // NPC (Code) và map đặt NPC; cả hai 0 khi mở bằng vật phẩm.
                                           // Một NPC đặt ở nhiều map thì mỗi map một phần tử.
    int item = 0;                          // ItemID khi mở bằng vật phẩm; 0 khi mở bằng NPC
    std::vector<int> selections;           // lựa chọn hội thoại (AddSelection) phải chọn theo thứ tự, trừ lựa chọn phái
    // join_faction: phái script cho vào. NPC Chưởng Môn lấy Global_NameMapItemPhaiID[map].FactionID trong
    // ScriptGlobal.lua; map không có trong bảng thì không phải dịch vụ. 0 = người chơi chọn phái trong hội thoại,
    // khi đó lựa chọn cuối cùng là faction_selection_base + mã phái (Túi Tân Thủ: AddSelection(100 + key, ...)).
    // shop (contract do-danh-vong): phái mà nhánh script đòi, 0 = không kiểm. Lời gọi Player.OpenShop nằm trong chuỗi
    // if/elseif "player:GetFactionID() == N" (NPC Quân Nhu, NPC/Common/QuanQuanNhu.lua: mỗi phái một ShopTab 37–48)
    // thì mỗi lời gọi là một dịch vụ với faction N; nhánh không có OpenShop (GetFactionID() == 0 báo "hãy vào môn
    // phái") thì không có dịch vụ. Điều kiện khác (cấp, số lần...) vẫn bỏ như trước.
    int faction = 0;
    int faction_selection_base = 0;
    int shop = 0;                          // shop: mã cửa hàng trong Player.OpenShop
    // Điều kiện script kiểm trước hành động; 0 = không kiểm.
    int min_level = 0;                     // player:GetLevel() < N thì từ chối
    int free_slots = 0;                    // Player.HasFreeBagSpaces(player, N)
    // Đi đường an toàn. Thêm cuối struct để khởi tạo kiểu aggregate đang có vẫn đúng. Chỉ có nghĩa với travel.
    // Đích là map và tọa độ server thật sự đưa tới khi chọn đủ selections: đọc giá trị bảng Global_* trong
    // ScriptGlobal.lua hoặc hằng số trong lời gọi ChangeScene, theo đúng thứ tự if/elseif của OnSelection. Nhánh OnOpen
    // rẽ theo scene:GetID() được tính với map đặt NPC (Xa Phu ở map 1616 chỉ có lựa chọn 100012 về map 5). Bảng lọc
    // "key ~= scene:GetID()" hoặc "value.ID ~= scene:GetID()" thì bỏ đích bị lọc ở map đó. Nhánh phụ thuộc trạng thái
    // người chơi (player:GetFactionID(), số lần, giờ...) hoặc đích không có trong MapConfig.xml (server báo "Bản đồ
    // này chưa được mở", ClientManager.cs:1959-1965) thì bỏ, không đoán. Đích là phụ bản thì cũng bỏ (cùng hàm, :1967).
    int to_map = 0;
    Point arrive;                          // tọa độ đến; server đặt lại (-1, -1) nếu ô đến không đi được
    // Giá: Player.MinusMoney(player, MoneyType, N) trên cùng nhánh, trước ChangeScene (KTLuaLib_Player.cs:193). currency
    // theo MoneyType như ShopOffer ("bound_silver" 0, "silver" 1, "coin" 2, "bound_coin" 3). Server hiện tại: mọi
    // Xa Phu đều miễn phí (price 0, currency rỗng).
    std::int64_t price = 0;
    std::string currency;
};

// ---------------------------------------------------------------------------------------------------------------
// B4: vật phẩm, giá trị trang bị, cường hóa, chế đồ, điểm hồi sinh. Mọi thứ đọc từ config server lúc chạy (§7).

// Yêu cầu khi mặc: <ListReqProp ReqPropType ReqPropValue>. kind giữ nguyên KE_ITEM_REQUIREMENT của server
// (KiemThe/Entities/Enumeration.cs:242-272): 1 nhánh, 5 cấp, 6 phái, 7 ngũ hành, 8 giới tính.
struct ItemRequirement { int kind = 0; int value = 0; };

// Hiệu ứng thuốc, thức ăn: <MedicineProp MagicName Value Time>.
struct ItemEffect {
    std::string magic;                     // "lifepotion_v", "manapotion_v", "lifegrow_v", "managrow_v"...
    int value = 0;                         // Value: lượng hồi mỗi lần
    std::int64_t duration_ms = 0;          // Time là số khung 18 khung/giây của server: Time * 1000 / 18
};

// Thuộc tính ẩn, xanh của mẫu trang bị: <GreenProp> rồi <HiddenProp>, đúng thứ tự trong file (giá trị trang bị
// đánh số vị trí theo thứ tự này, ItemManager.ItemValueCalculation).
struct ItemMagic { std::string name; int level = 0; };

// Chỉ số cơ bản của mẫu trang bị: <ListBasicProp BasicPropType BasicPropPA{1,2,3}Min/Max>, theo Index tăng dần (contract
// trang-bi-theo-cap). Server tạo món thì với mỗi PA có Min > 0 lấy ngẫu nhiên trong [Min, Max] và ghi độ lệch so với Min
// vào GoodsData.Props; PA có Min <= 0 ghi -1 (ItemManager.GenerateProbs, ItemManager.cs:1146-1197). Thiếu thuộc tính
// thì -1 như server.
struct ItemBasicProp {
    std::string name;                      // BasicPropType ("weapondamagemin_v", "damage_series_resist"...)
    std::array<int, 3> min{-1, -1, -1};    // BasicPropPA1Min, PA2Min, PA3Min
    std::array<int, 3> max{-1, -1, -1};    // BasicPropPA1Max, PA2Max, PA3Max
};

// Một mẫu vật phẩm, đọc đúng danh mục server nạp (KiemThe/Core/Item/ItemManager.cs:36-90 và ItemSetup 674-760):
// Config/KT_Item/BasicItem/*.xml, Crafting/*.xml, SetItem/greenequip.xml, Other/{medicine,scriptitem,stuffitem,
// taskquest}.xml. Không đọc TotalItem (server Linux không nạp).
// Contract farm và chế đồ (KiemTheMobile#331), đọc từ script Lua của vật phẩm (ItemDef::script) và ListExtPram của chính vật phẩm.
// Dùng một món được bao nhiêu điểm. gather: tinh lực (Player.AddCurGatherPoint), make: hoạt lực (Player.AddMakePoint). per_day: số món mỗi
// ngày script cho dùng, đếm riêng từng mã vật phẩm; 0 là không giới hạn.
struct ItemEnergy { int gather = 0; int make = 0; int per_day = 0; };
// Mở một món (rương) được count món item. item = 0: không phải vật phẩm mở ra món khác, hoặc script không hiểu được.
struct ItemOpens { int item = 0; int count = 0; };
// Contract mở rương, dùng lệnh bài (KiemTheMobile#438).
// Rương cho món ngẫu nhiên: script gọi Player.OpenRandomBox, nội dung ở KT_ConfigRandomBox.xml theo ItemValue. free_slots: số ô trống server đòi
// khi mở một rương; per_day, per_week: số rương server cho mở, 0 là không giới hạn. free_slots = 0: không phải loại này, hộp không có trong
// file, hoặc món chồng được (server hỏi số lượng bằng bảng nhập, bot chưa trả lời được).
struct ItemRandomBox { int free_slots = 0; int per_day = 0; int per_week = 0; };
// Lệnh bài: dùng một món được points danh vọng (Player.AddRetupeValue), món mất. per_day: số món mỗi ngày, đếm riêng từng mã; 0 là không giới
// hạn. points = 0: không phải lệnh bài, hoặc script không hiểu được.
struct ItemRepute { int points = 0; int per_day = 0; };

struct ItemDef {
    int id = 0;                            // ItemID
    std::string name;                      // chỉ để ghi log và bằng chứng
    int genre = 0;                         // Genre: 1–4 trang bị (KD_ISEQUIP), 17 thuốc/thức ăn, 18 script...
    int detail = 0;                        // DetailType: với trang bị là KE_ITEM_EQUIP_DETAILTYPE (1 vũ khí cận...)
    int category = 0;                      // Category: với vũ khí là loại vũ khí, so với SkillDef::weapon_limit
    int particular = 0;                    // ParticularType
    int level = 0;                         // Level (bậc của mẫu, quyết định cấp cường hóa tối đa)
    int stack = 1;                         // Stack
    int price = 0;                         // Price: giá mua ở shop bạc; bán vào NPC được price / 2
    std::int64_t value = 0;                // ItemValue: giá trị gốc (tài phú), Huyền Tinh dùng làm điểm cường hóa
    int series = -1;                       // Series; -1 = server chọn ngẫu nhiên khi tạo trang bị
    int bind_type = 0;                     // BindType
    int req_level = 0;                     // ReqLevel: cấp tối thiểu để dùng (thuốc, thức ăn, vật phẩm script)
    std::vector<ItemRequirement> requirements;   // ListReqProp, server kiểm khi mặc (KPlayerEquipBody.IsCanUsing)
    int buff = 0;                          // BuffID; 0 khi config ghi -1
    bool consumed = false;                 // DeductOnUse
    int script = 0;                        // ScriptID; 0 khi config ghi -1 hoặc 0
    bool artifact = false;                 // IsArtifact
    std::vector<ItemEffect> effects;       // MedicineProp
    std::vector<ItemMagic> magic;          // GreenProp rồi HiddenProp
    // Contract trang-bi-theo-cap. Thêm cuối struct để khởi tạo kiểu aggregate đang có vẫn đúng.
    std::vector<ItemBasicProp> basic;      // ListBasicProp theo Index; rỗng khi mẫu không có
    // Contract thú cưỡi (KiemTheMobile#287). Mã bài (DetailType 12): RidePropPA1Min của <RiderProp> có RidePropType
    // "fastwalkrun_p", phần trăm tốc chạy cộng thêm khi đang cưỡi. 0 khi không có.
    int ride_speed = 0;
    ItemEnergy energy;                     // KiemTheMobile#331; toàn 0 khi dùng món này không được điểm
    ItemOpens opens;                       // KiemTheMobile#331
    ItemRandomBox random_box;              // KiemTheMobile#438
    ItemRepute repute;                     // KiemTheMobile#438
};

// Luật rơi bình tinh lực, hoạt lực của Tinh Anh, Thủ Lĩnh: Config/KT_Drop/EliteEnergyDrop.xml (KiemTheMobile#330).
struct EnergyDropTier { int min_level = 0; std::vector<int> items; };   // Level Min, ItemIDs; xếp theo min_level tăng dần
struct EnergyDrop {
    int elite_rate = 0, leader_rate = 0;   // EliteRate, LeaderRate, phần 10.000
    int daily_limit = 0;                   // DailyLimit: tính cho người hạ quái, lúc bình rơi, kể cả không nhặt
    std::vector<EnergyDropTier> tiers;     // rỗng: server không có file này
};

// Bảng tính giá trị trang bị và cường hóa: Config/KT_Item/ItemValueCaculation.xml và MagicAttribLevel.xml.
// Khóa DetailType đổi từ tên enum (EquipType="equip_meleeweapon" là 1...) theo KE_ITEM_EQUIP_DETAILTYPE.
struct EquipValueTable {
    std::map<int, int> type_rate;                       // List_Equip_Type_Rate: DetailType -> Value
    std::map<int, int> level_rate;                      // List_Equip_Level: Level -> Value
    std::map<int, std::int64_t> enhance_value;          // List_Enhance_Value: EnhanceTimes -> Value
    std::map<int, int> magic_position_rate;             // List_Equip_Random_Pos: MAGIC_POS -> Value
    std::map<std::pair<std::string, int>, std::int64_t> magic_value;   // MagicAttribLevel: (MagicName, Level) -> ItemValue
    std::map<std::string, int> combine_source;          // Magic_Combine_Def/MagicSourceDef: MagicName -> Index
    std::map<std::string, std::vector<double>> combine_target;   // Magic_Combine_Def/MagicDescDef: MagicName -> ListValue
};

// Kỹ năng sống: <TotalSkill> trong Config/KT_Item/LifeSkill.xml.
struct LifeSkillDef {
    int id = 0;                            // Belong (mã kỹ năng trong công thức)
    std::string name;
    int gene = 0;                          // Gene: 1 gia công, tốn tinh lực (GatherPoint); 0 chế tạo, tốn hoạt lực (MakePoint)
    int max_level = 0;
};

// Một công thức chế: <TotalRecipe> trong LifeSkill.xml (ItemCraftingManager.DoCrafting).
struct RecipeDef {
    int id = 0;                            // ID, cũng là nội dung gói 50058
    std::string name;
    int skill = 0;                         // Belong
    int skill_level = 0;                   // SkillLevel tối thiểu
    int cost = 0;                          // Cost: tinh lực (gene 1) hoặc hoạt lực (gene 0)
    int exp = 0;                           // ExpGain
    std::int64_t make_ms = 0;              // MakeTime * 1000 / 18
    std::vector<ItemCount> materials;      // ListStuffRequest (ItemTemplateID, Number)
    struct Product { int item = 0; int rate = 0; int bind = 0; };
    std::vector<Product> products;         // ListProduceOut (ItemTemplateID, Rate %, Bind); server rút ngẫu nhiên
};

// Điểm hồi sinh mặc định: <Village ID PosX PosY> trong Config/KT_Setting/NewbieVillages.xml (dòng bị comment thì
// không tính). Hồi sinh "về thành" (lựa chọn 1) ở map thường đưa về một điểm ngẫu nhiên trong danh sách này, cho
// MỌI map, không theo map chết (KT_TCPHandler_Revive.cs:120-156, GetPlayerDefaultRelivePos :283-289; đọc file ở
// KTGlobal.cs:2183). Ngoại lệ server tự xử lý: phụ bản (ReliveMapCode của KT_CopyScenes, chỉ cho lựa chọn 1),
// Tống Kim, Môn phái chiến, và map có sự kiện (GameMapEventsManager.OnPlayerClickReliveButton). Nhân vật đã lưu điểm ở
// Thủ Khố thì server có thể đưa về điểm đó, không có trong danh sách này (KiemTheMobile#381).
struct RevivePoint { int map = 0; Point at; };

// Contract hái vật (nhiệm vụ thu thập, TaskType 7). Một điểm thu thập đặt sẵn trên map: <GrowPoint> trong
// MapConfig/<MapCode>/GrowPoints.xml của map (server nạp ở Program.cs:1455 qua KTGrowPointManager.LoadMapGrowPoints,
// KiemThe/Logic/Manager/GrowPoint/KTGrowPointManager.cs:30-55; thiếu file thì map không có điểm, không phải lỗi). Server
// dựng mỗi thẻ thành một đối tượng GrowPoint, gửi 50039 (GrowPointObject: ID, ResID, Name, PosX, PosY) cho người chơi ở
// gần (9 ô lưới quanh điểm) và 50040 "ID:map" khi điểm bị hái (KTGrowPointManager_Base.cs:223-273). Bấm (50041 "ID")
// thì server chạy thanh tiến trình CollectTick ms (50042 Type 1 bắt đầu, Type 2 dừng); xong thì script ScriptID cho vật
// phẩm (LuaScripts/GrowPoint/GrowPoint_Default.lua:72-85), điểm biến mất và mọc lại sau RespawnTime, rồi 200 ms sau
// server tính tiến độ nhiệm vụ có TargetNPC == code (KTGrowPointManager_Logic.cs:67-149, ProcessTask.cs:827-918).
struct GrowPointDef {
    int map = 0;                           // map có file GrowPoints.xml (chỉ map đã nạp, map() khác nullptr)
    int code = 0;                          // Code (GrowPointXML.ResID): so với TargetNPC của nhiệm vụ thu thập
    std::string name;                      // Name, chỉ để ghi log và bằng chứng
    Point at;                              // PosX, PosY
    std::int64_t collect_ms = 0;           // CollectTick: thời gian thanh tiến trình, ms
    // RespawnTime, ms, giữ nguyên số trong file: > 0 mọc lại sau chừng đó; -1 hái xong vẫn còn (server không gỡ điểm,
    // KTGrowPointManager_Logic.cs:30-33); -100 hái xong biến mất, không mọc lại (:41-44).
    std::int64_t respawn_ms = 0;
    int script = 0;                        // ScriptID; 0 khi config ghi -1 (không có script: không cho vật phẩm nào)
    bool interrupt_on_damage = false;      // InteruptIfTakeDamage: bị đánh thì server hủy thanh tiến trình
};

// Contract Tiêu Dao Cốc (KiemTheMobile#387): Config/KT_CopyScenes/XoYo.xml, cùng số server dùng, và NPC ghi danh.
// Một con trong ải. Máu thật là hp + hp_per_level * cấp người cao nhất đội.
struct XoyoFoe { int monster = 0; Point at; std::int64_t hp = 0; std::int64_t hp_per_level = 0; bool boss = false; };
// Một dòng <Map>. Hai dòng cùng mã map là hai ải khác nhau. kill_only: Type="KillMonster" (không có cơ quan, bẫy).
struct XoyoStage { int map = 0; int difficulty = 0; bool kill_only = false; std::uint64_t duration_ms = 0; Point enter;
                   std::vector<XoyoFoe> foes; };
struct XoyoDef {
    int min_level = 0, rounds_per_day = 0, stages = 0;   // RequireLevel, LimitRoundEachDay, MaxStage
    int register_map = 0, waiting_map = 0;               // RegisterMap, WaitingMap: báo danh; khu chờ của người đã chết
    int register_npc = 0;                                // NPC ở register_map có script gọi EventManager.XoYo_Begin
    std::map<int, int> selections;                       // độ khó -> lựa chọn ở NPC đó
    std::vector<std::pair<int, int>> open_hours;         // [từ, tới) theo giờ máy chủ, đọc từ script đó; rỗng: không đọc được
    std::map<int, std::vector<int>> rewards;             // độ khó -> uy danh khi qua ải thứ 1, 2, ... trong ngày (OneRound...)
    std::vector<XoyoStage> maps;                         // đúng thứ tự trong file
};

// KiemTheMobile#389. Du Long Các, đọc từ KT_CopyScenes/YouLong.xml và script Lua của NPC mở nó. Tên trong ngoặc là thuộc tính của file.
struct YouLongDef {
    int min_level = 0, fights_per_day = 0;               // RequireLevel, LimitRoundPerDay
    int ticket_item = 0;                                 // RequireItem: Chiến Thư, một món mỗi trận
    std::uint64_t idle_kick_ms = 0;                      // KickOutIfNoChallengeFor, tính từ lúc trận gần nhất bắt đầu
    int entry_npc = 0, entry_selection = 0;              // NPC có script gọi EventManager.YouLong_Begin; mọi chỗ đứng: npcs(entry_npc)
    int map = 0, host_npc = 0;                           // Map, NPC trong phụ bản
    Point host_at;
    int boss = 0;                                        // Boss
    Point boss_at;
    std::int64_t boss_hp = 0, boss_hp_per_level = 0;     // BaseHP, HPIncreaseEachLevel
    int again_max = 0;                                   // Awards MaxTryTime
};

// Contract Bí Cảnh (KiemTheMobile#392): Config/KT_CopyScenes/MiJing.xml, cùng số server dùng, và NPC mở phụ bản.
struct MiJingDef {
    int min_level = 0, rounds_per_day = 0;               // RequireLevel, LimitRoundPerDay
    std::uint64_t duration_ms = 0;                       // Duration
    int map = 0;                                         // MapInfo ID
    int ticket = 0;                                      // MapItem ID: đội trưởng nộp một cái
    int gate_map = 0, gate_npc = 0;                      // chỗ hẹn: map có mã nhỏ nhất (không phải phụ bản) có NPC gọi EventManager.MiJing_Begin
    std::vector<int> selections;                         // các lựa chọn theo thứ tự hội thoại tới lời gọi đó; rỗng: không đọc được
    std::vector<XoyoFoe> foes;                           // đúng thứ tự trong file. boss: AIType khác 0 (Tinh Anh, Thủ Lĩnh).
                                                         // Máu thật là hp + hp_per_level * cấp trung bình của đội
};

// Contract Bạch Hổ Đường (KiemTheMobile#394): Config/KT_GameEvents/BaiHuTang.xml, Config/KT_Activity/Activity.xml và script Lua của các NPC cửa.
// Một cửa ở Đại Điện. Cấp đọc từ bảng RequireLevel trong script.
struct BaiHuDoor { int hall_map = 0, npc = 0; std::vector<int> selections; int map = 0; int min_level = 0, max_level = 0; };
struct BaiHuStage {
    int map = 0, round = 0, level = 0;                   // một dòng cho mỗi map; level: ActivityLevel, cấp quái và trùm
    std::vector<int> starts;                             // phút trong ngày (giờ máy chủ) tầng này bắt đầu
    std::uint64_t duration_ms = 0;                       // DurationTicks của hoạt động
    std::uint64_t boss_after_ms = 0;                     // SpawnAfter: trùm ra sau lúc bắt đầu chừng này
    std::vector<XoyoFoe> foes;                           // quái thường (boss sai); trùm: mỗi chỗ có thể ra một dòng (boss đúng), chỉ ra ở một chỗ
    Point exit;                                          // cổng sang tầng sau, mở khi trùm chết và tầng sau đã bắt đầu
    int next_map = 0, out_map = 0;                       // 0: tầng cuối, cổng dẫn ra out_map (Đại Điện)
};
struct BaiHuDef {
    std::vector<int> register_at;                        // phút trong ngày mở báo danh
    std::uint64_t register_ms = 0;                       // mở bao lâu
    std::vector<BaiHuDoor> doors;
    std::vector<BaiHuStage> stages;
};

// Contract Đoán hoa đăng (KiemTheMobile#393): Config/KT_GameEvents/KnowledgeChallenge.xml và giờ mở trong KT_Activity/Activity.xml.
// Owner chốt 31/12/2026: bot được biết trước đáp án.
struct LanternQuestion { std::string content, right; std::vector<std::string> wrong; };   // Content, RightAnswer, OtherAnswer_1..3
struct LanternDef {
    int min_level = 0, questions_per_day = 0;            // LimitLevel, MaxQuestions
    std::uint64_t stand_ms = 0, gap_ms = 0;              // NPCStandDuration: đứng một chỗ bao lâu; DelayTicksEachQuestion: hai lần mở câu hỏi cách nhau
    int npc = 0, walker = 0;                             // NPCID: lúc đứng, hỏi được; MonsterID: lúc đang đi sang chỗ khác, là quái, không hỏi được
    std::vector<std::pair<int, int>> opens;              // (thứ 1 Hai ... 7 Chủ nhật, phút trong ngày), giờ máy chủ
    std::uint64_t open_ms = 0;                           // mở trong bao lâu
    std::map<int, std::vector<Point>> spots;             // map -> các chỗ NPC có thể đứng
    std::vector<LanternQuestion> questions;              // hai câu có thể trùng lời mà khác đáp án
};

// Contract Tần Lăng (KiemTheMobile#397): Config/KT_GameEvents/EmperorTomb.xml, giờ ở KT_Activity/Activity.xml, NPC vào và NPC ra đọc từ script Lua.
// stages: tầng đầu là tầng server đưa người mới vào (Relive MapID), rồi tới các tầng sau đúng thứ tự trong file. Cổng giữa các tầng chỉ có ở file này, không
// có trong GameData::gates(). Từ tầng nào thiếu map, thiếu quái thường hoặc không có cổng từ tầng trước thì bỏ nó và mọi tầng sau.
// selections: các lựa chọn theo thứ tự hội thoại. to_map: nơi được đưa tới.
struct EmperorTombDoor { int map = 0, npc = 0; Point at; std::vector<int> selections; int to_map = 0; };
struct EmperorTombGate { Point at; int to_map = 0; Point arrive; };   // Teleport: bước vào bán kính 100 là server đưa đi
struct EmperorTombStage {
    int map = 0;
    int pearls = 0;                                      // RequireNightPearl, chưa nhân theo tài phú (emperor_tomb_pearls)
    std::uint64_t respawn_ms = 0;                        // RespawnTicks của quái thường hồi sinh nhanh nhất; 0: không biết
    std::vector<XoyoFoe> foes;                           // quái thường (boss sai), đúng thứ tự trong file; trùm giờ cố định và mọi chỗ trùm nhỏ có thể ra (boss
                                                         // đúng). Máu thật là hp + hp_per_level * monster_level
    std::vector<EmperorTombGate> gates;                  // mọi cổng của tầng, lên và xuống
};
struct EmperorTombDef {
    int min_level = 0;                                   // LimitLevel
    std::uint64_t duration_ms = 0;                       // DurationPerDay: tổng thời gian được ở trong mỗi chu kỳ, chỉ trôi khi đang ở trong
    int monster_level = 0;                               // MonsterLevel: cấp của mọi quái, trùm
    int pearl = 0;                                       // NightPearlItemID
    int map = 0;                                         // tầng đầu
    Point enter;                                         // Relive: chỗ vào; ngã ở tầng nào cũng hồi sinh ở đây
    int opens_at = 0;                                    // phút trong ngày (giờ máy chủ) bắt đầu chu kỳ
    std::uint64_t open_ms = 0;                           // mở bao lâu: tới DurationTicks hoặc tới giờ đóng, cái nào trước
    std::vector<SpawnArea> safe;                         // SafeZones của tầng đầu, các tầng sau không có
    std::vector<EmperorTombStage> stages;                // không rỗng, stages[0].map == map
    std::vector<EmperorTombDoor> doors;                  // mọi NPC có script gọi EventManager.EmperorTomb_MoveToMap
    EmperorTombDoor exit;                                // NPC ở tầng đầu đưa ra thành
};

// Contract Vượt ải gia tộc (KiemTheMobile#395): Config/KT_CopyScenes/FamilyFuBen.xml và NPC mở phó bản. Chỉ có khi mọi bước chỉ gồm trùm và cổng: có cơ
// quan hay hộ vệ thì coi như server không có hoạt động này, vì bot chưa biết làm.
struct FamilyFubenDef {
    int min_level = 0, rounds_per_week = 0;              // MinLevel; MaxParticipatedTimesPerWeek: vừa là lượt của mỗi người, vừa là lượt của gia tộc
    std::uint64_t prepare_ms = 0, duration_ms = 0;       // PrepareDuration: vào rồi chờ chừng này trùm mới ra; Duration
    int map = 0;
    Point enter;                                         // cũng là chỗ hồi sinh
    int gate_map = 0, gate_npc = 0;                      // chỗ hẹn: map có mã nhỏ nhất (không phải phụ bản) có NPC gọi EventManager.FamilyFuBen_Begin
    Point gate;
    std::vector<int> selections;                         // các lựa chọn theo thứ tự hội thoại tới lời gọi đó; chỉ tộc trưởng thấy
    std::vector<XoyoFoe> bosses;                         // trùm của mọi bước, đúng thứ tự trong file. Máu thật là hp + hp_per_level * số người trong phó bản
    std::optional<Point> exit;                           // cổng đưa về chỗ báo danh (ToPosX, ToPosY là -1). Rỗng: chờ hết giờ server đưa ra
    int coin = 0, coin_per_boss = 0;                     // FamilyCoinItemID; FamilyCoinPerBoss, dữ liệu trước KiemTheMobile#460 không có thì 0
};

// Contract Quân doanh (KiemTheMobile#396): Config/KT_CopyScenes/MilitaryCamp.xml và NPC mở phó bản. Số trong ngoặc là Type của <Task>.
enum class CampTaskKind { collect = 1, boss = 2, give = 3, summon = 4, escort = 5, ordered = 6, open = 7, guess = 8, together = 9, protect = 10, loot = 11, unlucky = 12 };
struct CampTrigger { int code = 0; std::string name; std::uint64_t collect_ms = 0; int order = 0; };   // vật bấm được trong cảnh, gói 50039: code là ResID
struct CampTask {
    int id = 0;
    CampTaskKind kind = CampTaskKind::collect;
    std::string name;                                    // đúng chữ server ghi trên bảng tiến độ
    std::vector<int> after;                              // RequireTasks
    std::vector<std::pair<int, int>> items;              // collect, give, loot: Target Items (món, số lượng)
    bool each_member = false;                            // RequireAllMembers: mỗi người đủ số; sai thì cả đội cộng lại
    std::vector<CampTrigger> triggers;                   // collect: một loại điểm hái. summon, open: một cơ quan. ordered: xếp theo order. together, protect
    std::vector<Point> spots;                            // các chỗ triggers có thể đứng. Bằng số triggers thì trigger thứ i đứng ở spots[i], trừ collect
    int npc = 0; Point at;                               // give, guess, unlucky: NPC. escort: người đi và chỗ xuất phát
    Point to; int radius = 0;                            // escort: đích; phải có người trong bán kính này
    std::vector<XoyoFoe> foes;                           // boss, summon: quái phải hạ. Máu thật là hp + hp_per_level * cấp trung bình của đội, làm tròn lên; hp có thể âm
    std::vector<XoyoFoe> guards;                         // boss: ChildBoss, không phải hạ
    int drop = 0;                                        // loot: DropMonster, mã quái rơi món. Nó là quái thường của tầng, mỗi con cho một món
    int choices = 0;                                     // unlucky: mỗi lượt NPC đưa ra mấy số
    int chest = 0;                                       // rương cho mọi người đang ở trong khi xong nhiệm vụ; 0: không có
    CampTrigger fire;                                    // protect: thánh hỏa, hiện quanh cơ quan đã mở, phải gỡ
};
// Cổng trong map, bán kính 100 (số chỉ có trong code server). at_start: có từ lúc tầng bắt đầu; sai: qua tầng mới hiện. Cổng của tầng cũ vẫn còn.
struct CampPortal { Point at, to; bool at_start = false; };
inline constexpr int kCampPortalRadius = 100;
// Cửa chặn đường đi bộ (ObstacleTrigger có Radius): bước vào là bị đẩy về back. Bấm key ở key_at thì cửa hết chặn tới khi qua tầng, và key biến mất.
struct CampBarrier { std::string name; Point at; int radius = 0; Point back; CampTrigger key; Point key_at; };
struct CampStage {
    std::vector<CampTask> tasks;
    std::vector<CampPortal> portals;
    std::vector<SpawnArea> traps;                        // bước vào là bị đưa về enter; hết tầng thì mất
    std::vector<XoyoFoe> foes;                           // quái thường của tầng, sống lại hoài; chỉ phải hạ con rơi món của loot
    std::vector<CampBarrier> barriers;
    Point revive;                                        // chỗ sống lại, cũng là chỗ đứng khi vào lại
};
// Một dòng <Award>. main: mức chính tuyến, sai: mức hằng ngày. Người nhận lấy dòng có min_level cao nhất mà mình đạt tới.
struct CampAward { bool main = false; int min_level = 0; std::int64_t exp = 0, silver = 0; int repute = 0; };
struct CampEvent {
    std::string name;
    std::vector<int> selections;                         // các lựa chọn ở gate_npc mở phó bản này
    int map = 0;
    Point enter;
    std::uint64_t duration_ms = 0;
    std::vector<CampAward> awards;
    std::vector<CampStage> stages;
    int leave_npc = 0; Point leave_at; std::vector<int> leave;   // NPC trong phó bản đưa ra ngoài và lựa chọn; leave rỗng: không có
};
struct MilitaryCampDef {
    int min_level = 0, min_members = 0, rounds_per_day = 0;      // RequireLevel, LimitMembers, RoundsPerDay: lượt tính chung cho mọi phó bản
    int main_awards = 0, daily_silver = 0;               // MainAwardsPerWeek: chừng này lượt hoàn thành đầu tuần nhận mức chính tuyến. DailySilverPerWeek: chừng
                                                         // này lượt kế tiếp có bạc, sau đó mức hằng ngày không còn bạc
    std::map<int, std::string> chests;                   // <Chests>: mã rương -> tên. Đồ trong rương vào thẳng túi
    int gate_map = 0, gate_npc = 0;                      // chỗ hẹn: map có mã nhỏ nhất (không phải phụ bản) có NPC gọi EventManager.MilitaryCamp_Begin
    Point gate;
    std::vector<CampEvent> events;                       // đúng thứ tự trong file, cũng là số truyền cho MilitaryCamp_Begin
};

// Contract Thi đấu môn phái (KiemTheMobile#391): Config/KT_Battle/Faction_Battle.xml (bỏ phần nằm trong chú thích) và lối báo danh.
// Lối báo danh: NPC có script gọi Player.JoinFactionBattle(npc, player); selections là các lựa chọn theo thứ tự hội thoại tới lời gọi đó, faction là
// môn phái của map NPC đứng (bảng map -> phái mà chính script đó dùng). NPC đứng ở map không có trong bảng thì không tính.
struct FactionBattleDoor { int npc = 0; int map = 0; int faction = 0; std::vector<int> selections; };
struct FactionBattleDef {
    int min_level = 0, max_players = 0;                  // MIN_LEVEL, MAX_ATTEND_PLAYER
    std::vector<int> days;                               // OPEN_WEEK_DATE: 1 thứ Hai ... 7 Chủ nhật
    std::pair<int, int> open{-1, -1};                    // (giờ, phút) mở báo danh, giờ máy chủ
    std::uint64_t register_ms = 0, award_ms = 0;         // SIGN_UP_DULATION, REVICE_AWARD
    std::map<int, int> maps;                             // phái -> map đấu
    std::vector<FactionBattleDoor> doors;
    std::vector<Point> spawns;                           // PVPRandomRevice: chỗ server thả người trong vòng hỗn chiến; có thể rỗng
};
// Contract Tống Kim (KiemTheMobile#390): một file Config/KT_Battle/Battle_SongJin_*.xml, và NPC, cổng của trận đó.
// camp: phe server đặt cho người và quái (10 Tống, 20 Kim). general: tướng (IsBoss), after_ms từ lúc trận bắt đầu mới có (RebornTime).
struct SongJinFoe { int monster = 0; Point at; int camp = 0; bool general = false; std::uint64_t after_ms = 0; };
// NPC báo danh: script có Player.JoinSongJinBattle(npc, player, phe, tier) ở lựa chọn mà OnOpen thật sự đưa ra. Lựa chọn chỉ còn trong
// OnSelection (đã bị ghi chú bỏ ở OnOpen) thì không tính, dù server vẫn nhận mã đó.
struct SongJinDoor { int npc = 0; int map = 0; int camp = 0; int selection = 0; };
// Cổng trong map trận: id là Code trong teleports.xml; server chọn ngẫu nhiên chỗ đưa ra, chỉ khi trận đã mở.
struct SongJinGate { int id = 0; Point at; int radius = 0; };
struct SongJinDef {
    int tier = 0, map = 0;                               // 1 sơ, 2 trung, 3 cao; MapID
    int min_level = 0, max_level = 0;                    // MinLevel, MaxLevel
    std::vector<int> days;                               // 1 thứ Hai ... 7 Chủ nhật
    std::vector<std::pair<int, int>> opens;              // (giờ, phút) trận bắt đầu, giờ máy chủ, tăng dần
    std::uint64_t register_ms = 0, fight_ms = 0, award_ms = 0;
    int award_points = 0;                                // điểm thấp nhất trong BattelAward
    std::vector<SongJinDoor> doors;                      // rỗng: server không có đường báo danh cho bậc này
    std::map<int, std::vector<Point>> clerks;            // phe -> NPC nhận thưởng (ScriptID 5000), gần khu của phe nào thì thuộc phe đó
    std::map<int, SongJinGate> gates;                    // phe -> cổng từ khu của phe ra chiến trường
    std::vector<SongJinFoe> foes;
};

// Contract Tranh đoạt lãnh thổ (KiemTheMobile#398): Config/KT_Battle/GuildWarConfig.xml và NPC tuyên chiến, nhận thưởng.
// map: mã lãnh thổ (MapID), cũng là số của lựa chọn khi tuyên chiến. fight_map: map đánh trận; FightMapID > 0 (tân thủ thôn) thì là map đó, không thì chính map.
struct GuildWarLand {
    int map = 0, fight_map = 0;
    std::string name;                                    // MapName: server nhắc tên này trong thông báo
    int pillar = 0;                                      // mã quái của long trụ: ObjectPostion có IsMonster="false"
    std::vector<Point> pillars;
    [[nodiscard]] bool village() const { return fight_map != map; }
};
struct GuildWarClerk { int map = 0, npc = 0; Point at; };
struct GuildWarDef {
    std::vector<GuildWarLand> lands;                     // đúng thứ tự trong file; bỏ lãnh thổ mà server không nạp map hoặc không có long trụ
    std::map<int, std::vector<int>> near;                // NearMapConfig: MapId -> NearMap
    std::vector<int> days;                               // DayOfWeek: 1 thứ Hai ... 7 Chủ nhật
    std::pair<int, int> open{-1, -1};                    // (giờ, phút) mở tuyên chiến, giờ máy chủ
    std::uint64_t register_ms = 0;                       // SIGN_UP_DULATION: tuyên chiến, rồi tới trận
    std::uint64_t war_ms = 0;                            // WAR_DULATION: cả trận, gồm chặng cuối
    std::uint64_t last_ms = 0;                           // WAR_STOP: chặng cuối của trận
    std::uint64_t award_ms = 0;                          // WAR_CLEAR: nhận thưởng sau trận
    std::vector<GuildWarClerk> clerks;                   // NPC có script gọi Player.NpcGuildWarBattle(npc, player)
    std::vector<int> selections;                         // các lựa chọn ở hội thoại đầu dẫn tới lời gọi đó; mỗi lúc server chỉ hiện một (tuyên chiến hoặc nhận thưởng)
};

// Contract Thiên Võ Đường (KiemTheMobile#517): Config/KT_Activity/Dojo.xml. Nghĩa từng trường ghi ở đầu file đó.
struct DojoFoe { int monster = 0; Point at; };
enum class DojoStepKind : int { choose, go, kill, rescue, reach, join };
struct DojoStep {
    DojoStepKind kind = DojoStepKind::go;
    int map = 0;
    Point at;
    int radius = 0;                                      // chỉ của reach
    std::vector<DojoFoe> foes;                           // Targets trải ra từng con, ghép với Points theo đúng thứ tự
    [[nodiscard]] int count() const { return kind == DojoStepKind::reach ? 1 : int(foes.size()); }   // phần của bước này trong total
};
struct DojoStage { int id = 0; std::vector<DojoStep> steps; };
struct DojoKit { int faction = 0, route = 0; std::vector<int> skills; };
struct DojoDef {
    int skill_level = 0;                                 // SkillLevel
    int max_mana_percent = 0;                            // MaxManaPercent
    int boss = 0;                                        // mã trùm gọi lâu la; 0 là không có
    std::vector<DojoFoe> calls;                          // CallTargets, CallPoints: không tính vào số đếm
    std::vector<DojoStage> stages;
    std::vector<DojoKit> kits;
};

// Contract Thương Hội (KiemTheMobile#388): Config/KT_Task/FirmTask.xml. Nhiệm vụ thì ở SystemTasks.xml, quests_of_kind(QuestKind::firm).
// Mốc thưởng: trả xong nhiệm vụ thứ count trong tuần (không tính nhiệm vụ đã hủy) thì được thêm number món item.
struct FirmMilestone { int count = 0; int item = 0; int number = 0; };
struct FirmDef {
    int min_level = 0, min_prestige = 0;                 // MinLevel, MinPrestige
    int week_limit = 0;                                  // WeekLimit: số lượt mỗi tuần, trả hay hủy đều mất một lượt
    std::vector<FirmMilestone> milestones;               // theo count tăng dần
};

// Chỉ đọc. Một bản dùng chung cho mọi bot trong worker.
class GameData {
public:
    virtual ~GameData() = default;
    // SHA-256 của config server đã nạp, để ghi vào bằng chứng.
    [[nodiscard]] virtual const std::string& source_sha() const = 0;
    [[nodiscard]] virtual const MapInfo* map(int id) const = 0;
    [[nodiscard]] virtual std::vector<NpcSpot> npcs(int npc) const = 0;
    [[nodiscard]] virtual const std::vector<Gate>& gates() const = 0;
    // Mọi map có quái này, mỗi map một phần tử. Rỗng nếu config không có.
    [[nodiscard]] virtual std::vector<MonsterSpawn> spawns(int monster) const = 0;
    // Đòn đánh thường; nullptr nếu config không có đúng một đòn thoả điều kiện.
    [[nodiscard]] virtual const AttackSkill* basic_attack() const = 0;
    // Mọi món bán vật phẩm item ở mọi NPC có dịch vụ shop, kể cả món restricted (B4: xem ShopOffer). Rỗng nếu
    // không NPC nào bán. Thứ tự: theo map, npc, shop, offer tăng dần.
    [[nodiscard]] virtual std::vector<ShopOffer> offers(int item) const = 0;
    [[nodiscard]] virtual const QuestDef* quest(int id) const = 0;
    [[nodiscard]] virtual std::vector<int> main_line() const = 0;   // thứ tự chính tuyến theo config
    // Contract B5 (hoạt động theo loại nhiệm vụ). Mọi nhiệm vụ có TaskClass = kind trong SystemTasks.xml, ID tăng dần,
    // không lọc theo cấp, NPC hay danh sách nào. Hoạt động lặp (Nghĩa Quân: QuestKind::army) dựng danh sách nhiệm vụ,
    // NPC nhận/trả và khoảng cấp từ đây, đúng như server lọc TaskClass khi nạp (TaskManager.cs:386). Bản mặc định
    // rỗng để GameData đang có vẫn build; bộ đọc load_game_data phải override (tiêu chí: test gamedata_army).
    [[nodiscard]] virtual std::vector<int> quests_of_kind(int /*kind*/) const { return {}; }

    // Phát triển nhân vật (B3). Bản cài mặc định trả rỗng để các GameData đang có vẫn build trong lúc chờ cài;
    // bộ đọc load_game_data phải override cả ba (tiêu chí: test gamedata_b3).
    // Mọi phái trong Faction.xml, kể cả 0, theo thứ tự trong file.
    [[nodiscard]] virtual std::vector<FactionDef> factions() const { return {}; }
    // nullptr nếu SkillData.xml không có kỹ năng này.
    [[nodiscard]] virtual const SkillDef* skill(int /*id*/) const { return nullptr; }
    // Mọi dịch vụ loại kind đọc được từ LuaScripts. Thiếu thư mục LuaScripts thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::vector<NpcService> services(NpcServiceKind /*kind*/) const { return {}; }

    // Kinh tế, trang bị, chế đồ (B4). Cũng có bản mặc định rỗng để GameData đang có vẫn build; bộ đọc phải override
    // hết (tiêu chí: test gamedata_b4).
    // nullptr nếu server không có vật phẩm này.
    [[nodiscard]] virtual const ItemDef* item(int /*id*/) const { return nullptr; }
    // Mọi vật phẩm theo ItemID tăng dần.
    [[nodiscard]] virtual std::vector<ItemDef> items() const { return {}; }
    [[nodiscard]] virtual EquipValueTable equip_values() const { return {}; }
    [[nodiscard]] virtual std::vector<LifeSkillDef> life_skills() const { return {}; }
    // Mọi công thức theo ID tăng dần. Thiếu LifeSkill.xml thì rỗng.
    [[nodiscard]] virtual std::vector<RecipeDef> recipes() const { return {}; }
    // Mọi điểm hồi sinh mặc định theo thứ tự trong file.
    [[nodiscard]] virtual std::vector<RevivePoint> revive_points() const { return {}; }

    // Đi đường an toàn. Bản mặc định rỗng để GameData đang có vẫn build; bộ đọc phải override (tiêu chí:
    // test gamedata_travel). Mọi quái có trong MapConfig/<mã map>/Monsters.xml của map, mỗi mã quái một phần tử, nội
    // dung giống hệt phần tử cùng map của spawns(monster) (level, ordinary lấy từ Config/KT_Monster/Monsters.xml).
    // Thứ tự theo mã quái tăng dần. Map không có quái hoặc không có trong config thì rỗng.
    [[nodiscard]] virtual std::vector<MonsterSpawn> map_spawns(int /*map*/) const { return {}; }
    // KiemTheMobile#322. Tầm đuổi của mã quái: thuộc tính SeekRange trong Config/KT_Monster/Monsters.xml, cùng số server dùng. Quái tự
    // đánh thấy người trong tầm này; mọi quái bỏ đuổi khi cách chỗ ở của nó từ tầm này trở lên. 0: đứng yên, chỉ đáp trả khi bị đánh.
    // Số âm trả 0. nullopt: mã không có trong danh mục (luật xử lý: src/gameplay/combat/AGENTS.md "Tầm đuổi của từng con"). Thiếu hoặc
    // hỏng SeekRange ở bất kỳ quái nào là lỗi nạp, nên nullopt không bao giờ có nghĩa đó. Bản mặc định ném lỗi thay vì trả một số, để
    // GameData nào chưa có tầm đuổi thì lộ ra ngay; load_game_data phải override (tiêu chí: test gamedata_monster_hp).
    [[nodiscard]] virtual std::optional<int> seek_range(int /*monster*/) const { throw std::logic_error("GameData này chưa có seek_range"); }

    // Contract hái vật. Mọi điểm thu thập có Code == code trong GrowPoints.xml của mọi map đã nạp, theo map tăng dần
    // rồi thứ tự trong file. Rỗng nếu không có. Bản mặc định rỗng để GameData đang có vẫn build; bộ đọc load_game_data
    // phải override (tiêu chí: test gamedata_gather).
    [[nodiscard]] virtual std::vector<GrowPointDef> grow_points(int /*code*/) const { return {}; }

    // KiemTheMobile#331. Server chưa có file luật rơi thì trả bảng rỗng, không phải lỗi nạp. Bản mặc định rỗng để GameData giả vẫn build.
    [[nodiscard]] virtual EnergyDrop energy_drop() const { return {}; }

    // KiemTheMobile#387. Server không có XoYo.xml thì rỗng, không phải lỗi nạp. Bản mặc định rỗng để GameData giả vẫn build.
    [[nodiscard]] virtual std::optional<XoyoDef> xoyo() const { return {}; }

    // KiemTheMobile#389. Server không có YouLong.xml, hoặc không NPC nào mở nó, thì rỗng, không phải lỗi nạp. Bản mặc định rỗng như trên.
    [[nodiscard]] virtual std::optional<YouLongDef> you_long() const { return {}; }

    // KiemTheMobile#392. Server không có MiJing.xml thì rỗng, không phải lỗi nạp. Bản mặc định rỗng để GameData giả vẫn build.
    [[nodiscard]] virtual std::optional<MiJingDef> mi_jing() const { return {}; }
    // KiemTheMobile#394. Server không có BaiHuTang.xml, hoặc không đọc được cửa hay giờ, thì rỗng, không phải lỗi nạp. Bản mặc định rỗng như trên.
    [[nodiscard]] virtual std::optional<BaiHuDef> bai_hu_tang() const { return {}; }
    // KiemTheMobile#391. Server không có Faction_Battle.xml thì rỗng, không phải lỗi nạp. Bản mặc định rỗng để GameData giả vẫn build.
    [[nodiscard]] virtual std::optional<FactionBattleDef> faction_battle() const { return {}; }
    // KiemTheMobile#397. Server không có EmperorTomb.xml, hoặc không đọc được giờ mở, NPC vào, NPC ra, thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::optional<EmperorTombDef> emperor_tomb() const { return {}; }
    // KiemTheMobile#395. Server không có FamilyFuBen.xml, hoặc không đọc được NPC mở, thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::optional<FamilyFubenDef> family_fuben() const { return {}; }
    // KiemTheMobile#396. Server không có MilitaryCamp.xml, không đọc được NPC mở, hoặc file chỉ là mẫu (map, vị trí, nhiệm vụ không dùng được), thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::optional<MilitaryCampDef> military_camp() const { return {}; }
    // KiemTheMobile#398. Server không có GuildWarConfig.xml, thiếu giờ, hoặc không đọc được Quan Lãnh Thổ, thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::optional<GuildWarDef> guild_war() const { return {}; }
    // KiemTheMobile#517. Server không có Dojo.xml, hoặc Enable="false", thì rỗng, không phải lỗi nạp. File sai thì ghi gamedata=WARN và cũng rỗng.
    [[nodiscard]] virtual std::optional<DojoDef> dojo() const { return {}; }
    // KiemTheMobile#393. Server không có KnowledgeChallenge.xml, hoặc không có giờ mở, thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::optional<LanternDef> lantern() const { return {}; }
    // KiemTheMobile#390. Theo tier tăng dần. Server không có file thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::vector<SongJinDef> song_jin() const { return {}; }
    // KiemTheMobile#388. Server không có FirmTask.xml (bản cũ), hoặc file sai, thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::optional<FirmDef> firm() const { return {}; }
    // KiemTheMobile#388: nguồn của một món phải nộp. Chỉ có dữ liệu cho món của nhiệm vụ Thương Hội loại chuyển (transfer_item); món khác, hoặc
    // server không có firm(), thì rỗng. Không phải danh sách viết tay: đọc từ config rơi đồ và rương của server.
    // Quái rơi món đó: KT_Drop/DropBuild.xml (món trong bảng rơi) nối với dòng đầu tiên của từng quái trong KT_Drop/MapDropProfile.xml, như
    // ItemDropManager.GetDropItem. Tăng dần.
    [[nodiscard]] virtual std::vector<int> droppers(int /*item*/) const { return {}; }
    // Rương ngẫu nhiên (ItemDef::random_box khác 0) có thể mở ra món đó. Tăng dần.
    [[nodiscard]] virtual std::vector<int> boxes_with(int /*item*/) const { return {}; }
};

} // namespace ktmbot::contracts
