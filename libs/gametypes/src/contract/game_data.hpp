#pragma once
// Dữ liệu game lấy từ config của chính server (data-driven, architecture §7).
// Bot chỉ được dựa vào dữ liệu này, không dựa vào file do script test sinh ra hay danh sách
// duyệt tay (quái, NPC, map, cổng, cửa hàng). Server đổi config thì nạp lại là bot chạy theo.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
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
};

// Đòn đánh thường không cần vũ khí, chọn theo thuộc tính trong SkillData (không theo ID cố định).
struct AttackSkill { int id = 0; int range = 0; int min_level = 0; };

struct ShopOffer {
    int map = 0, npc = 0, shop = 0, tab = 0, offer = 0;
    int item = 0, price = 0;
    std::string currency;                 // "bound_silver" | "silver" | ...
};

// Mục tiêu của một nhiệm vụ, giữ nguyên TaskType của server (GameServer/Logic/Enumeration.cs).
enum class QuestTarget : int {
    none = -1, talk = 0, kill_monster = 1, monster_drop = 2, buy = 3, use_item = 4, transfer_item = 5,
    get_item = 6, collect = 7, answer = 8, join_faction = 9, crafting = 10, enhance = 11, join_event = 12
};

struct QuestDef {
    int id = 0;
    int kind = 0;                          // chính tuyến, phụ tuyến... theo config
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
};

// Việc một script Lua của server làm khi người chơi chọn đúng nhánh hội thoại.
enum class NpcServiceKind : int {
    join_faction = 0,                      // gọi player:JoinFaction(...)
    shop = 1,                              // gọi Player.OpenShop(npc, player, shop)
    repair = 2                             // gọi Player.RepairAllItem(player)
};

// Một dịch vụ đọc từ LuaScripts của server, mở bằng NPC hoặc bằng vật phẩm trong túi:
//   NPC: npcs.xml@ScriptID của map -> LuaScripts/ScriptIndex.xml (ID -> Dir) -> file Lua;
//   vật phẩm: ItemData@ScriptID trong Config/KT_Item/TotalItem (mọi *.xml, như Item_Manager.cs của server)
//   -> ScriptIndex.xml -> file Lua.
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
    int faction = 0;
    int faction_selection_base = 0;
    int shop = 0;                          // shop: mã cửa hàng trong Player.OpenShop
    // Điều kiện script kiểm trước hành động; 0 = không kiểm.
    int min_level = 0;                     // player:GetLevel() < N thì từ chối
    int free_slots = 0;                    // Player.HasFreeBagSpaces(player, N)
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
    [[nodiscard]] virtual std::vector<ShopOffer> offers(int item) const = 0;
    [[nodiscard]] virtual const QuestDef* quest(int id) const = 0;
    [[nodiscard]] virtual std::vector<int> main_line() const = 0;   // thứ tự chính tuyến theo config

    // Phát triển nhân vật (B3). Bản cài mặc định trả rỗng để các GameData đang có vẫn build trong lúc chờ cài;
    // bộ đọc load_game_data phải override cả ba (tiêu chí: test gamedata_b3).
    // Mọi phái trong Faction.xml, kể cả 0, theo thứ tự trong file.
    [[nodiscard]] virtual std::vector<FactionDef> factions() const { return {}; }
    // nullptr nếu SkillData.xml không có kỹ năng này.
    [[nodiscard]] virtual const SkillDef* skill(int /*id*/) const { return nullptr; }
    // Mọi dịch vụ loại kind đọc được từ LuaScripts. Thiếu thư mục LuaScripts thì rỗng, không phải lỗi nạp.
    [[nodiscard]] virtual std::vector<NpcService> services(NpcServiceKind /*kind*/) const { return {}; }
};

} // namespace ktmbot::contracts
