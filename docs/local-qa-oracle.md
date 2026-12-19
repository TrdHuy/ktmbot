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

For the cross-map case use `--count 17 --timeout 650 --mainline-maps 6,35
--require-portal`. The map list only limits QA knowledge loading; the runtime
chooses a level-eligible portal from the reviewed resources, proves entry on
the same socket and checks a fresh destination snapshot. The oracle checks
persisted map/position against the final NPC location within tolerance.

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
fixed-reward mainline target types 0/3/4/5/8 (reviewed item and bound-silver
shop scripts). An experimental hunt slice adds target types 1/2 only for
reviewed normal monsters with independently verified ordinary money drops,
and a reviewed cost-free basic attack. Quest item rewards/consumption are
checked independently. This slice is not a proof of general B1 combat/loot,
faction, arbitrary crafting/trade, activity rewards or B3/B6 assertions.
Unsupported cases fail closed.

### Experimental continuation of a completed live case

`--resume-oracle /path/to/prior-pass-evidence --count 18 --mainline-maps 6,35
--require-hunt` is for the *same running isolated backend/data state* and
prior successful local run. The QA harness validates the prior PASS and
recomputes its expectation, requires current persisted role data to match
that evidence, and copies the stopped BotStore via SQLite backup (same
identity/role, no live lease and no unresolved intents). The ordinary Manager
API then restarts the same role. `--count` is the total chain length; only
new completions/receipts count for the continuation. It must not be used to
reset DB state, overwrite an account, or bypass an indeterminate receipt.
The source parser enables the narrow hunt only when explicitly reviewed
monster/skill/map metadata matches. `--require-hunt` additionally requires
observed damage and a confirmed kill, not just a skill ACK. Task 117 live
acceptance remains open: the first continuation was correctly rejected as
a fresh level-5 role with no BotStore association, and the second with the
copied stopped store failed to reach NPC 3583 on a fresh position read. No
hunt cast was sent in either failure. Reconcile the unresolved movement
before any retry; do not restore the prior successful snapshot to hide it.



### Cập nhật kiểm chứng combat và tổ đội

- Oracle săn quái chỉ áp dụng cho quái thường, solo, không buff tăng EXP và
  nguồn thưởng thường được kiểm tra riêng. `Exp=0` kích hoạt bảng kinh nghiệm mặc
  định của `MonsterDeadHelper.cs`, không có nghĩa là không nhận EXP. Tính
  EXP từng kill theo level hiện tại, từ receipt cast được server xác nhận,
  không lấy EXP trong GameDB làm expected. Kết quả còn phụ thuộc tính đúng
  của receipt; đây không phải một packet capture độc lập thứ hai.
- Task thu vật phẩm có xác suất rơi cần số vật phẩm thật trong túi và
  turn-in được xác nhận, không suy ra số vật phẩm từ số kill. Oracle đối
  chiếu chính xác phần thưởng, EXP, bạc, task history và túi sau stop.
- Một cast bị từ chối rõ ràng theo precondition đã review được journal là
  `rejected`, có thể refresh session rồi tạo intent mới trong giới hạn
  `hunt-policy.txt`; không gửi lại intent cũ. Mất ACK, receipt mâu thuẫn
  hoặc timeout vẫn `indeterminate` và dừng, không được bỏ qua.
- Ca `--scenario party --team-capacity 6 --party-leave` dùng thêm tín hiệu
  hoàn tất mục tiêu QA đã cấu hình từ đúng peer trong tổ đội, chứng minh
  chặn rời sớm và roster server của cả hai phía sau rời. Không suy diễn
  hoạt động thật đã hoàn tất từ chat bất kỳ; không phải scheduler hoặc
  bằng chứng cam kết được lưu qua restart. Không thay đổi ADR.

### Random monster money evidence (QA only)

`DropID=0` is not proof of no ordinary rewards. The reviewed old GameServer
5f6d937 calls `GetDropMonsterDie` before quest/EXP handling;
`MapDropProfile.xml` maps monster to the first matching profile and
`DropBuild.xml` defines its eligible reward rows. A normal solo kill
selects at most one row. RNG outcome is not calculable from XML alone.

For a fresh isolated one-role hunt use `--wire-money-audit` alongside
`--db-oracle`, `--count 18 --mainline-maps 6,35 --require-portal --require-hunt`.
The QA-only loopback relay forwards bytes unchanged and retains client
command headers plus payloads for movement (107/112/124/413) and cast
(45009). Server payloads are limited to movement/map/position/stop/speed
and timing (107/123/162/413/45019/613), wallet (138), and the reviewed
combat commands (45009/45014/45022). Login, role snapshots and chat
payloads are excluded. Each record includes `seq`, `conn` and `mono_ns`
(the relay's monotonic nanosecond timestamp, not the GameServer clock).
The trace helps correlate a stalled route; it does not prove that the
server accepted or completed a move. A grant must be a server wallet
notification (138) in the window of a uniquely matching confirmed kill intent, with an amount
allowed by the hashed config. The expected wallet is deterministic
quest/shop rewards plus the independently counted grants; DB is actual
only. The wire oracle relies on the worker's confirmed kill receipt
for hit/death semantics; it does not independently decode every raw
hit/ACK packet. Unknown sources, ambiguous grants, additional currency,
reordered or missing capture, and purchases after a hunt fail closed.
Alternative: `--server-events <GameServer Events directory>` requires
the real role-scoped MoneyEvent ledger, including ordinary deltas.
The old fixture has not produced that log. Do not manufacture it.
Wire audit is fresh-run only; resuming a wire-audited hunt is unsupported.

Round 4 local tests: config/source review and synthetic negative tests
passed; fresh live mainline runs stopped on earlier movement, so no new
117 grant was captured and the strict end-to-end blocker remains open.
