#include "../contract/gamedata.hpp"
#include <type_traits>
using namespace ktmbot;
static_assert(std::is_abstract_v<contracts::GameData>);
static_assert(static_cast<int>(contracts::QuestTarget::talk)==0);
static_assert(static_cast<int>(contracts::QuestTarget::join_faction)==9);
static_assert(static_cast<int>(contracts::QuestTarget::crafting)==10);
static_assert(static_cast<int>(contracts::QuestTarget::join_event)==12);
int main(){ return 0; }
