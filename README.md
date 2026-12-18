# ktmbot — login PoC (C++20 / ktmcore)

This repository starts with a **headless QA-only login proof of concept**, not a production Bot Manager. The bot uses the latest `ktmcore` C++ library to authenticate through KIEMTHESDK, exchange a GameServer token, create or load a real level-1 character, time-sync and enter the game. No renderer and no Unity/Godot process are required.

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
