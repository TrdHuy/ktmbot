// Test contract của libs/capabilities: header biên dịch độc lập, các năng lực đều là interface.
#include "../contract/ports.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;

static_assert(std::is_abstract_v<Mover> && std::is_base_of_v<Capability, Mover>);
static_assert(std::is_abstract_v<Hunter> && std::is_abstract_v<Buyer> && std::is_abstract_v<Survival>);
static_assert(std::is_abstract_v<Looter> && std::is_abstract_v<Builder> && std::is_abstract_v<Activity>);

int main() {
    HuntGoal goal;
    return (goal.kills == 0 && goal.drop_count == 0) ? 0 : 1;
}
