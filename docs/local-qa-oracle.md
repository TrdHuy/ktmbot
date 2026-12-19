# Local QA: independent GameDB assertions

This is a test-only supplement to protocol and reconnect verification. It does
not change `architecture.md`, provide a gameplay API, or let the bot use GameDB.

## Scope and isolation

- Run only against a fresh isolated Portable Linux QA backend on loopback.
  Record its component commits, resource manifest and any reduced fixture.
  A development fixture or older backend is not source-parity acceptance.
- The worker still creates and drives a level-1 KPlayer through the normal
  SDK/GameServer protocol. No role, XP, task or inventory rows are seeded or
  modified by the QA harness.
- Python QA uses a dedicated `ktm_qa_oracle`@`127.0.0.1` identity with only
  `SELECT` on `ktgamedb.t_roles`, `t_tasks`, `t_taskslog`, `t_goods`. It checks
  the effective identity and grants before querying. Credentials remain in a
  private 0600 connection file; do not commit that file, passwords, or the
  backend's private data directory. The harness does not pass the oracle
  config, password or observations to Manager/Worker. This is least-privilege
  separation in local QA, not an OS sandbox between same-user processes.
- `provision_gamedb_oracle.py` is a setup helper, not a runtime component. In
  the isolated QA database launcher, after importing the fresh schema and
  before starting GameDBServer, import `provision` from the bot's `tests/`
  directory and call `provision(ROOT, port, password, data_root)` with the
  launcher's ephemeral root credential and its private QA state directory.
  The helper grants only the four table-level SELECT permissions and creates
  `gamedb-oracle-connection.json` in that directory. Never call it on a shared
  or production database. No schema/gameplay data is changed by this helper.

## Run

Build/test locally first, with the exact core source under review:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS_DEBUG='-O0 -g0' -DKTMCORE_SOURCE_DIR=../ktmcore
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

Use the normal isolated QA launcher to start the backend. Supply the ordinary
QA account password in `KTM_BOT_PASSWORD` via your local secret setup. Then:

```sh
python tests/integration_b_local.py \
  --bundle /path/to/isolated/kiemthe-qa \
  --manager build/ktmbot-manager --worker build/ktmbot-worker \
  --scenario mainline --count 16 --timeout 500 \
  --db-oracle /private/qa/state/gamedb-oracle-connection.json \
  --evidence /path/to/new/evidence-directory
```

Add `--development-fixture` only for an explicitly identified reduced/older
backend. It always yields `source_parity=False`. `--max-shop-spend` caps the
reviewed bound-silver quest purchase (default 100; isolated QA only).

The harness initially denies the mainline policy, waits for ordinary level-1
login, verifies a stable baseline, then allows the bot to play. It checks
protocol completions, journal receipts and a fresh reconnect. It stops the
bot normally before reading final persisted rows. The expected values come
from the task and level XML and reviewed item/shop source; the oracle checks
all expected task log rows exactly once, completed task records, level/XP,
silver/bound silver and the whole bag's template quantities, including
consumption and purchase cost. Neither worker logs nor ACKs are sufficient
for a DB PASS. MyISAM tables have no transaction snapshot here: require two
identical final reads matching expectations after the role has stopped, with
a bounded timeout. This is not a proof of arbitrary transaction atomicity.

`gamedb-before.json`, `gamedb-oracle.json`, worker/manager logs and source/
binary/config hashes are evidence. A failed run can write
`gamedb-diagnostic.json` but it is explicitly not PASS. Keep private connection
files and account credentials out of evidence. The oracle currently supports
fixed-reward mainline target types 0/3/4/5/8 only (reviewed item and bound-silver
shop scripts), not B1 combat, faction, arbitrary crafting/trade, activity
rewards, or general B3/B6 assertions. Unsupported cases fail closed.
