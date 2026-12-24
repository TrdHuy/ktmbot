"""Read-only view of a ktmbot manager/worker pair: BotStore, logs and /proc.

Bot facts come from the per-bot intent journal, because most worker log lines do
not name their bot. Anything the sources do not say stays None; it is never guessed.
"""
from collections import deque
from datetime import datetime
import json
import os
from pathlib import Path
import re
import sqlite3
import threading
import time
import xml.etree.ElementTree as ET

TICKS = os.sysconf('SC_CLK_TCK')
PAGE = os.sysconf('SC_PAGE_SIZE')
FIRST_READ = 4 * 1024 * 1024
LINE_LIMIT = 2000
BOT_ID = re.compile(r'[A-Za-z0-9_.:-]{1,128}')
ONLINE = re.compile(r'async-bot-online=PASS bot=(\S+) role=(\d+) level=(\d+) map=(\d+)')
# Nhật ký vòng đời phiên (src/worker/AGENTS.md): lần ra khỏi game gần nhất của bot, kèm ai/cái gì gây ra.
SESSION_END = re.compile(r'bot-session=(?:logout|login-failed) bot=(\S+).*? cause=(\S+) code=(-?\d+).*? reason="(.*)"')
SESSION_START = re.compile(r'bot-session=login-start bot=(\S+)')
RUNNING = ('starting', 'online')   # statuses only a worker holding the lease may write (#107 bỏ recovering)
HEARTBEAT = re.compile(r'worker-heartbeat=OK active=(\d+) online=(\d+) pending-auth=(\d+)')
VIEWER = re.compile(r'(?:^|\s)viewer-port=(\d{1,5})(?:\s|$)')
FAILURE = re.compile(r'^(?:[a-z0-9-]+=FAIL\b|manager-error=|worker-fenced=)')
# Newer workers end each line with its time and bot; older ones print neither.
STAMP = re.compile(r' at=(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}[+-]\d{4})(?: bot=([A-Za-z0-9_-]{1,64}))?$')
TRACE_TAIL, TRACE_DOWNLOAD = 512 * 1024, 64 * 1024 * 1024
TRACE_FILES = {'live': 'trace', 'fault': 'fault'}
FIELD = re.compile(r'(?:^|[ ;])(task|map|level|xp|kind|monster|item)=(-?\d+)(?=;|$)')


def process_table():
    """Own ktmbot processes as {(binary name, resolved DB path): info}."""
    found = {}
    for entry in Path('/proc').iterdir():
        if not entry.name.isdigit():
            continue
        try:
            if entry.stat().st_uid != os.getuid():
                continue
            argv = (entry / 'cmdline').read_bytes().split(b'\0')
            name = os.path.basename(os.fsdecode(argv[0]))
            if name not in ('ktmbot-manager', 'ktmbot-worker') or len(argv) < 3:
                continue
            stat = (entry / 'stat').read_text()
            fields = stat[stat.rindex(')') + 2:].split()
            if fields[0] in 'ZX':
                continue
            database = os.path.realpath(os.path.join(os.readlink(entry / 'cwd'), os.fsdecode(argv[1])))
        except (OSError, ValueError, IndexError):
            continue
        found.setdefault((name, database), []).append({
            'pid': int(entry.name), 'start': int(fields[19]),
            'cpu_ticks': int(fields[11]) + int(fields[12]), 'rss': int(fields[21]) * PAGE})
    return found


def uptime():
    return float(Path('/proc/uptime').read_text().split()[0])


class Log:
    """Incremental reader: survives partial lines, truncation and replacement."""

    def __init__(self, path, secrets=(), keep=600):
        self.path = Path(path)
        self.secrets = [s for s in secrets if s]
        self.lines = deque(maxlen=keep)
        self.sequence = 0
        self.inode = None
        self.offset = 0
        self.partial = b''
        self.live = False
        self.reset_facts()

    def reset_facts(self):
        self.online, self.ended, self.named = {}, {}, False
        self.heartbeat = None
        self.viewer_port = None
        self.failures = deque(maxlen=20)

    def poll(self):
        try:
            with self.path.open('rb') as stream:
                info = os.fstat(stream.fileno())
                if self.inode != info.st_ino or info.st_size < self.offset:
                    self.live = False
                    self.inode, self.partial = info.st_ino, b''
                    self.offset = max(0, info.st_size - FIRST_READ)
                    self.lines.clear()
                    self.reset_facts()
                    skip = self.offset > 0
                else:
                    skip = False
                stream.seek(self.offset)
                data = stream.read(FIRST_READ)
                self.offset += len(data)
                self.modified = info.st_mtime
        except OSError:
            self.modified = None
            return
        chunks = (self.partial + data).split(b'\n')
        self.partial = chunks.pop()[-LINE_LIMIT:]
        for raw in chunks[1 if skip else 0:]:
            self.line(raw[:LINE_LIMIT].decode('utf-8', 'replace').rstrip('\r'))
        self.live = True

    def line(self, text):
        for secret in self.secrets:
            text = text.replace(secret, '***')
        stamp = STAMP.search(text)
        at, owner = time.time() if self.live else None, None
        if stamp:
            at, owner, text = datetime.strptime(stamp[1], '%Y-%m-%dT%H:%M:%S.%f%z').timestamp(), stamp[2], text[:stamp.start()]
            self.named = True
        beat = HEARTBEAT.match(text)
        if beat:
            self.heartbeat = dict(zip(('active', 'online', 'pending_auth'), map(int, beat.groups())))
            return
        match = VIEWER.search(text)
        if match and 0 < int(match[1]) < 65536:
            self.viewer_port = int(match[1])
        match = ONLINE.match(text)
        if match:
            bot, role, level, place = match.groups()
            self.online[bot] = {'role': int(role), 'level': int(level), 'map': int(place)}
        match = SESSION_START.match(text)
        if match:
            self.ended.pop(match[1], None)
        match = SESSION_END.match(text)
        if match:
            self.ended[match[1]] = {'cause': match[2], 'code': int(match[3]), 'reason': match[4]}
        if text.startswith(('manager-ready=', 'worker-ready=')):
            self.failures.clear()
        if FAILURE.match(text):
            self.failures.append(text)
        self.sequence += 1
        # An unstamped line gets a time only when it was seen arriving.
        self.lines.append((self.sequence, at, text, owner))

    def tail(self, after=0, limit=300, wanted=None):
        rows = [r for r in self.lines if r[0] > after and (wanted is None or wanted(r[2], r[3]))]
        return [{'n': n, 'at': at, 'text': text, 'bot': owner} for n, at, text, owner in rows[-limit:]]


def facts(*texts):
    """Last value of every known integer field in journal text."""
    out = {}
    for text in texts:
        for key, value in FIELD.findall(text or ''):
            out[key] = int(value)
    return out


def xml_names(path, tag, attribute):
    if not path:
        return {}
    try:
        return {int(t.get('ID')): t.get(attribute) or '' for t in ET.parse(path).iter(tag)
                if (t.get('ID') or '').isdigit()}
    except (OSError, ET.ParseError):
        return {}


def xml_values(path, tag, attribute):
    """Các giá trị khác nhau của một thuộc tính (ví dụ MapType của MapConfig.xml), sắp theo chữ."""
    if not path:
        return []
    try:
        return sorted({t.get(attribute) for t in ET.parse(path).iter(tag) if t.get(attribute)})
    except (OSError, ET.ParseError):
        return []


class Source:
    """One manager/worker pair sharing a BotStore."""

    def __init__(self, database, manager_log, worker_log, secrets=(), idle_seconds=180, trace_folder=None):
        self.database = os.path.realpath(database)
        self.trace_folder = Path(trace_folder or self.database + '.trace')
        self.secrets = [s for s in secrets if s]
        self.logs = {'manager': Log(manager_log, secrets), 'worker': Log(worker_log, secrets)}
        self.idle_seconds = idle_seconds
        self.cpu = {}
        self.lock = threading.Lock()
        self.cached = None
        self.cached_at = 0

    def open(self):
        db = sqlite3.connect(f'{Path(self.database).as_uri()}?mode=ro', uri=True, timeout=1)
        db.row_factory = sqlite3.Row
        db.execute('PRAGMA query_only=ON')
        return db

    def process(self, role, table):
        rows = table.get(('ktmbot-' + role, self.database), [])
        if not rows:
            self.cpu.pop(role, None)
            return None
        row = rows[0]
        now = uptime()
        before = self.cpu.get(role)
        percent = None
        if before and before[0] == (row['pid'], row['start']) and now > before[1]:
            percent = round(100 * (row['cpu_ticks'] - before[2]) / TICKS / (now - before[1]), 1)
        self.cpu[role] = ((row['pid'], row['start']), now, row['cpu_ticks'])
        return {'pid': row['pid'], 'uptime': round(now - row['start'] / TICKS), 'rss': row['rss'],
                'cpu': percent, 'count': len(rows)}

    def snapshot(self, max_age=1.0):
        with self.lock:
            if self.cached is None or time.monotonic() - self.cached_at >= max_age:
                self.cached = self.collect()
                self.cached_at = time.monotonic()
            return self.cached

    def collect(self):
        for log in self.logs.values():
            log.poll()
        table = process_table()
        worker = self.process('worker', table)
        out = {'manager': self.process('manager', table), 'worker': worker,
               'heartbeat': self.logs['worker'].heartbeat if worker else None,
               'bots': [], 'alerts': [], 'db_error': None, 'at': time.time()}
        try:
            out['bots'] = self.bots()
        except sqlite3.Error as error:
            out['db_error'] = str(error) if os.path.exists(self.database) else 'Chưa có file dữ liệu bot'
        self.alerts(out)
        return out

    def bots(self):
        now = int(time.time() * 1000)
        db = self.open()
        try:
            db.execute('BEGIN')
            rows = db.execute(
                'SELECT b.*,l.worker AS owner,COALESCE(l.expires,0) AS expires FROM bots b '
                'LEFT JOIN leases l ON l.bot_id=b.id ORDER BY b.id').fetchall()
            totals, newest = {}, {}
            for r in db.execute('SELECT bot_id,operation,status,COUNT(*) AS n,MAX(rowid) AS last FROM intents GROUP BY 1,2,3'):
                totals.setdefault(r['bot_id'], {}).setdefault(r['operation'], {})[r['status']] = r['n']
                newest[r['bot_id']] = max(newest.get(r['bot_id'], 0), r['last'])
            intents = {bot: db.execute('SELECT * FROM intents WHERE rowid=?', (row,)).fetchone()
                       for bot, row in newest.items()}
            traced = self.traced(db, rows)
            settled = {}
            for bot, row in newest.items():
                # The newest receipts; a pending action has none yet.
                settled[bot] = db.execute(
                    "SELECT server_result FROM intents WHERE rowid BETWEEN ? AND ? AND bot_id=? AND server_result LIKE 'server %' "
                    'ORDER BY rowid DESC LIMIT 8', (row - 2000, row, bot)).fetchall()
        finally:
            db.close()
        result = []
        worker = self.logs['worker']
        for row in rows:
            bot, last = row['id'], intents.get(row['id'])
            log = worker.online.get(bot, {})
            known = facts(*[r['server_result'] for r in reversed(settled.get(bot, []))])
            count = lambda name: totals.get(bot, {}).get(name, {}).get('confirmed', 0)
            levels = [x for x in (known.get('level'), log.get('level')) if x]
            item = {
                'id': bot, 'world': row['world'], 'group': row['group_name'], 'account': row['account'],
                'role': row['role_id'] or None, 'profile': row['profile'], 'desired': row['desired'],
                'status': row['status'], 'updated_at': row['updated_at'], 'owned': row['expires'] > now,
                'level': max(levels) if levels else None, 'xp': known.get('xp'),
                'map': log.get('map') or known.get('map'), 'task': None, 'action': None,
                # Normal while a worker owns the bot (a step waits for its server reply), unresolved once nobody does.
                'unsettled': 0 if row['expires'] > now else sum(
                    s.get('indeterminate', 0) + s.get('pending', 0) for s in totals.get(bot, {}).values()),
                'ended': worker.ended.get(bot), 'trace': traced.get(bot, False),
                'counts': {'tasks': count('main.quest.complete') + count('main.quest.answer'), 'hits': count('b1.combat.cast'),
                           'loot': count('b1.loot.take'), 'potions': count('b1.potion.use'),
                           'revives': count('b1.revive.town'), 'rests': count('b1.recover.sit')}}
            if last:
                item['task'] = facts(last['before_state']).get('task') or known.get('task')
                item['action'] = {'operation': last['operation'], 'status': last['status'], 'at': last['at_ms']}
            item['state'] = self.state(item)
            item['stale'] = self.stale(item)
            item['watch'] = item['state'] == 'online' and worker.viewer_port is not None   # nút Xem trong game
            result.append(item)
        return result

    @staticmethod
    def traced(db, rows):
        """The trace switch as the worker resolves it: world, profile, group, then bot."""
        try:
            found = {(r['scope'], r['subject'], r['key']): r['value'] for r in db.execute(
                "SELECT scope,subject,key,value FROM settings WHERE key IN ('trace','profile')")}
        except sqlite3.Error:
            return {}
        out = {}
        for row in rows:
            own = (('world', row['world']), ('group', row['group_name']), ('bot', row['id']))
            profile = row['profile']
            for scope in own:
                profile = found.get((*scope, 'profile'), profile)
            value = None
            for scope in (own[0], ('profile', profile), *own[1:]):
                value = found.get((*scope, 'trace'), value)
            out[row['id']] = value == 'enabled'
        return out

    def trace_path(self, bot_id, kind):
        """Only files of a bot in this store; the name never comes straight from the request."""
        if kind not in TRACE_FILES or not BOT_ID.fullmatch(bot_id or '') or \
                all(b['id'] != bot_id for b in self.snapshot()['bots']):
            return None
        return self.trace_folder / f'{bot_id}.{TRACE_FILES[kind]}.log'

    def trace_bytes(self, path, limit):
        """The newest bytes over both generations, from whole lines, without secrets."""
        parts, cut = [], False
        for part in (path, path.with_name(path.name + '.1')):
            if limit <= 0:
                cut = cut or part.exists()
                break
            try:
                with part.open('rb') as stream:
                    size = os.fstat(stream.fileno()).st_size
                    stream.seek(max(0, size - limit))
                    data = stream.read(limit)
            except OSError:
                continue
            cut = cut or size > limit
            limit -= len(data)
            parts.insert(0, data)
        data = b''.join(parts)
        if cut:
            data = data[data.find(b'\n') + 1:]
        for secret in self.secrets:
            data = data.replace(secret.encode(), b'***')
        return data, cut

    def trace(self, bot_id, kind, limit=3000):
        path = self.trace_path(bot_id, kind)
        if path is None:
            return None
        data, cut = self.trace_bytes(path, TRACE_TAIL)
        lines = data.decode('utf-8', 'replace').splitlines()
        return {'lines': lines[-limit:], 'cut': cut or len(lines) > limit}

    def trace_files(self, bot_id):
        out = {}
        for kind in TRACE_FILES:
            path = self.trace_path(bot_id, kind)
            try:
                info = path.stat()
                out[kind] = {'at': info.st_mtime, 'size': sum(p.stat().st_size for p in (path, path.with_name(path.name + '.1')) if p.exists())}
            except (OSError, AttributeError):
                out[kind] = None
        return out

    @staticmethod
    def state(bot):
        """What is true now. A dead worker leaves its last status in the DB, so the lease decides."""
        if bot['status'] == 'quarantined' and bot['desired'] == 'online':
            return 'quarantined'
        if bot['owned']:
            return bot['status'] if bot['desired'] == 'online' else 'stopping'
        return 'lost' if bot['desired'] == 'online' else bot['desired']

    @staticmethod
    def stale(bot):
        """The running status a worker left behind when it died or was killed: no lease holds the bot any more,
        yet the DB still says it plays. Shown beside the real state so nobody reads it as running."""
        return bot['status'] if not bot['owned'] and bot['status'] in RUNNING else None

    def alerts(self, out):
        for bot in out['bots']:  # just started: give a live worker time to pick it up
            if bot['state'] == 'lost' and out['worker'] and time.time() * 1000 - bot['updated_at'] < 10000:
                bot['state'] = 'starting'
        def add(level, text, bot=None):
            out['alerts'].append({'level': level, 'text': text, 'bot': bot})
        if out['db_error']:
            add('error', 'Không đọc được dữ liệu bot: ' + out['db_error'])
        wanted = [b for b in out['bots'] if b['desired'] == 'online']
        for role in ('manager', 'worker'):
            if out[role] and out[role]['count'] > 1:
                add('error', f"Có {out[role]['count']} tiến trình {role} dùng chung dữ liệu")
        if wanted and not out['worker']:
            add('error', f'Worker đã tắt, {len(wanted)} bot đang cần chạy')
        elif out['worker'] and self.logs['worker'].modified and out['worker']['uptime'] > 15 \
                and time.time() - self.logs['worker'].modified > 10:
            add('error', 'Worker còn chạy nhưng không ghi log hơn 10 giây, có thể bị treo')
        for role, log in self.logs.items():
            if log.failures and (role == 'worker' or not out['manager']):
                add('error', f'{role}: {log.failures[-1]}')
        now = time.time() * 1000
        for bot in out['bots']:
            if bot['state'] == 'quarantined':
                add('error', 'Bộ não ngừng chơi, bot đứng yên trong game', bot['id'])
            elif bot['state'] == 'disconnected':
                # Bot không tự vào lại game (contract luôn ở trong game): người vận hành tắt rồi bật.
                why = bot['ended']
                text = f"{why['cause']} mã {why['code']}: {why['reason']}" if why else 'không rõ lý do'
                add('error', f'Mất kết nối ({text}). Tắt rồi bật bot để vào lại game', bot['id'])
            elif bot['state'] == 'lost' and out['worker']:
                add('warn', 'Chưa được worker nào nhận', bot['id'])
            elif bot['state'] == 'online' and bot['action'] and now - bot['action']['at'] > self.idle_seconds * 1000:
                add('warn', f"Không có hành động mới trong {int((now - bot['action']['at']) / 60000)} phút", bot['id'])
            if bot['unsettled']:
                add('warn', f"Có {bot['unsettled']} thao tác chưa rõ kết quả", bot['id'])

    def detail(self, bot_id, limit=60):
        bot = next((b for b in self.snapshot()['bots'] if b['id'] == bot_id), None)
        if bot is None:
            return None
        db = self.open()
        try:
            rows = db.execute('SELECT intent_id,operation,before_state,status,server_result,at_ms FROM intents '
                              'WHERE bot_id=? ORDER BY rowid DESC LIMIT ?', (bot_id, limit)).fetchall()
            audit = db.execute("SELECT at_ms,action,detail FROM audit WHERE bot_id=? AND action<>'role' "
                               'ORDER BY id DESC LIMIT 20', (bot_id,)).fetchall()
            try:
                history = db.execute("SELECT at_ms,scope,subject,key,old_value,new_value,actor FROM config_history "
                                     "WHERE (scope='bot' AND subject=?) OR scope='world' OR (scope='group' AND subject=?) "
                                     'ORDER BY revision DESC LIMIT 40', (bot_id, bot['group'])).fetchall()
            except sqlite3.OperationalError:  # older store without history
                history = []
        finally:
            db.close()
        steps = [{'id': r['intent_id'], 'operation': r['operation'], 'status': r['status'], 'at': r['at_ms'],
                  'before': r['before_state'][:600], 'result': r['server_result'][:600]} for r in rows]
        with self.lock:
            alone = len(self.cached['bots']) == 1
            names = re.compile(r'(?<![\w.:-])(?:%s%s)(?![\w.:-])' % (
                re.escape(bot_id), f"|role={bot['role']}" if bot['role'] else ''))
            named = self.logs['worker'].named
            log = self.logs['worker'].tail(limit=200, wanted=None if alone else
                                           lambda text, owner: owner == bot_id if owner else names.search(text))
        return {'bot': bot, 'steps': steps, 'audit': [dict(r) for r in audit], 'log': log,
                'config_history': [dict(r) for r in history],
                'log_complete': alone or named, 'trace_files': self.trace_files(bot_id)}

    def log_tail(self, role, after):
        self.snapshot()
        with self.lock:
            return self.logs[role].tail(after)


class Runs:
    """View-only test runs: <folder>/<run>/{bots.sqlite,worker.log,manager.log}, optional <run>.exit."""
    NAME = re.compile(r'[A-Za-z0-9][A-Za-z0-9_.-]{0,99}')

    def __init__(self, folders, idle_seconds=180, limit=40):
        self.folders = [Path(f) for f in folders]
        self.idle_seconds, self.limit = idle_seconds, limit
        self.sources = {}
        self.verdicts = {}
        self.lock = threading.Lock()

    def path(self, name):
        if not self.NAME.fullmatch(name or ''):
            return None
        return next((f / name for f in self.folders if (f / name / 'bots.sqlite').is_file()), None)

    def source(self, name):
        path = self.path(name)
        if path is None:
            return None
        with self.lock:
            if name not in self.sources:
                if len(self.sources) >= 8:
                    self.sources.pop(next(iter(self.sources)))
                self.sources[name] = Source(path / 'bots.sqlite', path / 'manager.log', path / 'worker.log',
                                            idle_seconds=self.idle_seconds)
            return self.sources[name]

    def list(self):
        table = process_table()
        found = []
        for folder in self.folders:
            try:
                entries = [e for e in folder.iterdir() if self.NAME.fullmatch(e.name) and (e / 'bots.sqlite').is_file()]
            except OSError:
                continue
            found += [(e.stat().st_mtime, e) for e in entries]
        found.sort(reverse=True)
        return [self.describe(path, table) for _, path in found[:self.limit]]

    def describe(self, path, table):
        alive = ('ktmbot-worker', os.path.realpath(path / 'bots.sqlite')) in table
        log = path / 'worker.log'
        try:
            stamp = log.stat()
        except OSError:
            return {'name': path.name, 'result': 'unknown', 'reason': 'Không có log', 'tasks': 0, 'at': None}
        code = path.with_name(path.name + '.exit')
        key = (stamp.st_mtime_ns, stamp.st_size, alive, code.exists())
        saved = self.verdicts.get(path)
        if saved and saved[0] == key:
            return saved[1]
        text = log.read_text(errors='replace')
        out = {'name': path.name, 'tasks': text.count('main-task=COMPLETE'), 'at': stamp.st_mtime}
        failed = [l for l in text.splitlines() if FAILURE.match(l)]
        oracle = []
        for file in sorted(path.glob('*-oracle-fail.json')):
            try:
                reason = str(json.loads(file.read_text()).get('error', ''))
            except (OSError, ValueError, AttributeError):
                continue
            if reason and reason not in oracle:
                oracle.append(reason)
        exit_code = code.read_text().strip() if code.exists() else None
        try:
            passed = json.loads((path / 'gamedb-oracle.json').read_text()).get('result') == 'PASS'
        except (OSError, ValueError, AttributeError):
            passed = False
        if alive:
            out.update(result='running', reason='')
        elif exit_code == '0' or (exit_code is None and passed):
            out.update(result='passed', reason='')
        elif failed or (oracle and oracle != ['KeyboardInterrupt']):
            out.update(result='failed', reason=' · '.join(failed[:1] + oracle)[:300])
        elif exit_code == '130' or oracle == ['KeyboardInterrupt']:
            out.update(result='stopped', reason='Dừng giữa chừng')
        else:
            out.update(result='unknown', reason='Không có kết quả cuối')
        self.verdicts[path] = (key, out)
        return out
