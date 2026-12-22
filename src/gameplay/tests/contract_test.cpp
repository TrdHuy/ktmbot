#include "../contract/gameplay.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::is_base_of_v<contracts::Capability, contracts::Brain>);
static_assert(std::is_base_of_v<contracts::Capability, gameplay::Mover>);
static_assert(std::is_base_of_v<contracts::Capability, gameplay::Survival>);
static_assert(std::is_base_of_v<contracts::Capability, gameplay::Activity>);
int main(){ return 0; }
