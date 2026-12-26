#!/usr/bin/env python3
"""Kênh xem của dashboard (#228): vé, WebSocket RFC6455, chuyển bản ghi từ hub giả, nút Xem trong game."""
import base64
import gzip
import http.client
import json
from pathlib import Path
import secrets
import shutil
import socket
import sqlite3
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'scripts/dashboard'))
sys.dont_write_bytecode = True
import collector
import server
import watch

SECRET = 'adm-' + secrets.token_hex(12)


def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def until(check, seconds=8):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if value := check():
            return value
        time.sleep(.02)
    raise AssertionError('condition not met in time')


def record(kind, payload):
    return bytes([kind]) + struct.pack('<I', len(payload)) + payload


class FakeHub:
    """Hub giả theo viewer.hpp: nhận `WATCH <bot>\\n`, phát các bản ghi đã cho, ghi lại mọi byte nhận thêm."""

    def __init__(self, records, hold=True):
        self.records, self.hold = records, hold
        self.socket = socket.socket()
        self.socket.bind(('127.0.0.1', 0))
        self.socket.listen(4)
        self.port = self.socket.getsockname()[1]
        self.received, self.closed, self.gone = b'', threading.Event(), threading.Event()
        self.on_take = b''   # phát một lần khi nhận TAKE (loại 17)
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        conn, _ = self.socket.accept()
        conn.settimeout(5)
        while b'\n' not in self.received:
            self.received += conn.recv(1024)
        try:
            for item in self.records:
                for at in range(0, len(item), 7 if len(item) < 4096 else 65536):   # cắt nhỏ để thử ghép bản ghi
                    conn.sendall(item[at:at + (7 if len(item) < 4096 else 65536)])
                time.sleep(.005)
        except OSError:
            self.gone.set()   # dashboard đã đóng kết nối tới hub
            conn.close()
            return
        conn.settimeout(.5)
        while self.hold:
            try:
                data = conn.recv(1024)
            except socket.timeout:
                if self.closed.is_set():
                    break
                continue
            except OSError:
                break
            if not data:
                break
            self.received += data
            if self.on_take and b'\x11' in self.received:
                conn.sendall(self.on_take)
                self.on_take = b''
        conn.close()

    def stop(self):
        self.closed.set()
        self.hold = False


class Client:
    def __init__(self, port, bot='bot1', protocols=None, key=None, origin=None):
        self.socket = socket.create_connection(('127.0.0.1', port), timeout=5)
        self.key = key or base64.b64encode(secrets.token_bytes(16)).decode()
        lines = [f'GET /watch/{bot} HTTP/1.1', f'Host: 127.0.0.1:{port}', 'Upgrade: websocket', 'Connection: Upgrade',
                 f'Sec-WebSocket-Key: {self.key}', 'Sec-WebSocket-Version: 13']
        if protocols:
            lines.append('Sec-WebSocket-Protocol: ' + ', '.join(protocols))
        if origin:
            lines.append('Origin: ' + origin)
        self.socket.sendall(('\r\n'.join(lines) + '\r\n\r\n').encode())
        raw = b''
        while b'\r\n\r\n' not in raw:
            chunk = self.socket.recv(4096)
            if not chunk:
                break
            raw += chunk
        head, _, self.buffer = raw.partition(b'\r\n\r\n')
        self.status = int(head.split()[1])
        self.headers = {k.lower(): v for k, _, v in (l.decode().partition(': ') for l in head.split(b'\r\n')[1:])}

    def send(self, opcode, payload=b''):
        mask = secrets.token_bytes(4)
        n = len(payload)
        length = bytes([128 | n]) if n < 126 else bytes([128 | 126]) + struct.pack('>H', n)
        self.socket.sendall(bytes([0x80 | opcode]) + length + mask + bytes(b ^ mask[i & 3] for i, b in enumerate(payload)))

    def need(self, n):
        while len(self.buffer) < n:
            chunk = self.socket.recv(65536)
            if not chunk:
                raise EOFError
            self.buffer += chunk

    def message(self):
        self.need(2)
        opcode, n, at = self.buffer[0] & 15, self.buffer[1] & 127, 2
        if n == 126:
            self.need(4)
            n, at = struct.unpack('>H', self.buffer[2:4])[0], 4
        elif n == 127:
            self.need(10)
            n, at = struct.unpack('>Q', self.buffer[2:10])[0], 10
        self.need(at + n)
        payload, self.buffer = self.buffer[at:at + n], self.buffer[at + n:]
        return opcode, payload

    def close(self):
        self.socket.close()


class WatchTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.hub = None
        db = sqlite3.connect(self.folder / 'bots.sqlite')
        db.executescript('''CREATE TABLE bots(id TEXT PRIMARY KEY,world TEXT,group_name TEXT,account TEXT,role_id INTEGER DEFAULT 0,profile TEXT,desired TEXT,status TEXT,updated_at INTEGER);
          CREATE TABLE leases(bot_id TEXT PRIMARY KEY,worker TEXT,epoch INTEGER,expires INTEGER);
          CREATE TABLE audit(id INTEGER PRIMARY KEY AUTOINCREMENT,at_ms INTEGER,action TEXT,bot_id TEXT,detail TEXT);
          CREATE TABLE intents(bot_id TEXT,intent_id TEXT,operation TEXT,before_state TEXT,status TEXT,server_result TEXT DEFAULT '',at_ms INTEGER,PRIMARY KEY(bot_id,intent_id));''')
        now = int(time.time() * 1000)
        for name, desired in (('bot1', 'online'), ('bot2', 'offline')):
            db.execute('INSERT INTO bots VALUES(?,?,?,?,?,?,?,?,?)', (name, 'qa', 'g', name, 1, 'eco', desired, 'online', now))
            db.execute('INSERT INTO leases VALUES(?,?,?,?)', (name, 'wk', 1, now + 600000))
        db.commit()
        db.close()
        for name in ('ktmbot-manager', 'ktmbot-worker'):
            (self.folder / name).write_text('')
        env = self.folder / 'secret.env'
        env.write_text(f'KTM_ADMIN_TOKEN={SECRET}\n')
        env.chmod(0o600)
        (self.folder / 'web').mkdir()
        (self.folder / 'web/index.html').write_text('<html><head><title>g</title></head><body><script>start()</script></body></html>')
        (self.folder / 'web/index.wasm').write_bytes(b'\0asm\1\0\0\0')
        (self.folder / 'web/index.pck').write_bytes(b'pck')
        (self.folder / 'secret.txt').write_text('x')
        self.config = {'listen': ['127.0.0.1:0'], 'run_folders': [], 'web_client_dir': 'web',
                       'clusters': [{'id': 'qa', 'name': 'QA', 'manager': 'ktmbot-manager', 'worker': 'ktmbot-worker',
                                     'database': 'bots.sqlite', 'manager_port': 1, 'manager_log': 'manager.log',
                                     'worker_log': 'worker.log', 'env_file': 'secret.env'}]}
        self.database = str((self.folder / 'bots.sqlite').resolve())
        self.worker_up = True
        original = collector.process_table
        collector.process_table = lambda: ({('ktmbot-worker', self.database): [{'pid': 1, 'start': 1, 'cpu_ticks': 0, 'rss': 0}]}
                                           if self.worker_up else {})
        self.addCleanup(setattr, collector, 'process_table', original)
        self.start()

    def start(self):
        (self.folder / 'config.json').write_text(json.dumps(self.config))
        self.app = server.App(self.folder / 'config.json')
        self.app.hosts = set()
        handler = type('H', (server.Handler,), {'app': self.app})
        ThreadingHTTPServer.daemon_threads = True
        self.http = ThreadingHTTPServer(('127.0.0.1', 0), handler)
        self.port = self.http.server_address[1]
        self.app.hosts = {f'127.0.0.1:{self.port}'}
        threading.Thread(target=self.http.serve_forever, daemon=True).start()
        self.addCleanup(self.http.server_close)
        self.addCleanup(self.http.shutdown)

    def serve_hub(self, records, hold=True):
        self.hub = FakeHub(records, hold)
        self.addCleanup(self.hub.stop)
        (self.folder / 'worker.log').write_text(f'worker-ready=PASS\nviewer-port={self.hub.port}\n')
        return self.hub

    def post(self, path, body):
        form = json.loads(self.get('/api/session')[1])['form']
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        c.request('POST', path, json.dumps(body), {'Content-Type': 'application/json', 'X-Form-Token': form})
        r = c.getresponse()
        data = r.read()
        c.close()
        return r.status, json.loads(data)

    def get(self, path):
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        c.request('GET', path)
        r = c.getresponse()
        data = r.read().decode(errors='replace')
        c.close()
        self.last = r
        return r.status, data

    def ticket(self, bot='bot1'):
        status, body = self.post('/api/watch-ticket?cluster=qa&bot=' + bot, {'cluster': 'qa', 'bot': bot})
        self.assertEqual(status, 200, body)
        return body['ticket']

    def ws(self, ticket, bot='bot1', **kw):
        return Client(self.port, bot, ['ktm-watch', ticket], **kw)

    # --- vé ---
    def test_ticket_only_for_online_bot_with_hub(self):
        self.serve_hub([])
        self.assertGreaterEqual(len(self.ticket()), 40)
        status, body = self.post('/api/watch-ticket', {'cluster': 'qa', 'bot': 'bot2'})   # bot đặt "Dừng" -> đang dừng
        self.assertEqual(status, 409)
        self.assertIn('chưa online', body['error'])
        self.assertEqual(self.post('/api/watch-ticket', {'cluster': 'qa', 'bot': 'nope'})[0], 409)
        self.worker_up = False
        self.app.clusters['qa'].source.cached = None
        self.assertEqual(self.post('/api/watch-ticket', {'cluster': 'qa', 'bot': 'bot1'})[0], 409)

    def test_ticket_needs_form_token(self):
        self.serve_hub([])
        c = http.client.HTTPConnection('127.0.0.1', self.port)
        c.request('POST', '/api/watch-ticket', json.dumps({'cluster': 'qa', 'bot': 'bot1'}), {'Content-Type': 'application/json'})
        self.assertEqual(c.getresponse().status, 403)

    def test_ticket_unit_single_use_expiry_and_bot(self):
        now = [100.0]
        tickets = watch.Tickets(60, lambda: now[0])
        a, b, c = (tickets.issue('qa', 'bot1') for _ in range(3))
        self.assertEqual(len({a, b, c}), 3)
        self.assertEqual(tickets.redeem(a, 'bot1'), 'qa')
        self.assertIsNone(tickets.redeem(a, 'bot1'), 'dùng một lần')
        self.assertIsNone(tickets.redeem(b, 'bot2'), 'sai bot')
        self.assertIsNone(tickets.redeem(b, 'bot1'), 'vé sai bot cũng bị hủy')
        now[0] += 59.9
        self.assertEqual(tickets.redeem(c, 'bot1'), 'qa')
        d = tickets.issue('qa', 'bot1')
        page = tickets.issue('qa', 'bot1', page=True)
        now[0] += 60.1
        self.assertIsNone(tickets.redeem(d, 'bot1'), 'hết hạn')
        # Vé của trang xem chờ game web tải xong (điện thoại có thể mất vài phút) nhưng vẫn có hạn.
        self.assertEqual(tickets.redeem(page, 'bot1'), 'qa')
        late = tickets.issue('qa', 'bot1', page=True)
        now[0] += 600.1
        self.assertIsNone(tickets.redeem(late, 'bot1'), 'vé trang cũng hết hạn')

    # --- WebSocket ---
    def test_rfc6455_accept_key(self):
        self.assertEqual(watch.accept_key('dGhlIHNhbXBsZSBub25jZQ=='), 's3pPLMBiTxaQ9kYGzzhZRbK+xOo=')

    def test_bad_tickets_get_403(self):
        self.serve_hub([])
        for protocols in (['ktm-watch', 'khong-co'], ['ktm-watch'], ['khac', self.ticket()], None):
            client = Client(self.port, 'bot1', protocols)
            self.assertEqual(client.status, 403, protocols)
            client.close()
        wrong = self.ticket()
        client = Client(self.port, 'bot2', ['ktm-watch', wrong])
        self.assertEqual(client.status, 403, 'vé của bot khác')
        client.close()
        client = self.ws(wrong, 'bot1')
        self.assertEqual(client.status, 403, 'vé đã bị hủy sau lần thử sai bot')
        client.close()
        client = self.ws(self.ticket(), origin='http://evil.example')
        self.assertEqual(client.status, 403, 'Origin lạ')
        client.close()

    def test_expired_ticket_gets_403(self):
        self.serve_hub([])
        self.app.watch.tickets.seconds = -1
        client = self.ws(self.ticket())
        self.assertEqual(client.status, 403)
        client.close()

    def test_forwards_exact_records_and_viewer_reaches_no_hub_byte(self):
        records = [record(0, bytes(range(256)) * 300), record(1, b'\x05\0\0\0\x6b\0'), record(2, b''), record(0, b'live'), record(3, 'chậm'.encode())]
        records.pop()   # giữ kết nối mở để thử dữ liệu lên
        hub = self.serve_hub(records)
        client = self.ws(self.ticket())
        self.assertEqual(client.status, 101)
        self.assertEqual(client.headers['sec-websocket-accept'], watch.accept_key(client.key))
        self.assertEqual(client.headers['sec-websocket-protocol'], 'ktm-watch')
        for item in records:
            self.assertEqual(client.message(), (2, item))
        until(lambda: hub.received == b'WATCH bot1\n')
        client.send(2, record(18, b'\x6b\0goi-game'))    # chưa có quyền điều khiển
        client.send(9, b'hi')
        self.assertEqual(client.message(), (10, b'hi'))
        client.send(2, b'goi-gia-len-server')
        opcode, payload = client.message()
        self.assertEqual((opcode, struct.unpack('>H', payload[:2])[0]), (8, 1002), 'dữ liệu lạ thì đóng')
        time.sleep(.3)
        self.assertEqual(hub.received, b'WATCH bot1\n', 'không byte nào của trình duyệt tới hub')
        client.close()

    def test_end_record_closes_websocket(self):
        end = record(3, 'bot mất kết nối'.encode())
        self.serve_hub([record(2, b''), end], hold=True)
        client = self.ws(self.ticket())
        self.assertEqual(client.message(), (2, record(2, b'')))
        self.assertEqual(client.message(), (2, end))
        self.assertEqual(client.message()[0], 8)
        client.close()

    def test_hub_closing_closes_websocket(self):
        hub = self.serve_hub([record(2, b'')])
        client = self.ws(self.ticket())
        self.assertEqual(client.message()[0], 2)
        hub.stop()
        opcode, payload = client.message()
        self.assertEqual((opcode, struct.unpack('>H', payload[:2])[0]), (8, 1001))
        client.close()

    def test_slow_browser_is_dropped_and_hub_released(self):
        hub = self.serve_hub([record(0, b'x' * 65536) for _ in range(160)])   # 10 MiB, trình duyệt không đọc
        client = self.ws(self.ticket())
        client.socket.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
        self.assertEqual(client.status, 101)
        until(hub.gone.is_set, 15)   # dashboard bỏ trình duyệt chậm và nhả hub
        client.close()

    def test_control_frames_garbage_is_protocol_error(self):
        self.serve_hub([])
        client = self.ws(self.ticket())
        client.socket.sendall(b'\x82\x01\x00')   # không che
        opcode, payload = client.message()
        self.assertEqual((opcode, struct.unpack('>H', payload[:2])[0]), (8, 1002))
        client.close()

    # --- trang host và tệp tĩnh ---
    def test_large_game_file_is_served_gzipped_when_accepted(self):
        self.serve_hub([])
        raw = bytes(range(256)) * 1024  # 256 KiB, đủ lớn để nén
        (self.folder / 'web/index.side.wasm').write_bytes(raw)
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        c.request('GET', '/game/index.side.wasm', headers={'Accept-Encoding': 'gzip, br'})
        r = c.getresponse(); body = r.read(); c.close()
        self.assertEqual((r.status, r.headers['Content-Encoding'], r.headers['Content-Type']), (200, 'gzip', 'application/wasm'))
        self.assertLess(len(body), len(raw))
        self.assertEqual(gzip.decompress(body), raw)
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        c.request('GET', '/game/index.side.wasm')
        r = c.getresponse(); body = r.read(); c.close()
        self.assertIsNone(r.headers['Content-Encoding'])
        self.assertEqual(body, raw)

    def test_game_files_and_host_page(self):
        self.serve_hub([])
        status, _ = self.get('/game/index.wasm')
        self.assertEqual((status, self.last.headers['Content-Type']), (200, 'application/wasm'))
        self.assertIsNone(self.last.headers['Cross-Origin-Opener-Policy'])
        self.assertEqual(self.get('/game/../secret.txt')[0], 404)
        self.assertEqual(self.get('/game/%2e%2e/secret.txt')[0], 404)
        status, page = self.get('/watch-page/bot1?cluster=qa')
        self.assertEqual(status, 200)
        ticket = page.split('"watchTicket": "')[1].split('"')[0]
        self.assertIn(f'"watchRoute": "ws://127.0.0.1:{self.port}/watch/bot1"', page)
        self.assertIn('<base href="/game/">', page)
        self.assertIn("'nonce-", self.last.headers['Content-Security-Policy'])
        # Bản web Godot gọi JavaScriptBridge.eval (đọc window.ktmOrigin, kho lưu trữ trình duyệt).
        self.assertIn("'unsafe-eval'", self.last.headers['Content-Security-Policy'])
        self.assertEqual(self.ws(ticket).status, 101, 'vé trong trang dùng được')
        self.assertEqual(self.get('/watch-page/bot2?cluster=qa')[0], 409)

    def test_isolation_headers_are_optional(self):
        self.config['web_isolation'] = True
        self.start()
        self.get('/game/index.pck')
        self.assertEqual(self.last.headers['Cross-Origin-Opener-Policy'], 'same-origin')
        self.assertEqual(self.last.headers['Cross-Origin-Embedder-Policy'], 'require-corp')

    def test_worker_log_viewer_port_resets_on_restart(self):
        log = collector.Log(self.folder / 'w.log')
        (self.folder / 'w.log').write_text('worker-ready=PASS\nviewer-port=43210\n')
        log.poll()
        self.assertEqual(log.viewer_port, 43210)
        with (self.folder / 'w.log').open('a') as out:
            out.write('viewer-port=43211 at=2026-12-23T00:00:00.000+0700\nviewer-port=99999\n')
        log.poll()
        self.assertEqual(log.viewer_port, 43211, 'dòng có dấu thời gian; cổng sai bị bỏ')
        (self.folder / 'w.log').write_text('x\n')   # bị cắt: worker mới chưa in cổng
        log.poll()
        self.assertIsNone(log.viewer_port)

    def test_viewer_port_found_before_long_tail(self):
        # Dashboard khởi động lại khi worker đã chạy lâu: dòng viewer-port nằm trước phần đuôi được đọc.
        filler = ''.join(f'worker-heartbeat=OK active=1 online=1 pending-auth=0 n={i}\n' for i in range(120000))
        path = self.folder / 'long.log'
        path.write_text('viewer-port=43000\nworker-summary=PASS\nworker-ready=PASS\nviewer-port=43267\n' + filler)
        self.assertGreater(path.stat().st_size, collector.FIRST_READ)
        log = collector.Log(path)
        log.poll()
        self.assertEqual(log.viewer_port, 43267, 'lấy cổng của worker đang chạy')
        path.write_text('viewer-port=43000\nworker-summary=PASS\nworker-ready=PASS\n' + filler)
        log = collector.Log(path)
        log.poll()
        self.assertIsNone(log.viewer_port, 'cổng của lượt worker trước không dùng lại')

    # --- proxy content ---
    def content_server(self):
        seen, payload = [], bytes(range(256)) * 1000 + b'\x00end'

        class Upstream(BaseHTTPRequestHandler):
            def log_message(self, *_):
                pass

            def do_GET(self):
                seen.append(self.path)
                if self.path.startswith('/v2/catalog.json'):
                    body, kind = b'{"a":1}', 'application/json'
                else:
                    body, kind = payload, 'application/octet-stream'
                self.send_response(200 if not self.path.startswith('/v2/missing') else 404)
                self.send_header('Content-Type', kind)
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        upstream = ThreadingHTTPServer(('127.0.0.1', 0), Upstream)
        threading.Thread(target=upstream.serve_forever, daemon=True).start()
        self.addCleanup(upstream.server_close)
        self.addCleanup(upstream.shutdown)
        self.config['content_origin'] = f'http://127.0.0.1:{upstream.server_address[1]}/v2/'
        self.start()
        return seen, payload

    def test_content_proxy_streams_exact_bytes_and_blocks_traversal(self):
        seen, payload = self.content_server()
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        c.request('GET', '/content/regions/a.zip?x=1')
        r = c.getresponse()
        self.assertEqual((r.status, r.getheader('Content-Type'), r.read()), (200, 'application/octet-stream', payload))
        c.close()
        self.assertEqual(seen, ['/v2/regions/a.zip?x=1'])
        self.assertEqual(self.get('/content/catalog.json')[1], '{"a":1}')
        self.assertEqual(self.last.headers['Content-Type'], 'application/json')
        self.assertEqual(self.get('/content/missing')[0], 404, 'giữ mã trạng thái upstream')
        before = len(seen)
        for bad in ('/content/../x', '/content/%2e%2e/x', '/content/a/%2E%2E/b', '/content/a%5c..%5cb'):
            self.assertEqual(self.get(bad)[0], 404, bad)
        c = http.client.HTTPConnection('127.0.0.1', self.port)
        c.request('POST', '/content/catalog.json', '{}', {'Content-Type': 'application/json'})
        self.assertIn(c.getresponse().status, (403, 404))
        self.assertEqual(len(seen), before, 'không yêu cầu nào tới upstream')

    def test_content_proxy_off_without_config_and_upstream_down(self):
        self.assertEqual(self.get('/content/catalog.json')[0], 404)
        self.config['content_origin'] = f'http://127.0.0.1:{free_port()}/'
        self.start()
        self.assertEqual(self.get('/content/catalog.json')[0], 502)

    def test_host_page_sets_ktm_origin_only_with_content_origin(self):
        self.serve_hub([])
        self.assertNotIn('ktmOrigin', self.get('/watch-page/bot1?cluster=qa')[1])
        self.content_server()
        page = self.get('/watch-page/bot1?cluster=qa')[1]
        self.assertIn(f'"ktmOrigin": "http://127.0.0.1:{self.port}/content/"', page)

    # --- nút ---
    def test_state_tells_the_button(self):
        def watch():
            self.app.clusters['qa'].source.cached = None
            return {b['id']: b['watch'] for b in self.app.clusters['qa'].state()['bots']}
        self.assertEqual(watch(), {'bot1': False, 'bot2': False}, 'chưa có viewer-port')
        self.serve_hub([])
        self.assertEqual(watch(), {'bot1': True, 'bot2': False})   # bot2 đặt Dừng nên đang dừng
        db = sqlite3.connect(self.folder / 'bots.sqlite')
        db.execute("UPDATE leases SET expires=0 WHERE bot_id='bot1'")
        db.commit()
        db.close()
        self.assertEqual(watch(), {'bot1': False, 'bot2': False}, 'mất worker thì không bật')

    def test_button_follows_online_state(self):
        node = shutil.which('node')
        if not node:
            self.skipTest('không có node')
        script = r'''
const fs = require('fs'), vm = require('vm');
const node = () => ({dataset: {}, children: [], style: {}, classList: {add() {}, remove() {}}, append(...c) { this.children.push(...c); },
  addEventListener() {}, replaceChildren() {}, setAttribute() {}, querySelector() { return null; }, querySelectorAll() { return []; }});
const context = {document: {createElement: node, getElementById: node, addEventListener() {}, hidden: false, getSelection: () => ({})}, window: {},
  fetch: () => Promise.reject(new Error('x')), setInterval() {}, setTimeout() {}, clearTimeout() {}, AbortSignal: {timeout() {}}, Date, URLSearchParams, encodeURIComponent, console};
context.window = context; vm.createContext(context);
vm.runInContext(fs.readFileSync(process.argv[1], 'utf8') + '\nthis.watchButton = watchButton;', context);
const show = (c, b) => { const n = context.watchButton(c, b); return {tag: n.tagName, href: n.href, target: n.target, rel: n.rel, title: n.title, text: n.textContent,
  inner: n.children.map(x => ({disabled: x.disabled, text: x.textContent}))}; };
console.log(JSON.stringify([show('qa', {id: 'bot1', state: 'online', watch: true}), show('qa', {id: 'bot1', state: 'lost', watch: false}), show('qa', {id: 'bot1', state: 'starting', watch: false}), show(undefined, {id: 'x', state: 'online', watch: true})]));
'''
        out = subprocess.run([node, '-e', script, str(ROOT / 'scripts/dashboard/static/app.js')], capture_output=True, text=True, timeout=30)
        self.assertEqual(out.returncode, 0, out.stderr)
        online, lost, starting, run = json.loads(out.stdout)
        self.assertEqual((online['href'], online['target'], online['rel'], online['text']),
                         ('/watch-page/bot1?cluster=qa', '_blank', 'noopener', 'Xem trong game'))
        for off in (lost, starting, run):
            self.assertEqual(off['title'], 'Bot chưa online')
            self.assertEqual(off['inner'], [{'disabled': True, 'text': 'Xem trong game'}])
            self.assertFalse(off.get('href'))


if __name__ == '__main__':
    unittest.main(argv=sys.argv[:1], verbosity=1)
