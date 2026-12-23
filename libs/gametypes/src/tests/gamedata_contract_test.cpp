// Test contract phần đọc dữ liệu game (gamedata.hpp) của libs/gametypes: chữ ký load_game_data giữ đúng như đã chốt (#34),
// cùng các giá trị GameData mà thư viện này nạp và bên dùng dựa vào.
#include "../contract/gamedata.hpp"
#include <type_traits>

using namespace ktmbot;
static_assert(std::is_abstract_v<contracts::GameData>);
static_assert(static_cast<int>(contracts::QuestTarget::talk) == 0);
static_assert(static_cast<int>(contracts::QuestTarget::join_faction) == 9);
static_assert(static_cast<int>(contracts::QuestTarget::crafting) == 10);
static_assert(static_cast<int>(contracts::QuestTarget::join_event) == 12);
static_assert(std::is_same_v<decltype(&gamedata::load_game_data),
                             std::shared_ptr<const contracts::GameData> (*)(const std::filesystem::path&, std::string&)>);
static_assert(std::is_same_v<decltype(&contracts::GameData::basic_attack),
                             const contracts::AttackSkill* (contracts::GameData::*)() const>);

int main() {
    contracts::MapInfo m;
    contracts::QuestDef q;
    contracts::SpawnArea a;
    contracts::Gate g;
    return (m.cell == 20 && q.target_item == 0 && q.drop_percent == 0 && a.count == 0 && g.radius == 0) ? 0 : 1;
}
