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

int main() {
    Point p;
    WorkerBudget budget;
    return (p.x == 0 && p.y == 0 && !budget.worker_owns_lease) ? 0 : 1;
}
