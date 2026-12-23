#pragma once
#include "../../../../libs/gametypes/src/contract/capability.hpp"
#include "../../../../libs/gametypes/src/contract/budget.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace ktmbot::gameplay::progression {
// All values below MUST originate from one server role snapshot or subsequent
// ktmcore World observation in the same connection generation. Empty optional
// means unknown; it must never be replaced by invented starting points.
struct Attributes {
    // Wire order of CSPropAddPoint 516: Strength, Intelligence, Dexterity, Constitution.
    std::array<std::int64_t,4> current{};
    std::int64_t remaining=0;
};
struct Skill {
    int id=0, invested=0, bonus=0;
    bool can_study=false;
};
struct Snapshot {
    contracts::SessionIdentity session;
    std::uint64_t observed_at_ms=0, faction_event_at_ms=0;
    std::uint64_t skill_event_at_ms=0, attribute_event_at_ms=0;
    bool role_loaded=false, resync_required=true, skills_loaded=false;
    // This marker MUST mean a new server role load following a reconnect,
    // not a cached pre-disconnect client state.
    bool reloaded_from_server=false;
    int level=0, faction=0, route=0;
    std::int64_t experience=0;
    std::optional<int> skill_points;
    std::optional<Attributes> attributes;
    std::vector<Skill> skills;
    [[nodiscard]] bool fresh_for(const contracts::SessionIdentity& current) const noexcept {
        return role_loaded && level>0 && observed_at_ms>0 && !resync_required &&
               contracts::same_authority(session,current);
    }
    [[nodiscard]] const Skill* skill(int id) const noexcept {
        for (const auto& s:skills) if (s.id==id) return &s;
        return nullptr;
    }
};

// Neutral read-only B3 export for B1 skill selection and B4 equipment assessment.
// No predicted damage/power or locally-assigned character level is exported.
struct BuildReadModel {
    contracts::SessionIdentity session;
    std::string catalog_sha;
    int level=0, faction=0, route=0, element=0;
    bool physical=false;
    std::optional<int> unspent_skills;
    std::optional<std::int64_t> unspent_attributes;
    std::vector<int> route_skill_ids;
    std::vector<Skill> server_skills;
};
} // namespace ktmbot::gameplay::progression
