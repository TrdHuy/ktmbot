#!/usr/bin/env python3
"""Trang tải bản client: lệnh client_release.py (aapt/apksigner giả), API danh sách, tải APK và mã QR."""
import hashlib
import http.client
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / 'scripts/dashboard'
sys.path.insert(0, str(SCRIPTS))
import qr
import server as dashboard

SIGNER, COMMIT = 'ab' * 32, 'c0' * 20
# APK giả: dòng đầu là JSON mô tả, phần sau là dữ liệu bất kỳ. Công cụ giả in đúng dạng của SDK 36.1.0.
TOOLS = {'aapt': '''#!/usr/bin/env python3
import json, sys
assert sys.argv[1:3] == ['dump', 'badging']
try: x = json.loads(open(sys.argv[3], 'rb').readline())
except ValueError: sys.exit(1)
print(f"package: name='{x['package']}' versionCode='{x['code']}' versionName='{x['version']}' platformBuildVersionName='16'")
''', 'apksigner': '''#!/usr/bin/env python3
import json, sys
assert sys.argv[1:3] == ['verify', '--print-certs']
x = json.loads(open(sys.argv[3], 'rb').readline())
if not x['signers']: sys.exit(1)
for i, s in enumerate(x['signers'], 1):
    print(f'Signer #{i} certificate DN: CN=Test\\nSigner #{i} certificate SHA-256 digest: {s}\\nSigner #{i} certificate SHA-1 digest: 00')
'''}


def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def decode_qr(grid):
    """Đọc lại mã QR theo chuẩn, không dùng hàm của qr.py: định dạng, bỏ mặt nạ, đọc zigzag, kiểm Reed-Solomon."""
    size = len(grid)
    version = (size - 17) // 4
    form = 0
    for r, c in [(8, 0), (8, 1), (8, 2), (8, 3), (8, 4), (8, 5), (8, 7), (8, 8), (7, 8), (5, 8), (4, 8), (3, 8), (2, 8), (1, 8), (0, 8)]:
        form = form << 1 | grid[r][c]
    copy = 0
    for r, c in [(size - 1 - i, 8) for i in range(7)] + [(8, size - 8 + i) for i in range(8)]:
        copy = copy << 1 | grid[r][c]
    assert form == copy and grid[size - 8][8]
    # Chuỗi định dạng mức L của chuẩn, mặt nạ 0-7.
    mask = ['111011111000100', '111001011110011', '111110110101010', '111100010011101',
            '110011000101111', '110001100011000', '110110001000001', '110100101110110'].index(f'{form:015b}')
    flip = [lambda i, j: (i + j) % 2 == 0, lambda i, j: i % 2 == 0, lambda i, j: j % 3 == 0, lambda i, j: (i + j) % 3 == 0,
            lambda i, j: (i // 2 + j // 3) % 2 == 0, lambda i, j: (i * j) % 2 + (i * j) % 3 == 0,
            lambda i, j: ((i * j) % 2 + (i * j) % 3) % 2 == 0, lambda i, j: ((i + j) % 2 + (i * j) % 3) % 2 == 0][mask]

    def reserved(r, c):
        return r == 6 or c == 6 or (r < 9 and (c < 9 or c >= size - 8)) or (r >= size - 8 and c < 9) or \
            (version > 1 and size - 9 <= r < size - 4 and size - 9 <= c < size - 4)
    bits, column, up = [], size - 1, True
    while column > 0:
        column -= column == 6
        for r in (range(size - 1, -1, -1) if up else range(size)):
            bits += [grid[r][c] ^ flip(r, c) for c in (column, column - 1) if not reserved(r, c)]
        column, up = column - 2, not up
    words = [int(''.join('01'[b] for b in bits[i:i + 8]), 2) for i in range(0, len(bits) // 8 * 8, 8)]
    exp, x = [], 1
    for _ in range(255):
        exp.append(x)
        x = (x << 1) ^ (0x11d if x >= 128 else 0)
    for power in range({1: 7, 2: 10, 3: 15, 4: 20, 5: 26}[version]):
        total = 0
        for i, word in enumerate(reversed(words)):
            total ^= exp[(exp.index(word) + i * power) % 255] if word else 0
        assert total == 0, 'sai byte sửa lỗi'
    stream = ''.join(f'{w:08b}' for w in words)
    assert stream[:4] == '0100'
    length = int(stream[4:12], 2)
    return bytes(int(stream[12 + 8 * i:20 + 8 * i], 2) for i in range(length)).decode()


class ClientRelease(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        (self.base / 'tools').mkdir()
        for name, text in TOOLS.items():
            (self.base / 'tools' / name).write_text(text)
            (self.base / 'tools' / name).chmod(0o755)
        self.store = self.base / 'kho'
        self.port = free_port()
        self.configure()

    def configure(self, **more):
        spec = {'dir': 'kho', 'package': 'test.game', 'signer_sha256': SIGNER, 'build_tools': 'tools', 'keep': 3, **more}
        self.write_config({'client_releases': spec})

    def write_config(self, extra):
        (self.base / 'config.json').write_text(json.dumps({'listen': [f'127.0.0.1:{self.port}'], 'clusters': [], **extra}))

    def apk(self, code=1, package='test.game', signers=(SIGNER,), version=None, body=b'x' * 1000):
        path = self.base / f'in-{code}.apk'
        path.write_bytes(json.dumps({'package': package, 'code': code, 'version': version or f'1.0.{code}', 'signers': signers}).encode() + b'\n' + body)
        return path

    def run_tool(self, *args):
        return subprocess.run([sys.executable, '-B', str(SCRIPTS / 'client_release.py'), '--config', str(self.base / 'config.json'), *map(str, args)],
                              capture_output=True, text=True, timeout=60)

    def publish(self, apk, commit=COMMIT, notes='Thử đăng nhập', *more):
        return self.run_tool('publish', '--apk', apk, '--commit', commit, '--notes', notes, '--server', 'Test 175', *more)

    def ok(self, done):
        self.assertEqual(done.returncode, 0, done.stderr)
        return done

    def refused(self, done, text):
        self.assertNotEqual(done.returncode, 0)
        self.assertIn(text, done.stderr)
        self.assertNotIn('Traceback', done.stderr)

    def ids(self):
        return sorted((p.name for p in self.store.iterdir() if p.is_dir()), key=str)

    def start(self):
        app = dashboard.App(self.base / 'config.json')
        servers = dashboard.start(app)
        for server in servers:
            self.addCleanup(server.server_close)
            self.addCleanup(server.shutdown)
        return servers[0]

    def fetch(self, path, method='GET', **headers):
        connection = http.client.HTTPConnection('127.0.0.1', self.port, timeout=20)
        connection.request(method, path, headers={k.replace('_', '-'): v for k, v in headers.items()})
        reply = connection.getresponse()
        body = reply.read()
        connection.close()
        return reply, body

    def listing(self, **headers):
        reply, body = self.fetch('/api/client-releases', **headers)
        self.assertEqual(reply.status, 200)
        return json.loads(body)

    def test_publish_two_and_list(self):
        self.start()
        self.assertEqual(self.listing()['releases'], [])
        first, second = self.apk(1), self.apk(2)
        self.ok(self.publish(first, COMMIT, 'Dòng 1\nDòng 2', '--ticket', '312', '313', '--ticket', '9'))
        notes = self.base / 'notes.txt'
        notes.write_text('Từ file\n')
        self.ok(self.run_tool('publish', '--apk', second, '--commit', COMMIT, '--notes-file', notes, '--server', 'S'))
        rows = self.listing()['releases']
        self.assertEqual([r['id'] for r in rows], ['2', '1'])
        self.assertEqual((rows[0]['notes'], rows[1]['notes'], rows[1]['tickets']), ('Từ file', 'Dòng 1\nDòng 2', [312, 313, 9]))
        self.assertEqual(rows[1]['sha256'], hashlib.sha256(first.read_bytes()).hexdigest())
        self.assertEqual(sorted(p.name for p in (self.store / '1').iterdir()), ['client.apk', 'release.json'])
        self.assertIn('2 1.0.2', self.ok(self.run_tool('list')).stdout)

    def test_refusals_leave_nothing(self):
        self.ok(self.publish(self.apk(5)))
        bad = self.base / 'bad.apk'
        bad.write_bytes(b'khong phai apk')
        cases = [(self.apk(6, package='other.game'), COMMIT, 'n', 'Sai tên gói'), (self.apk(7, signers=['cd' * 32]), COMMIT, 'n', 'Sai chữ ký'),
                 (self.apk(8, signers=[SIGNER, 'cd' * 32]), COMMIT, 'n', 'Sai chữ ký'), (self.apk(9, signers=[]), COMMIT, 'n', 'chưa ký'),
                 (self.apk(5), COMMIT, 'n', 'phải cao hơn'), (self.apk(4), COMMIT, 'n', 'phải cao hơn'), (self.apk(10), '', 'n', 'commit'),
                 (self.apk(10), 'abc123', 'n', 'commit'), (self.apk(10), 'g' * 40, 'n', 'commit'), (self.apk(10), COMMIT, ' ', 'ghi chú'),
                 (self.apk(10, version='1/../"x'), COMMIT, 'n', 'Số bản không hợp lệ'),
                 (bad, COMMIT, 'n', 'không phải APK'), (self.base / 'khong-co.apk', COMMIT, 'n', 'Không có file')]
        before = sorted(p.name for p in self.store.iterdir())
        for apk, commit, notes, text in cases:
            with self.subTest(text=text, apk=apk.name):
                self.refused(self.publish(apk, commit, notes), text)
                self.assertEqual(sorted(p.name for p in self.store.iterdir()), before)
        self.refused(self.run_tool('publish', '--commit', COMMIT, '--notes', 'n', '--server', 's'), '--apk')
        self.refused(self.run_tool('publish', '--apk', self.apk(10), '--commit', COMMIT, '--notes', 'n'), '--server')
        self.refused(self.run_tool('withdraw', '5'), 'lý do')
        for name in ('99', '../kho/5', '.'):
            self.refused(self.run_tool('pin', name), 'Không có bản')
        self.configure(build_tools='khong-co')
        self.refused(self.publish(self.apk(10)), 'Không chạy được aapt')
        self.assertEqual(sorted(p.name for p in self.store.iterdir()), before)
        (self.store / 'highest.json').write_text('{')
        self.configure()
        self.refused(self.publish(self.apk(10)), 'bị hỏng')

    def test_parallel_publish_same_code(self):
        apk = self.apk(1)
        with ThreadPoolExecutor(4) as pool:
            codes = [d.returncode for d in pool.map(lambda _: self.publish(apk), range(4))]
        self.assertEqual(sorted(codes), [0, 1, 1, 1])
        self.assertEqual(self.ids(), ['1'])

    def test_prune_pin_and_highest(self):
        (self.store / '.tam-cu').mkdir(parents=True)     # lượt đăng bị tắt ngang
        (self.store / '.tam-cu/client.apk').write_bytes(b'do')
        self.ok(self.publish(self.apk(1)))
        self.assertEqual(self.ids(), ['1'])
        self.ok(self.run_tool('pin', '1'))
        for code in (2, 3, 4):
            self.ok(self.publish(self.apk(code)))
        # Thứ không do lệnh tạo thì không xóa: thư mục lạ, bản có file lạ, thư mục số không có release.json.
        (self.store / 'cua-toi').mkdir()
        (self.store / '2/ghi-chu.txt').write_text('giữ')
        done = self.ok(self.publish(self.apk(5)))
        self.assertIn('Bỏ qua', done.stderr)
        self.assertEqual(self.ids(), ['1', '2', '3', '4', '5', 'cua-toi'])
        self.assertTrue((self.store / '2/client.apk').exists())
        self.ok(self.publish(self.apk(6)))
        self.assertEqual(self.ids(), ['1', '2', '4', '5', '6', 'cua-toi'])
        self.ok(self.run_tool('unpin', '1'))
        self.ok(self.publish(self.apk(7)))
        self.assertEqual(self.ids(), ['2', '5', '6', '7', 'cua-toi'])
        # Mã cao nhất vẫn được nhớ khi thư mục bản đó không còn.
        (self.store / '7').rename(self.base / 'da-don')
        self.refused(self.publish(self.apk(7)), 'phải cao hơn')

    def test_withdraw_restore(self):
        self.start()
        self.ok(self.publish(self.apk(1)))
        self.ok(self.run_tool('withdraw', '1', '--reason', 'Văng khi vào map'))
        self.assertEqual(self.listing()['releases'][0]['withdrawn'], 'Văng khi vào map')
        for method in ('GET', 'HEAD'):
            reply, body = self.fetch('/client/apk/1', method)
            self.assertEqual(reply.status, 410)
        self.assertIn('Văng khi vào map', self.fetch('/client/apk/1')[1].decode())
        self.ok(self.run_tool('restore', '1'))
        self.assertEqual(self.fetch('/client/apk/1')[0].status, 200)

    def test_download_range_etag(self):
        self.start()
        apk = self.apk(1, body=os.urandom(300000))
        data = apk.read_bytes()
        size, tag = len(data), f'"{hashlib.sha256(data).hexdigest()}"'
        self.ok(self.publish(apk))
        url = '/client/apk/1'
        reply, body = self.fetch(url)
        self.assertEqual((reply.status, reply.version, body == data), (200, 11, True))
        for name, value in {'Content-Type': 'application/vnd.android.package-archive', 'Content-Length': str(size), 'ETag': tag,
                            'Content-Disposition': 'attachment; filename="Wayfarer-1.0.1.apk"', 'Accept-Ranges': 'bytes'}.items():
            self.assertEqual(reply.getheader(name), value)
        reply, body = self.fetch(url, 'HEAD')
        self.assertEqual((reply.status, reply.getheader('Content-Length'), body), (200, str(size), b''))
        for asked, first, last in (('bytes=0-9', 0, 9), ('bytes=100000-', 100000, size - 1), ('bytes=-7', size - 7, size - 1),
                                   (f'bytes=5-{size * 2}', 5, size - 1), (f'bytes=-{size * 2}', 0, size - 1)):
            reply, body = self.fetch(url, Range=asked, If_Range=tag)
            self.assertEqual((reply.status, reply.getheader('Content-Range'), body == data[first:last + 1]), (206, f'bytes {first}-{last}/{size}', True), asked)
        for asked in (f'bytes={size}-', 'bytes=-0'):
            reply, body = self.fetch(url, Range=asked)
            self.assertEqual((reply.status, reply.getheader('Content-Range'), body), (416, f'bytes */{size}', b''))
        for headers in ({'Range': 'bytes=0-1,4-5'}, {'Range': 'bytes=9-2'}, {'Range': 'bytes=-'}, {'Range': 'x'}, {'Range': 'bytes=0-9', 'If_Range': '"khac"'}):
            reply, body = self.fetch(url, **headers)
            self.assertEqual((reply.status, body == data), (200, True), headers)
        reply, body = self.fetch(url, If_None_Match=tag)
        self.assertEqual((reply.status, body), (304, b''))
        (self.store / '1/client.apk').write_bytes(data[:-1])
        self.assertEqual(self.fetch(url)[0].status, 409)

    def test_slow_and_parallel_downloads(self):
        self.start().RequestHandlerClass.timeout = 0.5       # thay cho 15 giây thật
        apk = self.apk(1, body=os.urandom(12_000_000))
        want = apk.read_bytes()
        self.ok(self.publish(apk))

        def slow(_):
            with socket.socket() as s:
                s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4096)
                s.settimeout(20)
                s.connect(('127.0.0.1', self.port))
                s.sendall(f'GET /client/apk/1 HTTP/1.1\r\nHost: 127.0.0.1:{self.port}\r\n\r\n'.encode())
                got = bytearray(s.recv(1000))
                time.sleep(2)                                # đứng lâu hơn timeout của Handler rồi tải tiếp
                while chunk := s.recv(1 << 16):
                    got += chunk
            return bytes(got).split(b'\r\n\r\n', 1)[1] == want
        with ThreadPoolExecutor(8) as pool:
            jobs = [pool.submit(slow, i) for i in range(8)]
            time.sleep(0.5)
            for _ in range(5):
                began = time.monotonic()
                self.assertEqual(self.fetch('/api/state')[0].status, 200)
                self.assertLess(time.monotonic() - began, 1)
            self.assertFalse(any(job.done() for job in jobs))
            self.assertTrue(all(job.result() for job in jobs))

    def test_strange_paths(self):
        self.start()
        self.ok(self.publish(self.apk(1)))
        (self.store / '3').symlink_to(self.store / '1')
        for name in ('', '2', '3', '01', '1/', '1/release.json', '../1', '..%2f1', '%31', '../../config.json', '.lock', '%D9%A1', 'x' * 300):
            with self.subTest(name=name):
                self.assertEqual(self.fetch('/client/apk/' + name)[0].status, 404)
        self.assertEqual(self.fetch('/api/state', 'HEAD')[0].status, 501)
        self.assertEqual(self.fetch('/client/apk/1', Host='la.example')[0].status, 421)
        connection = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        connection.request('POST', '/client/apk/1', body='{}', headers={'Content-Type': 'application/json'})
        self.assertEqual(connection.getresponse().status, 403)
        connection.close()

    def test_not_configured_and_pages(self):
        self.write_config({'extra_hosts': ['bot.example.ts.net']})
        self.start()
        got = self.listing()
        self.assertEqual((got['configured'], got['releases']), (False, []))
        self.assertEqual(self.fetch('/client/apk/1')[0].status, 404)
        self.refused(self.publish(self.apk(1)), 'chưa có client_releases')
        for path, kind in (('/client', 'text/html'), ('/client.js', 'text/javascript')):
            reply, body = self.fetch(path)
            self.assertEqual((reply.status, reply.getheader('Content-Type')), (200, kind + '; charset=utf-8'))
            self.assertIn("script-src 'self'", reply.getheader('Content-Security-Policy'))
        self.assertNotIn(b'style=', self.fetch('/client')[1])
        self.assertIn(b'id="client-link" class="button" href="/client" hidden', self.fetch('/')[1])
        # Mã QR theo địa chỉ đang mở, kể cả sau proxy HTTPS.
        for headers, page in (({}, f'http://127.0.0.1:{self.port}/client'),
                              ({'Host': 'bot.example.ts.net', 'X_Forwarded_Proto': 'https'}, 'https://bot.example.ts.net/client')):
            got = self.listing(**headers)
            grid = [[f'M{c} {r}h1v1h-1z' in got['qr']['path'] for c in range(got['qr']['size'])] for r in range(got['qr']['size'])]
            self.assertEqual((got['page'], decode_qr(grid)), (page, page))

    def test_bad_config(self):
        for more in ({'signer_sha256': 'abc'}, {'keep': 0}, {'dir': ''}):
            self.configure(**more)
            with self.assertRaises(ValueError):
                dashboard.App(self.base / 'config.json')
            self.refused(self.run_tool('list'), 'client_releases')

    def test_qr(self):
        for length in (1, 17, 18, 32, 33, 53, 54, 78, 79, 106):
            text = ('https://192.168.1.24:9196/client?' + 'aZ9-' * 30)[:length]
            for mask in (None, *range(8)):
                self.assertEqual(decode_qr(qr.matrix(text, mask)), text)
        with self.assertRaises(ValueError):
            qr.matrix('x' * 107)


if __name__ == '__main__':
    unittest.main()
