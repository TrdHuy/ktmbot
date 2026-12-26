#include "../contract/social.hpp"
#include <type_traits>
using namespace ktmbot::gameplay;
static_assert(std::is_abstract_v<Capability>);
// Contract B6: Follower là Capability có following(io); make_follower nhận Mover chung và cổng điểm vào map; make_clan
// trả Capability.
static_assert(std::is_abstract_v<social::Follower>);
static_assert(std::is_base_of_v<Capability, social::Follower>);
static_assert(std::is_same_v<decltype(social::make_follower(nullptr, std::declval<social::FollowPorts>())),
                             std::unique_ptr<social::Follower>>);
static_assert(std::is_same_v<decltype(social::make_clan(nullptr)), std::unique_ptr<Capability>>);
static_assert(std::is_invocable_r_v<std::optional<ktmbot::contracts::Point>, social::MapEntry, int,
                                    ktmbot::contracts::Point, int, int>);
int main(){ return 0; }
