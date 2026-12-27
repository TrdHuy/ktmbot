#pragma once
// Choose only options offered by the live GameServer dialog. Parent converts this
// semantic choice using ktmcore::session::World::dialog_reply() (50006 / 50031).
#include "../../../libs/gametypes/src/contract/common.hpp"
#include <cstdint>
#include <optional>
#include <set>
#include <string>

namespace ktmbot::gameplay::npc {
struct Dialog {
    contracts::SessionIdentity session;
    std::int64_t conversation_id=-1, actor_id=-1;
    int template_id=-1;
    std::set<std::int64_t> choices;
    bool select_reward=false;
    std::size_t reward_count=0;
    std::uint64_t observed_at_monotonic_ms=0;
};
struct Selection {
    enum class Kind { none, choice, reward };
    Kind kind=Kind::none;
    std::int64_t option=0;
    std::string reason;
};
[[nodiscard]] inline Selection select(const Dialog& dialog,
                                      const contracts::SessionIdentity& current,
                                      int template_id,std::int64_t actor_id,
                                      std::optional<std::int64_t> choice,
                                      std::optional<std::size_t> reward_index={}) {
    if(!contracts::same_authority(dialog.session,current) || dialog.conversation_id<0 || actor_id<0 ||
       dialog.actor_id!=actor_id || dialog.template_id!=template_id ||
       dialog.observed_at_monotonic_ms==0)
        return {Selection::Kind::none,0,"stale_or_other_dialog"};
    if(dialog.select_reward) {
        if(!reward_index || *reward_index>=dialog.reward_count)
            return {Selection::Kind::none,0,"reward_choice_requires_b4"};
        return {Selection::Kind::reward,static_cast<std::int64_t>(*reward_index),"server_offered_reward"};
    }
    if(!choice || !dialog.choices.contains(*choice))
        return {Selection::Kind::none,0,"quest_choice_not_offered"};
    return {Selection::Kind::choice,*choice,"server_offered_choice"};
}
} // namespace ktmbot::gameplay::npc
