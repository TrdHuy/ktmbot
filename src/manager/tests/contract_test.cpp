#include "../contract/manager.hpp"
#include <type_traits>
using namespace ktmbot;
// Chữ ký cũ (bảng settings) còn tới PR ghép cuối.
using Handle = manager::Response (*)(contracts::Store&, const std::string&, const std::string&);
static_assert(std::is_same_v<decltype(static_cast<Handle>(&manager::handle_request)), Handle>);
// Contract config-hanh-vi: manager đọc, ghi file config hành vi qua BehaviorFiles.
using HandleBehavior = manager::Response (*)(contracts::Store&, contracts::BehaviorFiles&, const std::string&,
                                             const std::string&);
using ServeBehavior = int (*)(contracts::Store&, contracts::BehaviorFiles&, int, const std::string&);
static_assert(std::is_same_v<decltype(static_cast<HandleBehavior>(&manager::handle_request)), HandleBehavior>);
static_assert(std::is_same_v<decltype(static_cast<ServeBehavior>(&manager::serve)), ServeBehavior>);
using Migrate = int (*)(contracts::Store&, contracts::BehaviorFiles&, std::string_view, const std::string&,
                       const std::string&, std::ostream&);
static_assert(std::is_same_v<decltype(&manager::behavior_migrate), Migrate>);
int main(){ manager::Response r; return r.status==500 ? 0 : 1; }
