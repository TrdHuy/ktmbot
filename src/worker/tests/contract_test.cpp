#include "../contract/worker.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::is_same_v<decltype(&worker::run), int(*)(worker::WorkerPorts, const std::string&)>);
int main(){ return 0; }
