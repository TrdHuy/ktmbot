#pragma once
#include "eligibility.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace ktmbot::gameplay::activities {

// Server-source rule profiles. Numbers are injected ONLY by a verified runtime
// config projection; absent XML values stay nullopt and fail closed in evaluate().
// No hardcoded venue times, levels, quotas, ticket IDs or reward IDs.
enum class Kind : std::uint8_t {
    xoyo, mi_jing, you_long, military_camp, emperor_tomb, faction_arena, team_battle
};

struct SourceValues {
    std::string game_server_sha;
    std::string config_sha;
    bool config_verified = false;
    std::optional<int> minimum_level;
    std::optional<int> minimum_party_size;
    std::optional<int> maximum_entries;
    std::optional<int> entry_ticket_id;
    std::optional<int> entry_ticket_count;
    std::optional<int> exact_team_size;
    // Mandatory for per-subtype MilitaryCamp weekly quota (not a shared pool).
    std::string instance_variant;
};

[[nodiscard]] inline Rule profile(Kind kind, const SourceValues& source) {
    Rule rule;
    rule.game_server_sha = source.game_server_sha;
    rule.config_sha = source.config_sha;
    rule.config_verified = source.config_verified;
    rule.requirements.minimum_level = source.minimum_level;
    auto& r = rule.requirements;
    std::string_view name;
    switch (kind) {
        case Kind::xoyo:
            name = "xoyo";
            r.require_party = r.require_leader = true;
            r.minimum_party_size = source.minimum_party_size;
            r.check_all_party_levels = r.check_all_party_quotas = true;
            r.check_party_colocated = r.check_instance_capacity = true;
            r.check_registration_window = true;  // XoYo_Open
            r.check_quota = true;
            r.quota_period = Period::daily;
            r.maximum_entries = source.maximum_entries;
            break;
        case Kind::mi_jing:
            name = "mi_jing";
            r.require_party = r.require_leader = true;
            r.minimum_party_size = 1;            // existence of a team, no proven min 2+
            r.check_all_party_levels = r.check_all_party_quotas = true;
            r.check_party_colocated = r.check_instance_capacity = true;
            r.check_ticket = r.check_quota = true;
            r.ticket_item_id = source.entry_ticket_id;
            r.ticket_count = source.entry_ticket_count;
            r.maximum_entries = source.maximum_entries;
            r.quota_period = Period::daily;
            break;
        case Kind::you_long:
            name = "you_long";
            r.check_ticket = r.check_quota = r.check_instance_capacity = true;
            r.ticket_item_id = source.entry_ticket_id;
            r.ticket_count = source.entry_ticket_count;
            r.maximum_entries = source.maximum_entries;
            r.quota_period = Period::daily;
            break;
        case Kind::military_camp:
            name = "military_camp";
            r.require_party = r.require_leader = true;
            r.minimum_party_size = source.minimum_party_size;
            r.check_all_party_levels = r.check_all_party_quotas = true;
            r.check_party_colocated = r.check_instance_capacity = true;
            r.check_registration_window = r.check_quota = true; // MilitaryCamp_Open
            r.quota_period = Period::weekly;
            r.maximum_entries = source.maximum_entries;
            break;
        case Kind::emperor_tomb:
            name = "emperor_tomb";
            r.check_registration_window = r.check_remaining_budget = true;
            break;
        case Kind::faction_arena:
            name = "faction_arena";
            r.require_solo = r.check_registration_window = true;
            r.check_faction = r.check_instance_capacity = true;
            break;
        case Kind::team_battle:
            name = "team_battle";
            r.require_party = r.require_leader = true;
            r.minimum_party_size = source.exact_team_size;
            r.maximum_party_size = source.exact_team_size;
            r.check_registration_window = true;
            // Sign-up is monthly; do not invent a weekly/daily quota.
            break;
    }
    rule.activity_id = std::string{name};
    if (kind == Kind::military_camp) {
        if (source.instance_variant == "FootHills" || source.instance_variant == "MountainPeak" ||
            source.instance_variant == "RoyalTomb")
            rule.activity_id += "." + source.instance_variant;
        else
            rule.config_verified = false; // can't bind a weekly counter without the subtype
    }
    rule.capability = {"activity." + rule.activity_id, {}, contracts::Support::partial, {}};
    return rule;
}

} // namespace ktmbot::gameplay::activities
