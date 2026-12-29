# ktmbot — C++20 Headless Bot Server (ktmcore)

The repository contains a **working QA Bot Manager and asynchronous pooled worker**, plus the earlier login/pool PoCs. Bots use real KPlayer accounts from level 1, through the latest `ktmcore` C++ library. The runtime does not require Unity/Godot or a renderer. The A foundation is **single-host QA verified**; this does not imply full gameplay automation, cross-host HA or production readiness.

## Bot Manager / async worker (A2/A3)

Phần nền tảng quản trị bền vững và pooled sessions có hai binary mới:
`ktmbot-manager` (SQLite + authenticated loopback admin API) và `ktmbot-worker` (async SDK/curl-multi, TCP poll, multiple KPlayers per process, lease/fencing/reconnect). Xem [runbook tiếng Việt](docs/operation-A.md) để build, chạy QA, điều khiển bot và kiểm thử. File [architecture.md](docs/architecture.md) đã được Owner khóa; mọi thay đổi phải xin phép trước.

Các workload này hiện **chưa tự làm quest/farm/hoạt động**. Không coi session/heartbeat hoặc test map6 là full gameplay.


## Build

Requires CMake >=3.20, C++20, libcurl, OpenSSL, zlib and a **current checkout of `TrdHuy/ktmcore`**. It deliberately does not pin `ktmcli`'s older `ktmcore` submodule.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DKTMCORE_SOURCE_DIR=/absolute/path/to/ktmcore -DBUILD_TESTING=OFF
cmake --build build --parallel 2
```

## Run (isolated QA only)

Bring up the Portable QA GameServer/SDK first. Configure a test account password **outside Git**:

```sh
export KTM_BOT_HOST=127.0.0.1
export KTM_BOT_SDK_PORT=23870
export KTM_BOT_GS_PORT=23011
export KTM_BOT_USER=ktpoc1812
export KTM_BOT_PASSWORD='<QA-password>'
KTM_BOT_REGISTER=1 ./build/ktmbot-login-poc  # create an account and a level-1 role
KTM_BOT_REGISTER=0 ./build/ktmbot-login-poc  # login again to the same role
```

A successful run prints `ktmcore-bot-login=PASS`, role ID, level and map. The code does not store credentials; it deliberately uses isolated QA registration settings and should not be connected to production. Do not log or upload raw SDK/GS session tokens.

## ChatGPT workspace 4-GiB resource workaround

A complete QA GameServer requires more memory than the 4-GiB workspace used for the first PoC. To test the **login path only**, modify the extracted *throwaway QA bundle* to load the starter village, map 6, with `python3 scripts/qa_map6.py /path/to/extracted/kiemthe-qa`. The script makes a backup and never modifies source repositories. Run the QA server with a bounded .NET heap:

```sh
DOTNET_GCHeapHardLimit=0x58000000 DOTNET_gcServer=0 MALLOC_ARENA_MAX=2 ./kt-qa serve --data-dir /tmp/ktm-qa-state
```

**The map-6-only mode is not a full gameplay test**; it is appropriate only for account/login/role/enter smoke tests. QA also requires an unprivileged OS user (PostgreSQL refuses `initdb` as root).

## Evidence (18 December 2026)

Tested in a ChatGPT Linux workspace with `ktmcore/master` SHA `321cce5f83d01836e6901021b71f4c24019e3dce`: registration/login/verification, token exchange, role creation (`role=200003`, level 1), role load, time sync, play, second C++ login, and an **independent C# QA client** re-login all passed. All observed at map 6, `(7800, 3400)`. The C++ client frame uses `ktmcore::serialization::encode_client_frame` with QA protocol's outbound XOR mask `0x8c`; C++ host owns socket I/O, while session and serialization logic are in `ktmcore`.

This PoC covers a single login session only. Autonomous movement, sessions maintained for long periods, bot pooling and gameplay are **not implemented**.

## A2 slice — Online session heartbeat and event receive (18/12/2026)

The login PoC now supports an *optional bounded online session* after PLAY:

```sh
# On the isolated QA server only. Use the same account and password as before.
KTM_BOT_REGISTER=0 KTM_BOT_ONLINE_SECONDS=75 KTM_BOT_MIN_HEARTBEATS=2 \
  ./build/ktmbot-login-poc
```

`KTM_BOT_ONLINE_SECONDS` defaults to **2 seconds** for the original login smoke and
must be between 0 and 600 seconds. The bot polls its TCP connection in short
intervals, decodes server frames using `ktmcore::serialization::ServerFrameReader`,
accounts for all unsolicited frames, and generates/receives heartbeat **command 23**
using `ktmcore::session::Pulse` and the authentication token provided at game
login. A `KTM_BOT_MIN_HEARTBEATS` threshold makes the command fail if too few
heartbeats were exchanged. Disconnect/protocol errors also fail the run.

On completion, the program prints `online-session=PASS`, heartbeat counts, frame
count and a per-command histogram. Run `ctest --test-dir build --output-on-failure`
for a deterministic session-monitor unit test (includes heartbeat scheduling,
unsolicited packet delivery and explicit server rejection).

**Not yet supported:** persistent daemon lifecycle, reconnection while online,
typed game-state projection, pathfinding, quests, gameplay AI or pooled multi-bot
workers. The online-session histogram is not itself a gameplay state model.

## A1–A3 work-in-progress: projection, reconnect, one-process session pool (18/12/2026)

This is a **QA implementation slice**, not a production Bot Manager. Read
[`docs/architecture.md`](docs/architecture.md) for the approved architecture,
module contracts, failure isolation, resource design and acceptance gates.

The existing `ktmbot-login-poc` binary remains available and preserves the
legacy single-session login smoke interface. A second executable,
**`ktmbot-pool-poc`**, multiplexes multiple independent bot sockets, `WorldLogin`
instances, heartbeat timers and observed `ktmcore::session::World` projections
on **one OS thread** using `poll()`.

```sh
# Build both executables and all deterministic tests against latest ktmcore.
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DKTMCORE_SOURCE_DIR=/path/to/ktmcore -DBUILD_TESTING=ON
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure

# 5 new bot accounts + real level-1 characters, share one Linux process.
# Use ONLY an isolated QA GameServer with appropriate map/config data.
export KTM_BOT_PASSWORD='your-test-secret'  # never commit or log this
KTM_BOT_REGISTER=1 KTM_BOT_COUNT=5 KTM_BOT_MAX_SESSIONS=8 \
  KTM_BOT_ONLINE_SECONDS=25 KTM_BOT_MIN_HEARTBEATS=1 \
  ./build/ktmbot-pool-poc

# Controlled reconnect test against the same accounts. For N>1 the
# `KTM_BOT_USER` prefix is automatically suffixed 00, 01, ...
# when KTM_BOT_COUNT > 1. With COUNT=1 supply the exact role account.
KTM_BOT_REGISTER=0 KTM_BOT_USER=ktqa123400 KTM_BOT_COUNT=1 \
  KTM_BOT_ONLINE_SECONDS=44 KTM_BOT_TEST_DISCONNECT_AFTER_SECONDS=8 \
  KTM_BOT_RECONNECT_BUDGET=3 KTM_BOT_MIN_HEARTBEATS=1 \
  ./build/ktmbot-pool-poc
```

Runtime knobs: `KTM_BOT_COUNT` (default 1), `KTM_BOT_MAX_SESSIONS` (default
8, min 1 max 1024), `KTM_BOT_ONLINE_SECONDS` (1..600),
`KTM_BOT_RECONNECT_BUDGET` (0..6),
`KTM_BOT_TEST_DISCONNECT_AFTER_SECONDS` (0..120, QA only),
`KTM_BOT_MIN_HEARTBEATS` (0..10), `KTM_BOT_HOST`, `KTM_BOT_SDK_PORT`,
`KTM_BOT_GS_PORT`, `KTM_BOT_USER`, `KTM_BOT_REGISTER`. Variables are for QA,
not a production dynamic world/group/bot configuration policy.

**E2E outcomes (QA map 6 only, 4 GiB ChatGPT workspace):**

- Five distinct KPlayer roles, **5/5 logins and heartbeat ACKs**, 1,488 received
  frames in a 29-second run; **one OS thread**, peak RSS ~8.51 MiB for all five
  sessions combined (server memory is separate). These are **idle/login**
  workloads, not production capacity or active gameplay throughput.
- Forced socket close after 8 seconds, automatic reauthentication and restore
  of the **original role ID**. Subsequent server heartbeat ACK arrived; total
  44-second QA run finished `bot-pool=PASS`, `recoveries=1`.
- Core `World` projects typed fields from authoritative role snapshot + known
  commands: EXP/level (141), HP/MP (166), relocations (161), death (183).
  Other packets are still received and counted; unsupported event formats are
  **not guessed** into gameplay state. Reconnect rebuilds state from server
  instead of reusing stale projections.

**Since this historical PoC:** `ktmbot-manager` and `ktmbot-worker` now provide
an authenticated single-host BotStore, hierarchical config, durable lease/epochs,
multiple headless sessions in one nonblocking event loop, SDK `curl_multi`
authentication, map/quest/inventory/team event projection and crash recovery.
Consult [`docs/operation-A.md`](docs/operation-A.md) and the newest evidence on
[KiemTheMobile #25](https://github.com/TrdHuy/KiemTheMobile/issues/25).
**Still not gameplay:** no autonomous quests, farming, combat/build planning or
full 195-map QA; multi-host HA is not claimed by these tests.

## License

All rights reserved. This repository is public for viewing only. No use, copying, modification or distribution is allowed without prior written permission. See [LICENSE](LICENSE).
