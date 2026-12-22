#pragma once
// Dữ liệu game lấy từ config của chính server (data-driven, architecture §7).
// Bot chỉ được dựa vào dữ liệu này, không dựa vào file do script test sinh ra.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ktmbot::contracts {

struct Point { int x = 0; int y = 0; };

struct MapInfo {
    int id = 0;
    int width = 0, height = 0;
    std::vector<std::uint8_t> walkable;   // lưới ô đi được, hàng nối hàng
};

struct NpcSpot { int map = 0; int npc = 0; Point at; };

struct Gate { int from_map = 0; Point at; int to_map = 0; Point arrive; };

struct MonsterSpawn { int map = 0; int monster = 0; int level = 0; std::vector<Point> points; };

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
    int target_map = 0, target_id = 0, target_count = 0;   // NPC, quái, vật phẩm... tùy target
    std::vector<int> answers;              // lựa chọn hội thoại nếu có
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
    [[nodiscard]] virtual std::vector<MonsterSpawn> spawns(int monster) const = 0;
    [[nodiscard]] virtual std::vector<ShopOffer> offers(int item) const = 0;
    [[nodiscard]] virtual const QuestDef* quest(int id) const = 0;
    [[nodiscard]] virtual std::vector<int> main_line() const = 0;   // thứ tự chính tuyến theo config
};

} // namespace ktmbot::contracts
