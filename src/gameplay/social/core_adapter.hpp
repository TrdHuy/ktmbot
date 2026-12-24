#pragma once

#include "engine.hpp"
#include <ktmcore/protocol/family.hpp>
#include <ktmcore/protocol/guild.hpp>
#include <ktmcore/protocol/social.hpp>
#include <ktmcore/session/outgoing.hpp>
#include <ktmcore/session/world.hpp>

#include <algorithm>
#include <optional>
#include <string>

namespace ktmbot::social {

// The core adapter is the only B6 boundary that understands ktmcore objects.
// Command IDs follow KiemTheMobile.GameServer TCP_SERVER_CMD.txt @ c0f5a92b...
// The payload is ALWAYS constructed by ktmcore, never independently serialized here.
[[nodiscard]] inline PartyView read_party(const ktmcore::session::World& world) {
    PartyView result;
    result.id=world.team.id();
    result.leader=world.team.leader();
    for (const auto& m:world.team.members().rows)
        result.members.push_back({m.id,m.map,m.x,m.y});
    return result;
}

[[nodiscard]] inline PartyView read_party(const ktmcore::protocol::TeamSnapshot& snapshot) {
    PartyView result;
    result.id=snapshot.id;
    result.leader=snapshot.leader;
    for (const auto& m:snapshot.members.rows) result.members.push_back({m.id,m.map,m.x,m.y});
    for (const auto& a:snapshot.applicants.rows) result.applicants.push_back(a.id);
    return result;
}

// The caller must pass a *network-received* server frame; do not use for outgoing frames.
[[nodiscard]] inline std::optional<IncomingChat> read_inbound_chat(
    const ktmcore::serialization::Frame& inbound,
    const ktmcore::serialization::Schema& schema) {
    if (inbound.command != 159) return {};
    const auto data=ktmcore::serialization::decode_message(schema,"sprite_chat",inbound.body,{1,3,4});
    if (!data) return {};
    auto text=[&](int tag)->std::optional<std::string> {
        for (const auto& [id,val]:*data) if (id==tag)
            if (const auto* str=std::get_if<std::string>(&val.data)) return *str;
        return {};
    };
    auto number=[&](int tag)->std::optional<std::int64_t> {
        for (const auto& [id,val]:*data) if (id==tag)
            if (const auto* n=std::get_if<std::int64_t>(&val.data)) return *n;
        return {};
    };
    auto name=text(1),body=text(3);
    auto channel=number(4);
    if (!name || !body || !channel) return {};
    const auto c=static_cast<Channel>(*channel);
    if (!detail::supported_channel(c)) return {};
    return IncomingChat{c,*name,text(2).value_or(""),*body,true};
}

[[nodiscard]] inline std::optional<ktmcore::serialization::Frame> encode_chat(
    const Action& action, const ktmcore::session::Outgoing& core,
    std::string own_name) {
    if (action.kind!=ActionKind::chat || !core.active || core.role!=action.request.session.role_id ||
        !detail::supported_channel(action.channel) ||
        action.message.empty() || own_name.empty()) return {};
    return core.chat(std::move(own_name),action.receiver,action.message,
                     static_cast<std::int64_t>(action.channel));
}

[[nodiscard]] inline std::optional<ktmcore::serialization::Frame> encode_party(
    const Action& action, const ktmcore::session::World& world) {
    using Op=ktmcore::protocol::TeamOp;
    if (!action.request.valid() || action.request.session.role_id<=0) return {};
    Op operation=Op::info;
    std::int32_t command=0;
    switch (action.kind) {
    case ActionKind::party_create: operation=Op::create; command=50017; break;
    case ActionKind::party_invite: operation=Op::invite; command=50016; break;
    case ActionKind::party_accept: operation=Op::accept; command=50018; break;
    case ActionKind::party_request: operation=Op::request; command=50027; break;
    case ActionKind::party_approve: operation=Op::approve; command=50018; break;
    case ActionKind::party_leave: operation=Op::leave; command=50025; break;
    default: return {};
    }
    // Prevent sending a stale accept after any later team invitation arrived.
    if (action.kind==ActionKind::party_accept &&
        (action.invite_serial==0 || world.team.serial()!=action.invite_serial ||
         action.team<0 || action.target<=0)) return {};
    if (action.kind==ActionKind::party_invite || action.kind==ActionKind::party_approve ||
        action.kind==ActionKind::party_leave) {
        if (world.team.id()!=action.team) return {};
    }
    const auto body=ktmcore::protocol::team_request(operation,action.target,action.team);
    return ktmcore::serialization::Frame{command,
        ktmcore::serialization::Bytes(body.begin(),body.end())};
}

[[nodiscard]] inline std::optional<ktmcore::serialization::Frame> encode_family(
    const Action& action, const ktmcore::session::World& world) {
    if (action.request.session.role_id != world.character.role.number(1)) return {};
    const auto& role=world.character.role;
    std::optional<std::string> body;
    std::int32_t command=0;
    if (action.kind==ActionKind::family_join) {
        command=50083;
        body=world.family.join(role.number(1),role.number(8),action.team).body;
    } else if (action.kind==ActionKind::family_leave) {
        command=50091;
        body=world.family.manage({role.number(1),role.number(8),role.number(39)},
                                  ktmcore::protocol::FamilyOp::quit,0,0,true);
    }
    if (!body) return {};
    return ktmcore::serialization::Frame{command,ktmcore::serialization::Bytes(body->begin(),body->end())};
}

[[nodiscard]] inline std::optional<ktmcore::serialization::Frame> encode_guild_reply(
    const Action& action, const ktmcore::session::World& world,
    const ktmcore::protocol::InvitationData& invite, bool accept) {
    if (action.kind!=ActionKind::guild_reply || action.team<=0 ||
        action.request.session.role_id!=world.character.role.number(1) || invite.group!=action.team)
        return {};
    const auto& role=world.character.role;
    const ktmcore::protocol::GuildRole actor{role.number(1),role.number(6),role.number(8),
                                              role.number(38),role.number(39),role.number(7)};
    const auto result=ktmcore::protocol::Guild::answer(actor,invite,accept);
    if (!result.body) return {};
    const auto command=result.op==ktmcore::protocol::GuildOp::accept_recruit?50119:
                       result.op==ktmcore::protocol::GuildOp::accept_application?50117:0;
    if (!command) return {};
    return ktmcore::serialization::Frame{command,
        ktmcore::serialization::Bytes(result.body->begin(),result.body->end())};
}

// Guild quit is explicitly gated and processed by the real core permission check. Rời bang là 50121 thân guildID
// (client KT_TCPHandler_Guild.cs:431-436, server :1486-1595); 50112 là giải tán bang (server :1369-1460).
[[nodiscard]] inline std::optional<ktmcore::serialization::Frame> encode_guild_leave(
    const Action& action, ktmcore::session::World& world) {
    if (action.kind!=ActionKind::guild_leave ||
        action.request.session.role_id!=world.character.role.number(1)) return {};
    const auto& role=world.character.role;
    const ktmcore::protocol::GuildRole actor{role.number(1),role.number(6),role.number(8),
                                              role.number(38),role.number(39),role.number(7)};
    if (actor.guild!=action.team) return {};
    const auto result=world.guild.request(actor,{ktmcore::protocol::GuildOp::quit,0,0,true});
    if (!result.body) return {};
    return ktmcore::serialization::Frame{50121,
        ktmcore::serialization::Bytes(result.body->begin(),result.body->end())};
}

// A second authoritative member snapshot is required; an ACK or empty frame is not success.
[[nodiscard]] inline contracts::ProtocolOutcome reconcile_group(
    const Action& action, const contracts::CoreStateView& latest,
    bool server_observed) {
    contracts::ProtocolOutcome out;
    out.request=action.request;
    out.server_observed=server_observed && latest.fresh_for(action.request.session);
    if (!out.server_observed) {out.phase=contracts::RequestPhase::indeterminate;return out;}
    const auto& r=latest.server_state->character.role;
    const auto family=r.number(8),guild=r.number(6);
    switch (action.kind) {
    case ActionKind::family_join: out.postcondition_verified=family==action.team; break;
    case ActionKind::family_leave: out.postcondition_verified=family<=0; break;
    case ActionKind::guild_reply: out.postcondition_verified=false; break; // Existing membership proves nothing about an invitation reply.
    case ActionKind::guild_leave: out.postcondition_verified=guild<=0; break;
    default: break;
    }
    out.phase=out.postcondition_verified?contracts::RequestPhase::confirmed:
        contracts::RequestPhase::pending;
    return out;
}
} // namespace ktmbot::social
