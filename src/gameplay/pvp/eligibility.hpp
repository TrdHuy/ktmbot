#pragma once
#include "../activities/eligibility.hpp"
#include <optional>

namespace ktmbot::gameplay::pvp {
// PvP-specific preflight composes B5 activity gates; it does not enable PK modes.
// Camp/faction are server-observed, not inferred from appearance or UI calendar.
struct Requirements {
    bool check_faction = false;
    std::optional<int> required_faction;
    bool check_camp = false;
    std::optional<int> required_camp;
    bool check_pk_permission = false;
};
struct Observation {
    std::optional<int> faction;
    std::optional<int> camp;
    std::optional<bool> pk_permitted;
};

[[nodiscard]] inline activities::Evaluation evaluate(const Requirements& rule,
                                                     const Observation& observed,
                                                     activities::Evaluation base) {
    if (!base.conditions_met()) return base;
    if (rule.check_faction) {
        if (!rule.required_faction) return {activities::Eligibility::unknown, "faction_rule_unavailable"};
        if (!observed.faction) return {activities::Eligibility::unknown, "faction_not_observed"};
        if (*observed.faction != *rule.required_faction)
            return {activities::Eligibility::denied, "wrong_faction"};
    }
    if (rule.check_camp) {
        if (!rule.required_camp) return {activities::Eligibility::unknown, "camp_rule_unavailable"};
        if (!observed.camp) return {activities::Eligibility::unknown, "camp_not_observed"};
        if (*observed.camp != *rule.required_camp)
            return {activities::Eligibility::denied, "wrong_camp"};
    }
    if (rule.check_pk_permission) {
        if (!observed.pk_permitted) return {activities::Eligibility::unknown, "pk_mode_not_observed"};
        if (!*observed.pk_permitted) return {activities::Eligibility::denied, "pk_mode_forbidden"};
    }
    return {activities::Eligibility::eligible, "pvp_preconditions_observed"};
}
} // namespace ktmbot::gameplay::pvp
