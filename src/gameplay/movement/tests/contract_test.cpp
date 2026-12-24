#include "../contract/movement.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;
namespace mv = ktmbot::gameplay::movement;
namespace c = ktmbot::contracts;
static_assert(std::is_abstract_v<Mover>);
// Đi đường an toàn: chữ ký quy tắc thuần (cài đặt kiểm ở travel_criteria_test sau cờ KTMBOT_TRAVEL_CRITERIA).
static_assert(std::is_same_v<decltype(&mv::strongest_ordinary), int (*)(const c::GameData&, int)>);
static_assert(std::is_same_v<decltype(&mv::dangerous), bool (*)(const c::GameData&, int, int, int)>);
static_assert(std::is_same_v<decltype(&mv::plan_route),
                             mv::RoutePlan (*)(const c::GameData&, int, c::Point, std::span<const int>, const mv::RouteRules&)>);
static_assert(std::is_same_v<decltype(&mv::route_rules), bool (*)(const PolicyValues&, mv::RouteRules&, std::string&)>);
int main(){
    const mv::RouteRules rules;
    const mv::RouteLeg leg;
    // Mặc định: dùng NPC miễn phí, biên 5, không tránh map nào ngoài luật cấp quái.
    return rules.travel && rules.danger_margin == 5 && rules.max_travel_price == 0 && rules.avoid.empty() &&
           leg.kind == mv::LegKind::gate ? 0 : 1;
}
