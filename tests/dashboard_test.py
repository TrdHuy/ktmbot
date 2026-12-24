#!/usr/bin/env python3
"""Dashboard tests: log/DB edge cases, HTTP security, and real manager/worker control."""
import http.client
import json
import os
from pathlib import Path
import secrets
import signal
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'scripts/dashboard'))
sys.dont_write_bytecode = True
from cluster import read_env
from collector import Log, Runs, Source, process_table
import behavior

MANAGER, WORKER = (str(Path(p).resolve()) for p in sys.argv[1:3])
TOKEN, BOT_PASSWORD = secrets.token_hex(20), 'bot-' + secrets.token_hex(12)


def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def until(check, seconds=12, step=.05):
    # Máy CI chạy nhiều test song song: tiến trình thật có thể khởi động chậm vài giây.
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        value = check()
        if value:
            return value
        time.sleep(step)
    raise AssertionError('condition not met in time')


def store(path):
    db = sqlite3.connect(path)
    db.executescript('''PRAGMA journal_mode=WAL;
      CREATE TABLE bots(id TEXT PRIMARY KEY,world TEXT,group_name TEXT,account TEXT,role_id INTEGER DEFAULT 0,profile TEXT,desired TEXT,status TEXT,updated_at INTEGER);
      CREATE TABLE leases(bot_id TEXT PRIMARY KEY,worker TEXT,epoch INTEGER,expires INTEGER);
      CREATE TABLE audit(id INTEGER PRIMARY KEY AUTOINCREMENT,at_ms INTEGER,action TEXT,bot_id TEXT,detail TEXT);
      CREATE TABLE intents(bot_id TEXT,intent_id TEXT,operation TEXT,before_state TEXT,status TEXT,server_result TEXT DEFAULT '',at_ms INTEGER,PRIMARY KEY(bot_id,intent_id));''')
    return db


def add_bot(db, name, role=0, desired='online', status='online', lease=60000):
    now = int(time.time() * 1000)
    db.execute('INSERT INTO bots VALUES(?,?,?,?,?,?,?,?,?)', (name, 'qa', 'helpers', name, role, 'eco', desired, status, now - 60000))
    if lease is not None:
        db.execute('INSERT INTO leases VALUES(?,?,?,?)', (name, 'wk', 1, now + lease))
    db.commit()


def add_intent(db, bot, name, operation, before, status, result='', age=0):
    db.execute('INSERT INTO intents VALUES(?,?,?,?,?,?,?)', (bot, name, operation, before, status, result, int(time.time() * 1000) - age))
    db.commit()


class LogTest(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.path = Path(self.folder.name) / 'worker.log'

    def texts(self, log):
        return [l['text'] for l in log.tail()]

    def test_missing_then_partial_line(self):
        log = Log(self.path)
        log.poll()
        self.assertEqual(self.texts(log), [])
        self.path.write_text('one\ntw')
        log.poll()
        self.assertEqual(self.texts(log), ['one'])
        with self.path.open('a') as f:
            f.write('o\n')
        log.poll()
        self.assertEqual(self.texts(log), ['one', 'two'])
        self.assertIsNone(log.tail()[0]['at'])
        self.assertIsNotNone(log.tail()[1]['at'])

    def test_truncated_and_replaced(self):
        self.path.write_text('async-bot-online=PASS bot=a role=7 level=9 map=6\n' * 3)
        log = Log(self.path)
        log.poll()
        self.assertEqual(log.online['a']['level'], 9)
        self.path.write_text('new\n')
        log.poll()
        self.assertEqual((self.texts(log), log.online), (['new'], {}))
        other = self.path.with_name('next')
        other.write_text('rotated file with more bytes than before\n')
        other.replace(self.path)
        log.poll()
        self.assertEqual(self.texts(log), ['rotated file with more bytes than before'])

    def test_stamped_lines(self):
        self.path.write_text('async-bot-online=PASS bot=a role=7 level=9 map=6 at=2026-12-20T18:34:05.500+0700 bot=a\nmain-quest=BLOCKED reason=x at=2026-12-20T18:34:06.000+0700\n')
        log = Log(self.path)
        log.poll()
        first, second = log.tail()
        self.assertEqual((first['text'], first['bot'], first['at']), ('async-bot-online=PASS bot=a role=7 level=9 map=6', 'a', 1797766445.5))
        self.assertEqual((second['text'], second['bot']), ('main-quest=BLOCKED reason=x', None))
        self.assertEqual(log.online['a']['map'], 6)

    def test_secrets_bad_bytes_and_long_lines(self):
        self.path.write_bytes(b'password=hunter2secret\n\xff\xfe\n' + b'x' * 9000 + b'\n')
        log = Log(self.path, ['hunter2secret', ''])
        log.poll()
        self.assertEqual(self.texts(log)[0], 'password=***')
        self.assertLessEqual(max(map(len, self.texts(log))), 2000)

    def test_retry_caused_by_stopping_is_not_counted(self):
        self.path.write_text('async-bot-retry=a attempt=1\nasync-bot-retry=a attempt=2\nbot-stopped=a\nasync-bot-retry=b attempt=1\nbot-stopped=a\n')
        log = Log(self.path)
        log.poll()
        self.assertEqual(log.retries, {'a': 1, 'b': 1})

    def test_restart_clears_old_failure(self):
        self.path.write_text('worker-summary=FAIL reason=x\n')
        log = Log(self.path)
        log.poll()
        self.assertEqual(len(log.failures), 1)
        with self.path.open('a') as f:
            f.write('worker-ready=PASS worker=w\n')
        log.poll()
        self.assertEqual(len(log.failures), 0)


class SourceTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.db = store(self.folder / 'bots.sqlite')
        self.addCleanup(self.db.close)
        self.source = Source(self.folder / 'bots.sqlite', self.folder / 'manager.log', self.folder / 'worker.log', idle_seconds=60)

    def bot(self, name='a'):
        return next(b for b in self.source.snapshot(0)['bots'] if b['id'] == name)

    def alerts(self):
        return [(a['bot'], a['text']) for a in self.source.snapshot(0)['alerts']]

    def test_unknown_is_not_guessed(self):
        add_bot(self.db, 'a', status='starting')
        bot = self.bot()
        self.assertEqual([bot[k] for k in ('role', 'level', 'map', 'task', 'xp', 'action')], [None] * 6)

    def test_two_bots_do_not_mix(self):
        add_bot(self.db, 'a', 11)
        add_bot(self.db, 'b', 12)
        add_intent(self.db, 'a', '1', 'main.quest.complete', 'task=117;map=35', 'confirmed', 'server complete task=117;map=35;xp=39;level=6')
        add_intent(self.db, 'b', '1', 'main.quest.answer', 'task=103;map=6', 'confirmed', 'server answer task=103;map=6;xp=0;level=2')
        add_intent(self.db, 'a', '2', 'b1.move', 'task=118;task-db=9;map=35;monster=1', 'pending')
        a, b = self.bot('a'), self.bot('b')
        self.assertEqual((a['level'], a['task'], a['map'], a['action']['status'], a['counts']['tasks']), (6, 118, 35, 'pending', 1))
        self.assertEqual((b['level'], b['task'], b['map'], b['counts']['tasks']), (2, 103, 6, 1))

    def test_dead_worker_is_not_shown_online(self):
        add_bot(self.db, 'a', 11, lease=-1)
        add_intent(self.db, 'a', '1', 'b1.move', 'task=100', 'pending')
        self.assertEqual(self.bot()['state'], 'lost')
        found = self.alerts()
        self.assertIn((None, 'Worker đã tắt, 1 bot đang cần chạy'), found)
        self.assertIn(('a', 'Có 1 thao tác chưa rõ kết quả'), found)

    def test_states(self):
        add_bot(self.db, 'off', desired='offline', status='offline', lease=-1)
        add_bot(self.db, 'stopping', desired='offline')
        add_bot(self.db, 'bad', status='quarantined')
        add_bot(self.db, 'paused', desired='paused', status='offline', lease=None)
        self.assertEqual({b['id']: b['state'] for b in self.source.snapshot(0)['bots']},
                         {'off': 'offline', 'stopping': 'stopping', 'bad': 'quarantined', 'paused': 'paused'})

    def test_idle_alert(self):
        add_bot(self.db, 'a', 11)
        add_intent(self.db, 'a', '1', 'b1.move', 'task=100', 'confirmed', 'server move task=100;map=6', age=50000)
        self.assertFalse([x for x in self.alerts() if 'Không có hành động' in x[1]])
        add_intent(self.db, 'a', '2', 'b1.move', 'task=100', 'confirmed', 'server move task=100;map=6', age=130000)
        self.assertIn(('a', 'Không có hành động mới trong 2 phút'), self.alerts())

    def test_missing_db_and_writer_lock(self):
        empty = Source(self.folder / 'none.sqlite', 'x', 'y').snapshot(0)
        self.assertEqual(empty['db_error'], 'Chưa có file dữ liệu bot')
        self.assertFalse((self.folder / 'none.sqlite').exists())
        add_bot(self.db, 'a')
        self.db.execute('BEGIN IMMEDIATE')
        self.db.execute("UPDATE bots SET status='recovering'")
        self.assertEqual(self.bot()['status'], 'online')
        self.db.rollback()

    def test_exclusive_lock_is_reported(self):
        add_bot(self.db, 'a')
        self.db.execute('PRAGMA journal_mode=DELETE')
        self.db.execute('BEGIN EXCLUSIVE')
        self.assertIn('locked', self.source.snapshot(0)['db_error'])
        self.db.rollback()
        self.assertIsNone(self.source.snapshot(0)['db_error'])

    def test_detail_filters_log_to_the_named_bot(self):
        add_bot(self.db, 'a', 11)
        add_bot(self.db, 'ab', 111)
        (self.folder / 'worker.log').write_text('async-bot-retry=a attempt=1\nasync-bot-retry=ab attempt=1\nmain-loot=CONFIRMED role=111 x\nmain-loot=CONFIRMED role=11 x\n')
        detail = self.source.detail('a')
        self.assertEqual([l['text'] for l in detail['log']], ['async-bot-retry=a attempt=1', 'main-loot=CONFIRMED role=11 x'])
        self.assertFalse(detail['log_complete'])
        self.assertIsNone(self.source.detail('zzz'))

    def test_stamped_log_is_complete_per_bot(self):
        add_bot(self.db, 'a', 11)
        add_bot(self.db, 'b', 12)
        stamp = ' at=2026-12-20T18:34:05.500+0700'
        (self.folder / 'worker.log').write_text(f'main-step=X{stamp} bot=a\nmain-loot=Y role=11{stamp} bot=b\nworker-heartbeat=odd{stamp}\n')
        detail = self.source.detail('a')
        self.assertEqual([l['text'] for l in detail['log']], ['main-step=X'])
        self.assertTrue(detail['log_complete'])

    def test_trace_switch_scope_order(self):
        self.db.execute('CREATE TABLE settings(scope TEXT,subject TEXT,key TEXT,value TEXT)')
        for name in ('a', 'b'):
            add_bot(self.db, name)
        put = lambda *row: (self.db.execute('INSERT INTO settings VALUES(?,?,?,?)', row), self.db.commit())
        traced = lambda: [self.bot(n)['trace'] for n in ('a', 'b')]
        self.assertEqual(traced(), [False, False])
        put('group', 'helpers', 'trace', 'enabled')
        self.assertEqual(traced(), [True, True])
        put('bot', 'b', 'trace', 'disabled')
        self.assertEqual(traced(), [True, False])

    def test_trace_files(self):
        add_bot(self.db, 'a')
        folder = self.folder / 'bots.sqlite.trace'
        folder.mkdir()
        self.source.secrets = ['s3cret']
        self.assertEqual((self.source.trace('a', 'live'), self.source.trace_files('a')), ({'lines': [], 'cut': False}, {'live': None, 'fault': None}))
        (folder / 'a.trace.log.1').write_text('old\n')
        (folder / 'a.trace.log').write_text('new s3cret\n')
        self.assertEqual(self.source.trace('a', 'live'), {'lines': ['old', 'new ***'], 'cut': False})
        data, cut = self.source.trace_bytes(folder / 'a.trace.log', 13)
        self.assertEqual((data, cut), (b'new ***\n', True))
        (folder / 'secret.trace.log').write_text('x')
        for name, kind in (('secret', 'live'), ('../a', 'live'), ('a', '../a'), ('', 'live'), (None, None)):
            self.assertIsNone(self.source.trace(name, kind))

    def test_process_identity_needs_binary_and_database(self):
        fake = self.folder / 'ktmbot-worker'
        fake.symlink_to('/bin/sleep')
        process = subprocess.Popen([str(fake), '30'], cwd=self.folder)
        self.addCleanup(process.wait)
        self.addCleanup(process.kill)
        time.sleep(.1)
        self.assertIsNone(self.source.snapshot(0)['worker'])
        self.assertNotIn(('ktmbot-worker', self.source.database), process_table())


class BehaviorSpecTest(unittest.TestCase):
    def test_dashboard_spec_matches_the_worker_defaults(self):
        import re
        source = (Path(__file__).resolve().parents[1]/'libs/gametypes/src/contract/behavior.hpp').read_text()
        defaults = dict(re.findall(r'(?:bool|int) (\w+)=(\w+);', source))
        spec = {row['key']: row['default'] for row in behavior.SPEC}
        switch = {'true': 'enabled', 'false': 'disabled'}
        for key in ('food_buy', 'food_eat', 'potion', 'revive'):
            self.assertEqual(spec[key], switch[defaults[key]], key)
        for key in ('food_min', 'food_batch', 'revive_per_hour'):
            self.assertEqual(spec[key], defaults[key], key)
        self.assertEqual((spec['food_money'], defaults['food_silver']), ('bound', 'false'))
        self.assertEqual((spec['potion_hp'], defaults['potion_hp']), ('', '0'))
        for row in behavior.SPEC:
            if row['kind'] == 'number':
                self.assertIn(f'{{"{row["key"]}",{{{row["min"]},{row["max"]}}}}}', source.replace(' ', ''), row['key'])

    def test_activities_match_the_worker_and_keep_the_saved_order(self):
        import re
        source = (Path(__file__).resolve().parents[1]/'libs/gametypes/src/contract/activity.hpp').read_text()
        worker = [(i, playable == 'true') for i, playable in re.findall(r'Activity\{"(\w+)",(true|false)\}', source)]
        self.assertEqual(worker, [(i, playable) for i, _, playable in behavior.ACTIVITIES])
        effective = {'activity_order': {'value': 'pirate,main_quest', 'origin': 'bot:a'},
                     'main_quest': {'value': 'enabled', 'origin': 'bot:a'}}
        stuck = ['main-step=QUEUED task=1', 'main-quest=BLOCKED reason=next task conditions not met at=2026-12-21T22:00:00.000+0700 bot=a']
        view = behavior.activities(effective, stuck)
        self.assertEqual([r['id'] for r in view['rows']][:3], ['pirate', 'main_quest', 'army'])
        self.assertEqual((view['rows'][1]['on'], view['rows'][0]['on']), (True, False))
        self.assertIn('Chờ đủ điều kiện', view['rows'][1]['note'])
        self.assertIsNone(behavior.waiting(stuck + ['main-step=QUEUED task=2']))
        self.assertFalse(behavior.activities({})['rows'][0]['on'])
        self.assertIsNone(behavior.problem('activity_order', 'pirate,main_quest'))
        for bad in ('', 'pirate,pirate', 'revive', None):
            self.assertIn('không hợp lệ', behavior.problem('activity_order', bad))
        self.assertIsNotNone(behavior.problem('pirate', 'enabled'))  # not playable yet
        self.assertEqual({r['group'] for r in behavior.SPEC}, {g for g, _ in behavior.GROUPS})

    def test_problem_messages(self):
        self.assertIsNone(behavior.problem('food_min', '0'))
        self.assertIn('từ 0 đến 50', behavior.problem('food_min', '-1'))
        self.assertIn('từ 1 đến 99', behavior.problem('potion_hp', '０'))
        self.assertIsNone(behavior.problem('revive', 'disabled'))


class RunsTest(unittest.TestCase):
    def test_verdicts_and_paths(self):
        with tempfile.TemporaryDirectory() as d:
            for name, log, code in (('ok', 'main-task=COMPLETE task=1\n', '0'), ('bad', 'main-loot=FAIL reason=x\n', '1'), ('stop', 'a\n', '130'), ('odd', 'a\n', None)):
                folder = Path(d) / name
                folder.mkdir()
                store(folder / 'bots.sqlite').close()
                (folder / 'worker.log').write_text(log)
                if code:
                    (Path(d) / f'{name}.exit').write_text(code)
            runs = Runs([d])
            self.assertEqual({r['name']: r['result'] for r in runs.list()}, {'ok': 'passed', 'bad': 'failed', 'stop': 'stopped', 'odd': 'unknown'})
            for name in ('..', '../x', '/etc', '', None, 'ok/../bad', '.hidden'):
                self.assertIsNone(runs.source(name))
            self.assertEqual(runs.source('ok').snapshot(0)['bots'], [])


class Live(unittest.TestCase):
    """Real binaries. The game ports are closed, so bots can only fail to log in."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='ktmbot-dashboard-')
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.port, self.web_port = free_port(), free_port()
        self.write('secret.env', f'KTM_ADMIN_TOKEN={TOKEN}\nKTM_BOT_PASSWORD={BOT_PASSWORD}\n')
        # Bước cài đặt: worker đọc config hành vi ở <botstore>.behavior (config/README.md), thiếu thì không chạy.
        behavior_dir = self.folder / 'state' / 'bots.sqlite.behavior'
        behavior_dir.mkdir(parents=True)
        for name in ('behavior.schema.json', 'behavior.default.json'):
            (behavior_dir / name).write_bytes((ROOT / 'config' / name).read_bytes())
        closed = free_port()
        self.write('config.json', json.dumps({
            'listen': [f'127.0.0.1:{self.web_port}'], 'run_folders': ['runs'],
            'clusters': [{'id': 'qa', 'name': 'QA', 'world': 'qa', 'manager': MANAGER, 'worker': WORKER, 'database': 'state/bots.sqlite',
                          'manager_port': self.port, 'manager_log': 'state/manager.log', 'worker_log': 'state/worker.log', 'env_file': 'secret.env',
                          'worker_env': {'KTM_BOT_SDK_PORT': closed, 'KTM_BOT_GS_PORT': closed}}]}))
        self.output = open(self.folder / 'dashboard.out', 'w')
        self.addCleanup(self.output.close)
        self.boot()
        self.addCleanup(self.cleanup)
        self.form = None

    def write(self, name, text):
        path = self.folder / name
        path.write_text(text)
        path.chmod(0o600)

    def boot(self):
        self.dashboard = subprocess.Popen([sys.executable, '-B', str(ROOT / 'scripts/dashboard/server.py'), '--config', str(self.folder / 'config.json')],
                                          stdout=self.output, stderr=subprocess.STDOUT)
        def ready():
            self.assertIsNone(self.dashboard.poll(), (self.folder / 'dashboard.out').read_text())
            try:
                return self.request('GET', '/')[0] == 200
            except OSError:
                return False
        until(ready)

    def pids(self, role):
        return [r['pid'] for r in process_table().get(('ktmbot-' + role, str((self.folder / 'state/bots.sqlite').resolve())), [])]

    def cleanup(self):
        self.dashboard.kill()
        self.dashboard.wait()
        for role in ('worker', 'manager'):
            for pid in self.pids(role):
                os.kill(pid, signal.SIGKILL)

    def request(self, method, path, body=None, headers=None, raw=None):
        connection = http.client.HTTPConnection('127.0.0.1', self.web_port, timeout=10)
        try:
            sent = {}
            if method == 'POST':
                sent.update({'Content-Type': 'application/json', 'X-Form-Token': self.form or ''})
            sent.update(headers or {})
            connection.request(method, path, raw if raw is not None else json.dumps(body) if body is not None else None, sent)
            reply = connection.getresponse()
            data = reply.read()
            self.last = reply
            return reply.status, json.loads(data) if 'json' in reply.headers['Content-Type'] else data.decode()
        finally:
            connection.close()

    def login(self):
        status, body = self.request('GET', '/api/session')
        self.assertEqual(status, 200)
        self.form = body['form']

    def state(self):
        return self.request('GET', '/api/state')[1]['clusters'][0]

    def bot(self, name='bot1'):
        return next(b for b in self.state()['bots'] if b['id'] == name)

    def cluster(self, action):
        status, body = self.request('POST', '/api/cluster-action', {'cluster': 'qa', 'action': action})
        self.assertEqual(status, 200, body)
        return until(lambda: (lambda o: o if o and not o['running'] else None)(self.state()['operation']), 40)

    def register(self, *names):
        connection = http.client.HTTPConnection('127.0.0.1', self.port, timeout=3)
        for name in names:
            connection.request('POST', f'/bot?id={name}&account={name}&world=qa', headers={'Authorization': 'Bearer ' + TOKEN})
            reply = connection.getresponse()
            self.assertEqual((reply.status, reply.read() and True), (201, True))
            connection.close()

    def test_security(self):
        self.assertIn("default-src 'none'", (self.request('GET', '/'), self.last.headers['Content-Security-Policy'])[1])
        self.assertEqual(self.request('GET', '/api/state')[0], 200)
        for path in ('/api/bot-action', '/api/bot-trace', '/api/bot-behavior', '/api/cluster-action'):
            self.assertEqual(self.request('POST', path, {'cluster': 'qa', 'action': 'start'})[0], 403, path)
        self.assertEqual(self.request('GET', '/api/session', headers={'Host': 'evil.example'})[0], 421)
        self.login()
        start = {'cluster': 'qa', 'action': 'start'}
        self.assertEqual(self.request('POST', '/api/cluster-action', start, {'X-Form-Token': 'x'})[0], 403)
        self.assertEqual(self.request('POST', '/api/cluster-action', start, {'Origin': 'http://evil.example'})[0], 403)
        self.assertEqual(self.request('POST', '/api/cluster-action', start, {'Content-Type': 'text/plain'})[0], 403)
        self.assertEqual(self.request('GET', '/api/state', headers={'Host': 'evil.example'})[0], 421)
        self.assertEqual(self.request('POST', '/api/cluster-action', raw='x' * 5000)[0], 413)
        self.assertEqual(self.request('POST', '/api/cluster-action', raw='[]')[0], 400)
        for path in ('/../server.py', '/static/app.js', '/config.json', '/%2e%2e/secret.env'):
            self.assertEqual(self.request('GET', path)[0], 404, path)
        for path in ('/api/run?run=../state', '/api/log?run=..&role=worker', '/api/log?cluster=qa&role=../../secret.env', '/api/bot?cluster=x&id=a'):
            self.assertEqual(self.request('GET', path)[0], 409, path)
        for body in ({'cluster': 'qa', 'action': 'rm -rf'}, {'cluster': ['qa'], 'action': 'start'}, {'cluster': 'other', 'action': 'start'}):
            self.assertIn(self.request('POST', '/api/cluster-action', body)[0], (409, 500), body)
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'a&id=b', 'action': 'stop'})[0], 409)
        self.assertEqual(self.pids('manager') + self.pids('worker'), [])

    def test_control_real_processes(self):
        self.login()
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'start'}), (409, {'error': 'Manager đang tắt, hãy bật cụm trước'}))
        self.assertTrue(self.cluster('start')['ok'])
        manager, worker = self.pids('manager'), self.pids('worker')
        self.assertEqual((len(manager), len(worker)), (1, 1))
        self.assertEqual(self.cluster('start')['text'], 'Cụm đã chạy sẵn')
        self.assertEqual((self.pids('manager'), self.pids('worker')), (manager, worker))
        self.register('bot1', 'bot2')
        for action, desired, state in (('start', 'online', None), ('pause', 'paused', 'paused'), ('resume', 'online', None), ('drain', 'draining', 'draining'), ('start', 'online', None), ('stop', 'offline', 'offline')):
            self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': action})[0], 200)
            until(lambda: self.bot()['state'] == state if state else self.bot()['owned'], 30)
            until(lambda: not self.state()['leaving'], 30)
            self.assertEqual(self.bot()['desired'], desired)
            self.assertEqual(self.bot('bot2')['desired'], 'offline')
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'nobody', 'action': 'stop'})[0], 409)
        for body in ({'cluster': 'qa', 'id': 'nobody', 'on': True}, {'cluster': 'qa', 'id': 'bot1', 'on': 'yes'}):
            self.assertEqual(self.request('POST', '/api/bot-trace', body)[0], 409)
        self.assertEqual(self.request('GET', '/api/trace-file?cluster=qa&id=bot1&file=live')[0], 409)
        code, body = self.request('POST', '/api/bot-trace', {'cluster': 'qa', 'id': 'bot1', 'on': True})
        if code == 200:  # a worker built with the trace switch
            self.assertTrue(self.bot()['trace'])
            self.assertFalse(self.bot('bot2')['trace'])
            self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'start'})
            until(lambda: self.request('GET', '/api/trace?cluster=qa&id=bot1&file=live')[1]['lines'], 30)
            code, text = self.request('GET', '/api/trace-file?cluster=qa&id=bot1&file=live')
            self.assertEqual((code, 'trace enabled' in text), (200, True))
            self.assertIn('bot1.trace.log', self.last.headers['Content-Disposition'])
            self.assertNotIn(BOT_PASSWORD, text)
            self.request('POST', '/api/bot-trace', {'cluster': 'qa', 'id': 'bot1', 'on': False})
            self.assertFalse(self.bot()['trace'])
            self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'stop'})
            until(lambda: self.bot()['state'] == 'offline', 30)
            until(lambda: not self.state()['leaving'], 30)
        else:
            self.assertIn('trace', body['error'])
        detail = self.request('GET', '/api/bot?cluster=qa&id=bot1')[1]
        self.assertTrue(detail['audit'])
        self.assertIsInstance(detail['config'], dict)

        # Behavior: saved per bot through the manager, shown with its origin, reset back to default.
        rows = lambda: {r['key']: r for r in self.request('GET', '/api/bot?cluster=qa&id=bot1')[1]['behavior']['rows']}
        self.assertEqual((rows()['food_min']['value'], rows()['food_min']['origin']), ('2', 'default'))
        def behave(key, value, bot='bot1'):
            return self.request('POST', '/api/bot-behavior', {'cluster': 'qa', 'id': bot, 'key': key, 'value': value})
        self.assertEqual(behave('food_min', '7')[0], 200)
        self.assertEqual((rows()['food_min']['value'], rows()['food_min']['origin']), ('7', 'bot:bot1'))
        self.assertEqual(behave('food_money', 'bound_then_silver')[0], 200)
        self.assertEqual(rows()['food_money']['value'], 'bound_then_silver')
        other = {r['key']: r for r in self.request('GET', '/api/bot?cluster=qa&id=bot2')[1]['behavior']['rows']}
        self.assertEqual(other['food_min']['origin'], 'default')
        for key, value, text in (('food_min', '51', 'từ 0 đến 50'), ('food_batch', 'x', 'từ 1 đến 50'),
                                 ('revive', 'yes', 'bật hoặc tắt'), ('food_money', 'gold', 'Lựa chọn'),
                                 ('max_sessions', '5', 'Không có mục hành vi')):
            code, body = behave(key, value)
            self.assertEqual(code, 409, key)
            self.assertIn(text, body['error'])
        self.assertEqual(behave('food_min', '3', bot='nobody')[0], 409)
        self.assertEqual(behave('food_min', None)[0], 200)
        self.assertEqual((rows()['food_min']['value'], rows()['food_min']['origin']), ('2', 'default'))
        history = self.request('GET', '/api/bot?cluster=qa&id=bot1')[1]['behavior']['history']
        self.assertEqual([(h['key'], h['old_value'], h['new_value'], h['actor']) for h in history[:2]],
                         [('food_min', '7', None, 'dashboard'), ('food_money', None, 'bound_then_silver', 'dashboard')])

        # Activities: saved order and switch, reset back to default.
        acts = lambda: self.request('GET', '/api/bot?cluster=qa&id=bot1')[1]['behavior']['activities']['rows']
        self.assertEqual(behave('activity_order', 'pirate,main_quest')[0], 200)
        self.assertEqual([a['id'] for a in acts()][:2], ['pirate', 'main_quest'])
        self.assertEqual(behave('main_quest', 'enabled')[0], 200)
        self.assertTrue(acts()[1]['on'])
        self.assertEqual(behave('activity_order', None)[0], 200)
        self.assertEqual([a['id'] for a in acts()][0], 'main_quest')
        self.assertEqual(behave('main_quest', None)[0], 200)

        # A bot is taken out only between two actions, unless told otherwise.
        def leave(**more):
            return self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'pause', **more})
        def settle(status):
            with sqlite3.connect(self.folder / 'state/bots.sqlite', timeout=5) as db:
                db.execute("UPDATE intents SET status=? WHERE bot_id='bot1'", (status,))
            db.close()
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'start'})[0], 200)
        until(lambda: self.bot()['owned'])
        with sqlite3.connect(self.folder / 'state/bots.sqlite', timeout=5) as db:
            db.execute("INSERT INTO intents VALUES('bot1','i1','b1.move','task=100','pending','',1)")
        db.close()
        self.assertTrue(leave()[1]['waiting'])
        self.assertEqual(leave()[0], 409)
        time.sleep(2.5)
        self.assertEqual(self.bot()['desired'], 'online')
        settle('confirmed')
        until(lambda: self.bot()['state'] == 'paused', 5)
        until(lambda: not self.state()['leaving'])
        settle('indeterminate')
        code, body = self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'resume'})
        self.assertEqual((code, 'kéo theo các bot khác' in body['error']), (409, True))
        self.assertEqual(self.bot()['desired'], 'paused')
        settle('confirmed')
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'resume'})[0], 200)
        until(lambda: self.bot()['owned'])
        settle('pending')
        leave()
        self.assertEqual(leave(now=True)[1], {'id': 'bot1', 'desired': 'paused'})
        until(lambda: self.bot()['state'] == 'paused', 5)
        settle('confirmed')

        # A killed worker must not leave its bots looking online.
        self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot2', 'action': 'start'})
        until(lambda: self.bot('bot2')['owned'])
        os.kill(worker[0], signal.SIGKILL)
        began = time.monotonic()
        until(lambda: self.bot('bot2')['state'] == 'lost' and any('Worker đã tắt' in a['text'] for a in self.state()['alerts']), 10)
        self.assertLess(time.monotonic() - began, 10)
        self.assertTrue(self.cluster('start')['ok'])
        until(lambda: self.bot('bot2')['owned'])
        self.assertEqual(self.pids('manager'), manager)

        # Restarting the dashboard leaves the bots alone and finds them again.
        worker = self.pids('worker')
        self.dashboard.terminate()
        self.assertEqual(self.dashboard.wait(10), 0)
        self.assertEqual((self.pids('manager'), self.pids('worker')), (manager, worker))
        self.boot()
        self.login()
        self.assertEqual(self.state()['worker']['pid'], worker[0])

        # A frozen manager fails the command promptly and does not freeze the page.
        os.kill(manager[0], signal.SIGSTOP)
        try:
            self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot2', 'action': 'pause', 'now': True}), (409, {'error': 'Manager không trả lời kịp, lệnh có thể vẫn được chạy sau'}))
            self.assertEqual(self.request('GET', '/api/state')[0], 200)
        finally:
            os.kill(manager[0], signal.SIGCONT)
        until(lambda: self.bot('bot2')['state'] == 'paused')  # the queued command did run
        self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot2', 'action': 'resume'})
        until(lambda: self.bot('bot2')['owned'])

        stop = self.cluster('stop')
        self.assertTrue(stop['ok'], stop)
        self.assertEqual(self.pids('manager') + self.pids('worker'), [])
        self.assertEqual((self.bot('bot2')['desired'], self.state()['resuming']), ('paused', ['bot2']))
        self.assertTrue(self.cluster('start')['ok'])
        until(lambda: self.bot('bot2')['owned'])
        self.assertEqual((self.state()['resuming'], self.bot('bot1')['desired']), ([], 'paused'))

        # After a crash in the middle of an action, starting must not walk into the same failure.
        with sqlite3.connect(self.folder / 'state/bots.sqlite', timeout=5) as db:
            db.execute("INSERT INTO intents VALUES('bot2','i2','b1.move','task=100','indeterminate','',1)")
        db.close()
        os.kill(self.pids('worker')[0], signal.SIGKILL)
        until(lambda: not self.pids('worker'))
        result = self.cluster('start')
        self.assertFalse(result['ok'])
        self.assertIn('bot2', result['text'])
        self.assertEqual(self.pids('worker'), [])
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot2', 'action': 'stop'})[0], 200)
        self.assertTrue(self.cluster('start')['ok'])
        self.assertTrue(self.cluster('stop')['ok'])
        output = ''.join(str(self.request('GET', p)[1]) for p in ('/', '/app.js', '/api/state', '/api/names', '/api/bot?cluster=qa&id=bot2', '/api/log?cluster=qa&role=worker', '/api/log?cluster=qa&role=manager'))
        self.output.flush()
        output += (self.folder / 'dashboard.out').read_text()
        for secret in (TOKEN, BOT_PASSWORD):
            self.assertNotIn(secret, output)
        for name in ('manager.log', 'worker.log'):
            self.assertEqual((self.folder / 'state' / name).stat().st_mode & 0o077, 0)

    def test_double_click_and_wrong_manager(self):
        self.login()
        body = {'cluster': 'qa', 'action': 'start'}
        codes = []
        threads = [threading.Thread(target=lambda: codes.append(post(self.web_port, '/api/cluster-action', body, self.form)[0])) for _ in range(6)]
        for t in threads: t.start()
        for t in threads: t.join()
        until(lambda: not self.state()['operation']['running'])
        self.assertEqual(codes.count(200), 1, codes)
        self.assertEqual((len(self.pids('manager')), len(self.pids('worker'))), (1, 1))
        self.assertTrue(self.cluster('stop')['ok'])
        other = subprocess.Popen([MANAGER, str(self.folder / 'other.sqlite'), str(self.port)], env=dict(os.environ, KTM_ADMIN_TOKEN='z' * 20), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            time.sleep(.3)
            result = self.cluster('start')
            self.assertFalse(result['ok'])
            self.assertIn('Manager', result['text'])
            self.assertEqual(self.pids('worker'), [])
        finally:
            other.kill()
            other.wait()

    def test_secret_files_must_be_private(self):
        (self.folder / 'secret.env').chmod(0o644)
        with self.assertRaises(ValueError):
            read_env(self.folder / 'secret.env')


def post(port, path, body, form=None):
    connection = http.client.HTTPConnection('127.0.0.1', port, timeout=20)
    try:
        connection.request('POST', path, json.dumps(body), {'Content-Type': 'application/json', 'X-Form-Token': form or ''})
        reply = connection.getresponse()
        return reply.status, json.loads(reply.read())
    finally:
        connection.close()


if __name__ == '__main__':
    unittest.main(argv=sys.argv[:1], verbosity=1)
