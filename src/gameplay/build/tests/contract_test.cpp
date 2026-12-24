// Test contract của module build: kiểu và chữ ký giữ đúng như contract B3 (chỉ khai báo, không gọi hàm).
#include "../contract/build.hpp"
#include <type_traits>
#include <utility>
using namespace ktmbot::gameplay;
namespace c = ktmbot::contracts;
static_assert(std::is_abstract_v<Builder>);
static_assert(std::is_same_v<decltype(&build::eligible_factions),
                             std::vector<int> (*)(const c::GameData&, int, const std::vector<int>&)>);
static_assert(std::is_same_v<decltype(&build::split_potential), std::array<int, 4> (*)(const c::FactionRoute&, int)>);
static_assert(std::is_same_v<decltype(&build::plan_skill_points),
                             std::vector<std::pair<int, int>> (*)(const c::GameData&, const c::FactionRoute&, int, int,
                                                                  const std::map<int, int>&)>);
static_assert(std::is_same_v<decltype(std::declval<build::Ports>().clicks), ClickClock*>);
static_assert(std::is_same_v<decltype(std::declval<build::Ports>().pick), build::Pick>);
int main() {
    // FactionGoal mặc định: phái 0 và nhánh 0 nghĩa là để Builder tự chọn.
    const FactionGoal goal;
    return goal.faction == 0 && goal.branch == 0 ? 0 : 1;
}
