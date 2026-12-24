# B6 — rule-based social capability (feature notes, not an ADR)

Scope restricted to src/social/** and tests/social/** per docs/coordination-B.md.
**Never change docs/architecture.md or parent/other-chat files in this PR.**

## Source-aligned protocol

Source checked:
- ktmbot/master baseline 72accf346aa45982e9e068dd8ec3ae03cbcf0ecc.
- ktmcore/master 321cce5f83d01836e6901021b71f4c24019e3dce.
- KiemTheMobile.GameServer/dev_v0.1 c0f5a92badd433269465bfd04811f2927a934676.
- KiemTheMobile.Client/dev_v0.1 67914e664ec805c9083f71f6ee1431f7478e4325.

Do not duplicate serialization or authoritative game rules. Use ktmcore::protocol::team_request,
ktmcore::session::Outgoing::chat, ktmcore::protocol::Family/Guild and
ktmcore::session::World::team/character role state. Commands:
159 chat, 50017 party create, 50016 invite, 50027 request,
50018 accept or leader approve, 50025 leave, 50083 family apply,
50091 family quit, 50117/50119 guild response, 50121 guild quit (50112 là giải tán bang, không bao giờ gửi).
All outbound actions must be validated again at worker dispatch against the
current SessionIdentity/owner lease/generation and time budget.

GameServer map permissions are independent AllowCreateTeam / AllowInviteToTeam /
AllowJoinTeam / AllowLeaveTeam; these are not derived from the team packet.
MapPermissions must come from version-checked, readonly GameServer map/config knowledge.
std::nullopt means unknown -> reject the action. Team capacity is a version-checked
GameServer value (MaxTeamSize); never infer it from packet shape. Chat channels from
GameServer ChatChannel: guild 2, family 3, team 4, near 5, faction 6, private 7,
world 8. World chat level >=20. Actual cooldown/ban/item/route/GM rules remain
server enforced: static policy must not claim these checks are complete. Default
policy is disabled; no hidden numeric defaults or LLM path. Use effective_config.

## Integration API

- Instantiate Engine per bot with validated effective policy and configured ChatRule rows.
  No LLM, independent OS thread/process or background task is created.
- Feed read_party(World) from a fresh ktmcore World for team membership/leader movement,
  and read_party(TeamSnapshot) for server-side applicants from 50027. Consume the
  pending TeamSnapshot once in the owning session (do not discard unsolicited events).
- Use read_inbound_chat only on network-received command 159 frames and a matching
  ktmcore Schema; never interpret an outgoing frame as a received human message.
- Engine.chat/party/group/follow are pure planner decisions except bounded per-bot
  chat cooldown and group commitment. They do not send packets. Use core_adapter.hpp
  to translate eligible intents to real ktmcore-encoded frames.
- Engine.follow returns a leader coordinate for B1 to path to, **not** a teleport,
  move command or permission to cross maps. Cross-map follow is blocked pending B1.
- Store Engine::commitment in BotStore via Chat 0 worker integration; restore on reconnect
  and clear only after explicit goal release/reconciliation. A new event must not
  automatically cause leave.
- Never consider socket write or ACK a success. Use reconcile_party/reconcile_group
  with a newer authoritative GameServer projection. Lost ACK on side-effect =>
  indeterminate, reconcile; **no blind retry**. Journal, timeout, correlation,
  deduplication and persistence are Chat 0 runtime responsibilities.

## Verification and acceptance status

Direct ChatGPT workspace run:
  bash src/gameplay/social/tests/run_engine.sh
  C++20 local in-process two-bot state simulation; pass/fail is a *unit simulation*,
  not a network E2E and not a proof of client visibility.

Owned CTest targets for Chat 0 to wire in root CMake:
  add_subdirectory(tests/social)
  ctest -R '^b6_social_'
The ktmcore adapter test requires the pinned core to compile and link.

**BLOCKED / NOT DONE**
- Parent worker event dispatch, sending, journal, persistent social history/commitment,
  and real state refresh: Chat 0 ownership; request through issue #25.
- B1 actual follow movement/portal and B2 group activity context: dependency.
- Full family/guild membership/admission/permissions and live cross-bot gameplay
  verification require QA GameServer/config and worker integration; only guarded
  helpers exist. Guild invitations require separate eligibility checks in ktmcore
  and observed GameServer role updates before claiming success.
- Live GameServer tests with at least two independently authenticated level-1 bots,
  and human-client receipt of messages/team invites, same-party visibility, joining
  and shared activity: **NO EVIDENCE YET**. Never mark this B6 complete without it.
- No source SHA or artifact should be described as tested unless it was actually used.

Conservative capability support: planner must keep B6 not_supported/partial
until the worker + protocol adapter have actual gameplay evidence, and only
Chat 0 can elevate support and tick ticket #25 after acceptance.
