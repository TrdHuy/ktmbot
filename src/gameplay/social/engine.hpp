#pragma once

#include "../../../libs/gametypes/src/contract/capability.hpp"
#include "../../../libs/gametypes/src/contract/budget.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ktmbot::social {

// The owner resolves all values from effective_config(world -> group -> bot).
// Zero/false are deny-by-default; no profile or fixed chat rate is baked into the binary.
struct Policy {
    bool chat = false;
    bool party_create = false;
    bool party_invite = false;
    bool party_join = false;
    bool party_approve = false;
    bool party_leave = false;
    bool follow_leader = false;
    bool family_join = false;
    bool family_leave = false;
    bool guild_reply = false;
    bool guild_leave = false;
    std::uint64_t action_timeout_ms = 0;
    std::uint64_t chat_cooldown_ms = 0;
    std::size_t max_chat_bytes = 0;
    std::size_t max_incoming_bytes = 0;
    std::size_t max_chat_rules = 0;
    std::int64_t follow_distance = 0;
    std::vector<std::int32_t> allowed_chat_channels;

    [[nodiscard]] bool valid() const noexcept {
        return action_timeout_ms > 0 && chat_cooldown_ms > 0 &&
               max_chat_bytes > 0 && max_incoming_bytes > 0 &&
               max_chat_rules > 0 && follow_distance > 0;
    }
};

// Numbers from GameServer/KiemThe/Entities/Enumeration.cs @ c0f5a92b...;
// do not expose system/special/cross-server as autonomous chat destinations.
enum class Channel : std::int32_t { guild=2, family=3, team=4, near=5, faction=6, private_message=7, global=8 };

struct ChatRule {
    Channel channel = Channel::near;
    std::string contains;  // Literal configured trigger; ASCII folding only (UTF-8 bytes are preserved).
    std::string reply;     // Configured static response; never interpolate incoming user text.
};
struct IncomingChat {
    Channel channel = Channel::near;
    std::string sender;
    std::string receiver;
    std::string message;
    bool server_observed = false;
};

struct PartyMember {
    std::int64_t role = 0;
    std::int64_t map = 0;
    std::int64_t x = 0;
    std::int64_t y = 0;
};
struct PartyView {
    std::int64_t id = -1;
    std::int64_t leader = -1;
    std::vector<PartyMember> members;
    std::vector<std::int64_t> applicants;
    [[nodiscard]] bool has_applicant(std::int64_t role) const noexcept {
        return std::find(applicants.begin(),applicants.end(),role) != applicants.end();
    }
    [[nodiscard]] bool has(std::int64_t role) const noexcept {
        return std::any_of(members.begin(),members.end(),[role](const PartyMember& m){return m.role == role;});
    }
};
struct MapPermissions {
    // std::nullopt means the actual GameServer map/config permission is not known.
    std::optional<bool> create, invite, join, leave;
    std::optional<std::size_t> team_capacity; // GameServer KTTeamManager.MaxTeamSize
};
struct Invite { std::int64_t team = -1, sender = 0; std::uint64_t serial = 0; };
struct Commitment {
    std::int64_t team = -1;
    std::string purpose;
    bool released = false; // Only the goal owner may release it; serialize in BotStore.
    [[nodiscard]] bool active() const noexcept { return team >= 0 && !released; }
};

enum class ActionKind {
    chat, party_create, party_invite, party_accept, party_request,
    party_approve, party_leave, family_join, family_leave, guild_reply, guild_leave
};
struct Action {
    ActionKind kind = ActionKind::chat;
    contracts::ProtocolRequest request;
    std::int64_t team = -1;
    std::int64_t target = 0;
    std::uint64_t invite_serial = 0;
    Channel channel = Channel::near;
    std::string receiver, message;
};
struct Decision {
    std::optional<Action> action;
    std::string reason;
    [[nodiscard]] explicit operator bool() const noexcept { return action.has_value(); }
};
struct FollowTarget {
    std::int64_t leader = 0, map = 0, x = 0, y = 0;
};
struct FollowDecision {
    std::optional<FollowTarget> target;
    std::string reason;
};

namespace detail {
inline bool safe_text(std::string_view s, std::size_t max_bytes) {
    if (s.empty() || s.size() > max_bytes) return false;
    // GameServer processes HTML, #emoji and @GOTO_ links: don't generate those from rules.
    if (s.find('<') != s.npos || s.find('>') != s.npos || s.find('@') != s.npos ||
        s.find('#') != s.npos) return false;
    for (unsigned char c : s) if (c < 0x20 || c == 0x7f) return false;
    return true;
}
inline char lower_ascii(char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c + ('a'-'A'));
    return c;
}
inline bool contains_ascii_fold(std::string_view haystack, std::string_view needle) {
    if (needle.empty() || needle.size() > haystack.size()) return false;
    return std::search(haystack.begin(),haystack.end(),needle.begin(),needle.end(),
        [](char a,char b){return lower_ascii(a)==lower_ascii(b);}) != haystack.end();
}
inline bool supported_channel(Channel c) {
    switch(c) {
    case Channel::guild: case Channel::family: case Channel::team:
    case Channel::near: case Channel::faction: case Channel::private_message:
    case Channel::global: return true;
    }
    return false;
}
} // namespace detail

// One instance per bot. No LLM, background task, OS thread or network side-effect.
// Callers keep protocol dispatch, journal, state reconciliation and persistent memory.
class Engine {
public:
    explicit Engine(Policy policy, std::vector<ChatRule> rules = {})
        : policy_(std::move(policy)), rules_(std::move(rules)) {}

    void restore_commitment(Commitment state) { commitment_ = std::move(state); }
    [[nodiscard]] const Commitment& commitment() const noexcept { return commitment_; }
    [[nodiscard]] bool commit(const PartyView& observed_team, std::int64_t role, std::string purpose) {
        if (observed_team.id < 0 || !observed_team.has(role) || purpose.empty()) return false;
        commitment_ = {observed_team.id,std::move(purpose),false};
        return true;
    }
    [[nodiscard]] bool release_commitment(std::int64_t team) {
        if (!commitment_.active() || commitment_.team != team) return false;
        commitment_.released = true;
        return true;
    }

    template<class State>
    [[nodiscard]] Decision chat(const contracts::WorkerBudget& gate,
                                const contracts::ObservedStateView<State>& observed,
                                const IncomingChat& incoming, std::string_view own_name,
                                const PartyView& team, bool in_family, bool in_guild, std::int64_t level,
                                std::uint64_t now, std::string intent_id) {
        if (!ready(gate,observed)) return {{},"worker_or_state_not_ready"};
        if (!policy_.chat || !incoming.server_observed || !detail::supported_channel(incoming.channel) ||
            rules_.size() > policy_.max_chat_rules ||
            incoming.message.size() > policy_.max_incoming_bytes)
            return {{},"chat_disabled_or_unobserved"};
        if (incoming.sender.empty() || incoming.sender == own_name ||
            !detail::safe_text(incoming.sender,policy_.max_chat_bytes)) return {{},"invalid_sender"};
        const auto channel = static_cast<std::int32_t>(incoming.channel);
        if (std::find(policy_.allowed_chat_channels.begin(),policy_.allowed_chat_channels.end(),channel)
            == policy_.allowed_chat_channels.end()) return {{},"channel_denied"};
        if (incoming.channel == Channel::team && (team.id < 0 || !team.has(gate.session.role_id))) return {{},"not_in_team"};
        if (incoming.channel == Channel::family && !in_family) return {{},"not_in_family"};
        if (incoming.channel == Channel::guild && !in_guild) return {{},"not_in_guild"};
        if (incoming.channel == Channel::global && level < 20) return {{},"server_level_requirement"};
        if (incoming.channel == Channel::private_message &&
            incoming.receiver != own_name) return {{},"private_not_addressed_to_bot"};
        if (last_chat_ms_ && (now < *last_chat_ms_ || now - *last_chat_ms_ < policy_.chat_cooldown_ms))
            return {{},"chat_cooldown"};
        for (const auto& rule:rules_) {
            if (rule.channel != incoming.channel || !detail::contains_ascii_fold(incoming.message,rule.contains) ||
                !detail::safe_text(rule.reply,policy_.max_chat_bytes)) continue;
            auto action = make_action(gate,ActionKind::chat,now,std::move(intent_id));
            if (!action) return {{},"invalid_intent_or_deadline"};
            action->channel = incoming.channel;
            action->receiver = incoming.channel == Channel::private_message ? incoming.sender : "";
            action->message = rule.reply;
            last_chat_ms_ = now;
            return {std::move(action),"chat_rule_matched"};
        }
        return {{},"no_matching_chat_rule"};
    }

    template<class State>
    [[nodiscard]] Decision party(const contracts::WorkerBudget& gate,
                                 const contracts::ObservedStateView<State>& observed,
                                 const PartyView& team, const MapPermissions& map,
                                 ActionKind kind, std::int64_t target, std::int64_t team_id,
                                 std::uint64_t now, std::string intent_id,
                                 std::optional<Invite> incoming = std::nullopt) const {
        if (!ready(gate,observed)) return {{},"worker_or_state_not_ready"};
        if (team.id >= 0 && !team.has(gate.session.role_id)) return {{},"invalid_party_projection"};
        if (commitment_.active() && team.id != commitment_.team) return {{},"commitment_requires_reconciliation"};
        const bool member = team.id >= 0;
        const bool leader = member && team.leader == gate.session.role_id;
        bool allowed = false;
        std::string_view reason = "not_eligible";
        switch(kind) {
        case ActionKind::party_create:
            allowed = policy_.party_create && !member && map.create == true;
            reason="create_requires_empty_party_and_map_create_permission"; break;
        case ActionKind::party_invite:
            allowed = policy_.party_invite && leader && target > 0 && target != gate.session.role_id &&
                      !team.has(target) && map.invite == true &&
                      map.team_capacity && team.members.size() < *map.team_capacity;
            reason="invite_requires_leader_target_and_map_permission"; break;
        case ActionKind::party_request:
            allowed = policy_.party_join && !member && target > 0 && target != gate.session.role_id && map.join == true;
            reason="request_requires_empty_party_and_map_permission"; break;
        case ActionKind::party_accept:
            allowed = policy_.party_join && !member && map.join == true && incoming &&
                      incoming->team >= 0 && incoming->sender > 0 && incoming->serial > 0 &&
                      incoming->sender != gate.session.role_id && incoming->sender == target &&
                      incoming->team == team_id;
            reason="accept_requires_observed_invite_serial_and_map_permission"; break;
        case ActionKind::party_approve:
            allowed = policy_.party_approve && leader && map.join == true &&
                      target > 0 && target != gate.session.role_id && team.has_applicant(target) &&
                      !team.has(target) && team_id == team.id && map.team_capacity &&
                      team.members.size() < *map.team_capacity;
            reason="approve_requires_leader_observed_applicant_and_map_permission"; break;
        case ActionKind::party_leave:
            allowed = policy_.party_leave && member && map.leave == true && !commitment_.active();
            reason="leave_denied_by_commitment_or_map"; break;
        default: return {{},"unsupported_party_operation"};
        }
        if (!allowed) return {{},std::string(reason)};
        auto a = make_action(gate,kind,now,std::move(intent_id));
        if (!a) return {{},"invalid_intent_or_deadline"};
        a->team = member ? team.id : team_id;
        a->target = target;
        if (incoming) a->invite_serial = incoming->serial;
        return {std::move(a),"eligible_pending_server"};
    }

    template<class State>
    [[nodiscard]] Decision group(const contracts::WorkerBudget& gate,
                                 const contracts::ObservedStateView<State>& observed,
                                 ActionKind kind, std::int64_t group_id, std::uint64_t now,
                                 std::string intent_id, bool core_eligible) const {
        if (!ready(gate,observed)) return {{},"worker_or_state_not_ready"};
        bool enabled=false;
        switch(kind) {
        case ActionKind::family_join: enabled=policy_.family_join; break;
        case ActionKind::family_leave: enabled=policy_.family_leave && !commitment_.active(); break;
        case ActionKind::guild_reply: enabled=policy_.guild_reply; break;
        case ActionKind::guild_leave: enabled=policy_.guild_leave && !commitment_.active(); break;
        default: return {{},"unsupported_group_operation"};
        }
        if (!enabled || !core_eligible || group_id <= 0) return {{},"policy_or_core_eligibility_denied"};
        auto a=make_action(gate,kind,now,std::move(intent_id));
        if (!a) return {{},"invalid_intent_or_deadline"};
        a->team=group_id;
        return {std::move(a),"eligible_pending_server"};
    }

    // Called with the latest authoritative team snapshot. Never declare success on send/ACK.
    template<class State>
    [[nodiscard]] contracts::ProtocolOutcome reconcile_party(
        const Action& action, const contracts::ObservedStateView<State>& latest,
        const PartyView& team, bool server_observed) const {
        contracts::ProtocolOutcome outcome;
        outcome.request=action.request;
        outcome.server_observed=server_observed && latest.fresh_for(action.request.session);
        if (!outcome.server_observed) {outcome.phase=contracts::RequestPhase::indeterminate; return outcome;}
        const auto me=action.request.session.role_id;
        bool verified=false;
        switch(action.kind) {
        case ActionKind::party_create: verified=team.id>=0 && team.leader==me && team.has(me); break;
        case ActionKind::party_accept: verified=team.id==action.team && team.has(me); break;
        case ActionKind::party_request: verified=team.id>=0 && team.has(me) && team.has(action.target); break;
        case ActionKind::party_approve: verified=team.id==action.team && team.has(action.target); break;
        case ActionKind::party_leave: verified=team.id<0 && !team.has(me); break;
        case ActionKind::party_invite: verified=team.id==action.team && team.has(action.target); break;
        default: break;
        }
        outcome.postcondition_verified=verified;
        outcome.phase=verified?contracts::RequestPhase::confirmed:contracts::RequestPhase::pending;
        return outcome;
    }

    // Server team member attributes (50023) are an observation, not a teleport/move authorization.
    // B1 owns pathing, collision, portal, stuck recovery and movement ACK verification.
    template<class State>
    [[nodiscard]] FollowDecision follow(const contracts::WorkerBudget& gate,
                                        const contracts::ObservedStateView<State>& observed,
                                        const PartyView& team, std::int64_t my_map,
                                        std::int64_t x, std::int64_t y, bool leader_position_fresh) const {
        if (!leader_position_fresh || !ready(gate,observed) || !policy_.follow_leader) return {{},"state_or_policy_denied"};
        if (team.id<0 || team.leader<=0 || team.leader==gate.session.role_id || !team.has(gate.session.role_id)) return {{},"no_other_leader"};
        for (const auto& m:team.members) if (m.role==team.leader) {
            if (m.map!=my_map) return {{},"cross_map_requires_B1_portal"};
            const auto dx=static_cast<long double>(m.x)-x;
            const auto dy=static_cast<long double>(m.y)-y;
            const auto min=static_cast<long double>(policy_.follow_distance);
            if (dx*dx+dy*dy <= min*min) return {{},"within_follow_distance"};
            return {FollowTarget{m.role,m.map,m.x,m.y},"delegate_to_B1"};
        }
        return {{},"leader_position_not_observed"};
    }

private:
    template<class State>
    [[nodiscard]] bool ready(const contracts::WorkerBudget& gate,
                             const contracts::ObservedStateView<State>& observed) const noexcept {
        return policy_.valid() && gate.can_dispatch(observed);
    }
    [[nodiscard]] std::optional<Action> make_action(const contracts::WorkerBudget& gate,
        ActionKind kind, std::uint64_t now, std::string intent_id) const {
        if (!now || intent_id.empty() || now > std::numeric_limits<std::uint64_t>::max()-policy_.action_timeout_ms)
            return {};
        Action action;
        action.kind=kind;
        action.request={gate.session,"social.b6",std::move(intent_id),now+policy_.action_timeout_ms,
                        kind != ActionKind::chat};
        if (!action.request.valid()) return {};
        return action;
    }
    Policy policy_;
    std::vector<ChatRule> rules_;
    Commitment commitment_;
    std::optional<std::uint64_t> last_chat_ms_;
};
} // namespace ktmbot::social
