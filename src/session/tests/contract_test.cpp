#include "../contract/session.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::has_virtual_destructor_v<contracts::GameConnection>);
static_assert(std::is_same_v<decltype(&session::make_game_connection),
    std::unique_ptr<contracts::GameConnection>(*)(const contracts::ConnectionConfig&)>);
int main(){
    contracts::ConnectionConfig c;
    // Mặc định phải giữ đúng các giá trị đã kiểm chứng trên server QA.
    return (c.region_enter_delay_ms==1000 && c.reconnect_budget==3 && c.password.empty()) ? 0 : 1;
}
