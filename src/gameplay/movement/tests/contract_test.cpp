#include "../contract/movement.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;
static_assert(std::is_abstract_v<Mover>);
int main(){ return 0; }
