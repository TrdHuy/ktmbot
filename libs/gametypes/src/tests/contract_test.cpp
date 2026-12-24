// Test contract của libs/gametypes: mọi header biên dịch độc lập, không cần gì trong src/.
#include "../contract/activity.hpp"
#include "../contract/behavior.hpp"
#include "../contract/budget.hpp"
#include "../contract/capability.hpp"
#include "../contract/common.hpp"
#include "../contract/game_data.hpp"
#include "../contract/game_io.hpp"
#include "../contract/ports.hpp"
#include "../contract/protocol.hpp"
#include "../contract/state.hpp"
#include <type_traits>
using namespace ktmbot::contracts;

static_assert(std::is_abstract_v<Capability>);
static_assert(std::is_base_of_v<Capability, Brain>);
static_assert(std::is_abstract_v<GameData>);
static_assert(std::is_abstract_v<ktmbot::gameplay::Mover> && std::is_abstract_v<ktmbot::gameplay::Hunter>);
static_assert(std::is_abstract_v<ktmbot::gameplay::Buyer> && std::is_abstract_v<ktmbot::gameplay::Builder>);

static_assert(std::is_abstract_v<ktmbot::gameplay::ClickClock>);
static_assert(std::is_same_v<decltype(QuestDef{}.target_items), std::vector<ItemCount>>);
static_assert(std::is_same_v<decltype(QuestDef{}.reward.items), std::vector<ItemCount>>);
static_assert(std::is_same_v<decltype(RegionEntry{}.destination_map), int>);
// B3: phái, nhánh, kỹ năng, dịch vụ đọc từ Lua.
static_assert(std::is_same_v<decltype(FactionRoute{}.potential_weights), std::array<int, 4>>);
static_assert(std::is_same_v<decltype(FactionDef{}.routes), std::vector<FactionRoute>>);
static_assert(std::is_same_v<decltype(NpcService{}.selections), std::vector<int>>);
static_assert(static_cast<int>(NpcServiceKind::join_faction) == 0 && static_cast<int>(NpcServiceKind::shop) == 1 &&
              static_cast<int>(NpcServiceKind::repair) == 2);
static_assert(std::is_same_v<decltype(&GameData::factions), std::vector<FactionDef> (GameData::*)() const>);
static_assert(std::is_same_v<decltype(&GameData::skill), const SkillDef* (GameData::*)(int) const>);
static_assert(std::is_same_v<decltype(&GameData::services), std::vector<NpcService> (GameData::*)(NpcServiceKind) const>);

int main() {
    Point p;
    WorkerBudget budget;
    QuestDef q;
    // Mặc định "không ràng buộc" cho các điều kiện mới, để config thiếu thuộc tính vẫn đọc đúng.
    const bool open = q.max_level == 0 && q.sex == 0 && q.faction == 0 && q.prev == 0 && !q.target_pos && !q.reward.other;
    // Mặc định B3: mọi giới tính, chưa có trọng số (không cộng), dịch vụ chưa ràng buộc điều kiện.
    const FactionDef f;
    const FactionRoute r;
    const NpcService s;
    const bool b3 = f.sex_limit == -1 && r.potential_weights == std::array<int, 4>{} && s.faction == 0 &&
                    s.faction_selection_base == 0 && s.min_level == 0 && s.free_slots == 0;
    return (p.x == 0 && p.y == 0 && !budget.worker_owns_lease && open && b3) ? 0 : 1;
}
