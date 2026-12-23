// Test contract của libs/gamedata: chữ ký load_game_data giữ đúng như đã chốt (#34).
#include "../contract/gamedata.hpp"
#include <type_traits>

static_assert(std::is_same_v<decltype(&ktmbot::gamedata::load_game_data),
                             std::shared_ptr<const ktmbot::contracts::GameData> (*)(const std::filesystem::path&, std::string&)>);

int main() { return 0; }
