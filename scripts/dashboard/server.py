#!/usr/bin/env python3
"""Web dashboard for ktmbot processes. Standard library only; see README.md."""
import agents
import behavior
import board
import argparse
import client_release
import hmac
import http.client
import ipaddress
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import secrets
import signal
import ssl
import sqlite3
import threading
import time
from urllib.parse import parse_qs, quote, unquote, urlsplit

from cluster import Cluster, Refused, Rejected
import qr
import skills
import videos
import watch
import web_client
from collector import BOT_ID, JOURNAL_KINDS, Runs, TRACE_DOWNLOAD, xml_names, xml_values

STATIC = {'/': ('index.html', 'text/html'), '/app.js': ('app.js', 'text/javascript'),
          '/style.css': ('style.css', 'text/css'), '/skills.js': ('skills.js', 'text/javascript'),
          '/client': ('client.html', 'text/html'), '/client.js': ('client.js', 'text/javascript'),
          '/videos': ('videos.html', 'text/html'), '/videos.js': ('videos.js', 'text/javascript'),
          '/agents': ('agents.html', 'text/html'), '/agents.js': ('agents.js', 'text/javascript'),
          '/agents.css': ('agents.css', 'text/css'), '/agents-sw.js': ('agents-sw.js', 'text/javascript')}
# Trang agent gọi thẳng GitHub để approve, nên token của Owner không đi qua dashboard.
AGENTS_CSP = ("default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self' https://api.github.com; worker-src 'self'; "
              "img-src data:; base-uri 'none'; form-action 'none'; frame-ancestors 'none'")
DOWNLOAD_STALL = 120    # giây chờ mỗi khối 64 KiB khi tải APK; máy tester chậm hoặc chập chờn vẫn tải tiếp được


class App:
    def __init__(self, path):
        path = Path(path).resolve()
        spec = json.loads(path.read_text())
        base = path.parent
        place = lambda value: base / os.path.expanduser(value)
        # No login: whoever reaches a listen address controls the bots. The token only
        # stops other web pages in the same browser from sending commands.
        self.form = secrets.token_urlsafe(32)
        # "https://host:port" nghe bằng TLS (tls_cert/tls_key): trang xem live cần secure context ngoài localhost.
        entries = [(x.startswith('https://'), x.removeprefix('https://').removeprefix('http://'))
                   for x in spec.get('listen', ['127.0.0.1:8727'])]
        self.tls_listen = {(h, int(p)) for secure, x in entries if secure for h, p in [x.rsplit(':', 1)]}
        self.listen = [(h, int(p)) for _, x in entries for h, p in [x.rsplit(':', 1)]]
        self.tls = None
        if self.tls_listen:
            if not spec.get('tls_cert') or not spec.get('tls_key'):
                raise ValueError('listen https:// cần tls_cert và tls_key')
            self.tls = ssl.create_default_context(ssl.Purpose.CLIENT_AUTH)
            self.tls.load_cert_chain(place(spec['tls_cert']), place(spec['tls_key']))
        self.hosts = {f'{h}:{p}' for h, p in self.listen} | {f'localhost:{p}' for h, p in self.listen if h == '127.0.0.1'}
        self.hosts |= set(spec.get('extra_hosts', []))
        idle = int(spec.get('idle_seconds', 300))
        self.clusters = {}
        for row in spec.get('clusters', []):
            cluster = Cluster(row, base, idle)
            if not BOT_ID.fullmatch(cluster.id) or cluster.id in self.clusters:
                raise ValueError(f'Mã cụm không hợp lệ hoặc bị trùng: {cluster.id}')
            self.clusters[cluster.id] = cluster
        folder = spec.get('web_client_dir')
        self.content_origin = spec.get('content_origin')
        if self.content_origin and urlsplit(self.content_origin).scheme not in ('http', 'https'):
            raise ValueError('content_origin phải là URL http hoặc https')
        self.watch = watch.Watch(self, place(folder) if folder else None, spec.get('web_globals', {}),
                                 spec.get('web_isolation') is True)
        self.config_file, self.web_seen = path, path.read_text()
        self.web_commit = web_client.build_commit(self.watch.web_dir)
        self.web_status = base / web_client.STATUS_FILE
        self.releases = client_release.from_config(path)
        self.agents = agents.from_config(path)
        self.videos = videos.Videos(place(spec['visual_runs'])) if spec.get('visual_runs') else None
        self.runs = Runs([place(x) for x in spec.get('run_folders', [])], idle)
        names = lambda key, tag, attribute: xml_names(place(spec[key]) if spec.get(key) else None, tag, attribute)
        self.names = {'tasks': names('tasks_file', 'Task', 'Title'), 'maps': names('maps_file', 'Map', 'Name'),
                      'skills': names('skills_file', 'TotalSkill', 'Name')}
        # Bảng kỹ năng (KiemTheMobile#340): tên, loại chiêu và tên phái, nhánh.
        self.skills = skills.catalog(place(spec['combat_skills_file']) if spec.get('combat_skills_file') else None)
        self.schools = skills.factions(place(spec['factions_file']) if spec.get('factions_file') else None)
        # Gợi ý cho khóa có x-suggest (schema hành vi): giá trị đọc từ config server, không có danh sách viết tay.
        self.suggest = {'map_types': xml_values(place(spec['maps_file']) if spec.get('maps_file') else None, 'Map', 'MapType')}

    def cluster(self, name):
        if name not in self.clusters:
            raise Refused('Không có cụm này')
        return self.clusters[name]

    def refresh_web(self):
        """Đổi web_client_dir trong cấu hình là trang xem dùng bản mới ngay, không khởi động lại (KiemTheMobile#375).
        Cấu hình đang ghi dở hoặc thư mục thiếu bản web thì giữ bản đang phục vụ."""
        try:
            seen = self.config_file.read_text()    # so nội dung: hai lần ghi sát nhau có thể trùng giờ sửa
            if seen == self.web_seen:
                return
            folder = json.loads(seen).get('web_client_dir')
        except (OSError, ValueError):
            return
        folder = (self.config_file.parent / os.path.expanduser(folder)).resolve() if folder else None
        if folder and (folder / 'index.html').is_file():
            self.watch.web_dir, self.web_commit = folder, web_client.build_commit(folder)
        self.web_seen = seen

    def web_client(self):
        self.refresh_web()
        return web_client.info(self.web_commit, self.web_status)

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
            return {'clusters': [c.state() for c in self.clusters.values()], 'runs': self.runs.list(),
                    'web_client': self.web_client()}
        if path == '/api/web-client':
            return self.web_client()
        if path == '/api/names':
            return self.names
        if path == '/api/run':
            return self.source({'run': query.get('run')})[0].snapshot()
        if path == '/api/bot':
            source, cluster = self.source(query)
            detail = source.detail(query.get('id', ''))
            if detail is None:
                raise Refused('Không có bot này')
            detail.pop('config_history', None)
            detail['config'] = cluster.effective(detail['bot']['id']) if cluster else None
            detail['behavior'] = behavior.form(cluster.behavior_state(detail['bot']['id']) if cluster else None,
                                               self.suggest, [row['text'] for row in detail['log']],
                                               detail['bot'].get('status'))
            if detail['behavior'] and detail['bot'].get('blocked'):
                detail['behavior']['note'] = detail['bot']['blocked']['reason']
            detail['skills'] = skills.panel(detail['skills'], self.skills, self.schools, detail['behavior'])
            return detail
        if path == '/api/intents':
            bot = query.get('id', '')
            if not BOT_ID.fullmatch(bot):
                raise Refused('Mã bot không hợp lệ')
            return self.cluster(query.get('cluster')).intents(bot)
        if path == '/api/trace':
            trace = self.source(query)[0].trace(query.get('id'), query.get('file'))
            if trace is None:
                raise Refused('Không có trace này')
            return trace
        if path == '/api/journal':
            journal = self.source(query)[0].journal(query.get('id'), **self.journal_filter(query, True))
            if journal is None:
                raise Refused('Không có bot này')
            return journal
        if path == '/api/log':
            role = query.get('role')
            if role not in ('manager', 'worker'):
                raise Refused('Không có log này')
            after = query.get('after', '0')
            return {'lines': self.source(query)[0].log_tail(role, int(after) if after.isdecimal() else 0)}
        return None

    @staticmethod
    def journal_filter(query, with_limit):
        """Bộ lọc nhật ký từ query (README "Nhật ký từng bot"); sai thì báo lỗi, không đoán."""
        out = {'q': query.get('q', '')[:200]}
        kinds = query.get('kinds')
        if kinds:
            out['kinds'] = set(kinds.split(','))
            if not out['kinds'] <= set(JOURNAL_KINDS):
                raise Refused('Tham số nhật ký không hợp lệ')
        for key in ('since', 'until') + (('limit',) if with_limit else ()):
            value = query.get(key, '')
            if value and not value.isdecimal():
                raise Refused('Tham số nhật ký không hợp lệ')
            if value:
                out[key] = int(value)
        return out

    def journal_download(self, query):
        found = self.source(query)[0].journal_file(query.get('id'), **self.journal_filter(query, False))
        if found is None:
            raise Refused('Không có bot này')
        if not found[1]:
            raise Refused('Chưa có nhật ký để tải')
        return found

    def download(self, query):
        source = self.source(query)[0]
        path = source.trace_path(query.get('id'), query.get('file'))
        data = source.trace_bytes(path, TRACE_DOWNLOAD)[0] if path else b''
        if not data:
            raise Refused('Chưa có trace để tải')
        return path.name, data

    def post(self, path, body, address=''):
        if path == '/api/intent-release':
            # Không có tài khoản dashboard: người gỡ là tên tự nhập kèm địa chỉ máy.
            values = [body.get(k) for k in ('id', 'intent', 'actor', 'note')]
            if not all(isinstance(v, str) for v in values) or not BOT_ID.fullmatch(values[0]):
                raise Refused('Lệnh không hợp lệ')
            bot, intent, name, note = values[0], values[1], ' '.join(values[2].split()), ' '.join(values[3].split())
            if not name or not note:
                raise Refused('Hãy nhập tên và ghi chú đã kiểm gì')
            return self.cluster(body.get('cluster')).release(bot, intent, f'{name}@{address}', note)
        if path == '/api/bot-trace':
            if not isinstance(body.get('id'), str) or not isinstance(body.get('on'), bool):
                raise Refused('Lệnh không hợp lệ')
            return self.cluster(body.get('cluster')).trace(body['id'], body['on'])
        if path == '/api/bot-action':
            bot = body.get('id')
            if not isinstance(bot, str) or not BOT_ID.fullmatch(bot):
                raise Refused('Mã bot không hợp lệ')
            return self.cluster(body.get('cluster')).bot(bot, body.get('action'), body.get('now') is True)
        if path in ('/api/bot-behavior', '/api/bot-behavior-rollback'):
            bot, scope = body.get('bot', body.get('id')), body.get('scope', 'bot')
            if not isinstance(bot, str) or not BOT_ID.fullmatch(bot):
                raise Refused('Mã bot không hợp lệ')
            if scope not in behavior.SCOPES:
                raise Refused('Chỉ sửa được riêng bot, nhóm hoặc world của bot')
            cluster = self.cluster(body.get('cluster'))
            if path == '/api/bot-behavior-rollback':
                if not isinstance(body.get('audit'), int):
                    raise Refused('Thiếu dòng lịch sử')
                return cluster.behavior_rollback(bot, scope, body['audit'])
            # Kiểm trước bằng cùng luật với manager, rồi chuyển nguyên patch (manager kiểm lại cả bản hợp nhất).
            problems = behavior.patch_problems(cluster.schema()['json'], body.get('patch'))
            if problems:
                raise Rejected(422, problems[0][1], [{'key': k, 'reason': r, 'origin': scope} for k, r in problems])
            base = body.get('base', '')
            if not isinstance(base, str) or len(base) > 64:
                raise Refused('base không hợp lệ')
            return cluster.behavior_write(bot, scope, body['patch'], base)
        if path == '/api/watch-ticket':
            bot = body.get('bot', body.get('id'))
            if not isinstance(bot, str) or not BOT_ID.fullmatch(bot):
                raise Refused('Mã bot không hợp lệ')
            return self.watch.issue(body.get('cluster'), bot)
        if path == '/api/control-ticket':
            bot = body.get('bot')
            if not isinstance(bot, str) or not BOT_ID.fullmatch(bot):
                raise Refused('Mã bot không hợp lệ')
            return self.watch.issue_control(body.get('cluster'), bot, body.get('key'))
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

    def address(self):
        """IP trình duyệt; qua proxy trên chính máy này (tailscale serve) thì lấy X-Forwarded-For."""
        peer = self.client_address[0]
        try:
            if ipaddress.ip_address(peer).is_loopback and (via := self.headers.get('X-Forwarded-For')):
                return str(ipaddress.ip_address(via.split(',')[-1].strip()))
        except ValueError:
            pass
        return peer

    def is_owner(self):
        return agents.is_owner(self.app.agents.spec, self.headers, self.client_address, self.server.server_address[1], self.address(),
                               getattr(self.server, 'secure', False))

    def reply(self, code, body, kind='application/json', headers=()):
        data = body if isinstance(body, bytes) else json.dumps(body, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header('Content-Type', kind + '; charset=utf-8')
        self.send_header('Content-Length', str(len(data)))
        self.send_header('Cache-Control', 'no-store')
        self.send_header('X-Content-Type-Options', 'nosniff')
        self.send_header('Referrer-Policy', 'no-referrer')
        if not any(name == 'Content-Security-Policy' for name, _ in headers):
            self.send_header('Content-Security-Policy', "default-src 'none'; script-src 'self'; style-src 'self'; "
                             "connect-src 'self'; img-src data:; media-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'")
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        if self.command != 'HEAD':
            self.wfile.write(data)

    def do_GET(self):
        self.handle_request(self.read)

    def do_POST(self):
        self.handle_request(self.write)

    def do_HEAD(self):
        if not self.path.startswith('/client/apk/'):
            return self.send_error(501)
        self.handle_request(self.read)

    def handle_request(self, action):
        try:
            # An exact Host list stops DNS rebinding from reaching this private address.
            if self.headers.get('Host') not in self.app.hosts:
                return self.reply(421, {'error': 'Địa chỉ không được phép'})
            action(urlsplit(self.path))
        except Rejected as error:
            self.reply(error.status, {'error': str(error), 'problems': error.problems})
        except Refused as error:
            self.reply(409, {'error': str(error)})
        except sqlite3.Error:
            self.reply(503, {'error': 'Dữ liệu bot đang bận, hãy thử lại'})
        except (BrokenPipeError, ConnectionResetError, TimeoutError):
            self.close_connection = True
        except Exception as error:  # keep serving; details go to the service log only
            self.audit(f'error {type(error).__name__}: {error}')
            self.reply(500, {'error': 'Lỗi trong dashboard, xem log của service'})

    def watch_socket(self, bot):
        """GET /watch/<bot>: nâng cấp lên WebSocket khi vé trong subprotocol đúng, ngược lại 403."""
        origin, key = self.headers.get('Origin'), self.headers.get('Sec-WebSocket-Key', '')
        offered = [x.strip() for x in self.headers.get('Sec-WebSocket-Protocol', '').split(',')]
        upgrade = self.headers.get('Upgrade', '').lower() == 'websocket' and 'upgrade' in self.headers.get('Connection', '').lower()
        if not upgrade or self.headers.get('Sec-WebSocket-Version') != '13' or len(key) != 24:
            return self.reply(400, {'error': 'Không phải yêu cầu WebSocket'})
        if (origin is not None and urlsplit(origin).netloc != self.headers['Host']) or \
                len(offered) != 2 or offered[0] != watch.SUBPROTOCOL or not BOT_ID.fullmatch(bot):
            return self.reply(403, {'error': 'Vé xem không hợp lệ'})
        try:
            found = self.app.watch.connect(offered[1], bot)
        except OSError:
            return self.reply(502, {'error': 'Không nối được kênh xem của worker'})
        if found is None:
            self.audit(f'/watch {bot} refused: vé sai hoặc hết hạn')
            return self.reply(403, {'error': 'Vé xem không hợp lệ hoặc đã hết hạn'})
        hub, cluster = found
        by = self.address()

        def take(ticket):
            # Trang lạ, hoặc chương trình không khai Origin, chỉ được xem.
            answer = self.app.watch.take(ticket, cluster, bot, by) if origin is not None else None
            self.audit(f"/watch {bot} take by={by} {'ok' if answer else 'refused'}")
            return answer

        with hub:
            self.send_response(101, 'Switching Protocols')
            for name, value in (('Upgrade', 'websocket'), ('Connection', 'Upgrade'), ('Sec-WebSocket-Accept', watch.accept_key(key)),
                                ('Sec-WebSocket-Protocol', watch.SUBPROTOCOL)):
                self.send_header(name, value)
            self.end_headers()
            self.wfile.flush()
            self.close_connection = True
            self.audit(f'/watch {bot} open')
            self.connection.settimeout(None)
            watch.bridge(self.connection, hub, bot, take)
            self.audit(f'/watch {bot} closed')

    def watch_page(self, bot):
        """Trang host: vé mới, biến cho bản web, rồi nạp game từ /game/."""
        self.app.refresh_web()
        index = self.app.watch.file('index.html')
        if index is None or not BOT_ID.fullmatch(bot):
            return self.reply(404, {'error': 'Chưa cấu hình web_client_dir hoặc chưa có bản web'})
        cluster = urlsplit(self.path).query and parse_qs(urlsplit(self.path).query).get('cluster', [''])[0]
        ticket = self.app.watch.issue(cluster, bot, page=True)['ticket']
        secure = getattr(self.server, 'secure', False) or self.headers.get('X-Forwarded-Proto') == 'https'
        scheme = 'wss' if secure else 'ws'
        nonce = secrets.token_urlsafe(16)
        scheme_page = 'https' if scheme == 'wss' else 'http'
        extra = {'ktmOrigin': f"{scheme_page}://{self.headers['Host']}/content/"} if self.app.content_origin else {}
        values = {**self.app.watch.globals, **extra, 'watchRoute': f"{scheme}://{self.headers['Host']}/watch/{bot}", 'watchTicket': ticket}
        script = f'<script nonce="{nonce}">Object.assign(window,{json.dumps(values).replace("<", "\\u003c")});{self.app.watch.page_script(cluster, bot)}{web_client.page_script(self.app.web_client())}</script>'
        html = index.read_text(errors='replace').replace('<script', f'<script nonce="{nonce}"', )
        head = html.find('<head>')
        html = html[:head + 6] + '<base href="/game/">' + script + html[head + 6:] if head >= 0 else script + html
        csp = (f"default-src 'self' data: blob:; script-src 'self' 'nonce-{nonce}' 'unsafe-eval' 'wasm-unsafe-eval' blob:; "
               "style-src 'self' 'unsafe-inline'; connect-src * data: blob:; img-src * data: blob:; media-src * data: blob:; "
               "worker-src 'self' blob:; frame-ancestors 'none'; base-uri 'self'")
        self.reply(200, html.encode(), 'text/html', headers=[('Content-Security-Policy', csp), *self.app.watch.isolation_headers()])

    def game_file(self, relative):
        path = self.app.watch.file(relative)
        if path is None:
            return self.reply(404, {'error': 'Không có tệp này'})
        packed = self.app.watch.gzipped(path) if 'gzip' in self.headers.get('Accept-Encoding', '') else None
        body = packed or path
        size = body.stat().st_size
        self.send_response(200)
        self.send_header('Content-Type', self.app.watch.kind(path))
        self.send_header('Content-Length', str(size))
        self.send_header('Vary', 'Accept-Encoding')
        if packed:
            self.send_header('Content-Encoding', 'gzip')
        self.send_header('Cache-Control', 'no-cache')
        self.send_header('X-Content-Type-Options', 'nosniff')
        for name, value in self.app.watch.isolation_headers():
            self.send_header(name, value)
        self.end_headers()
        with body.open('rb') as stream:
            while chunk := stream.read(1 << 16):
                self.wfile.write(chunk)

    def content_proxy(self, url):
        """GET /content/<đường dẫn>: lấy từ content_origin và chuyển tiếp theo khối (dịch vụ content không có CORS)."""
        base = self.app.content_origin
        relative = unquote(url.path[len('/content/'):])
        if not base or '\\' in relative or '\0' in relative or '..' in relative.split('/'):
            return self.reply(404, {'error': 'Không có tệp này'})
        target = urlsplit(base)
        path = target.path.rstrip('/') + '/' + quote(relative) + ('?' + url.query if url.query else '')
        connection = (http.client.HTTPSConnection if target.scheme == 'https' else http.client.HTTPConnection)(target.netloc, timeout=20)
        started = False
        try:
            connection.request('GET', path, headers={'Accept-Encoding': 'identity', 'User-Agent': 'ktmbot-dashboard'})
            upstream = connection.getresponse()
            started = True
            self.send_response(upstream.status)
            self.send_header('Content-Type', upstream.getheader('Content-Type', 'application/octet-stream'))
            length = upstream.getheader('Content-Length')
            if length and length.isdecimal():
                self.send_header('Content-Length', length)
            else:
                self.close_connection = True
            self.send_header('Cache-Control', 'no-cache')
            self.send_header('X-Content-Type-Options', 'nosniff')
            self.end_headers()
            while chunk := upstream.read(1 << 16):
                self.wfile.write(chunk)
        except (OSError, http.client.HTTPException):
            if not started:
                return self.reply(502, {'error': 'Không nối được dịch vụ content'})
            self.close_connection = True
        finally:
            connection.close()

    def client_releases(self):
        """Danh sách bản client, kèm mã QR của trang /client theo đúng địa chỉ đang mở."""
        store = self.app.releases
        secure = getattr(self.server, 'secure', False) or self.headers.get('X-Forwarded-Proto') == 'https'
        page = f"{'https' if secure else 'http'}://{self.headers['Host']}/client"
        try:
            grid = qr.matrix(page)
            code = {'size': len(grid), 'path': qr.svg_path(grid)}
        except ValueError:
            code = None
        self.reply(200, {'configured': store is not None, 'releases': store.list() if store else [], 'page': page, 'qr': code})

    def client_apk(self, name):
        """GET/HEAD /client/apk/<mã bản>: truyền theo khối, có ETag và Range một khoảng để điện thoại tải tiếp."""
        store = self.app.releases
        row = store.get(name) if store else None
        if row is None:
            return self.reply(404, {'error': 'Không có bản này'})
        if row['withdrawn']:
            return self.reply(410, {'error': f"Bản này đã ngừng dùng: {row['withdrawn']}"})
        try:
            stream = (store.dir / name / client_release.APK).open('rb')
        except OSError:
            return self.reply(404, {'error': 'Không có bản này'})
        with stream:
            if os.fstat(stream.fileno()).st_size != row['size']:
                raise Refused('File của bản này bị hỏng, hãy báo người đăng bản')
            self.send_stream(stream, f'"{row["sha256"]}"', 'application/vnd.android.package-archive',
                             (('Content-Disposition', f'attachment; filename="Wayfarer-{row["version"]}.apk"'),))

    def video_file(self, name):
        """GET /videos/<lượt>/<tên>.mp4: video một lượt quay bot (KiemTheMobile#366), tua được nhờ Range."""
        run, _, clip = name.partition('/')
        path = self.app.videos.file(run, clip) if self.app.videos else None
        if path is None:
            return self.reply(404, {'error': 'Không có video này'})
        with path.open('rb') as stream:
            info = os.fstat(stream.fileno())
            self.send_stream(stream, f'"{info.st_mtime_ns:x}-{info.st_size:x}"', 'video/mp4')

    def send_stream(self, stream, tag, kind, extra=()):
        """Gửi file theo khối 64 KiB, có ETag và Range một khoảng."""
        size = os.fstat(stream.fileno()).st_size
        first, last, status = 0, size - 1, 200
        asked = re.fullmatch(r'bytes=([0-9]{0,18})-([0-9]{0,18})', self.headers.get('Range', '').strip())
        if asked and any(asked.groups()) and self.headers.get('If-Range', tag) == tag:
            start, end = asked.groups()
            first = int(start) if start else max(size - int(end), 0)
            last = min(int(end), size - 1) if start and end else size - 1
            status = 206 if first <= last else 416
            if start and end and int(end) < int(start):    # khoảng viết sai thì bỏ qua, gửi cả file
                first, last, status = 0, size - 1, 200
        if tag in self.headers.get('If-None-Match', ''):
            status = 304
        # Chrome chỉ tải tiếp khi phản hồi là HTTP/1.1; vẫn đóng kết nối sau mỗi lượt như các trang khác.
        self.protocol_version = 'HTTP/1.1'
        self.send_response(status)
        for key, value in (('ETag', tag), ('Accept-Ranges', 'bytes'), ('Cache-Control', 'no-cache'),
                           ('X-Content-Type-Options', 'nosniff'), ('Connection', 'close')):
            self.send_header(key, value)
        if status in (206, 416):
            self.send_header('Content-Range', f'bytes {first}-{last}/{size}' if status == 206 else f'bytes */{size}')
        left = last - first + 1 if status in (200, 206) else 0
        if status != 304:
            self.send_header('Content-Length', str(left))
        if left:
            for key, value in (('Content-Type', kind), *extra):
                self.send_header(key, value)
        self.end_headers()
        if self.command == 'HEAD':
            return
        self.connection.settimeout(DOWNLOAD_STALL)
        stream.seek(first)
        try:
            while left and (chunk := stream.read(min(left, 1 << 16))):
                self.wfile.write(chunk)
                left -= len(chunk)
        except OSError:    # tester hủy tải hoặc mất mạng: đã gửi header nên không trả lỗi JSON được nữa
            pass

    def read(self, url):
        if url.path.startswith('/content/'):
            return self.content_proxy(url)
        if url.path.startswith('/watch/'):
            return self.watch_socket(url.path[7:])
        if url.path.startswith('/watch-page/'):
            return self.watch_page(url.path[12:])
        if url.path.startswith('/game/'):
            return self.game_file(unquote(url.path[6:]))
        if url.path.startswith('/client/apk/'):
            return self.client_apk(url.path[12:])
        if url.path.startswith('/videos/'):
            return self.video_file(url.path[8:])
        if url.path == '/api/videos':
            return self.reply(200, {'configured': bool(self.app.videos), 'runs': self.app.videos.list() if self.app.videos else []})
        if url.path == '/api/client-releases':
            return self.client_releases()
        if url.path in STATIC:
            name, kind = STATIC[url.path]
            return self.reply(200, (Path(__file__).parent / 'static' / name).read_bytes(), kind,
                              headers=[('Content-Security-Policy', AGENTS_CSP)] if url.path == '/agents' else ())
        if url.path == '/api/session':
            return self.reply(200, {'form': self.app.form})
        query = {k: v[0] for k, v in parse_qs(url.query).items()}
        if url.path == '/api/agents':
            return self.reply(200, {'configured': True, **self.app.agents.state(self.is_owner())} if self.app.agents else {'configured': False})
        if url.path == '/api/agents/events' and self.app.agents:
            return self.reply(200, self.app.agents.events(query.get('kinds', '').split(',')))
        if url.path == '/api/journal-file':
            name, data = self.app.journal_download(query)
            return self.reply(200, data, 'text/plain', headers=[('Content-Disposition', f'attachment; filename="{name}"')])
        if url.path == '/api/trace-file':
            name, data = self.app.download(query)
            return self.reply(200, data, 'text/plain', headers=[('Content-Disposition', f'attachment; filename="{name}"')])
        result = self.app.get(url.path, query)
        self.reply(404, {'error': 'Không có trang này'}) if result is None else self.reply(200, result)

    def write(self, url):
        length = self.headers.get('Content-Length', '')
        if not length.isdecimal() or int(length) > 65536:
            self.close_connection = True
            return self.reply(413, {'error': 'Nội dung không hợp lệ'})
        raw = self.rfile.read(int(length))
        origin = self.headers.get('Origin')
        # Vé điều khiển bot: trình duyệt luôn gửi Origin với POST, nên thiếu Origin cũng bị chặn.
        if (origin is None and url.path == '/api/control-ticket') or \
                (origin is not None and urlsplit(origin).netloc != self.headers['Host']) or \
                self.headers.get('Content-Type', '').split(';')[0] != 'application/json':
            return self.reply(403, {'error': 'Yêu cầu từ trang khác bị chặn'})
        try:
            body = json.loads(raw)
            assert isinstance(body, dict)
        except (ValueError, AssertionError):
            return self.reply(400, {'error': 'Nội dung không hợp lệ'})
        if not hmac.compare_digest(self.headers.get('X-Form-Token', '').encode(), self.app.form.encode()):
            return self.reply(403, {'error': 'Phiên không hợp lệ, hãy tải lại trang'})
        target = ' '.join(str(body.get(k, ''))[:130] for k in ('cluster', 'id', 'bot', 'scope', 'action', 'on', 'patch', 'audit', 'intent', 'actor', 'note')
                          if k in body).encode('unicode_escape').decode()
        if url.path.startswith('/api/agents/') and self.app.agents:
            if origin is None or not self.is_owner():
                self.audit(f'{url.path} by={self.address()} refused: không phải thiết bị của Owner')
                return self.reply(403, {'error': 'Địa chỉ này chỉ để xem. Hãy mở trang bằng HTTPS từ mạng của Owner hoặc qua Tailscale'})
            try:
                result = self.app.agents.post(url.path, body)
            except board.Refusal as error:
                raise Refused(str(error))
            self.audit(f"{url.path} by={self.address()} {'unknown' if result is None else 'ok'}")
            return self.reply(404, {'error': 'Không có lệnh này'}) if result is None else self.reply(200, result)
        try:
            result = self.app.post(url.path, body, self.address())
        except Refused as error:
            self.audit(f'{url.path} {target} refused: {error}')
            raise
        if result is None:
            return self.reply(404, {'error': 'Không có lệnh này'})
        self.audit(f'{url.path} {target} ok')
        self.reply(200, result)


def start(app):
    """Mở mọi địa chỉ listen (https:// thì bọc TLS) và chạy nền; trả về danh sách server."""
    handler = type('BoundHandler', (Handler,), {'app': app})
    ThreadingHTTPServer.daemon_threads = True
    servers = [ThreadingHTTPServer(address, handler) for address in app.listen]
    for server in servers:
        server.secure = server.server_address[:2] in app.tls_listen
        if server.secure:
            # Bắt tay TLS ở luồng xử lý yêu cầu, không chặn vòng accept.
            server.socket = app.tls.wrap_socket(server.socket, server_side=True, do_handshake_on_connect=False)
        threading.Thread(target=server.serve_forever, daemon=True).start()
    return servers


def serve(config):
    app = App(config)
    stop = threading.Event()
    for name in (signal.SIGTERM, signal.SIGINT):
        signal.signal(name, lambda *_: stop.set())
    servers = start(app)
    if app.agents:
        app.agents.start()
    print('dashboard-ready', ' '.join(f"{'https' if (h, p) in app.tls_listen else 'http'}://{h}:{p}/" for h, p in app.listen), flush=True)
    stop.wait()
    for server in servers:
        server.shutdown()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--config', required=True, help='file cấu hình JSON')
    serve(parser.parse_args().config)
