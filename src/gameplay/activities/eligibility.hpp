#pragma once

#include "../../../libs/gametypes/src/contract/capability.hpp"
#include "../../../libs/gametypes/src/contract/budget.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace ktmbot::gameplay::activities {

// Metadata must come from the deployed GameServer configuration, NOT the client calendar.
// This is a read-only preflight; it never sends a packet, consumes a ticket or claims a reward.
enum class Period : std::uint8_t { none, daily, weekly, monthly };
enum class Eligibility : std::uint8_t { eligible, denied, unknown, blocked };

struct Requirements {
    bool check_level = true;
    std::optional<int> minimum_level;
    bool check_prestige = false;
    std::optional<int> minimum_prestige;
    bool check_repute = false;
    std::optional<int> minimum_repute;
    bool require_party = false;
    std::optional<int> minimum_party_size;
    std::optional<int> maximum_party_size;
    bool require_leader = false;
    bool require_solo = false;
    bool check_all_party_levels = false;
    bool check_all_party_quotas = false;
    bool check_ticket = false;
    std::optional<int> ticket_item_id;
    std::optional<int> ticket_count;
    bool check_quota = false;
    std::optional<int> maximum_entries;
    Period quota_period = Period::none;
    bool check_registration_window = false;
    bool check_guild = false;
    bool check_faction = false;
    bool check_quest_prerequisites = false;
    bool check_instance_capacity = false;
    bool check_party_colocated = false;
    bool check_remaining_budget = false;
};

struct Rule {
    std::string activity_id;
    std::string game_server_sha;
    std::string config_sha;
    bool config_verified = false;
    Requirements requirements;
    contracts::CapabilityDescriptor capability;
};

// Facts must be server-observed for the same role, lease and socket generation.
// Unknown values remain nullopt: zero is not a substitute for an unobserved count.
struct PartyMember {
    std::int64_t role_id = 0;
    std::optional<int> level;
    std::optional<int> entries_in_period;
};

struct Observation {
    contracts::SessionIdentity session;
    std::string activity_id;
    std::string config_sha;
    std::uint64_t observed_at_monotonic_ms = 0;
    std::optional<int> level;
    std::optional<int> prestige;
    std::optional<int> repute;
    std::optional<int> party_size;
    std::optional<bool> has_party;
    std::optional<std::vector<PartyMember>> party_members;
    std::optional<bool> is_party_leader;
    std::optional<bool> belongs_to_guild;
    std::optional<int> faction_id;
    std::optional<bool> quest_prerequisites_met;
    std::optional<bool> instance_capacity_available;
    std::optional<bool> all_party_same_map;
    std::optional<int> entries_in_period;
    // Server-defined budget units (e.g. Emperor Tomb DurationPerDay); not necessarily seconds.
    std::optional<std::int64_t> remaining_event_budget;
    std::optional<bool> registration_open;
    std::unordered_map<int, int> items_in_bag;
};

struct Evaluation {
    Eligibility status = Eligibility::unknown;
    std::string reason;
    [[nodiscard]] bool conditions_met() const noexcept { return status == Eligibility::eligible; }
};

// Fail closed on stale identity, incomplete config or an unobserved server gate.
template<class WorldState>
[[nodiscard]] Evaluation evaluate(const Rule& rule,
                                  const Observation& facts,
                                  const contracts::ObservedStateView<WorldState>& state,
                                  const contracts::SessionIdentity& current) {
    if (!state.fresh_for(current) || !contracts::same_authority(facts.session, current) ||
        facts.observed_at_monotonic_ms != state.observed_at_monotonic_ms)
        return {Eligibility::blocked, "stale_or_cross_session_state"};
    if (rule.activity_id.empty() || rule.activity_id != facts.activity_id)
        return {Eligibility::blocked, "activity_identity_mismatch"};
    if (!rule.config_verified || rule.config_sha.empty() || rule.game_server_sha.empty() ||
        facts.config_sha != rule.config_sha)
        return {Eligibility::unknown, "runtime_config_unverified"};

    const auto& r = rule.requirements;
    std::string unknown;
    auto missing = [&](const char* reason) {
        if (unknown.empty()) unknown = reason;
    };

    if (r.check_level) {
        if (!r.minimum_level) missing("level_rule_unavailable");
        else if (!facts.level) missing("level_not_observed");
        else if (*facts.level < *r.minimum_level) return {Eligibility::denied, "level_too_low"};
    }
    if (r.check_prestige) {
        if (!r.minimum_prestige) missing("prestige_rule_unavailable");
        else if (!facts.prestige) missing("prestige_not_observed");
        else if (*facts.prestige < *r.minimum_prestige) return {Eligibility::denied, "prestige_too_low"};
    }
    if (r.check_repute) {
        if (!r.minimum_repute) missing("repute_rule_unavailable");
        else if (!facts.repute) missing("repute_not_observed");
        else if (*facts.repute < *r.minimum_repute) return {Eligibility::denied, "repute_too_low"};
    }
    if (r.require_party || r.require_solo) {
        if (!facts.has_party) missing("team_membership_not_observed");
        else if (r.require_party && !*facts.has_party)
            return {Eligibility::denied, "party_required"};
        else if (r.require_solo && *facts.has_party)
            return {Eligibility::denied, "party_forbidden"};
        if (r.require_party) {
            if (!r.minimum_party_size || *r.minimum_party_size <= 0) missing("party_rule_unavailable");
            else if (!facts.party_size) missing("party_not_observed");
            else if (*facts.party_size < *r.minimum_party_size)
                return {Eligibility::denied, "party_too_small"};
            else if (r.maximum_party_size && *facts.party_size > *r.maximum_party_size)
                return {Eligibility::denied, "party_too_large"};
        }
    }
    if (r.check_all_party_levels || r.check_all_party_quotas) {
        if (!facts.party_size || !facts.party_members ||
            static_cast<int>(facts.party_members->size()) != *facts.party_size)
            missing("full_party_snapshot_not_observed");
        else for (const auto& member : *facts.party_members) {
            if (member.role_id <= 0) { missing("party_role_identity_missing"); continue; }
            if (r.check_all_party_levels) {
                if (!r.minimum_level || !member.level) missing("party_member_level_unknown");
                else if (*member.level < *r.minimum_level)
                    return {Eligibility::denied, "party_member_level_too_low"};
            }
            if (r.check_all_party_quotas) {
                if (!r.maximum_entries || r.quota_period == Period::none ||
                    !member.entries_in_period) missing("party_member_quota_unknown");
                else if (*member.entries_in_period >= *r.maximum_entries)
                    return {Eligibility::denied, "party_member_quota_exhausted"};
            }
        }
    }
    if (r.require_leader) {
        if (!facts.is_party_leader) missing("leader_not_observed");
        else if (!*facts.is_party_leader) return {Eligibility::denied, "leader_required"};
    }
    if (r.check_ticket) {
        if (!r.ticket_item_id || !r.ticket_count || *r.ticket_item_id <= 0 || *r.ticket_count <= 0)
            missing("ticket_rule_unavailable");
        else if (!facts.items_in_bag.contains(*r.ticket_item_id))
            missing("ticket_inventory_not_observed");
        else if (facts.items_in_bag.at(*r.ticket_item_id) < *r.ticket_count)
            return {Eligibility::denied, "ticket_missing"};
    }
    if (r.check_quota) {
        if (!r.maximum_entries || *r.maximum_entries <= 0 || r.quota_period == Period::none)
            missing("quota_rule_unavailable");
        else if (!facts.entries_in_period) missing("quota_not_observed");
        else if (*facts.entries_in_period >= *r.maximum_entries)
            return {Eligibility::denied, "quota_exhausted"};
    }
    if (r.check_remaining_budget) {
        if (!facts.remaining_event_budget) missing("time_budget_not_observed");
        else if (*facts.remaining_event_budget <= 0)
            return {Eligibility::denied, "time_budget_exhausted"};
    }
    if (r.check_registration_window) {
        if (!facts.registration_open) missing("server_window_not_observed");
        else if (!*facts.registration_open) return {Eligibility::denied, "registration_closed"};
    }
    if (r.check_faction) {
        if (!facts.faction_id) missing("faction_not_observed");
        else if (*facts.faction_id <= 0) return {Eligibility::denied, "faction_required"};
    }
    if (r.check_quest_prerequisites) {
        if (!facts.quest_prerequisites_met) missing("quest_prerequisite_not_observed");
        else if (!*facts.quest_prerequisites_met) return {Eligibility::denied, "quest_prerequisite_missing"};
    }
    if (r.check_instance_capacity) {
        if (!facts.instance_capacity_available) missing("instance_capacity_not_observed");
        else if (!*facts.instance_capacity_available) return {Eligibility::denied, "instance_capacity_exhausted"};
    }
    if (r.check_party_colocated) {
        if (!facts.all_party_same_map) missing("party_map_not_observed");
        else if (!*facts.all_party_same_map) return {Eligibility::denied, "party_not_colocated"};
    }
    if (r.check_guild) {
        if (!facts.belongs_to_guild) missing("guild_not_observed");
        else if (!*facts.belongs_to_guild) return {Eligibility::denied, "guild_required"};
    }
    return unknown.empty() ? Evaluation{Eligibility::eligible, "preconditions_observed"}
                           : Evaluation{Eligibility::unknown, unknown};
}

// A green preflight is not permission to perform gameplay: only supported+evidence
// and the existing worker lease/policy/queue gate can make the request ready.
template<class WorldState>
[[nodiscard]] contracts::CapabilityResult prepare(const Rule& rule,
                                                  const Observation& facts,
                                                  const contracts::ObservedStateView<WorldState>& state,
                                                  const contracts::WorkerBudget& budget) {
    auto check = evaluate(rule, facts, state, budget.session);
    if (!check.conditions_met()) return {contracts::CapabilityPhase::blocked, check.reason, std::nullopt};
    if (!rule.capability.plannable())
        return {contracts::CapabilityPhase::blocked, "capability_not_supported_or_unverified", std::nullopt};
    if (!budget.can_dispatch(state))
        return {contracts::CapabilityPhase::blocked, "worker_policy_lease_or_budget", std::nullopt};
    return {contracts::CapabilityPhase::ready, "eligible_for_server_request_only", std::nullopt};
}

// Request verification is deferred to the worker/ktmcore protocol adapter.
// Do not interpret an ACK alone as a completed activity or retry lost side effects.
[[nodiscard]] inline contracts::CapabilityResult observe_outcome(
    const contracts::ProtocolOutcome& outcome,
    const contracts::SessionIdentity& current) {
    if (outcome.committed_for(current))
        return {contracts::CapabilityPhase::confirmed, "server_postcondition_verified", outcome};
    if (outcome.needs_reconciliation())
        return {contracts::CapabilityPhase::needs_reconciliation, "reconcile_before_retry", outcome};
    if (outcome.phase == contracts::RequestPhase::rejected)
        return {contracts::CapabilityPhase::failed, "server_rejected", outcome};
    return {contracts::CapabilityPhase::waiting_for_server, "not_authoritatively_verified", outcome};
}

} // namespace ktmbot::gameplay::activities
