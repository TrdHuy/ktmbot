#!/usr/bin/env python3
"""Tiêu chí xong của PR cài đặt nhật ký trên dashboard (contract nhat-ky-bot, scripts/dashboard/README.md mục
"Nhật ký từng bot"). CTest dashboard_journal_criteria, chạy ở mọi lần build (PR cài đặt đã bỏ cờ KTMBOT_JOURNAL_CRITERIA).

Gồm ba phần:
- Source đọc file nhật ký: lọc, nhiều file, nhiều ngày, che bí mật, từ chối id lạ.
- Route API và mục giao diện có mặt.
- Live, chạy manager và worker thật như tests/dashboard_test.py: cổng game đóng nên bot chỉ đăng nhập lỗi. Ca này kiểm
  nhật ký có dòng phiên, xem và tải được qua HTTP, và không chứa mật khẩu.
Chạy: python3 tests/dashboard_journal_test.py <ktmbot-manager> <ktmbot-worker>
"""
import datetime
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tests'))
sys.path.insert(0, str(ROOT / 'scripts/dashboard'))
sys.dont_write_bytecode = True
import dashboard_test as base  # noqa: E402  (dùng lại store(), add_bot(), until() và lớp Live)
from collector import Source  # noqa: E402

KINDS = {'session', 'decision', 'intent', 'result', 'error', 'config'}


def stamp(when):
    """Giờ địa phương đúng định dạng journal.hpp: 2026-12-24T10:00:00.123+0700."""
    local = when.astimezone()
    return local.strftime('%Y-%m-%dT%H:%M:%S.') + f'{local.microsecond // 1000:03d}' + local.strftime('%z')


def ms(when):
    return int(when.timestamp() * 1000)


class SourceJournal(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.db = base.store(self.folder / 'bots.sqlite')
        self.addCleanup(self.db.close)
        base.add_bot(self.db, 'a')
        base.add_bot(self.db, 'b')
        self.source = Source(self.folder / 'bots.sqlite', self.folder / 'manager.log', self.folder / 'worker.log',
                             secrets=['s3cret-value'], idle_seconds=60)
        self.now = datetime.datetime.now().astimezone().replace(microsecond=0)
        self.journal = self.folder / 'bots.sqlite.journal'

    def write(self, bot, name, rows):
        folder = self.journal / bot
        folder.mkdir(parents=True, exist_ok=True)
        with (folder / name).open('a', encoding='utf-8') as out:
            for when, kind, event, text in rows:
                out.write(f'{stamp(when)} {kind} {event} {text}\n')

    def sample(self):
        yesterday, today = self.now - datetime.timedelta(days=1), self.now
        day = lambda d: d.strftime('%Y-%m-%d')
        self.write('a', f'{day(yesterday)}.1.log', [
            (yesterday, 'session', 'bot-session', 'login-start bot=a world=qa cause=operator_start'),
            (yesterday + datetime.timedelta(seconds=1), 'decision', 'main-portal', 'REJECTED map=1 reason=no-map-change'),
        ])
        self.write('a', f'{day(today)}.1.log', [
            (today - datetime.timedelta(minutes=30), 'intent', 'b1.move', 'id=i1 admitted=1 before="x"'),
            (today - datetime.timedelta(minutes=29), 'result', 'b1.move', 'id=i1 phase=confirmed result="ok s3cret-value"'),
        ])
        self.write('a', f'{day(today)}.2.log', [
            (today - datetime.timedelta(minutes=2), 'error', 'worker-error', 'where=tick reason="boom"'),
            (today - datetime.timedelta(minutes=1), 'session', 'bot-session', 'logout bot=a cause=operator_stop'),
        ])
        self.write('b', f'{day(today)}.1.log', [(today, 'session', 'bot-session', 'login-start bot=b')])
        return yesterday, today

    def test_all_lines_oldest_first_across_files_and_days(self):
        yesterday, _ = self.sample()
        got = self.source.journal('a')
        self.assertEqual([l['event'] for l in got['lines']],
                         ['bot-session', 'main-portal', 'b1.move', 'b1.move', 'worker-error', 'bot-session'])
        self.assertEqual(got['lines'][0], {'at': ms(yesterday), 'kind': 'session', 'event': 'bot-session',
                                           'text': 'login-start bot=a world=qa cause=operator_start'})
        self.assertFalse(got['cut'])
        self.assertEqual(got['usage']['files'], 3)
        self.assertEqual(got['usage']['bytes'], sum(p.stat().st_size for p in (self.journal / 'a').iterdir()))
        self.assertEqual(got['usage']['oldest'], ms(yesterday))
        self.assertTrue(all(l['kind'] in KINDS for l in got['lines']))

    def test_filters(self):
        yesterday, today = self.sample()
        kinds = self.source.journal('a', kinds={'session', 'error'})['lines']
        self.assertEqual([l['kind'] for l in kinds], ['session', 'error', 'session'])
        self.assertEqual([l['event'] for l in self.source.journal('a', q='NO-MAP')['lines']], ['main-portal'])
        self.assertEqual([l['event'] for l in self.source.journal('a', q='b1.MOVE')['lines']], ['b1.move', 'b1.move'])
        since = ms(today - datetime.timedelta(minutes=30))
        until = ms(today - datetime.timedelta(minutes=2))
        self.assertEqual([l['kind'] for l in self.source.journal('a', since=since, until=until)['lines']],
                         ['intent', 'result', 'error'])
        last = self.source.journal('a', limit=2)
        self.assertEqual(([l['kind'] for l in last['lines']], last['cut']), (['error', 'session'], True))
        self.assertEqual(len(self.source.journal('a', limit=99999)['lines']), 6)   # trần 5000, không lỗi
        self.assertEqual(self.source.journal('a', kinds={'config'})['lines'], [])

    def test_unreadable_line_is_kept(self):
        self.sample()
        with (self.journal / 'a' / sorted(p.name for p in (self.journal / 'a').iterdir())[-1]).open('a') as out:
            out.write('dòng hỏng không có giờ\n')
        line = self.source.journal('a')['lines'][-1]
        previous = self.source.journal('a')['lines'][-2]
        self.assertEqual((line['kind'], line['event'], line['text'], line['at']),
                         ('decision', 'log', 'dòng hỏng không có giờ', previous['at']))

    def test_secrets_hidden_in_view_and_download(self):
        self.sample()
        view = self.source.journal('a')
        self.assertNotIn('s3cret-value', str(view))
        self.assertIn('result="ok ***"', [l['text'] for l in view['lines'] if l['kind'] == 'result'][0])
        name, data = self.source.journal_file('a')
        self.assertNotIn(b's3cret-value', data)
        self.assertRegex(name, r'^a-journal-\d{8}-\d{4}-\d{8}-\d{4}\.log$')
        self.assertEqual(len(data.decode().splitlines()), 6)
        name, data = self.source.journal_file('a', kinds={'error'})
        self.assertEqual(len(data.decode().splitlines()), 1)
        self.assertIn(b' error worker-error ', data)

    def test_refuses_unknown_ids_and_paths(self):
        self.sample()
        (self.journal / 'ghost').mkdir()
        self.write('ghost', '2026-01-01.1.log', [(self.now, 'session', 'bot-session', 'x')])
        for bot in ('ghost', '../a', 'a/../b', '', None, '.', 'a\x00'):
            self.assertIsNone(self.source.journal(bot), bot)
            self.assertIsNone(self.source.journal_file(bot), bot)
        self.assertEqual(self.source.journal('b')['lines'][0]['text'], 'login-start bot=b')   # bot khác không lẫn

    def test_missing_folder_is_empty(self):
        got = self.source.journal('a')
        self.assertEqual((got['lines'], got['cut'], got['usage']['files'], got['usage']['oldest']), ([], False, 0, None))


class Routes(unittest.TestCase):
    def test_api_and_ui_present(self):
        server = (ROOT / 'scripts/dashboard/server.py').read_text(encoding='utf-8')
        app = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        for route in ("'/api/journal'", "'/api/journal-file'"):
            self.assertIn(route, server)
        for text in ('Nhật ký', 'Phiên', 'Quyết định', 'Ý định', 'Kết quả', 'Lỗi', 'Tải về', 'Xem cũ hơn', 'datetime-local'):
            self.assertIn(text, app)


class LiveJournal(base.Live):
    def test_real_worker_writes_journal(self):
        self.login()
        self.assertTrue(self.cluster('start')['ok'])
        self.register('bot1')
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'start'})[0], 200)
        lines = base.until(lambda: [l for l in self.request('GET', '/api/journal?cluster=qa&id=bot1&kinds=session')[1]['lines']
                                    if l['text'].startswith('login-start bot=bot1')], 40)
        self.assertEqual(lines[0]['kind'], 'session')
        status, body = self.request('GET', '/api/journal?cluster=qa&id=bot1&kinds=nope')
        self.assertEqual(status, 409, body)
        self.assertEqual(self.request('GET', '/api/journal?cluster=qa&id=../bot1')[0], 409)
        status, text = self.request('GET', '/api/journal-file?cluster=qa&id=bot1')
        self.assertEqual(status, 200)
        self.assertIn('bot1-journal-', self.last.headers['Content-Disposition'])
        self.assertIn(' session bot-session login-start bot=bot1', text)
        self.assertNotIn(base.BOT_PASSWORD, text)
        folder = self.folder / 'state' / 'bots.sqlite.journal' / 'bot1'
        raw = b''.join(p.read_bytes() for p in folder.iterdir())
        self.assertNotIn(base.BOT_PASSWORD.encode(), raw)
        self.assertEqual(folder.stat().st_mode & 0o777, 0o700)
        self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'stop'})
        base.until(lambda: self.bot()['state'] == 'offline', 30)


if __name__ == '__main__':
    loader = unittest.TestLoader()
    suite = unittest.TestSuite([loader.loadTestsFromTestCase(SourceJournal), loader.loadTestsFromTestCase(Routes),
                                LiveJournal('test_real_worker_writes_journal')])
    ok = unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful()
    sys.exit(0 if ok else 1)
