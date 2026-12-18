# Section B — Shared contracts and Chat ownership (Chat 0)

**Scope:** coordination/integration boundary only. Source of truth: [EPIC #25](https://github.com/TrdHuy/KiemTheMobile/issues/25) and **Owner-approved** [`docs/architecture.md`](architecture.md). **CRITICAL:** do not edit that ADR or change its architecture without explicit Owner approval. This document does not supersede either source.

## Baseline and contract semantics

- `ktmbot/master` baseline before B0: `e42f5ecd3f36dec6916448e7a48b2a3b21659cff`; `ktmcore/master` inspected: `321cce5f83d01836e6901021b71f4c24019e3dce`. Re-fetch and record **actual** SHAs at each build, never assume these remain latest.
- Shared C++20 headers in `src/contracts/`: `common.hpp` (v1.0/identity), `state.hpp` (borrowed read-only `ktmcore::session::World` view), `protocol.hpp` (intent/outcome), `capability.hpp` (support/evidence/preconditions/result), `worker.hpp` (policy/lease/budget gate). These are neutral metadata/contracts, **not** a new protocol stack, runtime scheduler, gameplay implementation or substitute for ktmcore.
- Always compare `(bot ID, world, role, lease epoch, connection generation)` for action/ACK/state; invalidate observations on reconnect, map resync and ownership loss. `ACK` or packet-send != successful gameplay; require server-observed verified outcome. Lost ACK on side-effect: `indeterminate`, reconcile before retry. The runtime still enforces deadlines, bounded queues, hard deny and fencing.
- Capability support defaults to `not_supported`. A capability is plannable only with `supported` and a linked verifiable evidence record. `partial`/`blocked` cannot become planner-ready by accident. API major version mismatch is incompatible.
- **No runtime integration in B0.** Chat 0 integrates approved feature PRs into parent orchestration/worker through separate changes after review. Local unit/CI CTest of the contracts does not prove gameplay B1–B6.

## Exclusive file ownership during Section B

| Chat | Scope | Files it may edit independently | Depends on |
| --- | --- | --- | --- |
| **Chat 0** | Coordination, neutral shared contracts, parent/runtime integration, CI and issue #25 checklist | `src/contracts/**`, `tests/contracts_test.cpp`, `docs/coordination-B.md`, root `CMakeLists.txt`; cross-cutting parent files `src/worker/**`, `src/protocol/**`, `src/state/**`, `src/manager/**`, `src/persistence/**`, `src/gameplay/` root files and `.github/workflows/**` **only after request/review** | Approved ADR, current `ktmcore` |
| **B1** | Movement, portals, combat, loot | `src/gameplay/movement/**`, `src/gameplay/combat/**`, `src/gameplay/loot/**`, `tests/gameplay/b1_*.cpp` | Contracts + existing `ktmcore` movement/combat |
| **B2** | Quest/NPC interaction/turn-in | `src/gameplay/quest/**`, `src/gameplay/npc/**`, `tests/gameplay/b2_*.cpp` | Contracts; B1 movement interface for travel |
| **B3** | Faction, route, build, skills, progression | `src/gameplay/progression/**`, `src/gameplay/build/**`, `src/gameplay/skills/**`, `tests/gameplay/b3_*.cpp` | Contracts; B2 for quest-based eligibility |
| **B4** | Inventory, shop/trade, craft/enhance/economy | `src/gameplay/inventory/**`, `src/gameplay/economy/**`, `src/gameplay/crafting/**`, `tests/gameplay/b4_*.cpp` | Contracts; B3 build metadata; server reconciliation |
| **B5** | Daily/weekly, activities, instances, PvE/PvP, world events | `src/gameplay/activities/**`, `src/gameplay/pvp/**`, `tests/gameplay/b5_*.cpp` | B1/B2/B3/B4; B6 for team activities |
| **B6** | Social, party, family/guild | `src/social/**`, `tests/social/**` | Contracts; B1 travel/follow, B2 activity context |

`docs/architecture.md`, `AGENTS.md`, `ktmcore/**` and files owned by any other chat are **not shared edit areas**. A feature must not modify another chat's code to make its PR pass. Under `gameplay/` a parent may coordinate its children; child modules never import their parent; no circular deps. Keep feature-specific test fixtures in the owning subtree. If CI wiring needs root `CMakeLists.txt`, use a REQUEST.

## Dependency / parallel work

- **Immediately after B0 merge:** B1, B2 (quest/NPC core without assuming movement completed), B3 (build/skill data and eligibility rules), B4 (inventory/economy data + journal semantics), B6 (social/party protocol and policy) may work in parallel **within their file ownership**, marking unimplemented external calls as blocked rather than inventing functionality.
- **Integration gates:** B2 travel integration awaits B1; B3 faction journey may await B2; B4 equipment assessment awaits B3; B6 follow-leader awaits B1; B5 full activities waits for required B1–B4/B6 capabilities. B5 may inventory/plan coverage before dependencies land, without claiming execution PASS.
- Shared parent wiring and any change to `src/contracts/**` are serialized through Chat 0. A failing dependency should be exposed in the PR as blocked, not bypassed with extra copies or fake successes.

## GitHub-only communication: REQUEST -> DECISION -> PR -> EVIDENCE

ChatGPT Web sessions **do not communicate automatically**. Every chat reads latest `master`, this document and issue #25 at the start of its session. No new child issues unless Owner requests them.

1. Open a feature PR **against latest `ktmbot/master`** containing only owned files. In PR description cite baseline bot/core SHAs, exact changed files, dependency requirements, tests (`ChatGPT workspace` vs `GitHub Actions`), evidence and scope limits.
2. If another module/API, root build files, `ktmcore`, or architecture needs modification, add a top-level comment to [EPIC #25](https://github.com/TrdHuy/KiemTheMobile/issues/25) using:

   `[REQUEST][B<n> -> Chat 0 / B<m> / Owner]` plus PR permalink, source SHA, file/path & API needed, justification, expected behavior, affected tests and whether work is blocked. **Do not edit the other owner's files.** For an ADR change, route to **Owner** and stop until explicit approval.
3. Receiving chat reads issue/PR comments on its **next turn**, responds `[DECISION][request permalink]` with approved/rejected/deferred and a PR/commit link if it implements a change. Requester rebases on the merged SHA; no unapproved copy/paste workaround.
4. Post `[EVIDENCE][B<n>]` to issue #25 with source/core/server/config SHAs, command/test, environment, exit code, expected/actual, artifact/run URLs and limitations. **Only Chat 0 updates the checkbox text on issue #25**, and only after full acceptance; PR/CI green alone is not gameplay success.
5. Chat 0 reviews diff/file ownership and cross-consumer `ktmcore` compatibility, runs available local tests and GitHub Actions, then merges only green, in-scope PRs. A chat may not infer other chats saw the request: comment permalinks are the handoff.
