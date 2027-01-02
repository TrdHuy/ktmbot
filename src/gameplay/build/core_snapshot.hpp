#pragma once
#include "model.hpp"
#include <ktmcore/session/world.hpp>
#include <ktmcore/serialization/message.hpp>
#include <algorithm>
#include <optional>
#include <variant>

namespace ktmbot::gameplay::progression {
// These values are produced by Chat 0's central ktmcore packet dispatcher,
// not independently decoded by the bot gameplay child.
struct AttributeEvent {
    contracts::SessionIdentity session;
    Attributes attributes;
    std::uint64_t at_ms=0;
};
namespace detail {
inline const ktmcore::serialization::Value* field(const ktmcore::serialization::Object& row,int tag) {
    for (const auto& [k,v]:row) if (k==tag) return &v;
    return nullptr;
}
inline std::optional<std::int64_t> number(const ktmcore::serialization::Object& row,int tag) {
    if (auto v=field(row,tag)) if (auto n=std::get_if<std::int64_t>(&v->data)) return *n;
    return {};
}
inline std::optional<bool> flag(const ktmcore::serialization::Object& row,int tag) {
    if (auto v=field(row,tag)) if (auto b=std::get_if<bool>(&v->data)) return *b;
    return {};
}
} // namespace detail

// Borrowed ktmcore World state: the caller must hold the same lease/generation
// and use a fresh CoreStateView. Explicit event times prevent a cached field
// from being mistaken for a newly confirmed server operation.
[[nodiscard]] inline Snapshot from_core(const contracts::CoreStateView& view,
        std::uint64_t faction_event_ms,std::uint64_t skill_event_ms,
        std::optional<AttributeEvent> attribute_event={},bool reloaded=false) {
    Snapshot out;
    out.session=view.session;
    out.observed_at_ms=view.observed_at_monotonic_ms;
    out.resync_required=view.resync_required;
    if (!view.fresh_for(view.session)) return out;
    const auto& role=view.server_state->character.role;
    if (role.number(1)!=view.session.role_id || role.number(5)<=0) {
        out.resync_required=true;
        return out;
    }
    out.role_loaded=true;
    out.reloaded_from_server=reloaded;
    out.level=int(role.number(5));
    out.experience=role.number(9);
    out.faction=view.joined_faction();
    out.route=int(role.number(45));
    out.faction_event_at_ms=faction_event_ms<=out.observed_at_ms?faction_event_ms:0;

    const auto& fields=role.fields;
    auto points=detail::number(fields,49);
    const auto* raw=detail::field(fields,28);
    const auto* list=raw?std::get_if<ktmcore::serialization::List>(&raw->data):nullptr;
    if (points && *points>=0 && *points<=INT32_MAX && list) {
        out.skill_points=int(*points);
        out.skills_loaded=true;
        out.skill_event_at_ms=skill_event_ms<=out.observed_at_ms?skill_event_ms:0;
        for (const auto& entry:*list) {
            auto row=std::get_if<ktmcore::serialization::Object>(&entry.data);
            if (!row) {out.skills_loaded=false;break;}
            auto id=detail::number(*row,2),lvl=detail::number(*row,3),lent=detail::number(*row,9),bonus=detail::number(*row,6);
            // ProtoBuf omits a false bool; absent CanStudy is false, not a decode error.
            const auto allowed=detail::flag(*row,7).value_or(false);
            if (!id || *id<=0 || *id>INT32_MAX || !lvl || *lvl<0 || *lvl>INT32_MAX ||
                (bonus && (*bonus<0 || *bonus>INT32_MAX))) {
                out.skills_loaded=false;break;
            }
            out.skills.push_back(Skill{int(*id),int(std::max<std::int64_t>(*lvl-lent.value_or(0),0)),int(bonus.value_or(0)),allowed});
        }
        if (!out.skills_loaded) {
            out.skill_points.reset();out.skills.clear();out.skill_event_at_ms=0;
        }
    }
    if (attribute_event && contracts::same_authority(attribute_event->session,view.session) &&
        attribute_event->at_ms>0 && attribute_event->at_ms<=out.observed_at_ms &&
        attribute_event->attributes.remaining>=0) {
        out.attributes=attribute_event->attributes;
        out.attribute_event_at_ms=attribute_event->at_ms;
    }
    return out;
}
} // namespace ktmbot::gameplay::progression
