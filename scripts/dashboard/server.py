#!/usr/bin/env python3
"""Web dashboard for ktmbot processes. Standard library only; see README.md."""
import behavior
import argparse
import getpass
import hashlib
import hmac
from http.cookies import CookieError, SimpleCookie
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import secrets
import signal
import sqlite3
import sys
import threading
import time
from urllib.parse import parse_qs, urlsplit

from cluster import Cluster, Refused
from collector import BOT_ID, Runs, TRACE_DOWNLOAD, xml_names

STATIC = {'/': ('index.html', 'text/html'), '/app.js': ('app.js', 'text/javascript'),
          '/style.css': ('style.css', 'text/css')}
SESSION_SECONDS = 12 * 3600
COOKIE = 'ktmbot_dashboard'


def hash_password(password, salt=None):
    salt = salt or secrets.token_bytes(16)
    return salt.hex() + ':' + hashlib.scrypt(password.encode(), salt=salt, n=2**14, r=8, p=1).hex()


def check_password(password, stored):
    return hmac.compare_digest(hash_password(password, bytes.fromhex(stored.split(':')[0])), stored)


class Guard:
    """Sessions plus a login throttle."""
    TRIES, WINDOW, SESSIONS = 5, 60, 32

    def __init__(self, stored):
        self.stored = stored
        self.sessions, self.failed = {}, {}
        self.lock = threading.Lock()

    def login(self, address, password):
        now = time.monotonic()
        with self.lock:
            # Counted before hashing, so parallel guesses cannot slip past the limit.
            self.failed = {a: r for a, r in ((a, [t for t in r if now - t < self.WINDOW]) for a, r in self.failed.items()) if r}
            if len(self.failed.get(address, ())) >= self.TRIES:
                raise Refused('Sai quá nhiều lần, hãy chờ 1 phút')
            self.failed.setdefault(address, []).append(now)
            if not check_password(password, self.stored):
                raise Refused('Sai mật khẩu')
            self.failed.pop(address, None)
            self.sessions = {k: v for k, v in self.sessions.items() if v[1] > now}
            if len(self.sessions) >= self.SESSIONS:
                self.sessions.pop(next(iter(self.sessions)))
            key, form = secrets.token_urlsafe(32), secrets.token_urlsafe(32)
            self.sessions[key] = (form, now + SESSION_SECONDS)
            return key, form

    def session(self, key):
        with self.lock:
            row = self.sessions.get(key)
            return row[0] if row and row[1] > time.monotonic() else None

    def logout(self, key):
        with self.lock:
            self.sessions.pop(key, None)


class App:
    def __init__(self, path):
        path = Path(path).resolve()
        spec = json.loads(path.read_text())
        base = path.parent
        place = lambda value: base / os.path.expanduser(value)
        hash_file = place(spec['password_file'])
        if hash_file.stat().st_mode & 0o077:
            raise ValueError(f'{hash_file}: cần quyền 0600')
        self.guard = Guard(hash_file.read_text().strip())
        self.listen = [(h, int(p)) for h, p in (x.rsplit(':', 1) for x in spec.get('listen', ['127.0.0.1:8727']))]
        self.hosts = {f'{h}:{p}' for h, p in self.listen} | {f'localhost:{p}' for h, p in self.listen if h == '127.0.0.1'}
        self.hosts |= set(spec.get('extra_hosts', []))
        idle = int(spec.get('idle_seconds', 180))
        self.clusters = {}
        for row in spec.get('clusters', []):
            cluster = Cluster(row, base, idle)
            if not BOT_ID.fullmatch(cluster.id) or cluster.id in self.clusters:
                raise ValueError(f'Mã cụm không hợp lệ hoặc bị trùng: {cluster.id}')
            self.clusters[cluster.id] = cluster
        self.runs = Runs([place(x) for x in spec.get('run_folders', [])], idle)
        names = lambda key, tag, attribute: xml_names(place(spec[key]) if spec.get(key) else None, tag, attribute)
        self.names = {'tasks': names('tasks_file', 'Task', 'Title'), 'maps': names('maps_file', 'Map', 'Name')}

    def cluster(self, name):
        if name not in self.clusters:
            raise Refused('Không có cụm này')
        return self.clusters[name]

    def source(self, query):
        """(read model, cluster or None) for a configured cluster or a view-only run."""
        if query.get('cluster'):
            cluster = self.cluster(query['cluster'])
            return cluster.source, cluster
        source = self.runs.source(query.get('run'))
        if source is None:
            raise Refused('Không có lượt chạy này')
        return source, None

    def get(self, path, query):
        if path == '/api/state':
            return {'clusters': [c.state() for c in self.clusters.values()], 'runs': self.runs.list()}
        if path == '/api/names':
            return self.names
        if path == '/api/run':
            return self.source({'run': query.get('run')})[0].snapshot()
        if path == '/api/bot':
            source, cluster = self.source(query)
            detail = source.detail(query.get('id', ''))
            if detail is None:
                raise Refused('Không có bot này')
            detail['config'] = cluster.effective(detail['bot']['id']) if cluster else None
            detail['behavior'] = behavior.view(detail['config'], detail.pop('config_history', []))
            return detail
        if path == '/api/trace':
            trace = self.source(query)[0].trace(query.get('id'), query.get('file'))
            if trace is None:
                raise Refused('Không có trace này')
            return trace
        if path == '/api/log':
            role = query.get('role')
            if role not in ('manager', 'worker'):
                raise Refused('Không có log này')
            after = query.get('after', '0')
            return {'lines': self.source(query)[0].log_tail(role, int(after) if after.isdecimal() else 0)}
        return None

    def download(self, query):
        source = self.source(query)[0]
        path = source.trace_path(query.get('id'), query.get('file'))
        data = source.trace_bytes(path, TRACE_DOWNLOAD)[0] if path else b''
        if not data:
            raise Refused('Chưa có trace để tải')
        return path.name, data

    def post(self, path, body):
        if path == '/api/bot-trace':
            if not isinstance(body.get('id'), str) or not isinstance(body.get('on'), bool):
                raise Refused('Lệnh không hợp lệ')
            return self.cluster(body.get('cluster')).trace(body['id'], body['on'])
        if path == '/api/bot-action':
            bot = body.get('id')
            if not isinstance(bot, str) or not BOT_ID.fullmatch(bot):
                raise Refused('Mã bot không hợp lệ')
            return self.cluster(body.get('cluster')).bot(bot, body.get('action'), body.get('now') is True)
        if path == '/api/bot-behavior':
            bot, key, value = body.get('id'), body.get('key'), body.get('value')
            if not isinstance(bot, str) or not BOT_ID.fullmatch(bot):
                raise Refused('Mã bot không hợp lệ')
            if value is not None and behavior.problem(key, value):
                raise Refused(behavior.problem(key, value))
            if key not in behavior.KEYS:
                raise Refused('Không có mục hành vi này')
            return self.cluster(body.get('cluster')).behavior(bot, key, value)
        if path == '/api/cluster-action':
            self.cluster(body.get('cluster')).change(body.get('action'))
            return {'accepted': True}
        return None


class Handler(BaseHTTPRequestHandler):
    server_version, sys_version = 'ktmbot-dashboard', ''
    timeout = 15
    app = None

    def log_message(self, *_):
        pass

    def audit(self, text):
        print(time.strftime('%F %T'), self.client_address[0], text, flush=True)

    def reply(self, code, body, kind='application/json', headers=()):
        data = body if isinstance(body, bytes) else json.dumps(body, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header('Content-Type', kind + '; charset=utf-8')
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Referrer-Policy', 'no-referrer')
        self.send_header('Content-Security-Policy', "default-src 'none'; script-src 'self'; style-src 'self'; "
                         "connect-src 'self'; img-src data:; base-uri 'none'; form-action 'none'; frame-ancestors 'none'")
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(data)

    def session(self):
        try:
            jar = SimpleCookie(self.headers.get('Cookie', ''))
        except CookieError:
            return None, None
        key = jar[COOKIE].value if COOKIE in jar else ''
        return key, self.app.guard.session(key)

    def do_GET(self):
        self.handle_request(self.read)

    def do_POST(self):
        self.handle_request(self.write)

    def handle_request(self, action):
        try:
            # An exact Host list stops DNS rebinding from reaching this private address.
            if self.headers.get('Host') not in self.app.hosts:
                return self.reply(421, {'error': 'Địa chỉ không được phép'})
            action(urlsplit(self.path))
        except Refused as error:
            self.reply(409, {'error': str(error)})
        except sqlite3.Error:
            self.reply(503, {'error': 'Dữ liệu bot đang bận, hãy thử lại'})
        except (BrokenPipeError, ConnectionResetError, TimeoutError):
            self.close_connection = True
        except Exception as error:  # keep serving; details go to the service log only
            self.audit(f'error {type(error).__name__}: {error}')
            self.reply(500, {'error': 'Lỗi trong dashboard, xem log của service'})

    def read(self, url):
        if url.path in STATIC:
            name, kind = STATIC[url.path]
            return self.reply(200, (Path(__file__).parent / 'static' / name).read_bytes(), kind)
        _, form = self.session()
        if form is None:
            return self.reply(401, {'error': 'Chưa đăng nhập'})
        if url.path == '/api/session':
            return self.reply(200, {'form': form})
        query = {k: v[0] for k, v in parse_qs(url.query).items()}
        if url.path == '/api/trace-file':
            name, data = self.app.download(query)
            return self.reply(200, data, 'text/plain', headers=[('Content-Disposition', f'attachment; filename="{name}"')])
        result = self.app.get(url.path, query)
        self.reply(404, {'error': 'Không có trang này'}) if result is None else self.reply(200, result)

    def write(self, url):
        length = self.headers.get('Content-Length', '')
        if not length.isdecimal() or int(length) > 4096:
            self.close_connection = True
            return self.reply(413, {'error': 'Nội dung không hợp lệ'})
        raw = self.rfile.read(int(length))
        origin = self.headers.get('Origin')
        if (origin is not None and urlsplit(origin).netloc != self.headers['Host']) or \
                self.headers.get('Content-Type', '').split(';')[0] != 'application/json':
            return self.reply(403, {'error': 'Yêu cầu từ trang khác bị chặn'})
        try:
            body = json.loads(raw)
            assert isinstance(body, dict)
        except (ValueError, AssertionError):
            return self.reply(400, {'error': 'Nội dung không hợp lệ'})
        if url.path == '/api/login':
            password = body.get('password')
            try:
                key, form = self.app.guard.login(self.client_address[0], password if isinstance(password, str) else '')
            except Refused as error:
                self.audit('login refused')
                return self.reply(401, {'error': str(error)})
            self.audit('login')
            return self.reply(200, {'form': form}, headers=[(
                'Set-Cookie', f'{COOKIE}={key}; HttpOnly; SameSite=Strict; Path=/; Max-Age={SESSION_SECONDS}')])
        key, form = self.session()
        if form is None:
            return self.reply(401, {'error': 'Chưa đăng nhập'})
        if not hmac.compare_digest(self.headers.get('X-Form-Token', '').encode(), form.encode()):
            return self.reply(403, {'error': 'Phiên không hợp lệ, hãy tải lại trang'})
        if url.path == '/api/logout':
            self.app.guard.logout(key)
            return self.reply(200, {}, headers=[('Set-Cookie', f'{COOKIE}=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0')])
        target = ' '.join(str(body.get(k, ''))[:130] for k in ('cluster', 'id', 'action', 'on')).encode('unicode_escape').decode()
        try:
            result = self.app.post(url.path, body)
        except Refused as error:
            self.audit(f'{url.path} {target} refused: {error}')
            raise
        if result is None:
            return self.reply(404, {'error': 'Không có lệnh này'})
        self.audit(f'{url.path} {target} ok')
        self.reply(200, result)


def set_password(path):
    path = Path(path)
    password = getpass.getpass('Mật khẩu mới: ') if sys.stdin.isatty() else sys.stdin.readline().rstrip('\n')
    if len(password) < 10:
        raise SystemExit('Mật khẩu cần ít nhất 10 ký tự')
    if sys.stdin.isatty() and getpass.getpass('Nhập lại: ') != password:
        raise SystemExit('Hai lần nhập không giống nhau')
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    temporary = path.with_name(path.name + '.new')
    temporary.unlink(missing_ok=True)
    with open(os.open(temporary, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'w') as stream:
        stream.write(hash_password(password) + '\n')
    temporary.replace(path)
    print('Đã lưu. Khởi động lại dashboard để áp dụng.')


def serve(config):
    app = App(config)
    handler = type('BoundHandler', (Handler,), {'app': app})
    ThreadingHTTPServer.daemon_threads = True
    servers = [ThreadingHTTPServer(address, handler) for address in app.listen]
    stop = threading.Event()
    for name in (signal.SIGTERM, signal.SIGINT):
        signal.signal(name, lambda *_: stop.set())
    for server in servers:
        threading.Thread(target=server.serve_forever, daemon=True).start()
    print('dashboard-ready', ' '.join(f'http://{h}:{p}/' for h, p in app.listen), flush=True)
    stop.wait()
    for server in servers:
        server.shutdown()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument('--config', help='file cấu hình JSON')
    group.add_argument('--set-password', metavar='FILE', help='ghi mật khẩu đăng nhập đã băm vào FILE')
    options = parser.parse_args()
    set_password(options.set_password) if options.set_password else serve(options.config)
