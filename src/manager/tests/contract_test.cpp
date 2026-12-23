#include "../contract/manager.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::is_same_v<decltype(&manager::handle_request),
    manager::Response(*)(contracts::Store&, const std::string&, const std::string&)>);
int main(){ manager::Response r; return r.status==500 ? 0 : 1; }
