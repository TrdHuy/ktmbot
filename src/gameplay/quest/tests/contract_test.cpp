#include "../contract/quest.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;
static_assert(std::is_abstract_v<Activity>);
// Contract hái vật: nhiệm vụ thu thập giao Gatherer qua Ports (mặc định nullptr để nơi dựng cũ vẫn build).
static_assert(std::is_same_v<decltype(quest::Ports::gatherer), Gatherer*>);
// Contract B5: hoạt động Nghĩa Quân cùng Ports với chính tuyến.
static_assert(std::is_same_v<decltype(&quest::make_army),
                             std::unique_ptr<Activity>(*)(std::shared_ptr<const ktmbot::contracts::GameData>, quest::Ports)>);
static_assert(std::is_same_v<decltype(&quest::army_supported), bool(*)(ktmbot::contracts::QuestTarget)>);
// Contract Hải Tặc: cùng Ports với chính tuyến và Nghĩa Quân.
static_assert(std::is_same_v<decltype(&quest::make_pirate), decltype(&quest::make_army)>);
static_assert(std::is_same_v<decltype(quest::Ports::squad), Squad*>);
static_assert(std::is_same_v<decltype(&quest::pirate_supported), bool(*)(ktmbot::contracts::QuestTarget)>);
int main(){ return 0; }
