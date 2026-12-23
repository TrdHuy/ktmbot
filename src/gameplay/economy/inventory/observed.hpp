#pragma once

#include "../../../../libs/gametypes/src/contract/common.hpp"
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>

namespace ktmbot::gameplay::inventory {
using contracts::SessionIdentity;

// A copy made ONLY from a complete, server-observed ktmcore World projection.
// The adapter must not promote a partial packet, predicted loot, or cached BotStore state.
struct Item {
    std::int64_t db_id = 0, template_id = 0, count = 0;
    std::int64_t site = -1, slot = -1, binding = 0, forge = 0, index = -1;
    bool equipment = false;
};
struct Assets {
    SessionIdentity session;
    std::uint64_t sequence = 0; // Host-assigned monotonic observation sequence.
    bool server_observed = false, full_bag = false, full_wallet = false;
    bool full_equipment = false, resync_required = true;
    std::int64_t bag_capacity = -1;
    std::map<std::int64_t,Item> items;         // By unique server database ID.
    std::map<std::int64_t,std::int64_t> money; // Server currency IDs, not assumed silver.
    std::map<std::int64_t,std::int64_t> energy;// Server resource IDs, not assumed stamina.

    [[nodiscard]] bool complete_for(const SessionIdentity& current) const noexcept {
        if (!contracts::same_authority(session,current) || !server_observed || !sequence ||
            !full_bag || !full_wallet || !full_equipment || resync_required || bag_capacity < 0)
            return false;
        std::int64_t used = 0;
        for (const auto& [db,item] : items) {
            if (db <= 0 || item.db_id != db || item.template_id <= 0 || item.count <= 0 ||
                item.site < 0 || item.binding < 0 || item.forge < 0 || item.index < 0) return false;
            if (item.site == 0 && item.slot < 0) {
                if (used == std::numeric_limits<std::int64_t>::max()) return false;
                ++used;
            }
        }
        if (used > bag_capacity) return false;
        for (const auto& [id,value] : money)
            if (id < 0 || value < 0) return false;
        for (const auto& [id,value] : energy)
            if (id < 0 || value < 0) return false;
        return true;
    }
    [[nodiscard]] const Item* find(std::int64_t db) const noexcept {
        const auto it = items.find(db);
        return it == items.end() ? nullptr : &it->second;
    }
    [[nodiscard]] std::int64_t bag_count(std::int64_t template_id, bool unbound_only = false) const noexcept {
        std::int64_t total = 0;
        for (const auto& [db,item] : items) {
            if (item.site != 0 || item.slot >= 0 || item.template_id != template_id ||
                (unbound_only && item.binding != 0)) continue;
            if (item.count > std::numeric_limits<std::int64_t>::max() - total)
                return -1;
            total += item.count;
        }
        return total;
    }
    [[nodiscard]] bool has_bag_slots(std::int64_t needed) const noexcept {
        if (needed < 0 || bag_capacity < 0) return false;
        std::int64_t used = 0;
        for (const auto& [id,item] : items)
            if (item.site == 0 && item.slot < 0) ++used;
        return needed <= bag_capacity - used;
    }
};

struct BuildScore { std::int64_t score = 0; std::int64_t slot = -1; bool eligible = false; };
// B3 supplies the actual character-build evaluator; B4 must not invent class/element rules.
using BuildEvaluator = std::function<std::optional<BuildScore>(const Item&)>;
// B3 must provide the score of an EMPTY slot before a level-1 character equips
// their first piece. Guessing an empty slot score would hardcode build policy.
using EmptySlotEvaluator = std::function<std::optional<std::int64_t>(std::int64_t slot)>;
struct EquipmentChoice { std::int64_t db_id, slot, improvement; };
[[nodiscard]] inline std::optional<EquipmentChoice> choose_upgrade(
    const Assets& observed, const SessionIdentity& owner, const BuildEvaluator& evaluate,
    bool verified_b3_build, const std::string& build_source_sha,
    const EmptySlotEvaluator& empty_slot = {}) {
    if (!observed.complete_for(owner) || !evaluate || !verified_b3_build || build_source_sha.empty())
        return std::nullopt;
    std::map<std::int64_t,std::int64_t> current;
    for (const auto& [db,item] : observed.items) {
        if (item.site != 0 || item.slot < 0 || !item.equipment) continue;
        auto v = evaluate(item);
        if (!v || !v->eligible || v->slot != item.slot) return std::nullopt;
        if (!current.emplace(item.slot,v->score).second) return std::nullopt;
    }
    std::optional<EquipmentChoice> best;
    for (const auto& [db,item] : observed.items) {
        if (item.site != 0 || item.slot >= 0 || !item.equipment) continue;
        auto v = evaluate(item);
        if (!v || !v->eligible || v->slot < 0) continue;
        auto it = current.find(v->slot);
        const std::optional<std::int64_t> baseline = it != current.end() ?
            std::optional<std::int64_t>{it->second} :
            (empty_slot ? empty_slot(v->slot) : std::nullopt);
        if (!baseline || v->score <= *baseline ||
            (*baseline < 0 && v->score > std::numeric_limits<std::int64_t>::max()+*baseline)) continue;
        const auto delta = v->score - *baseline;
        if (!best || delta > best->improvement) best = EquipmentChoice{db,v->slot,delta};
    }
    return best;
}
} // namespace ktmbot::gameplay::inventory
