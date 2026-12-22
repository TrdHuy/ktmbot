#include "../contract/session.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::has_virtual_destructor_v<contracts::GameConnection>);
static_assert(std::is_abstract_v<contracts::ConnectionPool>);
static_assert(std::is_same_v<decltype(&session::make_connection_pool),
    std::unique_ptr<contracts::ConnectionPool>(*)(std::size_t)>);
int main(){
    contracts::ConnectionConfig c;
    contracts::ConnectionHooks h;
    // Không có hook thì không được coi là đã duyệt chuyển vùng; mặc định không chạy gameplay.
    if (h.approve_region_entry || c.gameplay || c.tracer || c.owns_lease) return 2;
    // Mặc định phải giữ đúng các giá trị đã kiểm chứng trên server QA.
    return (c.region_enter_delay_ms==1000 && c.reconnect_budget==3 && c.password.empty()) ? 0 : 1;
}
