#include "../contract/activities.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;
static_assert(std::is_same_v<decltype(&ktmbot::gameplay::activities::choose_activity), std::string(*)(const std::vector<std::string>&, const std::string&, bool, const std::function<bool(const std::string&)>&)>);
int main(){ return 0; }
