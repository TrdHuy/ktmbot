#include "../contract/observability.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::is_abstract_v<contracts::TraceBook>);
int main(){ observability::TraceOptions o; return o.max_bytes_per_bot>0 ? 0 : 1; }
