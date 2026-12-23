#pragma once
// Dữ liệu game lấy từ config của chính server (data-driven, architecture §7).
// Bot chỉ được dựa vào dữ liệu này, không dựa vào file do script test sinh ra hay danh sách
// duyệt tay (quái, NPC, map, cổng, cửa hàng). Server đổi config thì nạp lại là bot chạy theo.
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
};

} // namespace ktmbot::contracts
