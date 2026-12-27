#include "../contract/movement.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;
namespace mv = ktmbot::gameplay::movement;
namespace c = ktmbot::contracts;
static_assert(std::is_abstract_v<Mover>);
// Đi đường an toàn: chữ ký quy tắc thuần (cài đặt kiểm ở travel_criteria_test).
static_assert(std::is_same_v<decltype(&mv::strongest_ordinary), int (*)(const c::GameData&, int)>);
static_assert(std::is_same_v<decltype(&mv::dangerous), bool (*)(const c::GameData&, int, int, int)>);
static_assert(std::is_same_v<decltype(&mv::plan_route),
                             mv::RoutePlan (*)(const c::GameData&, int, c::Point, std::span<const int>, const mv::RouteRules&)>);
// RouteRules không có giá trị mặc định thành viên: người dựng điền đủ (Mover từ config hành vi).
static_assert(std::is_aggregate_v<mv::RouteRules>);
static_assert(std::is_same_v<decltype(mv::make_mover(std::shared_ptr<const c::GameData>{})), std::unique_ptr<Mover>>);
static_assert(std::is_same_v<decltype(mv::make_mover(std::shared_ptr<const c::GameData>{}, mv::Ports{})), std::unique_ptr<Mover>>);
int main(){
    const mv::RouteLeg leg;
    return leg.kind == mv::LegKind::gate ? 0 : 1;
}
