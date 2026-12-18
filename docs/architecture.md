> **CRITICAL — KIẾN TRÚC ĐÃ ĐƯỢC OWNER PHÊ DUYỆT. NGHIÊM CẤM TỰ Ý SỬA FILE NÀY HOẶC THAY ĐỔI CÁC QUYẾT ĐỊNH KIẾN TRÚC BÊN TRONG. MỌI THAY ĐỔI PHẢI XIN PHÉP VÀ ĐƯỢC OWNER CHẤP THUẬN RÕ RÀNG TRƯỚC KHI THỰC HIỆN.**

# KTMBot — Architecture Decision Record (ADR-001)

**Ngày:** 18/12/2026 · **Trạng thái:** Accepted for implementation (EPIC [KiemTheMobile#25](https://github.com/TrdHuy/KiemTheMobile/issues/25)) · **Phạm vi:** C++20 bot runtime, không phải GameServer.

## 1. Quyết định đã chốt

- Một bot = một tài khoản thật + một role/KPlayer thật, xuất phát cấp 1; GameServer quyết định toàn bộ thay đổi gameplay. Không seed tài nguyên, level, kỹ năng hoặc bypass luật.
- Dùng **latest pinned SHA ở mỗi build** của [ktmcore](https://github.com/TrdHuy/ktmcore) làm engine-independent transport/protocol/session/state core. Không dùng engine Godot/Unity và không sao chép implementation protocol sang bot. `ktmcli` là consumer khác, không phải runtime dependency của bot.
- **Bot Manager độc lập** quản lý nhiều bot. Trong một worker **nhiều session trên một event loop** (mỗi session sở hữu network socket, Core WorldLogin/Receiver/Character state, timers/limits). Không có process/thread/LLM riêng cho mỗi bot.
- Dependency chỉ **một chiều**: parent orchestration -> child capability. Trong mỗi category parent được chứa file; child không được import parent. Contracts/DTO chung nằm ở module trung lập. Không có circular imports.
- Mỗi bot có kế hoạch và tính cách độc lập; bot không phải pet điều khiển bởi người thật. AI/LLM tùy chọn chỉ sử dụng thông qua capability allowlist, gameplay không phụ thuộc LLM.

## 2. Ranh giới và trách nhiệm

```text
Operator CLI / Config
        ↓
manager/ [population, placement, admin, health]
        ↓                      policy/ [profiles, validation, resource budget]
worker/ [event-loop, N sessions, admission] ─────────→ per-world/per-bot effective policy
        ↓
protocol/ [socket-adapter, SDK auth, ktmcore WorldLogin/Stream]
        ↓
state/ [game server observed state, ktmcore Character/Population]
        ↓
gameplay/ [planned capabilities: quest/combat/move/social/economy]
        ↓
**GameServer / SDK / GameDB** (authoritative)

Independent cross-cutting packages: persistence/ (identity+goals+lease),
observability/ (bounded metrics+audit), contracts/ (DTOs, schema, API version).
```

`ktmcore` provides packet definitions, serialization, session and game state projections. `ktmbot` only provides platform socket/network IO, event loop, bot-specific decision/goal/policy and lifecycle; never alters authoritative game data. GameServer can accept sessions from game clients and bots identically.

### 2.1 Interfaces (contracts)

| Contract | Inputs | Outputs / invariant |
| --- | --- | --- |
| Session.open | verified account identity, server ID, core protocol version | active socket + unique role ID loaded from server; **no duplicate game session** |
| Session.poll | readable/writable/deadline events | 0..N typed server events, packet ACKs; bounded memory and no silent unsolicited-frame loss |
| Session.tick | monotonic clock, effective policy | validated core heartbeat/action frames; never invent success |
| Session.recover | reason, prior role ID, generation | release old socket; bounded retry+jitter; re-authorize & re-load original role; reject role mismatch |
| State.project | game protocol frame + current state | updated typed `Character`, telemetry or explicit `unsupported`; snapshot authoritative after reconnection |
| Manager.admit | requested bot, pool/world budget | start / defer / reject reason; max online and hard deny enforced |
| Manager.shutdown | configured drain deadline | stop scheduling actions, drain/close all sessions safely, persist intent |
| Capability.execute | request validated against current state/policy | send protocol request; observe server outcome before commit/next state |

### 2.2 Session state machine

`offline → authenticating → selecting-role → entering → online → reconnecting → online`, or `offline / quarantined` on repeated failure. When GameServer disconnects, first close socket; do not reuse `Receiver`, `WorldLogin` auth generation or stale world state. Do not create a new character when resuming. Full worker ownership fencing (lease, epoch) remains **A3/C4**, not proven by A2 PoC.

### 2.3 Inbound dispatch / authoritative state

- All incoming frames must be parsed, including unsolicited commands (e.g., heartbeat `23`, EXP `141`, HP/MP `166`, skill info). A response awaited by login cannot cause unrelated frames to disappear. Bounded queue/stream; overflow is explicit failure, not drop.
- Typed state originates from role snapshot `104`, `ktmcore::state::Character` and known packet contracts; unknown commands are counted but not invented into gameplay state. The `observed` marker means **server provided**, never prediction.
- Core session heartbeat `cmd 23` must use the token returned by Server. Every connection must have distinct Receiver/Token/State. 
- Reconnect invalidates transient map/monster observations and re-syncs authoritative player state; check role ID persisted and heartbeat ACK resumed. Side-effect actions must be reconciled before retry (not in initial login PoC).

## 3. Config, constraints và resource budgets

- Schema versioned, `world → group → bot` overrides, with non-overridable **world hard deny/resource ceilings**. `effective_config` must expose origin of every value; invalid config retains last valid revision.
- Presets Eco, Standard, Social change decision rate, memory/chat/LLM budget but not allowed gameplay logic. LLM off = bot gameplay still functional.
- **Worker pool model:** one process, one event loop and N concurrent sockets per worker. Overheads measured using RSS/PSS/USS & CPU/time separately from GameServer. Per-bot resource budgets are **logical** (queue/bytes/action rate), not kernel RSS guarantees.
- Enforce maximum sessions, queue capacities, deadlines and retry budgets by config. Backpressure should reduce optional AI/planning/chat before heartbeat or live combat. Rescale worker count by measured hardware and server latency, not by every bot requiring a thread.
- Bot lifecycle and credentials are managed by Manager; credentials always provided via secret store/environment, never committed, echoed or logged. World isolation is mandatory.

## 4. Delivery & stages

| Stage | Scope | Acceptance |
| --- | --- | --- |
| A0 | Existing PoC login and Core smoke | [evidence](https://github.com/TrdHuy/KiemTheMobile/issues/25#issuecomment-7844854719) |
| A1 | ADR-001, module boundaries, API, lifecycle/config/ownership contracts | source doc, review; **ticket A1 requires real source contract/code compliance** |
| A2 | continuous packet stream, heartbeat, **typed projection, automatic reconnect** | unit + live GameServer fault-injection, no duplicate role |
| A3 | BotManager lifecycle + **multiple sessions in one process/event-loop**, admissison/config, shutdown; durable lease/fencing for multi worker | live at least 5 concurrent sessions, metrics & crash tests; not one process/bot |
| B* | gameplay goal planners / quest / combat / item / PvP / social | server-side state + real game client QA evidence |
| C* / D* | robust config, quotas, crash recovery, benchmarks | active workloads + repeatable artifacts |

**Allowed verification:** ChatGPT workspace **and/or** GitHub Actions; log explicitly which environment ran, source/config SHA, commands, stdout, exit code, evidence. Github Actions passing build/CTest **does not imply live E2E**.

## 5. Known limitations / assumptions to challenge

- `ktmcore` is a **library**, not socket owner, SDK network client or standalone bot. Host must implement IO correctly and correlate responses.
- A single-process multiplexer has no cross-process lease; further A3/C4 must provide durable worker ownership and fencing before scaling horizontally.
- Full GameServer QA can OOM 4-GiB ChatGPT workspace; **map 6-only QA** tests login/session/projection but not world gameplay. No production map config changes.
- Heartbeat-only bot looks online but is **not autonomous**. Do not mark A2/A3/B* complete from login/idle tests.
- For benchmark, count CPU/RAM server-side increments, login workload and real gameplay—not just per-process idle RSS.

## 6. Review rules

- No connection of gameplay child modules back to orchestration parent; no engine dependencies in core/bot.
- Each state transition has test for failure and repeat invocation; no unbounded buffers/loops; no secrets in logs.
- Public protocol/core API changes must be coordinated with ktmcli and tested across consumers; don't fork/reinvent core logic in ktmbot.
- Work on QA only; isolate temporary accounts and state, clean processes and port use after each run. Production deployment remains separate.
