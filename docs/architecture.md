> **CRITICAL — KIẾN TRÚC ĐÃ ĐƯỢC OWNER PHÊ DUYỆT. NGHIÊM CẤM TỰ Ý SỬA FILE NÀY HOẶC THAY ĐỔI CÁC QUYẾT ĐỊNH KIẾN TRÚC BÊN TRONG. MỌI THAY ĐỔI PHẢI XIN PHÉP VÀ ĐƯỢC OWNER CHẤP THUẬN RÕ RÀNG TRƯỚC KHI THỰC HIỆN.**

# KTMBot — Architecture Decision Record (ADR-001)

**Ngày:** 18/12/2026, bổ sung 22/12/2026 (§1.1, §7–§9), 23/12/2026 (§8 thư viện `libs/` độc lập hoàn toàn, §8.1 cổng CI kiến trúc) · **Trạng thái:** Accepted for implementation (EPIC [KiemTheMobile#25](https://github.com/TrdHuy/KiemTheMobile/issues/25)) · **Phạm vi:** C++20 bot runtime, không phải GameServer.

## 1. Quyết định đã chốt

- Một bot = một tài khoản thật + một role/KPlayer thật, xuất phát cấp 1; GameServer quyết định toàn bộ thay đổi gameplay. Không seed tài nguyên, level, kỹ năng hoặc bypass luật.
- Dùng **latest pinned SHA ở mỗi build** của [ktmcore](https://github.com/TrdHuy/ktmcore) làm engine-independent transport/protocol/session/state core. Không dùng engine Godot/Unity và không sao chép implementation protocol sang bot. `ktmcli` là consumer khác, không phải runtime dependency của bot.
- **Bot Manager độc lập** quản lý nhiều bot. Trong một worker **nhiều session trên một event loop** (mỗi session sở hữu network socket, Core WorldLogin/Receiver/Character state, timers/limits). Không có process/thread riêng cho mỗi bot.
- Dependency chỉ **một chiều**: parent orchestration -> child capability. Trong mỗi category parent được chứa file; child không được import parent. Contracts/DTO chung nằm ở module trung lập. Không có circular imports.
- Mỗi bot có kế hoạch và tính cách độc lập; bot không phải pet điều khiển bởi người thật. **Không dùng LLM/AI** (xem §1.1): mọi quyết định của bot là luật và script chạy theo cấu hình.

## 1.1 Quyết định bổ sung — 22/12/2026

Owner chốt ngày 22/12/2026, thay thế mọi chỗ trong tài liệu này còn nhắc tới LLM hoặc AI:

1. **Không dùng LLM/AI để điều khiển bot.** Toàn bộ hành vi là luật, script và công cụ chạy theo cấu hình. Chat (nếu có) cũng theo luật. Không có đường gọi LLM nào trong runtime.
2. **Phát triển hướng dữ liệu (data-driven)**, chi tiết ở §7.
3. **Modular monolith phân cấp, contract-first**: mọi folder trong `src/` là một module có `contract/` và `AGENTS.md` riêng, chi tiết ở §8–§9.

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

`offline → authenticating → selecting-role → entering → online ⇄ changing-map (123 → 106 → 124, cùng socket) → ended`. Contract "luôn ở trong game" (owner chốt 24/12/2026): bot ở trong game như client thật và **không bao giờ tự đăng nhập lại**; phiên kết thúc (người vận hành tắt bot, mất kết nối thật, server đóng, đăng nhập lỗi) thì kết nối ở `ended` và bot chờ người vận hành tắt rồi bật lại trên dashboard (`libs/gametypes/src/contract/connection.hpp`). When GameServer disconnects, first close socket; do not reuse `Receiver`, `WorldLogin` auth generation or stale world state. Do not create a new character when resuming. Full worker ownership fencing (lease, epoch) remains **A3/C4**, not proven by A2 PoC.

### 2.3 Inbound dispatch / authoritative state

- All incoming frames must be parsed, including unsolicited commands (e.g., heartbeat `23`, EXP `141`, HP/MP `166`, skill info). A response awaited by login cannot cause unrelated frames to disappear. Bounded queue/stream; overflow is explicit failure, not drop.
- Typed state originates from role snapshot `104`, `ktmcore::state::Character` and known packet contracts; unknown commands are counted but not invented into gameplay state. The `observed` marker means **server provided**, never prediction.
- Core session heartbeat `cmd 23` must use the token returned by Server. Every connection must have distinct Receiver/Token/State. 
- Reconnect invalidates transient map/monster observations and re-syncs authoritative player state; check role ID persisted and heartbeat ACK resumed. Side-effect actions must be reconciled before retry (not in initial login PoC).

## 3. Config, constraints và resource budgets

- Schema versioned, `world → group → bot` overrides, with non-overridable **world hard deny/resource ceilings**. `effective_config` must expose origin of every value; invalid config retains last valid revision.
- Presets Eco, Standard, Social change decision rate, memory/chat budget but not allowed gameplay logic. No LLM is used (§1.1).
- **Worker pool model:** one process, one event loop and N concurrent sockets per worker. Overheads measured using RSS/PSS/USS & CPU/time separately from GameServer. Per-bot resource budgets are **logical** (queue/bytes/action rate), not kernel RSS guarantees.
- Enforce maximum sessions, queue capacities, deadlines and retry budgets by config. Backpressure should reduce optional planning/chat before heartbeat or live combat. Rescale worker count by measured hardware and server latency, not by every bot requiring a thread.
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

## 7. Phát triển hướng dữ liệu (data-driven)

- Nhiệm vụ, hoạt động, NPC, map, cổng, quái, cửa hàng và vật phẩm lấy từ **cấu hình của game** (ví dụ `KT_Task/SystemTasks.xml`) lúc chạy. Không viết code riêng cho từng nhiệm vụ, NPC hay map.
- Code viết theo **loại**, mỗi loại một lần: mỗi loại mục tiêu nhiệm vụ của server (`TaskTypes` của GameServer), mỗi loại hoạt động, mỗi loại thao tác. Nhiệm vụ mới cùng loại chạy được mà không thêm code.
- Gặp loại chưa hỗ trợ thì bot dừng và báo rõ "chưa hỗ trợ loại X"; không đoán.
- Hành vi của người vận hành (bật tắt hoạt động, thứ tự ưu tiên, thức ăn, bình, hồi sinh, giới hạn chi) là cấu hình theo `world → group → bot` (§3), không viết cứng trong code.
- Danh sách duyệt tay (map, quái, cửa hàng được phép) chỉ là giới hạn an toàn tùy chọn trong cấu hình; bot không được phụ thuộc vào dữ liệu do script test sinh ra để chơi được.

## 8. Modular monolith phân cấp, contract-first

**Mọi folder trong `src/`, ở mọi cấp, là một module**, trừ chính các folder `contract/`. Mỗi module gồm:

```text
<module>/
  AGENTS.md      module làm gì, contract cung cấp và contract dùng, cách build/test riêng, điều cấm
  contract/      chỉ interface và kiểu dữ liệu module cung cấp cho cha; không có logic
  tests/         test riêng của module, mock các module con qua contract của chúng
  ...            cài đặt bên trong, file lắp ráp và các module con
```

Ngoài `src/` là `app/`: mỗi chương trình (`ktmbot-worker`, `ktmbot-manager`) có một file `main` chỉ gọi hàm trong `src/contract/app.hpp`. Trong `src/` không có hàm `main`.

Ngoài `src/` còn có `libs/`: mỗi thư viện dùng chung là một khối **độc lập hoàn toàn**, có cấu trúc y hệt `src/`. Thư viện không dùng thư viện khác và không biết gì về `src/`:

```text
libs/<tên>/          ví dụ libs/gametypes, libs/gamedata, libs/store, libs/combat
  CMakeLists.txt     một target ktmbot_lib_<tên>; chỉ src/contract/ là public
  src/               cùng cấu trúc và cùng quy tắc với src/ của dự án
    AGENTS.md        thư viện làm gì, contract cung cấp, điều cấm
    contract/        API public duy nhất của thư viện
    tests/
    ...              cài đặt, file lắp ráp và các module con của thư viện
```

Thư viện là nơi đặt kiểu dữ liệu, interface và logic dùng chung cho nhiều module (ví dụ kiểu `GameData`, bộ đọc config server, lưới đường đi). Module trong `src/` dùng thư viện, còn thư viện không biết gì về `src/`.

Quy tắc:

1. **Phụ thuộc một chiều.** Module cha chỉ dùng `contract/` của module con trực tiếp. Module con không biết cha và mọi tổ tiên: không include gì của cha, kể cả `contract/` của cha. Hai module anh em không gọi nhau trực tiếp; cha nối chúng.
2. **Chỉ thấy contract.** Bên ngoài một module chỉ được include `contract/` của nó, không include phần cài đặt bên trong. Một file trong module M chỉ được include:
   - file của chính M (không tính phần bên trong module con);
   - `contract/` của module con trực tiếp của M;
   - `src/contract/` của một thư viện trong `libs/` (quy tắc 9);
   - header ngoài repo (ktmcore, thư viện chuẩn).

   File trong `contract/` chỉ include `contract/` khác hoặc header ngoài repo. Include tới file trong repo phải viết bằng đường tương đối, để cổng CI kiểm được.
3. **Ép bằng build và CI.** Mỗi module là một target CMake: `contract/` là phần public, phần cài đặt là private. Include sai ranh giới thì build hỏng. Cổng CI kiến trúc (§8.1) kiểm lại toàn bộ quy tắc trên mọi module của `src/` và `libs/`, không phụ thuộc trạng thái chuyển của module.
4. **Ai dựng ai.** Module cha tạo module con qua hàm khai báo trong `contract/` của con (ví dụ `make_quest_engine(config)`).
5. **Kiểu dữ liệu dùng chung** cho nhiều module đặt trong một thư viện ở `libs/`, không đặt ở `contract/` của tổ tiên. Port chỉ một module cần thì module đó tự khai báo trong `contract/` của nó (quy tắc 8). `src/contract/` chỉ chứa những gì `src` cung cấp cho `app/` và test (`run_worker`, `run_manager`).
6. **Module không cần thiết thì gộp.** Folder quá nhỏ, không có gì đáng khai báo trong contract, thì gộp vào cha thay vì tách riêng.
7. **Test trong từng module** (`<module>/tests/`), độc lập, mock module con theo contract. Test liên module và test với server thật vẫn nằm ở `tests/` gốc.
8. **Cha nối anh em bằng file lắp ráp.** Việc dựng và nối các module con nằm trong một file lắp ráp (composition root) đặt ngay trong folder cha, ví dụ `src/worker_app.cpp` cài đặt `run_worker`. Đây là nơi duy nhất thấy contract của cả hai module anh em.
   - Module con cần đưa dữ liệu hoặc gọi ra ngoài thì tự khai báo port trong `contract/` của chính nó (ví dụ worker khai báo "bên nhận khung"), hoặc dùng interface trong một thư viện khi nhiều module cùng dùng (quy tắc 5). Nó không include `contract/` của anh em hay của tổ tiên.
   - File lắp ráp chuyển cài đặt của anh em này thành port của anh em kia (adapter), rồi đưa vào lúc dựng. Bỏ hoặc thay một module con chỉ sửa file lắp ráp.
9. **Thư viện độc lập hoàn toàn.** Thư viện trong `libs/` theo đúng quy tắc 1–8 bên trong nó.
   - Thư viện không include bất cứ gì trong `src/`, `app/` hay thư viện khác trong `libs/`. Ngoài chính nó, thư viện chỉ dùng ktmcore và thư viện chuẩn.
   - Target CMake của thư viện không link target của thư viện khác.
   - Hai thư viện cần chung một kiểu dữ liệu thì gộp làm một thư viện. Nếu không muốn gộp, mỗi thư viện tự khai báo kiểu của mình, và module trong `src/` dùng cả hai sẽ tự chuyển đổi giữa hai kiểu.
   - Module bất kỳ trong `src/` được dùng `src/contract/` của mọi thư viện mà không cần cha nối.
   - Thư viện là khối nhiều module dùng; đặt logic vào thư viện khi ít nhất hai module ở hai nhánh khác nhau cùng cần, nếu không thì để trong module.

### 8.1 Cổng CI kiến trúc

Test `architecture_gate` trong CTest chạy ở mọi PR và push. Nó kiểm:

1. Include theo quy tắc 1, 2, 9 trên mọi file `.hpp`, `.cpp`, `.h` của `src/` và `libs/`, kể cả include viết không theo đường tương đối. File trong một thư viện include bất kỳ file nào của thư viện khác là lỗi.
2. Mỗi folder trong `src/` và `libs/<tên>/src/` (trừ `contract/`, `tests/` và folder bên trong chúng) có `AGENTS.md`, `contract/`, `tests/`.
3. Không có hàm `main` trong `src/` và `libs/`, ngoài `tests/`.
4. `CMakeLists.txt` không công khai (`PUBLIC`, `INTERFACE`) thư mục nào ngoài `contract/` của module hoặc thư viện.
5. `CMakeLists.txt` của thư viện không link target của thư viện khác (`ktmbot_lib_*`) hay của module trong `src/`.

Vi phạm có sẵn lúc bật cổng được ghi trong `tests/architecture_baseline.txt`. Cổng hỏng khi có vi phạm không nằm trong danh sách, và cả khi danh sách còn dòng đã hết vi phạm. Vì vậy danh sách chỉ được giảm, không thêm dòng mới; thêm dòng là đổi kiến trúc và phải qua owner. PR từ nhánh tích hợp vào `master` chỉ ready khi danh sách rỗng.

Ở PR, CI cảnh báo khi một PR vừa sửa `contract/` vừa sửa phần cài đặt, vì §9 yêu cầu PR contract riêng.

## 9. Agent theo module và quy trình đổi contract

**Phạm vi agent.** Mỗi module, kể cả module của thư viện trong `libs/`, có một agent sở hữu. Agent của một module:

- chỉ sửa file trong module đó (trừ các module con có agent riêng);
- nắm từng module con làm gì qua `AGENTS.md` và `contract/` của con, không cần đọc phần cài đặt bên trong;
- tự sửa phần cài đặt bên trong mà không cần duyệt contract, miễn không đổi `contract/`.

**Đổi contract** (thêm, sửa, xóa interface hoặc kiểu dữ liệu trong bất kỳ `contract/` nào):

1. Agent điều phối soạn thay đổi và mở **PR riêng chỉ chứa contract**: chỉ sửa file trong `contract/`, `AGENTS.md` liên quan, và **test của contract** mô tả hành vi mong đợi. Test này là tiêu chí xong của các module phải cài đặt.
2. **Owner duyệt** PR contract. Chưa duyệt thì không module nào bắt đầu cài đặt theo contract mới.
3. PR contract được merge vào **nhánh tích hợp** của đợt thay đổi, không merge thẳng vào `master`.
4. Agent điều phối chia việc: mỗi module bị ảnh hưởng giao cho đúng agent sở hữu module đó. Mỗi agent dùng worktree, nhánh và PR riêng nhắm vào nhánh tích hợp.
5. Agent của module phát hiện contract sai hoặc thiếu thì dừng và báo agent điều phối; không tự sửa contract. Việc sửa đi lại từ bước 1.
6. Đủ các module và toàn bộ test đạt thì agent điều phối mở PR từ nhánh tích hợp vào `master` để owner merge.

