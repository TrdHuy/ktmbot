#!/usr/bin/env python3
"""Trang xem tự lên bản client mới (KiemTheMobile#375): mã bản hiện trên trang, đưa bản lên, giữ bản đang chạy khi hỏng,
tự lùi, dọn bản cũ. Dashboard thật trong cùng tiến trình; git, build và thử vào game được thay."""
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
import tu_len_web
import web_client


def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def commit(n):
    return f'{n:x}' * 40


def bundle(folder, sha, mark=True):
    folder.mkdir()
    (folder / 'index.html').write_text('<html><head></head></html>')
    (folder / 'index.pck').write_text('pck ' + sha)
    (folder / 'BUILD.txt').write_text(f'ktmcli {sha}\nindex.pck: sha256 {"ab" * 32}\n')
    if mark:
        (folder / tu_len_web.MARK).write_text(sha)
    return folder


class Fake(tu_len_web.Updater):
    """Thay những việc cần máy thật; phần quyết định, sửa cấu hình và kiểm trang là code thật."""

    def __init__(self, test, **kw):
        super().__init__(test.cfg, **kw)
        self.test = test

    def latest(self):
        return self.test.head

    def build(self, sha, target):
        self.test.builds.append(sha)
        self.remove(target)
        bundle(target, sha)

    def smoke(self, folder):
        if self.test.smoke_error:
            raise self.test.smoke_error


class WebClientTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.old = bundle(self.root / 'web-khangia1', commit(1), mark=False)
        self.port, self.servers = free_port(), []
        self.config = self.root / 'config.json'
        self.config.write_text('{\n  "listen": ["127.0.0.1:%d"],\n  "web_client_dir": "%s",\n  "clusters": []\n}\n' % (self.port, self.old))
        self.cfg = {'dashboard_config': str(self.config), 'work_dir': str(self.root / 'work'), 'build_tree': str(self.root / 'tree'),
                    'check_url': f'http://127.0.0.1:{self.port}', 'min_free_gb_disk': 0,
                    'verify_seconds': 1}
        self.head, self.builds = commit(1), []
        self.smoke_error = None
        self.serve()
        self.addCleanup(self.stop)

    def stop(self):
        for s in self.servers:
            s.shutdown()
            s.server_close()
        self.servers = []

    def serve(self):
        self.stop()
        self.app = dashboard.App(self.config)
        self.servers = dashboard.start(self.app)

    def get(self, path):
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        c.request('GET', path)
        r = c.getresponse()
        body = r.read().decode()
        c.close()
        return json.loads(body)

    def serving(self):
        return Path(json.loads(self.config.read_text())['web_client_dir']).name

    def update(self, **kw):
        return Fake(self, **kw).update()

    def test_up_to_date_does_nothing(self):
        self.assertEqual(self.update(), 0)
        self.assertEqual((self.builds, self.serving()), ([], 'web-khangia1'))
        self.assertEqual(self.get('/api/web-client'), {'commit': '11111111', 'latest': '11111111', 'pending': False, 'error': None})

    def test_new_commit_goes_live_and_only_one_line_changes(self):
        before = self.config.read_text().splitlines()
        self.head = commit(2)
        self.assertEqual(self.update(), 0)
        after = self.config.read_text().splitlines()
        self.assertEqual([i for i, (a, b) in enumerate(zip(before, after)) if a != b], [2])
        self.assertEqual(self.serving(), 'web-22222222')
        self.assertEqual(self.get('/api/state')['web_client'], {'commit': '22222222', 'latest': '22222222', 'pending': False, 'error': None})

    def test_bad_commit_keeps_running_version_and_is_tried_twice_only(self):
        self.head, self.smoke_error = commit(2), tu_len_web.Bad('không vào được game')
        for _ in range(3):
            self.assertEqual(self.update(), 1)
        self.assertEqual((len(self.builds), self.serving()), (2, 'web-khangia1'))
        shown = self.get('/api/web-client')
        self.assertTrue(shown['pending'])
        self.assertIn('không vào được game', shown['error'])
        self.assertFalse((self.root / 'web-dang-thu-22222222').exists())
        self.head, self.smoke_error = commit(3), None
        self.assertEqual(self.update(), 0, 'commit mới thì thử lại')
        self.assertIsNone(self.get('/api/web-client')['error'])

    def test_unreachable_windows_is_postponed_not_counted_and_build_is_reused(self):
        self.head, self.smoke_error = commit(2), tu_len_web.Later('máy Windows không kết nối được')
        for _ in range(3):
            self.assertEqual(self.update(), 75)
        self.assertEqual((self.builds, self.serving()), ([commit(2)], 'web-khangia1'))
        self.assertIn('Windows', self.get('/api/web-client')['error'])
        self.smoke_error = None
        self.assertEqual(self.update(), 0)
        self.assertEqual((self.builds, self.serving()), ([commit(2)], 'web-22222222'))

    def test_dashboard_down_is_postponed_and_config_restored(self):
        self.head = commit(2)
        self.stop()
        self.assertEqual(self.update(), 75)
        self.assertEqual(self.serving(), 'web-khangia1')
        self.serve()
        self.assertEqual(self.update(), 0)
        self.assertEqual((self.builds, self.serving()), ([commit(2)], 'web-22222222'))

    def test_dashboard_that_does_not_switch_rolls_back(self):
        self.head, self.app.refresh_web = commit(2), lambda: None
        self.assertEqual(self.update(), 1)
        self.assertEqual(self.serving(), 'web-khangia1')
        self.assertIn('đã lùi', self.get('/api/web-client')['error'])
        self.assertFalse((self.root / 'web-22222222').exists())

    def test_running_dashboard_keeps_its_version_when_config_is_broken(self):
        good = self.config.read_text()
        for broken in (good[:20], good.replace('web-khangia1', 'web-khong-co')):
            self.config.write_text(broken)
            self.assertEqual(self.get('/api/web-client')['commit'], '11111111')
        new = bundle(self.root / 'web-moi', commit(4))
        self.config.write_text(good.replace(str(self.old), str(new)))
        self.assertEqual(self.get('/api/web-client')['commit'], '44444444')

    def test_keeps_two_previous_versions_and_only_removes_its_own(self):
        other = bundle(self.root / 'web-aaaaaaaa', commit(10), mark=False)
        pinned = bundle(self.root / 'web-bbbbbbbb', commit(11))
        (self.root / 'config-khac.json').write_text(json.dumps({'web_client_dir': str(pinned)}))
        for n in (2, 3, 4, 5):
            self.head = commit(n)
            self.assertEqual(self.update(), 0)
        self.assertEqual(sorted(p.name for p in self.root.glob('web-*') if p.is_dir()),
                         ['web-33333333', 'web-44444444', 'web-55555555', 'web-aaaaaaaa', 'web-bbbbbbbb', 'web-khangia1'])
        self.assertTrue(other.is_dir())
        Fake(self).remove(self.old)
        self.assertTrue(self.old.is_dir())

    def test_manual_roll_back_is_not_undone_by_next_run(self):
        self.head = commit(2)
        self.assertEqual(self.update(), 0)
        self.assertEqual(Fake(self).roll_back(), 0)
        self.assertEqual(self.serving(), 'web-khangia1')
        self.assertEqual(self.update(), 1)
        self.assertEqual((self.serving(), self.builds), ('web-khangia1', [commit(2)]))

    def test_assumed_old_version_with_separate_status_file(self):
        status = self.root / 'thu.json'
        self.head, self.smoke_error = commit(2), tu_len_web.Bad('hỏng cố ý')
        self.assertEqual(self.update(status_file=status, assume=commit(0), corrupt=True), 1)
        self.assertIn('hỏng cố ý', json.loads(status.read_text())['error'])
        self.assertFalse((self.root / web_client.STATUS_FILE).exists())

    def test_page_badge_shows_loaded_version_without_breaking_script(self):
        script = web_client.page_script({'commit': '11111111', 'error': '</script><b>', 'latest': None, 'pending': False})
        self.assertIn('"commit": "11111111"', script)
        self.assertNotIn('</script>', script)
        self.assertIn('pointer-events:none', script)


if __name__ == '__main__':
    unittest.main()
