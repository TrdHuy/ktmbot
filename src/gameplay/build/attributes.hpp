#pragma once
#include "selection.hpp"
#include <array>
#include <cstdint>
#include <numeric>

namespace ktmbot::gameplay::build {
struct AttributePlan {
    // Strength, Intelligence, Dexterity, Constitution (core Outgoing::allocate).
    std::array<std::int64_t,4> increase{};
    std::int64_t total=0;
};
// Spend only server-confirmed unallocated points and never assume points per level.
// Largest-remainder distribution is deterministic across platforms.
[[nodiscard]] inline std::optional<AttributePlan> plan_attributes(
        const progression::Snapshot& observed,const Preference& wanted,
        std::int64_t spending_cap) {
    if (!observed.fresh_for(observed.session) || !observed.attributes ||
        observed.attribute_event_at_ms==0 || spending_cap<=0) return {};
    const auto points=observed.attributes->remaining;
    if (points<=0) return {};
    std::int64_t weight_sum=0;
    for (auto w:wanted.attribute_weights) {
        if (w<0) return {};
        weight_sum+=w;
    }
    if (weight_sum<=0) return {};
    const auto spend=std::min(points,spending_cap);
    AttributePlan out;
    std::array<std::int64_t,4> residues{};
    std::int64_t allocated=0;
    for (std::size_t i=0;i<4;i++) {
        // Overflow-safe for typical int32 GameServer points: cap explicitly.
        if (spend>INT32_MAX || weight_sum>INT32_MAX ||
            wanted.attribute_weights[i]>INT32_MAX/spend) return {};
        const auto numerator=spend*wanted.attribute_weights[i];
        out.increase[i]=numerator/weight_sum;
        residues[i]=numerator%weight_sum;
        allocated+=out.increase[i];
    }
    while (allocated<spend) {
        std::size_t best=0;
        for (std::size_t i=1;i<4;i++) if (residues[i]>residues[best]) best=i;
        out.increase[best]++;
        residues[best]=-1;
        allocated++;
    }
    out.total=spend;
    return out;
}
} // namespace ktmbot::gameplay::build
