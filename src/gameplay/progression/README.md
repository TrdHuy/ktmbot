# B3 — Faction/route/build/skills/progression (feature-owned slice)

**Source:** Owner-approved `ktmbot/docs/architecture.md` (untouched) and
`docs/coordination-B.md`; `ktmcore` remains the only shared protocol/World
implementation. All catalogs/weights/priorities are inputs, **not seeded bots**.

- `model.hpp` / `core_snapshot.hpp`: read-only role/level/EXP, faction/route,
  server skill list (45000), current points, and externally decoded attributes;
  a reconnected role requires fresh server data. Missing data is **unknown**.
- `build/selection.hpp`: validates the desired faction/branch against the
  GameServer `Config/KT_Faction/Faction.xml` catalog and content SHA, and
  routes faction entry through **B2 quest/NPC** only, gated by a
  session-bound NPC/quest evidence token. The first valid 45001
  skill allocation can select a branch; no fake join-faction wire command.
- `build/attributes.hpp`: configurable nonnegative attribute ratios and a
  spending cap derived solely from confirmed unallocated potential.
- `skills/core_plan.hpp`: reuses **ktmcore `SkillTree`**, the server-observed
  skill list and points, then constructs **ktmcore `PlayAction::distribute`
  (45001)** or **ktmcore `Outgoing::allocate` (516)**. Server validates again.
- `journal.hpp`: one side-effecting action per role/session, lease/policy/queue
  fencing from B0, no optimistic mutation, no claiming ACK alone as success.
  Distinct skill (45000 + branch/remaining), attribute (516 success + server
  attribute report), and faction (50003) postconditions. Disconnection ->
  **indeterminate**; reconnect requires actual server role load + relevant
  snapshots and **never replays blindly**. Old authority is not forged into a
  new-generation `ProtocolOutcome`.
- `BuildReadModel` exports immutable observed route/element/physical/skills
  to **B1/B4** with shared B0 `SessionIdentity`. It does not predict power,
  damage, equipment eligibility or invent learned skills.

## Unresolved integration gates

1. **Chat 0** must route real 50003, 45000, 516 and
   `CMD_KT_ROLE_ATRIBUTES` through the existing ktmcore `World`/worker;
   supply exact event timestamps & authoritative attribute report, not a
   cached/default snapshot. B3 cannot edit parent/protocol/worker paths.
2. **Chat 0/config source** must supply the exact Faction.xml content and SHA
   from the QA server assets; a catalog without verified SHA is blocked.
   Skill definition data (`Spells`) must come from the same deployed config.
3. **B2** must provide an authoritative quest/NPC eligibility and execution
   path for `JoinFaction`; B3 does not claim to join a faction by packet.
4. **Chat 0** owns CMake/CI wiring for `tests/gameplay/b3_rules.cpp` and
   `tests/gameplay/b3_core.cpp` and runtime dispatch integration.
5. Real level-1 gameplay progression, B2 faction journey, server persistence
   after reconnect, and B1/B4 gameplay E2E remain **BLOCKED**, not PASS.

Local deterministic test (no ktmcore dependency):

```sh
g++ -std=c++20 -Wall -Wextra -Werror -O2 -I src \
  tests/gameplay/b3_rules.cpp -o /tmp/b3_rules && /tmp/b3_rules
```

`b3_core.cpp` is a separate **ktmcore-linked synthetic contract** test;
requires an actual ktmcore checkout and Chat 0's CMake registration. It is
not a GameServer E2E test.
