#include "../contract/persistence.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::is_abstract_v<contracts::Store>);
int main(){ contracts::Lease l; return (!l.granted && l.epoch==0) ? 0 : 1; }
