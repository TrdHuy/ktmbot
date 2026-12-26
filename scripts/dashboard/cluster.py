"""Start and stop one configured manager/worker pair, and forward bot commands to its manager."""
import hashlib
import hmac
import http.client
import json
import os
from pathlib import Path
import signal
import sqlite3
import subprocess
import threading
import time
import urllib.parse

from collector import Source, process_table

BOT_ACTIONS = ('start', 'pause', 'resume', 'drain', 'stop')
ADMIN_TOKEN = 'KTM_ADMIN_TOKEN'
CONTROL_KEY = 'KTM_BOT_CONTROL_KEY'


class Refused(Exception):
    """A request that was not carried out; the text is shown to the operator."""


class Rejected(Refused):
    """Manager hoặc dashboard từ chối giá trị config hành vi: mã HTTP (409, 422) và lỗi theo từng khóa."""

    def __init__(self, status, text, problems=()):
        super().__init__(text)
        self.status, self.problems = status, list(problems)


def read_env(path):
    path = Path(path)
    if path.stat().st_mode & 0o077:
        raise ValueError(f'{path}: cần quyền 0600')
    out = {}
    for number, line in enumerate(path.read_text().splitlines(), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        key, mark, value = line.removeprefix('export ').partition('=')
        if not mark or not key.isidentifier():
            raise ValueError(f'{path}:{number}: sai định dạng TEN=gia_tri')
        if len(value) > 1 and value[0] == value[-1] and value[0] in '"\'':
            value = value[1:-1]
        out[key] = value
    return out


class Cluster:
    """A bot is only taken out between two actions, so none is left unsettled. When one is, the worker settles it from
    server state at the next login, or keeps that bot quarantined until the operator releases the action here."""
    START_WAIT, STOP_WAIT, STEP_WAIT = 10, 30, 180
    LEASE_GRACE = 60  # giây; lease quá hạn lâu hơn là của worker đã chết, không phải worker đang bị đứng

    def __init__(self, spec, base, idle_seconds):
        place = lambda value: str((base / os.path.expanduser(value)).resolve())
        self.id, self.name = spec['id'], spec.get('name') or spec['id']
        self.world = spec.get('world', 'qa')
        self.port = int(spec['manager_port'])
        self.database = place(spec['database'])
        self.log_path = {role: place(spec[role + '_log']) for role in ('manager', 'worker')}
        self.binary = {role: place(spec[role]) for role in ('manager', 'worker')}
        for role, path in self.binary.items():
            if os.path.basename(path) != 'ktmbot-' + role:
                raise ValueError(f'{self.id}: {role} phải trỏ tới ktmbot-{role}')
        secret = read_env(place(spec['env_file']))
        self.token = secret.pop(ADMIN_TOKEN, '')
        if len(self.token) < 16:
            raise ValueError(f'{self.id}: thiếu {ADMIN_TOKEN} (ít nhất 16 ký tự)')
        self.worker_env = {**{k: str(v) for k, v in spec.get('worker_env', {}).items()}, **secret}
        self.worker_env[CONTROL_KEY] = self.control_key()
        hidden = [self.token, self.control_key()] + [v for k, v in secret.items() if any(x in k for x in ('PASS', 'TOKEN', 'SECRET', 'KEY'))]
        self.source = Source(self.database, self.log_path['manager'], self.log_path['worker'], hidden, idle_seconds,
                             place(folder).resolve() if (folder := self.worker_env.get('KTM_BOT_TRACE_DIR')) else None,
                             place(folder).resolve() if (folder := self.worker_env.get('KTM_BOT_JOURNAL_DIR')) else None)
        self.lock = threading.Lock()
        self.children = {}
        self.operation = None
        self.leaving, self.leave_lock = {}, threading.Lock()
        self.resume_file = Path(self.database + '.resume.json')

    def control_key(self):
        """Khóa chung với hub của worker cho yêu cầu điều khiển bot. Tính lại được từ token: dashboard khởi động lại vẫn dùng đúng khóa."""
        return hmac.new(self.token.encode(), f'ktm-control:{self.id}'.encode(), hashlib.sha256).hexdigest()

    def running(self, role):
        self.reap()
        return [row['pid'] for row in process_table().get(('ktmbot-' + role, os.path.realpath(self.database)), [])]

    def reap(self):
        for role, child in list(self.children.items()):
            if child.poll() is not None:
                del self.children[role]

    def state(self):
        self.reap()
        return {'id': self.id, 'name': self.name, 'world': self.world, 'operation': self.operation,
                'leaving': dict(self.leaving), 'resuming': self.resumable(), **self.source.snapshot()}

    def viewer_port(self):
        """Cổng hub kênh xem trên 127.0.0.1 của worker đang chạy (dòng `viewer-port=` trong log), hoặc None."""
        snapshot = self.source.snapshot()
        return self.source.logs['worker'].viewer_port if snapshot['worker'] else None

    def resumable(self):
        try:
            return [b for b in json.loads(self.resume_file.read_text()) if isinstance(b, str)]
        except (OSError, ValueError, TypeError):
            return []

    def held(self, bot_id):
        """Worker chưa trả lease của bot (trả thì expires=0): bot còn trong tay worker, kể cả khi worker đang bị đứng."""
        db = self.source.open()
        try:
            return db.execute('SELECT 1 FROM leases WHERE bot_id=? AND expires>?',
                              (bot_id, int((time.time() - self.LEASE_GRACE) * 1000))).fetchone() is not None
        finally:
            db.close()

    def desired(self):
        db = self.source.open()
        try:
            return dict(db.execute('SELECT id,desired FROM bots').fetchall())
        finally:
            db.close()

    def call(self, method, path, body=None, keep=(), **params):
        """Gọi manager. body là JSON gửi kèm (merge patch). Có keep thì trả (mã, nội dung), mã lỗi trong keep không báo lỗi."""
        connection = http.client.HTTPConnection('127.0.0.1', self.port, timeout=3)
        try:
            query = '?' + urllib.parse.urlencode(params) if params else ''
            headers = {'Authorization': 'Bearer ' + self.token}
            data = None
            if body is not None:
                data = json.dumps(body, ensure_ascii=False).encode()
                headers['Content-Type'] = 'application/json'
            connection.request(method, path + query, body=data, headers=headers)
            reply = connection.getresponse()
            body = json.loads(reply.read(4 * 1024 * 1024))
        except TimeoutError as error:
            # The request may sit in the manager's socket queue and still run once it wakes up.
            raise Refused('Manager không trả lời kịp' + (', lệnh có thể vẫn được chạy sau' if method == 'POST' else '')) from error
        except (OSError, http.client.HTTPException, ValueError) as error:
            raise Refused('Manager không phản hồi') from error
        finally:
            connection.close()
        if reply.status == 401:
            raise Refused('Manager từ chối token; có thể cổng này thuộc manager khác')
        if reply.status == 503:
            raise Refused('Kho đang bận, thử lại')
        if keep and (reply.status in keep or reply.status < 400):
            return reply.status, body
        if reply.status >= 400:
            raise Refused('Manager từ chối: ' + str(body.get('error', reply.status))[:200])
        return body

    def own_manager(self):
        # Another manager may hold the configured port; never send it commands for this DB.
        if not self.running('manager'):
            raise Refused('Manager đang tắt, hãy bật cụm trước')

    def bot(self, bot_id, action, now=False):
        if action not in BOT_ACTIONS:
            raise Refused('Lệnh không hợp lệ')
        self.own_manager()
        desired = self.desired().get(bot_id)
        if desired is None:
            raise Refused('Không có bot này')
        if action in ('start', 'resume'):
            if bot_id in self.leaving and self.leaving[bot_id]['error'] is None:
                raise Refused('Bot đang được dừng, hãy chờ xong')
            self.leaving.pop(bot_id, None)
        elif not now and self.running('worker') and (desired == 'online' or desired == 'draining' and self.held(bot_id)):
            with self.leave_lock:
                if self.leaving.get(bot_id, {'error': ''})['error'] is None:
                    raise Refused('Bot đang chờ làm xong bước hiện tại')
                self.call('POST', '/drain', id=bot_id)
                self.leaving[bot_id] = mine = {'action': action, 'since': time.time(), 'error': None}
            self.source.cached = None
            threading.Thread(target=self.leave, args=(bot_id, action, mine), daemon=True).start()
            return {'id': bot_id, 'waiting': True}
        with self.leave_lock:  # sau lệnh này không còn lệnh chờ nào của bot được gửi nữa
            self.leaving.pop(bot_id, None)
            result = self.call('POST', '/' + action, id=bot_id)
        self.source.cached = None
        return result

    def leave(self, bot_id, action, mine):
        """Worker đã nhận /drain và tự cho bot ra khi xong việc đang làm; chờ nó trả bot rồi ghi trạng thái cuối."""
        error = None
        try:
            deadline = time.monotonic() + self.STEP_WAIT
            while self.held(bot_id) and self.running('worker'):
                if self.leaving.get(bot_id) is not mine:
                    return  # replaced by "now"
                if time.monotonic() > deadline:
                    raise Refused(f'Bot chưa xong bước hiện tại sau {self.STEP_WAIT} giây; bot sẽ dừng khi xong, '
                                  'hoặc bấm Dừng rồi Dừng ngay')
                time.sleep(.04)
            with self.leave_lock:
                if action != 'drain' and self.leaving.get(bot_id) is mine:
                    self.call('POST', '/' + action, id=bot_id)
        except (Refused, OSError, sqlite3.Error) as problem:
            error = str(problem)
        finally:
            if self.leaving.get(bot_id) is mine:
                if error:
                    mine['error'] = error
                else:
                    del self.leaving[bot_id]
            self.source.cached = None

    def intents(self, bot_id):
        """Thao tác treo và lịch sử cách ly, gỡ của bot (README "Thao tác treo và gỡ cách ly")."""
        self.own_manager()
        return {**self.call('GET', '/intents', id=bot_id), 'rows': self.call('GET', '/intents/history', id=bot_id)['rows']}

    def release(self, bot_id, intent, actor, note):
        self.own_manager()
        code, body = self.call('POST', '/intents/release', keep=(404, 409, 422), id=bot_id, intent=intent, actor=actor, note=note)
        if code >= 400:
            raise Refused({404: 'Thao tác này không còn treo, hãy tải lại', 409: 'Hãy bấm Dừng và chờ bot thoát hẳn rồi mới gỡ'}.get(
                code, 'Hãy nhập tên và ghi chú đã kiểm gì'))
        self.source.cached = None
        return body

    def trace(self, bot_id, on):
        self.own_manager()
        if bot_id not in self.desired():
            raise Refused('Không có bot này')
        self.call('POST', '/config', scope='bot', subject=bot_id, key='trace', value='enabled' if on else 'disabled')
        self.source.cached = None
        return {'id': bot_id, 'trace': on}

    def schema(self):
        """Schema hành vi qua manager (GET /behavior/schema); giữ bản theo sha, đổi file thì manager trả bản mới."""
        reply = self.call('GET', '/behavior/schema')
        if getattr(self, 'cached_schema', None) is None or self.cached_schema['sha'] != reply['sha']:
            self.cached_schema = reply
        return self.cached_schema

    def subjects(self, bot_id):
        """{scope: tên} của các lớp ghi đè một bot dùng (bot, nhóm, world của chính bot)."""
        bot = self.call('GET', '/bot', id=bot_id)
        return {'bot': bot['id'], 'group': bot['group'], 'world': bot['world']}

    def behavior_state(self, bot_id):
        """Mọi thứ form hành vi cần: schema, giá trị hiệu lực, file ghi đè từng lớp và lịch sử. None khi manager tắt."""
        try:
            self.own_manager()
            subjects = self.subjects(bot_id)
            files = {scope: {'subject': name, **self.call('GET', '/behavior', scope=scope, subject=name)}
                     for scope, name in subjects.items()}
            history = []
            for scope, name in subjects.items():
                history += self.call('GET', '/behavior/history', scope=scope, subject=name, limit=20)['rows']
            history.sort(key=lambda row: row['id'], reverse=True)
            return {'schema': self.schema(), 'effective': self.call('GET', '/behavior/effective', id=bot_id),
                    'files': files, 'history': history[:30]}
        except Refused:
            return None

    def behavior_write(self, bot_id, scope, patch, base):
        """Ghi một merge patch vào file ghi đè của bot, nhóm hoặc world của bot đó (actor dashboard)."""
        self.own_manager()
        if bot_id not in self.desired():
            raise Refused('Không có bot này')
        subject = self.subjects(bot_id)[scope]
        status, body = self.call('POST', '/behavior', body=patch, keep=(409, 422), scope=scope, subject=subject,
                                 base=base, actor='dashboard')
        self.raise_rejected(status, body)
        self.source.cached = None
        return {'id': bot_id, 'scope': scope, 'subject': subject, **body}

    def behavior_rollback(self, bot_id, scope, audit):
        self.own_manager()
        if bot_id not in self.desired():
            raise Refused('Không có bot này')
        subject = self.subjects(bot_id)[scope]
        status, body = self.call('POST', '/behavior/rollback', keep=(404, 409, 422), scope=scope, subject=subject,
                                 audit=audit, actor='dashboard')
        self.raise_rejected(status, body)
        return {'id': bot_id, 'scope': scope, 'subject': subject, **body}

    @staticmethod
    def raise_rejected(status, body):
        problems = [{'key': p.get('key', ''), 'reason': p.get('reason', ''), 'origin': p.get('origin', '')}
                    for p in (body.get('problems') or [])[:50]] if isinstance(body, dict) else []
        if status == 409:
            raise Rejected(409, 'Có người vừa sửa, tải lại', problems)
        if status in (404, 422):
            raise Rejected(422, 'Manager từ chối: ' + (problems[0]['reason'] if problems else str(status)), problems)

    def effective(self, bot_id):
        try:
            self.own_manager()
            return self.call('GET', '/effective', id=bot_id).get('effective')
        except Refused:
            return None

    def change(self, action):
        if action not in ('start', 'stop'):
            raise Refused('Lệnh không hợp lệ')
        if not self.lock.acquire(blocking=False):
            raise Refused('Cụm đang được bật hoặc tắt, hãy chờ xong')
        self.operation = {'action': action, 'running': True, 'ok': None, 'text': 'Đang bật' if action == 'start' else 'Đang tắt'}
        threading.Thread(target=self.perform, args=(action,), daemon=True).start()

    def perform(self, action):
        ok, text = False, 'Lỗi không xác định'
        try:
            text = self.start() if action == 'start' else self.stop()
            ok = True
        except (Refused, OSError, sqlite3.Error) as error:
            text = str(error)
        finally:
            self.operation = {'action': action, 'running': False, 'ok': ok, 'text': text, 'at': time.time()}
            self.source.cached = None
            self.lock.release()

    def spawn(self, role, arguments, environment):
        log = Path(self.log_path[role])
        log.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
        if log.exists() and log.stat().st_size > 64 * 1024 * 1024:
            log.replace(log.with_name(log.name + '.1'))
        base = {k: os.environ[k] for k in ('PATH', 'HOME', 'LANG', 'TZ', 'LD_LIBRARY_PATH') if k in os.environ}
        with open(os.open(log, os.O_WRONLY | os.O_APPEND | os.O_CREAT, 0o600), 'ab') as stream:
            self.children[role] = subprocess.Popen(
                [self.binary[role], self.database, *arguments], env={**base, **environment},
                cwd=log.parent, stdin=subprocess.DEVNULL, stdout=stream, stderr=subprocess.STDOUT,
                start_new_session=True, umask=0o077)
        return self.children[role]

    def start(self):
        started = []
        Path(self.database).parent.mkdir(parents=True, exist_ok=True, mode=0o700)
        if not self.running('manager'):
            child = self.spawn('manager', [str(self.port)], {ADMIN_TOKEN: self.token})
            started.append('manager')
            deadline = time.monotonic() + self.START_WAIT
            while True:
                if child.poll() is not None:
                    raise Refused(f'Manager thoát ngay với mã {child.returncode}, xem log manager')
                try:
                    self.call('GET', '/health')
                    break
                except Refused:
                    if time.monotonic() > deadline:
                        raise Refused('Manager chưa sẵn sàng sau 10 giây') from None
                    time.sleep(.1)
        if not self.running('worker'):
            child = self.spawn('worker', [self.world], self.worker_env)
            started.append('worker')
            time.sleep(1.5)
            if child.poll() is not None:
                raise Refused(f'Worker thoát ngay với mã {child.returncode}, xem log worker')
        waiting = self.resumable()
        known = self.desired()
        for bot in waiting:
            if known.get(bot) in ('paused', 'draining'):  # draining: xong việc sau khi hết giờ chờ tắt cụm
                self.call('POST', '/resume', id=bot)
        self.resume_file.unlink(missing_ok=True)
        return 'Đã bật ' + ' và '.join(started) if started else 'Cụm đã chạy sẵn'

    def stop(self):
        # Bots leave between actions first and are listed on disk, so the next start brings back
        # exactly these. Never SIGKILL: it would strand actions.
        if self.running('worker') and self.running('manager'):
            online = sorted(b for b, wanted in self.desired().items() if wanted == 'online')
            if online:
                temporary = Path(str(self.resume_file) + '.new')
                temporary.write_text(json.dumps(sorted({*online, *self.resumable()})))
                temporary.replace(self.resume_file)
                self.operation['text'] = f'Đang chờ {len(online)} bot làm xong bước hiện tại'
                for bot in online:
                    try:
                        self.bot(bot, 'pause')
                    except Refused:
                        pass  # already leaving, or the manager refused: checked below
                while any(self.leaving.get(b, {'error': ''})['error'] is None for b in online):
                    time.sleep(.1)
                wanted = self.desired()
                failed = [b for b in online if wanted.get(b) == 'online' or self.held(b)]
                if failed and self.running('worker'):
                    raise Refused('Chưa tắt cụm vì có bot chưa dừng được: ' + ', '.join(failed)[:300])
        stopped = []
        for role in ('worker', 'manager'):
            pids = self.running(role)
            for pid in pids:
                os.kill(pid, signal.SIGTERM)
            deadline = time.monotonic() + self.STOP_WAIT
            while pids and self.running(role):
                if time.monotonic() > deadline:
                    raise Refused(f'{role} chưa thoát sau {self.STOP_WAIT} giây, cần kiểm tra bằng tay')
                time.sleep(.1)
            if pids:
                stopped.append(role)
        return 'Đã tắt ' + ' và '.join(stopped) if stopped else 'Cụm đã tắt sẵn'
