#include "../contract/loot.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;
static_assert(std::is_abstract_v<Looter>);
// Contract hái vật: Gatherer dựng từ cùng Ports với Looter.
static_assert(std::is_same_v<decltype(&loot::make_gatherer), std::unique_ptr<Gatherer> (*)(loot::Ports)>);
int main(){ return 0; }
