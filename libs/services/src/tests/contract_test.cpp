// Test contract của libs/services: header biên dịch độc lập, chỉ cần libs/gametypes.
#include "../contract/connection.hpp"
#include "../contract/store.hpp"
#include "../contract/trace.hpp"
#include <type_traits>
using namespace ktmbot::contracts;

static_assert(std::is_abstract_v<GameConnection>);
static_assert(std::is_abstract_v<Store>);
static_assert(std::is_abstract_v<TraceBook>);

int main() { return 0; }
