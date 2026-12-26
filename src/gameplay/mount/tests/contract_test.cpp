#include "../contract/mount.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;
static_assert(std::is_same_v<decltype(&mount::make_rider),
              std::unique_ptr<Rider> (*)(std::shared_ptr<const ktmbot::contracts::GameData>, mount::Ports)>);
static_assert(mount::toggle_gap_ms == 15000);
int main(){ return 0; }
