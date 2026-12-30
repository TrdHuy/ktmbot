#!/usr/bin/env python3
"""Trang video các lượt quay bot (KiemTheMobile#366): danh sách, tua bằng Range, chỉ mở được video của lượt quay."""
import http.client
import json
import socket
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts/dashboard'))
sys.dont_write_bytecode = True
import server as dashboard

DATA = bytes(range(256)) * 600


class VideosTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        with socket.socket() as s:
            s.bind(('127.0.0.1', 0))
            self.port = s.getsockname()[1]
        for run, name in (('20261229-111003', 'bot1'), ('20261230-130500', 'bot1'), ('20261230-130500', 'bang-tui-do'), ('khac', 'bot1')):
            (self.root / 'luot' / run).mkdir(parents=True, exist_ok=True)
            (self.root / 'luot' / run / f'{name}.mp4').write_bytes(DATA)
        (self.root / 'luot/20261228-090000').mkdir()    # lượt đã hết video
        (self.root / 'luot/20261230-130500/bao-cao.md').write_text('Lỗi <b>một</b>')
        (self.root / 'mat.mp4').write_text('ngoài thư mục')
        (self.root / 'luot/20261230-130500/noi.mp4').symlink_to(self.root / 'mat.mp4')
        self.start({'visual_runs': 'luot'})

    def start(self, extra):
        (self.root / 'config.json').write_text(json.dumps({'listen': [f'127.0.0.1:{self.port}'], 'clusters': [], **extra}))
        servers = dashboard.start(dashboard.App(self.root / 'config.json'))
        self.addCleanup(lambda: [(s.shutdown(), s.server_close()) for s in servers])

    def get(self, path, **headers):
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        c.request('GET', path, headers=headers)
        r = c.getresponse()
        body = r.read()
        c.close()
        return r, body

    def test_list_newest_first_with_report(self):
        rows = json.loads(self.get('/api/videos')[1])
        self.assertTrue(rows['configured'])
        self.assertEqual([(r['id'], [c['name'] for c in r['clips']], r['report']) for r in rows['runs']],
                         [('20261230-130500', ['bang-tui-do', 'bot1'], 'Lỗi <b>một</b>'), ('20261229-111003', ['bot1'], '')])

    def test_video_can_seek(self):
        path = '/videos/20261230-130500/bot1.mp4'
        reply, body = self.get(path)
        self.assertEqual((reply.status, reply.getheader('Content-Type'), reply.getheader('Accept-Ranges'), body), (200, 'video/mp4', 'bytes', DATA))
        reply, body = self.get(path, Range='bytes=100000-')
        self.assertEqual((reply.status, reply.getheader('Content-Range'), body), (206, f'bytes 100000-{len(DATA) - 1}/{len(DATA)}', DATA[100000:]))

    def test_nothing_else_is_reachable(self):
        for path in ('khac/bot1.mp4', '20261230-130500/bao-cao.md', '20261230-130500/noi.mp4', '../mat.mp4', '20261230-130500/../../mat.mp4',
                     '20261230-130500/%2e%2e%2fmat.mp4', '20261230-130500', '20261230-130500/', '20261230-999999/bot1.mp4'):
            self.assertEqual(self.get('/videos/' + path)[0].status, 404, path)

    def test_page_may_play_only_its_own_media(self):
        reply, body = self.get('/videos')
        self.assertEqual(reply.status, 200)
        self.assertIn("media-src 'self'", reply.getheader('Content-Security-Policy'))
        self.assertIn(b'/videos.js', body)


class WithoutConfig(VideosTest):
    def start(self, extra):
        super().start({})

    def test_list_newest_first_with_report(self):
        self.assertEqual(json.loads(self.get('/api/videos')[1]), {'configured': False, 'runs': []})

    def test_video_can_seek(self):
        self.assertEqual(self.get('/videos/20261230-130500/bot1.mp4')[0].status, 404)


if __name__ == '__main__':
    unittest.main()
