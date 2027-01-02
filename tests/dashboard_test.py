#!/usr/bin/env python3
"""Dashboard tests: log/DB edge cases, HTTP security, and real manager/worker control."""
from datetime import datetime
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
import re
import time
import unittest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'scripts/dashboard'))
sys.dont_write_bytecode = True
from cluster import read_env
from collector import FIRST_READ, Log, Runs, Source, earlier_maps, process_table
import behavior
import skills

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
        self.assertEqual(log.maps['a'], 6)

    def test_secrets_bad_bytes_and_long_lines(self):
        self.path.write_bytes(b'password=hunter2secret\n\xff\xfe\n' + b'x' * 9000 + b'\n')
        log = Log(self.path, ['hunter2secret', ''])
        log.poll()
        self.assertEqual(self.texts(log)[0], 'password=***')
        self.assertLessEqual(max(map(len, self.texts(log))), 2000)

    def test_last_session_end_per_bot(self):
        # Nhật ký vòng đời phiên: lần ra khỏi game gần nhất (ai/cái gì gây ra); vào lại game thì xóa.
        self.path.write_text('bot-session=login-start bot=a world=w account=x cause=operator_start\n'
                             'bot-session=logout bot=a role=7 cause=network code=0 map=6 x=1 y=2 online-ms=9 reason="tcp server EOF"\n'
                             'bot-session=login-failed bot=b cause=login_rejected code=5 reason="SDK login rejected"\n'
                             'bot-session=login-start bot=b world=w account=y cause=operator_start\n')
        log = Log(self.path)
        log.poll()
        self.assertEqual(log.ended, {'a': {'cause': 'network', 'code': 0, 'reason': 'tcp server EOF'}})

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

    def write_log(self, *lines, mode='w'):
        with (self.folder / 'worker.log').open(mode) as f:
            f.write(''.join(line + '\n' for line in lines))

    @staticmethod
    def online_line(bot, place):
        return f'async-bot-online=PASS bot={bot} role=7 level=1 map={place} at=2026-12-25T12:05:59.757+0700'

    @staticmethod
    def change_line(bot, old, new):
        return (f'bot-session=map-change bot={bot} role=7 from={old} to={new} x=1 y=2 cause=portal generation=1 '
                'at=2026-12-25T12:09:02.012+0700')

    def test_map_follows_map_changes_of_each_bot(self):
        add_bot(self.db, 'a', 7)
        add_bot(self.db, 'ab', 8)
        self.write_log(self.online_line('a', 6), self.online_line('ab', 6), self.change_line('a', 6, 1))
        self.assertEqual((self.bot('a')['map'], self.bot('ab')['map']), (1, 6))
        # Bot đang online đổi map tiếp, dòng của bot khác xen giữa.
        self.write_log(self.change_line('ab', 6, 38), self.change_line('a', 1, 30), mode='a')
        self.assertEqual((self.bot('a')['map'], self.bot('ab')['map']), (30, 38))

    def test_blocked_bot_says_why_and_since_when(self):
        # #249: bot vẫn "Đang chơi" nhưng chính tuyến đứng yên; dòng thử lại định kỳ giữ nguyên mốc bắt đầu.
        add_bot(self.db, 'a', 7)
        add_bot(self.db, 'ab', 8)
        at = lambda second, text, bot='a': f'{text} at=2026-12-25T16:04:{second:02}.000+0700 bot={bot}'
        lost = 'main-hunt=UNREACHABLE actor=101 monster=2026 map=38 x=1 y=2 hero-x=3 hero-y=4 distance=5 task=141 reason=no-approach'
        self.write_log(at(10, 'main-step=QUEUED task=141 kind=hunt-cast'), at(20, lost),
                       at(21, 'main-quest=BLOCKED reason=no reachable hunt approach'), at(36, lost),
                       at(37, 'main-step=QUEUED task=141 kind=food item=128 db=1'), at(37, 'main-step=CONFIRMED task=141 kind=food generation=1'),
                       at(37, 'main-step=QUEUED task=141 kind=move', 'ab'))
        self.assertEqual((self.bot('a')['state'], self.bot('ab')['blocked']), ('online', None))
        self.assertEqual(self.bot('a')['blocked'], {'reason': 'Không có đường tới quái nhiệm vụ, bot thử lại định kỳ', 'since': 1798189460000})
        self.write_log(at(50, 'main-step=QUEUED task=141 kind=move'), mode='a')
        self.assertIsNone(self.bot('a')['blocked'])
        # Lý do thoáng qua của mỗi đòn (chờ hồi chiêu) không báo là bị chặn.
        now = time.strftime('%Y-%m-%dT%H:%M:%S.000%z')
        self.write_log(f'main-quest=BLOCKED reason=waiting for observed skill or action cooldown at={now} bot=a', mode='a')
        self.assertIsNone(self.bot('a')['blocked'])
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertEqual(page.count('blockedText(b'), 2)   # hàng trong bảng và ô Trạng thái ở trang chi tiết

    def test_paused_activity_says_why_the_bot_waits(self):
        # KiemTheMobile#316, #327: dòng thật của ktt521c663 (QA 175) đêm 27/12/2026, trang không ghi lý do chờ.
        add_bot(self.db, 'a', 7)
        at = lambda minute, text: f'{text} at=2026-12-27T04:{minute:02}:56.000+0700 bot=a'
        why = 'nhiệm vụ 7378 không làm được: nhiệm vụ chế đồ, army_craft tắt; đã hủy 5/5 lần hôm nay (army_cancel_max)'
        pause = f'army=PAUSE reason={why} until=1193707976'
        self.write_log(at(20, 'main-step=QUEUED task=0 kind=move army npc=3573'), at(32, pause), at(32, 'activity=none'),
                       at(33, 'main-quest=BLOCKED reason=next task conditions not met'),
                       at(34, 'main-quest=BLOCKED reason=waiting for observed skill or action cooldown'),
                       at(42, 'activity=army'), at(42, pause))
        since = int(datetime.strptime('2026-12-27T04:32:56+0700', '%Y-%m-%dT%H:%M:%S%z').timestamp() * 1000)
        self.assertEqual(self.bot('a')['blocked'], {'reason': 'Tạm thôi Nghĩa Quân: ' + why, 'since': since})
        # Hủy liền đủ army_cancel_row_max lần (#327): câu của Army::pause cũng hiện nguyên lý do.
        row = 'nhiệm vụ 7378 không làm được: nhiệm vụ chế đồ, army_craft tắt; đã hủy liền 10 nhiệm vụ mà chưa làm xong cái nào (army_cancel_row_max)'
        self.write_log(at(45, 'main-step=QUEUED task=0 kind=move army npc=3573'), at(46, f'army=PAUSE reason={row} until=1193707976'), mode='a')
        self.assertEqual(self.bot('a')['blocked']['reason'], 'Tạm thôi Nghĩa Quân: ' + row)
        # Bot làm việc khác thì không còn đứng chờ.
        self.write_log(at(50, 'main-step=QUEUED task=310 kind=move'), mode='a')
        self.assertIsNone(self.bot('a')['blocked'])

    def test_missing_item_service_has_a_sentence(self):
        # #238
        line = 'main-quest=BLOCKED reason=no consume service for item 1702'
        self.assertEqual(behavior.waiting([line]), 'Bot chưa biết dùng vật phẩm nhiệm vụ 1702')
        # Cả đường từ worker.log tới trạng thái của bot: vẫn online nhưng có lý do và mốc giờ.
        add_bot(self.db, 'a', 7)
        self.write_log(self.online_line('a', 34), f'{line} at=2026-12-25T11:14:15.000+0700 bot=a')
        blocked = self.bot('a')['blocked']
        self.assertEqual(blocked['reason'], 'Bot chưa biết dùng vật phẩm nhiệm vụ 1702')
        self.assertEqual(blocked['since'], int(datetime.strptime('2026-12-25T11:14:15+0700', '%Y-%m-%dT%H:%M:%S%z').timestamp() * 1000))

    def test_reward_block_with_free_slots_is_not_silent(self):
        # #238: túi còn đủ ô mà vẫn không trả được nhiệm vụ (thưởng lạ, túi chưa đọc được): lý do khác, phải hiện nguyên văn.
        line = 'main-quest=BLOCKED reason=reward capacity/shape not verified active=1 rewards=1 bag=0 free=9 need=1 slots=100 award=186,1 other='
        self.assertEqual(behavior.waiting([line]), behavior.RAW + line.split('reason=')[1])

    def test_unknown_reason_shows_verbatim_only_after_a_while(self):
        add_bot(self.db, 'a', 7)
        now = time.time()
        stamp = lambda ago: time.strftime('%Y-%m-%dT%H:%M:%S.000', time.localtime(now - ago)) + time.strftime('%z')
        at = lambda ago, reason: f'main-quest=BLOCKED reason={reason} at={stamp(ago)} bot=a'
        self.write_log(at(5, 'waiting for observed skill or action cooldown'))
        self.assertIsNone(self.bot('a')['blocked'])
        # Đổi qua lại giữa hai lý do nguyên văn, không có bước nào: tính từ lần đầu.
        self.write_log(f'main-step=QUEUED task=1 kind=move at={stamp(400)} bot=a', at(300, 'shop NPC missing'),
                       at(5, 'core rejected dialog reply'), mode='a')
        self.assertEqual(self.bot('a')['blocked']['reason'], behavior.RAW + 'core rejected dialog reply')
        self.assertLess(self.bot('a')['blocked']['since'], (now - 290) * 1000)
        self.write_log(f'main-step=QUEUED task=1 kind=move at={stamp(1)} bot=a', mode='a')
        self.assertIsNone(self.bot('a')['blocked'])

    def test_short_wait_does_not_hide_a_known_block(self):
        # Quái không tới được, bot chờ ăn: hunter không in lại lý do nên phải giữ câu đang hiện.
        food = 'main-quest=BLOCKED reason=waiting for shared source item-click gap before food'
        for reason in ('no reachable hunt approach',
                       'no reachable hunt approach: target NPC not reachable through verified level-eligible gates'):
            lines = [f'main-quest=BLOCKED reason={reason}', food]
            self.assertEqual(behavior.waiting(lines), 'Không có đường tới quái nhiệm vụ, bot thử lại định kỳ')

    def test_bot_without_a_horse_says_what_it_lacks(self):
        # KiemTheMobile#287: dòng main-mount=NEED mới nhất của bot, tới khi READY.
        add_bot(self.db, 'a', 7)
        at = lambda text: f'{text} at=2026-12-26T16:04:10.000+0700 bot=a'
        need = 'main-mount=NEED item=3459 price=2400 have=1481 short=939 prestige=0 prestige-need=21 bound=46904 bound-need=11000 reason='
        self.write_log(self.online_line('a', 6), at(need + 'prestige'))
        self.assertEqual(self.bot('a')['mount'], 'Chưa có ngựa: thiếu 939 bạc thường (giá 2400, đang có 1481); '
                                                 'cần 21 uy danh để đổi bạc khóa, đang có 0')
        self.write_log(at(need + 'bound_silver'), mode='a')
        self.assertIn('cần 11000 bạc khóa để đổi, đang có 46904', self.bot('a')['mount'])
        self.write_log(at('main-mount=NEED item=3459 price=2400 have=3000 short=0 reason=far'), mode='a')
        self.assertEqual(self.bot('a')['mount'], 'Chưa có ngựa: đủ tiền; tiệm Ngựa hoặc Chủ Thương Hội ngoài tầm đi mua')
        self.write_log(at('main-mount=NEED hỏng'), mode='a')
        self.assertIsNone(self.bot('a')['mount'])
        self.write_log(at(need + 'prestige'), at('main-mount=READY'), mode='a')
        self.assertIsNone(self.bot('a')['mount'])
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertEqual(page.count('mountText(b'), 2)

    def test_craft_points_skills_and_what_it_waits_for(self):
        # KiemTheMobile#331: dòng craft= mới nhất của bot; chưa có dòng nào thì null.
        add_bot(self.db, 'a', 7)
        at = lambda text: f'{text} at=2026-12-27T16:04:10.000+0700 bot=a'
        self.write_log(self.online_line('a', 6))
        self.assertIsNone(self.bot('a')['craft'])
        self.write_log(at('craft=POINTS gather=120 make=85 skills=1:12,6:10'), mode='a')
        self.assertEqual(self.bot('a')['craft'], {'gather': 120, 'make': 85, 'skills': [[1, 12], [6, 10]], 'wait': None})
        for reason, text in (('points', 'Chờ điểm'), ('silver', 'Thiếu bạc thường'), ('slots', 'Túi đầy')):
            self.write_log(at(f'craft=WAIT reason={reason} need=40 have=12'), mode='a')
            self.assertEqual(self.bot('a')['craft']['wait'], text)
        self.write_log(at('craft=POINTS gather=130 make=95 skills='), at('craft=WAIT reason=lạ'), at('craft=POINTS hỏng'), mode='a')
        self.assertEqual(self.bot('a')['craft'], {'gather': 130, 'make': 95, 'skills': [], 'wait': 'Túi đầy'})
        self.write_log(at('craft=PRACTICE skill=6 level=10 recipe=1296'), mode='a')
        self.assertIsNone(self.bot('a')['craft']['wait'])
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertEqual(page.count('craftText(b'), 2)

    def test_full_bag_says_slots_and_whether_selling(self):
        # KiemTheMobile#284: dòng log thật của kttcd55374 (QA 175), rồi các dòng Outfitter báo có bán được không.
        add_bot(self.db, 'kttcd55374', 7)
        real = ('main-quest=BLOCKED reason=reward capacity/shape not verified active=1 rewards=1 bag=1 free=0 need=1 '
                'slots=100 award=186,1 other= at=2026-12-26T10:13:13.321+0700 bot=kttcd55374')
        at = lambda second, text: f'{text} at=2026-12-26T10:14:{second:02}.000+0700 bot=kttcd55374'
        space = lambda action: f'main-outfit=BAG-FULL free=0 need=1 action={action}'
        full = 'Túi thiếu ô để nhận thưởng nhiệm vụ (còn 0 ô, cần 1)'
        reason = lambda: (self.bot('kttcd55374')['blocked'] or {}).get('reason')
        self.write_log(real)
        self.assertEqual(reason(), full)
        since = self.bot('kttcd55374')['blocked']['since']
        self.write_log(at(1, space('selling')), mode='a')
        self.assertEqual(reason(), full + ': đang đi bán đồ thừa')
        # Đi tới tiệm và bán (task=0) chưa phải là làm tiếp nhiệm vụ.
        self.write_log(at(2, 'main-step=QUEUED task=0 kind=move outfit npc=3574'), at(3, 'main-step=CONFIRMED task=0 kind=portal generation=1'),
                       at(4, 'main-outfit=QUEUED kind=sell'), at(5, 'main-outfit=SOLD db=9 gain=5'), mode='a')
        self.assertEqual(reason(), full + ': đang đi bán đồ thừa')
        self.write_log(at(6, 'main-step=QUEUED task=299 kind=complete npc=344'), at(7, 'main-task=COMPLETE task=299 count=1 level=47'), mode='a')
        self.assertIsNone(self.bot('kttcd55374')['blocked'])
        # Không có gì để bán: Outfitter báo trước, bot vẫn đi tới NPC trả rồi mới báo thiếu ô.
        for action, text in (('no-junk', 'không có đồ thừa để bán'), ('no-shop', 'không tới được nơi bán đồ'), ('off', 'bot đang tắt bán đồ')):
            self.write_log(at(10, space(action)), at(11, 'main-step=QUEUED task=300 kind=move npc=344'), mode='a')
            self.assertEqual(reason(), f'{full}: {text}')
            self.write_log(at(12, real.split(' at=')[0]), mode='a')
            self.assertEqual(reason(), f'{full}: {text}')
            self.write_log(at(13, 'main-task=COMPLETE task=300 count=1 level=47'), mode='a')
            self.assertIsNone(self.bot('kttcd55374')['blocked'])
        # Xong nhiệm vụ thì câu bán đồ cũ không còn dính sang lần sau; bị chặn vì lý do khác thì không báo thiếu ô mà hiện nguyên văn (#238).
        self.write_log(at(20, real.split(' at=')[0]), mode='a')
        self.assertEqual(reason(), full)
        self.assertGreater(self.bot('kttcd55374')['blocked']['since'], since)
        self.write_log(at(21, real.split(' at=')[0].replace('free=0', 'free=5')), mode='a')
        self.assertTrue(reason().startswith(behavior.RAW + 'reward capacity/shape not verified'), reason())
        # Ô "Chính tuyến:" của mục Hành vi đọc cùng luật.
        self.assertEqual(behavior.waiting([space('no-junk'), 'main-step=QUEUED task=299 kind=move', real]), full + ': không có đồ thừa để bán')
        self.assertIsNone(behavior.waiting([real, 'main-task=COMPLETE task=299']))

    def test_full_bag_stays_through_death_and_recovery(self):
        # #284: chết, hồi phục, đi lại, đánh quái không làm túi bớt đầy; worker không ghi lại dòng thiếu ô giống cũ.
        add_bot(self.db, 'a', 7)
        at = lambda second, text: f'{text} at=2026-12-26T10:14:{second:02}.000+0700 bot=a'
        blocked = 'main-quest=BLOCKED reason=reward capacity/shape not verified active=1 free=0 need=1 slots=100'
        full = 'Túi thiếu ô để nhận thưởng nhiệm vụ (còn 0 ô, cần 1)'
        reason = lambda: (self.bot('a')['blocked'] or {}).get('reason')
        self.write_log()
        for action, text in (('selling', 'đang đi bán đồ thừa'), ('no-junk', 'không có đồ thừa để bán')):
            self.write_log(at(1, f'main-outfit=BAG-FULL free=0 need=1 action={action}'), at(2, blocked), mode='a')
            since = self.bot('a')['blocked']['since']
            for line in ('main-quest=BLOCKED reason=role dead; survival owns revival', 'main-recovery=DEAD task=299',
                         'main-recovery=CONFIRMED task=299 kind=revive', 'main-step=CONFIRMED task=299 kind=recovery generation=1',
                         'main-step=QUEUED task=299 kind=move npc=344', 'main-step=CONFIRMED task=0 kind=portal generation=1',
                         'main-step=QUEUED task=299 kind=open npc=344', 'main-hunt=HIT skill=21 task=299',
                         'main-quest=BLOCKED reason=waiting for post-login bag rewrite before click'):
                self.write_log(at(3, line), mode='a')
                self.assertEqual((reason(), self.bot('a')['blocked']['since']), (f'{full}: {text}', since), line)
            # Qua được chỗ trả thưởng, hoặc Outfitter báo túi đã đủ ô: hết.
            self.write_log(at(4, 'main-step=QUEUED task=299 kind=complete npc=344' if action == 'selling' else 'main-outfit=BAG-OK'), mode='a')
            self.assertIsNone(self.bot('a')['blocked'])
        self.write_log(at(5, 'main-quest=BLOCKED reason=next task conditions not met'), at(6, 'main-outfit=BAG-OK'), mode='a')
        self.assertIn('Chờ đủ điều kiện', reason())   # BAG-OK không xóa lý do khác

    def test_searching_bot_says_what_where_and_since_when(self):
        # KiemTheMobile#297: đi tìm quái đi lạc; mốc bắt đầu là lúc bãi trống, chặng sau chỉ đổi chỗ đang tới.
        add_bot(self.db, 'a', 7)
        at = lambda second, text: f'{text} at=2026-12-25T16:04:{second:02}.000+0700 bot=a'
        leg = lambda x, seconds: (f'main-hunt=SEARCH monster=419 map=59 x={x} y=1820 hero-x=7233 hero-y=2522 look=field away=640 '
                                  f'seconds={seconds} task=255 name=Vô Sân Tử')
        self.write_log(at(1, 'main-quest=BLOCKED reason=waiting for visible quest monsters'))
        self.assertEqual((self.bot('a')['searching'], self.bot('a')['blocked']['reason']), (None, 'Đang chờ quái xuất hiện'))
        self.write_log(at(40, 'main-step=QUEUED task=255 kind=move monster=419 actor=-1'), at(40, leg(6299, 30)),
                       at(44, 'main-step=CONFIRMED task=255 kind=move generation=1'),
                       at(45, 'main-step=QUEUED task=255 kind=move monster=419 actor=-1'), at(45, leg(5900, 35)), mode='a')
        self.assertEqual(self.bot('a')['searching'], {'text': 'Vô Sân Tử (419), đang tới 5900,1820 ở map 59', 'since': 1798189450000})
        self.assertIsNone(self.bot('a')['blocked'])
        self.write_log(at(47, 'main-hunt=FOUND actor=9 monster=419 map=59 x=1 y=2 hero-x=3 hero-y=4 distance=5 seconds=37 task=255'), mode='a')
        self.assertIsNone(self.bot('a')['searching'])
        self.write_log(at(50, leg(5900, 1)), at(51, 'main-step=QUEUED task=255 kind=open npc=417'), mode='a')
        self.assertIsNone(self.bot('a')['searching'])
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertEqual(page.count('searchText(b'), 2)

    def test_offline_map_is_the_last_known_and_login_updates_it(self):
        add_bot(self.db, 'a', 7, desired='offline', status='offline', lease=None)
        # Biên nhận cũ của server không được đè map mới hơn trong log.
        add_intent(self.db, 'a', 'i', 'b1.loot.take', '', 'confirmed', 'server ok;map=6')
        self.write_log(self.online_line('a', 6), self.change_line('a', 6, 1),
                       'bot-session=logout bot=a role=7 cause=operator_stop code=0 map=30 x=1 y=2 online-ms=9 reason="map=99"')
        self.assertEqual(self.bot()['map'], 30)
        self.write_log('bot-session=login-start bot=a world=w account=a cause=operator_start',
                       'bot-session=login-failed bot=a cause=network code=0 reason="x"', mode='a')
        self.assertEqual(self.bot()['map'], 30)
        self.write_log('bot-session=login-ok bot=a role=7 map=38 x=1 y=2 level=1 generation=1', mode='a')
        self.assertEqual(self.bot()['map'], 38)

    def test_restarted_dashboard_finds_maps_before_the_tail(self):
        for name in ('a', 'b', 'c', 'd'):
            add_bot(self.db, name)
        noise = 'main-step=' + 'x' * 1000
        self.write_log(self.online_line('a', 6), self.change_line('a', 6, 30), self.online_line('b', 6),
                       self.online_line('c', 6), *[noise] * (FIRST_READ // len(noise) + 10), self.change_line('b', 6, 1))
        self.assertEqual([self.bot(n)['map'] for n in 'abcd'], [30, 1, 6, None])
        self.write_log(self.change_line('a', 30, 38), mode='a')
        self.assertEqual(self.bot('a')['map'], 38)

    def test_line_cut_by_the_tail_and_by_search_blocks_is_not_lost(self):
        path = self.folder / 'worker.log'
        line = self.change_line('a', 6, 30)
        after = 'y' * 99 + '\n'
        rest = after * (FIRST_READ // len(after) + 1)
        rest = rest[-(FIRST_READ - 20):]           # phần đuôi bắt đầu giữa dòng map-change
        self.write_log(self.online_line('a', 6), line)
        with path.open('a') as f:
            f.write(rest)
        log = Log(path)
        log.poll()
        self.assertNotIn('a', log.maps)
        log.recall_maps(['a'])
        self.assertEqual(log.maps['a'], 30)
        for chunk in (64, 150, 200, 1 << 12):
            self.assertEqual(earlier_maps(path, path.stat().st_size, ['a'], chunk), {'a': 30}, chunk)

    def test_stopped_brain_is_reported(self):
        # KiemTheMobile#496: worker ghi brain-failed= rồi đặt status quarantined; bot vẫn ở trong game nên phải có cảnh báo.
        add_bot(self.db, 'a', 11, status='quarantined')
        self.assertEqual(self.bot()['state'], 'quarantined')
        self.assertIn(('a', 'Bộ não ngừng chơi, bot đứng yên trong game'), self.alerts())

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
        text = lambda: next(t for b, t in self.alerts() if b == 'a' and 'thao tác chưa rõ' in t)
        self.assertRegex(text(), r'^Có 1 thao tác chưa rõ kết quả: đi bộ \(1\) từ [\d:]+ [\d/]+\. Bấm Chạy để bot vào game')

    def test_quarantined_bot_names_its_action(self):
        add_bot(self.db, 'a', 11, status='quarantined')
        add_intent(self.db, 'a', '1', 'economy.craft', 'recipe=1', 'indeterminate')
        self.assertTrue(any(b == 'a' and 'chế đồ (1)' in t and 'gỡ ở trang của bot' in t for b, t in self.alerts()))

    def test_states(self):
        add_bot(self.db, 'off', desired='offline', status='offline', lease=-1)
        add_bot(self.db, 'stopping', desired='offline')
        add_bot(self.db, 'bad', status='quarantined')
        add_bot(self.db, 'paused', desired='paused', status='offline', lease=None)
        self.assertEqual({b['id']: b['state'] for b in self.source.snapshot(0)['bots']},
                         {'off': 'offline', 'stopping': 'stopping', 'bad': 'quarantined', 'paused': 'paused'})

    def test_dead_worker_left_running_status(self):
        # Ca thật 25/12 (qa175): ktd1dd31b5 đặt Dừng, không worker nào giữ, DB vẫn ghi online/starting từ 20/12.
        # (Trạng thái recovering đã bỏ ở contract luôn ở trong game #107.)
        add_bot(self.db, 'ktd1dd31b5', desired='offline', status='online', lease=-1)
        add_bot(self.db, 'ktddcb5701', desired='offline', status='starting', lease=-1)
        add_bot(self.db, 'lost', status='online', lease=-1)
        add_bot(self.db, 'clean', desired='offline', status='offline', lease=-1)
        add_bot(self.db, 'playing', status='online')
        add_bot(self.db, 'bad', desired='offline', status='quarantined', lease=-1)
        got = {b['id']: (b['state'], b['stale']) for b in self.source.snapshot(0)['bots']}
        self.assertEqual(got, {'ktd1dd31b5': ('offline', 'online'),
                               'ktddcb5701': ('offline', 'starting'), 'lost': ('lost', 'online'),
                               'clean': ('offline', None), 'playing': ('online', None), 'bad': ('offline', None)})
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text()
        self.assertIn('Tắt đột ngột, trạng thái cũ', page)
        self.assertEqual(page.count('staleText(b'), 2)   # hàng trong bảng và ô Trạng thái ở trang chi tiết

    def test_idle_alert(self):
        add_bot(self.db, 'a', 11)
        add_intent(self.db, 'a', '1', 'b1.move', 'task=100', 'confirmed', 'server move task=100;map=6', age=50000)
        self.assertFalse([x for x in self.alerts() if 'Không có thao tác chơi' in x[1]])
        add_intent(self.db, 'a', '2', 'b1.move', 'task=100', 'confirmed', 'server move task=100;map=6', age=130000)
        self.assertIn(('a', 'Không có thao tác chơi nào trong 2 phút (không tính ăn, uống)'), self.alerts())

    def test_eating_does_not_hide_a_standing_bot(self):
        # KiemTheMobile#298: ktt6216719 đứng im hơn một giờ mà không có cảnh báo, vì nó vẫn ăn.
        for n, bot in enumerate('abc'):
            add_bot(self.db, bot, 11 + n)
        add_intent(self.db, 'a', '1', 'b1.combat.cast', 'task=254', 'confirmed', 'server hunt-cast task=254;map=59', age=400000)
        add_intent(self.db, 'b', '1', 'b4.food.use', '', 'confirmed', age=400000)
        for bot in 'ab':
            add_intent(self.db, bot, '2', 'b4.food.use', '', 'confirmed', age=20000)
            add_intent(self.db, bot, '3', 'b1.potion.use', '', 'confirmed', age=5000)
        add_intent(self.db, 'c', '1', 'b4.food.use', '', 'confirmed', age=20000)
        self.write_log('main-quest=BLOCKED reason=waiting for visible quest monsters at=2026-12-26T12:35:32.000+0700 bot=a')
        since = time.strftime('%H:%M:%S %d/%m', time.localtime(1798263332))
        text = 'Không có thao tác chơi nào trong 6 phút (không tính ăn, uống)'
        self.assertEqual([x for x in self.alerts() if 'thao tác chơi' in x[1]], [
            ('a', f'{text}. Đang chờ quái xuất hiện, từ {since}'), ('b', text)])
        self.assertEqual(self.bot('a')['action']['operation'], 'b1.potion.use')   # cột Hành động vẫn hiện việc mới nhất

    def test_farm_line(self):
        # KiemTheMobile#331: dòng train= mới nhất, mất khi bot chuyển hoạt động.
        add_bot(self.db, 'a', 11)
        at = lambda second, text: f'{text} at=2026-12-26T16:04:{second:02}.000+0700 bot=a'
        train = lambda: self.bot('a')['train']
        self.write_log(at(1, 'activity=train'))
        self.assertIsNone(train())
        self.write_log(at(2, 'train=SPOT map=20 monster=1015 level=15 area=42 mode=elite rate=478 reason=start'), mode='a')
        self.assertEqual(train(), {'map': 20, 'area': 42, 'level': 15, 'elite': True, 'bottles': None, 'limit': None})
        self.write_log(at(3, 'train=STATE map=20 area=42 normal=30 elite=2 leader=0 bottles=3 limit=10 exp=900'), mode='a')
        self.assertEqual((train()['bottles'], train()['limit']), (3, 10))
        self.write_log(at(4, 'train=SPOT map=55 monster=1055 level=55 area=1 mode=normal rate=478 reason=capped'), mode='a')
        self.assertEqual(train(), {'map': 55, 'area': 1, 'level': 55, 'elite': False, 'bottles': 3, 'limit': 10})
        self.write_log(at(5, 'activity=army'), mode='a')
        self.assertIsNone(train())
        self.write_log(at(6, 'activity=train') + '\n' + at(6, 'train=IDLE reason=no-spot'), mode='a')
        self.assertIsNone(train())
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertIn('Farm Tinh Anh: ${map}, quái cấp ${t.level}, bãi ${t.area}.', page)
        self.assertIn('Farm quái cấp ${t.level} lấy kinh nghiệm: ${map}, bãi ${t.area}.', page)

    def test_gift_line(self):
        # KiemTheMobile#386: mỗi trang quà một câu, dòng gift=STATE mới nhất thắng; vào game lại thì bỏ.
        add_bot(self.db, 'a', 11)
        at = lambda second, text: f'{text} at=2026-12-30T08:04:{second:02}.000+0700 bot=a'
        texts = lambda: [g['text'] for g in self.bot('a')['gifts']]
        self.write_log(at(1, 'activity=army'))
        self.assertEqual(texts(), [])
        self.write_log(at(2, 'gift=STATE page=online claimed=1 total=4 wait=time next_ms=60000'), mode='a')
        base = int(datetime.fromisoformat('2026-12-30T08:04:02+07:00').timestamp() * 1000)
        self.assertEqual(self.bot('a')['gifts'], [{'text': 'Quà online 1/4, chưa tới mốc kế', 'name': 'Quà online 1/4', 'until': base + 60000}])
        self.write_log(at(3, 'gift=GOT page=online id=2 item=184 count=1') + '\n' + at(4, 'gift=STATE page=login claimed=1 total=7 wait=bag next_ms=0 free=6 need=10') + '\n' +
                       at(5, 'gift=STATE page=online claimed=4 total=4 wait=none next_ms=0') + '\n' + at(6, 'gift=STATE page=level claimed=0 total=0 wait=silent next_ms=0'), mode='a')
        self.assertEqual(texts(), ['Quà online 4/4: đã nhận hết', 'Quà đăng nhập 1/7: chờ túi có đủ ô trống (còn 6 ô, cần 10)',
                                   'Quà thăng cấp: server không trả lời, thử lại khi sang ngày'])
        self.assertIsNone(self.bot('a')['gifts'][0]['until'])
        # Tắt khóa thì nói là đang tắt, không giữ câu cũ; bật lại thì về như trước.
        self.db.execute('CREATE TABLE behavior_running(bot_id TEXT PRIMARY KEY,values_json TEXT)')
        put = lambda on: (self.db.execute('INSERT OR REPLACE INTO behavior_running VALUES(?,?)', ('a', json.dumps({'gift_claim': {'value': on, 'origin': 'bot:a'}}))), self.db.commit())
        put(False)
        self.assertEqual(texts(), ['Nhận quà hằng ngày đang tắt'])
        put(True)
        self.assertEqual(len(texts()), 3)
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertIn('${g.name}, chờ thêm ${duration(', page)
        self.assertIn("'gift.claim': 'Nhận quà hằng ngày'", page)

    def test_counts_read_only_new_intents(self):
        # Bảng thao tác có hàng triệu dòng: mỗi lần làm mới chỉ đọc dòng mới và dòng chưa rõ kết quả, số đếm vẫn bằng đếm cả bảng.
        add_bot(self.db, 'a', 11)
        for i in range(5):
            add_intent(self.db, 'a', f'x{i}', 'b1.combat.cast', 'task=1', 'confirmed')
        add_intent(self.db, 'a', 'wait', 'b1.combat.cast', 'task=1', 'pending')
        self.db.commit()
        hits = lambda: self.bot('a')['counts']['hits']
        self.assertEqual((hits(), hits()), (5, 5))
        self.db.execute("UPDATE intents SET status='confirmed' WHERE intent_id='wait'")
        add_intent(self.db, 'a', 'loot', 'b1.loot.take', 'task=1', 'confirmed')
        self.db.commit()
        self.assertEqual((hits(), self.bot('a')['counts']['loot'], hits()), (6, 1, 6))
        # Trả lại bản sao lưu ít dòng hơn: đếm lại từ đầu.
        self.db.execute("DELETE FROM intents WHERE intent_id<>'x0'")
        self.db.commit()
        self.assertEqual(hits(), 1)

    def test_activity_notes(self):
        # KiemTheMobile#386: mỗi hoạt động có công tắc riêng nói đang làm gì, vì sao chưa đi, hay đang tắt.
        add_bot(self.db, 'a', 11)
        clock = iter(range(1, 60))
        at = lambda text: f'{text} at=2026-12-30T11:04:{next(clock):02}.000+0700 bot=a'
        notes = lambda: {n['name']: (n['state'], n['text']) for n in self.bot('a')['activities']}
        add = lambda *lines: self.write_log(*map(at, lines), mode='a')
        self.write_log(at('faction-battle=SKIP reason=đã xong kỳ hôm nay'))
        self.assertEqual(notes(), {})   # chưa biết worker đang chạy có những khóa nào
        self.db.execute('CREATE TABLE behavior_running(bot_id TEXT PRIMARY KEY,values_json TEXT)')
        def put(**keys):
            values = {'activity_' + k: {'value': v, 'origin': 'default'} for k, v in keys.items()}
            self.db.execute('INSERT OR REPLACE INTO behavior_running VALUES(?,?)', ('a', json.dumps(values)))
            self.db.commit()
        put(army=True, xoyo=False)   # worker bản cũ: chỉ có Tiêu Dao Cốc
        self.assertEqual(notes(), {'Tiêu Dao Cốc': ('off', None)})
        put(xoyo=True, you_long=False, song_jin=True, faction_battle=True)
        self.assertEqual(notes(), {'Tiêu Dao Cốc': ('ready', None), 'Du Long Các': ('off', None), 'Tống Kim': ('ready', None),
                                   'Thi đấu môn phái': ('waiting', 'đã xong kỳ hôm nay')})
        self.assertEqual(self.bot('a')['activities'][3]['id'], 'faction_battle')
        # Bắt đầu làm thì lý do cũ mất; dòng thứ hai của worker cho cùng lần đổi không ghi đè bước đang làm.
        add('activity=faction_battle')
        self.assertEqual(notes()['Thi đấu môn phái'], ('doing', 'đang làm'))
        add('faction-battle=REGISTER npc=3518', 'activity=faction_battle', 'faction-battle=REFUSED text=server không đưa vào')
        self.assertEqual(notes()['Thi đấu môn phái'], ('waiting', 'server từ chối: server không đưa vào'))
        add('faction-battle=ENTER map=243', 'faction-battle=PHASE fighting seconds=55')
        self.assertEqual(notes()['Thi đấu môn phái'], ('doing', 'đang tham gia'))
        put(xoyo=True, song_jin=True, faction_battle=False)   # tắt giữa trận: vẫn đang ở trong tới khi ra
        self.assertEqual(notes()['Thi đấu môn phái'][0], 'doing')
        add('faction-battle=LEAVE reason=server awards=2', 'activity=army')
        self.assertEqual(notes()['Thi đấu môn phái'], ('off', None))
        put(xoyo=True, song_jin=True, faction_battle=True)
        # Bỏ chuyến: mã được dịch, câu của server không bị mã "refused" đè.
        add('activity=xoyo', 'xoyo=SEEK percent=80 people=1', 'xoyo=DISBAND reason=not-enough-people size=1', 'activity=army')
        self.assertEqual(notes()['Tiêu Dao Cốc'], ('waiting', 'bỏ chuyến vừa rồi: không gom đủ người'))
        add('activity=xoyo', 'xoyo=REFUSED text=hết lượt tuần này', 'xoyo=DISBAND reason=refused size=2')
        self.assertEqual(notes()['Tiêu Dao Cốc'], ('waiting', 'server từ chối: hết lượt tuần này'))
        add('song-jin=SKIP reason=túi cần trống 5 ô', 'song-jin=SKIP reason=chờ giờ máy chủ')
        self.assertEqual(notes()['Tống Kim'], ('ready', None))
        # Đoán hoa đăng (KiemTheMobile#393): chữ GO, ASK của hoạt động khác không mang nghĩa này.
        put(xoyo=True, song_jin=True, faction_battle=True, lantern=True)
        add('song-jin=GO map=1', 'lantern=GO map=1')
        self.assertEqual((notes()['Tống Kim'], notes()['Đoán hoa đăng']), (('ready', None), ('doing', 'đang tới làng có sự kiện')))
        add('lantern=ASK count=2/30', 'lantern=RIGHT')
        self.assertEqual(notes()['Đoán hoa đăng'], ('doing', 'đang trả lời câu hỏi'))
        add('lantern=DONE right=29 asked=30 reason=hết lượt hôm nay', 'lantern=SKIP reason=đã xong kỳ hôm nay', 'activity=army')
        self.assertEqual(notes()['Đoán hoa đăng'], ('waiting', 'đã xong kỳ hôm nay'))
        # Thiên Võ Đường (KiemTheMobile#517): bot không ở trong chuỗi thì không hiện dòng nào; kẹt, tắt giữa chuỗi thì thấy lý do.
        put(xoyo=True, song_jin=True, faction_battle=True, dojo=True)
        self.assertNotIn('Thiên Võ Đường', notes())
        add('dojo=ENTER stage=2 done=0', 'activity=dojo', 'dojo=STAGE stage=2 done=1 total=8 title=Sơ luyện võ học')
        self.assertEqual(notes()['Thiên Võ Đường'], ('doing', 'đang tham gia'))
        add('dojo=STUCK stage=2 done=1 map=341 job=kill reason=không có đường tới')
        self.assertEqual(notes()['Thiên Võ Đường'], ('doing', 'kẹt: không có đường tới'))
        put(xoyo=True, song_jin=True, faction_battle=True, dojo=False)
        add('dojo=SKIP reason=đang ở Thiên Võ Đường nhưng hoạt động này đang tắt')
        self.assertEqual(notes()['Thiên Võ Đường'], ('waiting', 'đang ở Thiên Võ Đường nhưng hoạt động này đang tắt'))
        add('dojo=DONE fade=100', 'activity=army')
        self.assertNotIn('Thiên Võ Đường', notes())
        # Vào game lại thì bỏ hết câu cũ.
        self.write_log('bot-session=login-start bot=a world=w account=a cause=operator_start', mode='a')
        self.assertEqual({v for v in notes().values()}, {('ready', None)})
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertIn('...activityText(bot), giftText(bot)', page)
        self.assertIn('...activityText(b, true)', page)

    def test_activity_notes_before_the_tail(self):
        # Worker chỉ ghi lý do khi đổi: dashboard khởi động lại phải tìm được dòng nằm trước phần đuôi, và chỉ của lượt worker đang chạy.
        add_bot(self.db, 'a', 11)
        self.db.execute('CREATE TABLE behavior_running(bot_id TEXT PRIMARY KEY,values_json TEXT)')
        self.db.execute('INSERT INTO behavior_running VALUES(?,?)', ('a', json.dumps({f'activity_{k}': {'value': True, 'origin': 'default'} for k in ('xoyo', 'you_long', 'song_jin')})))
        self.db.commit()
        stamp = ' at=2026-12-30T11:04:05.000+0700'
        filler = f'main-step=QUEUED kind=move{stamp} bot=b\n'
        with (self.folder / 'worker.log').open('w') as f:
            f.write(f'you-long=SKIP reason=không có Chiến Thư{stamp} bot=a\nworker-ready=PASS worker=w{stamp}\n'
                    f'xoyo=SKIP reason=ngoài giờ báo danh{stamp} bot=a\nactivity=song_jin{stamp} bot=a\n')
            f.write(filler * (2 * FIRST_READ // len(filler)))
            f.write(f'song-jin=ENTER camp=1 round=1 map=9{stamp} bot=a\n')
        self.assertEqual([(n['id'], n['state'], n['text']) for n in self.bot('a')['activities']],
                         [('xoyo', 'waiting', 'ngoài giờ báo danh'), ('you_long', 'ready', None), ('song_jin', 'doing', 'đang tham gia')])

    def test_skills_line(self):
        # KiemTheMobile#340: bảng kỹ năng là dòng skills=STATE mới nhất của đúng bot, giữ cả khi bot đã thoát game.
        add_bot(self.db, 'a', 11)
        add_bot(self.db, 'b', 12)
        at = lambda second, text, bot='a': f'{text} at=2026-12-26T16:04:{second:02}.000+0700 bot={bot}'
        found = lambda bot='a': self.source.detail(bot)['skills']
        self.write_log(at(1, 'activity=train'))
        self.assertIsNone(found())
        line = 'skills=STATE faction=8 route=1 points=3 rows=199:10:10:958:10:use,198:0:6:-1:0:off,768:14:16:-1:0:idle'
        self.write_log(at(2, line), at(3, 'skills=STATE faction=0 route=0 points=0 rows=', 'b'), mode='a')
        self.source.cached = None
        self.assertEqual(found(), {'faction': 8, 'route': 1, 'points': 3, 'at': 1798275842000, 'rows': [
            {'id': 199, 'level': 10, 'cap': 10, 'damage': 958, 'hits': 10, 'state': 'use'},
            {'id': 198, 'level': 0, 'cap': 6, 'damage': None, 'hits': 0, 'state': 'off'},
            {'id': 768, 'level': 14, 'cap': 16, 'damage': None, 'hits': 0, 'state': 'idle'}]})
        self.assertEqual((found('b')['faction'], found('b')['rows']), (0, []))
        # Dòng bị cắt không làm mất bảng đang có; vào lại game cũng vậy.
        self.write_log(at(4, 'skills=STATE faction=8 route=1 points=3 rows=199:10:1'), at(5, 'bot-session=login-start bot=a'), mode='a')
        self.source.cached = None
        self.assertEqual(len(found()['rows']), 3)

    def test_skills_line_before_the_tail(self):
        # Dashboard khởi động lại, bot đã thoát từ lâu: dòng của nó nằm trước phần đuôi, có khi vắt qua hai khối đọc.
        add_bot(self.db, 'a', 11)
        add_bot(self.db, 'b', 12)
        stamp = ' at=2026-12-26T16:04:02.000+0700 bot='
        old, new = (f'skills=STATE faction=8 route=1 points={n} rows=199:10:10:958:10:use{stamp}a\n' for n in (1, 2))
        other = f'skills=STATE faction=3 route=1 points=9 rows={stamp}b\n'
        fill = 'x' * 99 + '\n'
        for shift in range(0, 300, 30):
            tail = other + fill * (FIRST_READ // 100 + 1)
            middle = fill * ((1 << 20) // 100 - 3) + 'y' * shift + '\n'
            (self.folder / 'worker.log').write_text(old + new + middle + tail)
            self.source = Source(self.folder / 'bots.sqlite', self.folder / 'manager.log', self.folder / 'worker.log')
            self.assertEqual(self.source.detail('a')['skills']['points'], 2, shift)
            self.assertEqual(self.source.detail('b')['skills']['points'], 9, shift)

    def test_too_strong_monster_says_what_is_missing(self):
        # KiemTheMobile#298: câu giống status().reason của hoạt động (src/gameplay/quest/AGENTS.md, mục "Quái quá sức").
        add_bot(self.db, 'a', 11)
        add_intent(self.db, 'a', '1', 'b1.move', '', 'confirmed', age=400000)
        at = lambda second, text: f'{text} at=2026-12-26T16:04:{second:02}.000+0700 bot=a'
        power = lambda: self.bot('a')['power']
        refuse = 'main-power=REFUSE task=254 monster=418 map=59 why=slow hp=111150 rate=300 need-ms=370500 limit-ms=120000 fought-ms=20000 hp-left=105150 short-dps=627 name=Vô Ưu Tử'
        self.write_log(at(1, refuse))
        self.assertIsNone(power())   # chưa hoạt động nào dừng vì con này
        self.write_log(at(1, 'main-power=UPGRADE task=254 monster=418 count=1 lacking=0 name=Vô Ưu Tử'), mode='a')
        self.assertEqual(power(), {'text': 'Vô Ưu Tử (418) cần 6 phút 11 giây để hạ, tối đa 2 phút. Đang nâng sức mạnh.',
                                   'since': 1798275841000, 'waiting': False})
        shelve = ('main-power=SHELVE task=254 monster=418 hp=111150 need-ms=370500 limit-ms=120000 short-dps=627 '
                  'changed=level:32>33,weapon:3154+0>3154+2,ring:0+0>77+0,skill21:3>4 name=Vô Ưu Tử')
        text = ('Để lại Vô Ưu Tử (418): cần 6 phút 11 giây để hạ, tối đa 2 phút, còn thiếu 627 sát thương mỗi giây. '
                'Đã nâng: cấp 32 lên 33, vũ khí +2, đổi nhẫn, 1 chiêu lên cấp. Làm việc khác, mạnh lên thì quay lại.')
        self.write_log(at(9, shelve), at(10, 'activity=pirate bot=a'), at(11, 'main-step=CONFIRMED task=0 kind=move generation=1'), mode='a')
        self.assertEqual(power(), {'text': text, 'since': 1798275849000, 'waiting': False})
        self.assertIn('Không có thao tác chơi', str(self.alerts()))
        # Hết việc: đứng ở thành là chủ ý, không báo treo. Worker ghi thêm dòng activity=none của nó ngay sau.
        self.write_log(at(20, 'activity=none reason=too-strong task=254 monster=418 map=59'), at(20, 'activity=none bot=a'), mode='a')
        self.assertTrue(power()['waiting'])
        self.assertEqual([x for x in self.alerts() if x[0] == 'a'], [('a', 'Không còn việc nào vừa sức, đang đứng chờ ở thành. ' + text)])
        self.write_log(at(30, 'activity=train bot=a'), mode='a')
        self.assertEqual((power()['waiting'], self.bot('a')['training']), (False, True))
        # Nhiệm vụ khác xong không xóa câu của nhiệm vụ này; được đánh lại hoặc xong thì xóa.
        self.write_log(at(31, 'main-power=CLEAR task=9 monster=1 reason=killed name='), mode='a')
        self.assertEqual(power()['text'], text)
        for line in ('main-power=RETRY task=254 monster=418 by=stronger changed=level:33>34 name=Vô Ưu Tử',
                     'main-power=CLEAR task=254 monster=418 reason=killed name=Vô Ưu Tử'):
            self.write_log(at(1, shelve))
            self.assertIsNotNone(power())
            self.write_log(at(40, line), mode='a')
            self.assertIsNone(power(), line)
        # Quái hồi nhanh thì không có thời gian; chưa nâng được gì thì nói rõ; dòng hỏng không làm hỏng trang.
        self.write_log(at(1, 'main-power=SHELVE task=254 monster=418 hp=1000 need-ms=0 limit-ms=120000 short-dps=9 changed=none name='),
                       at(2, 'main-power=SHELVE task=254 need-ms=x limit-ms=y'))
        self.assertEqual(power()['text'], 'Để lại Quái (418): máu không giảm vì nó hồi nhanh, còn thiếu 9 sát thương mỗi giây. '
                                          'Chưa nâng được gì. Làm việc khác, mạnh lên thì quay lại.')
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertEqual(page.count('...powerText(b'), 2)
        self.assertIn("row.unit === 'ms'", page)   # ô nhập mili giây hiện số dễ đọc

    def test_a_death_is_a_defeat(self):
        # KiemTheMobile#308: why=defeat là bot đã chết khi đánh con đó, không nói thời gian; cùng câu với PowerWall::reason.
        add_bot(self.db, 'a', 11)
        at = lambda second, text: f'{text} at=2026-12-27T16:04:{second:02}.000+0700 bot=a'
        text = lambda: self.bot('a')['power']['text']
        self.write_log(at(1, 'main-power=REFUSE task=254 monster=2132 map=87 why=defeat hp=5770 rate=300 need-ms=19234 limit-ms=120000 fought-ms=9000 hp-left=3000 short-dps=0 name=Thiết Diều Tử'),
                       at(1, 'main-power=UPGRADE task=254 monster=2132 count=1 lacking=1 why=defeat name=Thiết Diều Tử'))
        self.assertEqual(text(), 'Thiết Diều Tử (2132) đã hạ bot. Đang nâng sức mạnh.')
        shelve = 'main-power=SHELVE task=254 monster=2132 hp=5770 need-ms=19234 limit-ms=120000 short-dps={} changed=level:52>53 lacking={} why=defeat name=Thiết Diều Tử'
        self.write_log(at(2, shelve.format(0, 0)), mode='a')
        self.assertEqual(text(), 'Để lại Thiết Diều Tử (2132): đã hạ bot. Đã nâng: cấp 52 lên 53. Cần lên cấp, đồ hoặc cường hóa tốt hơn rồi mới quay lại.')
        self.write_log(at(3, shelve.format(12, 1)), mode='a')
        self.assertEqual(text(), 'Để lại Thiết Diều Tử (2132): đã hạ bot, còn thiếu 12 sát thương mỗi giây. Đã nâng: cấp 52 lên 53. '
                                 'Cần lên cấp, đồ hoặc cường hóa tốt hơn rồi mới quay lại. Đang thiếu bình hoặc thức ăn, chưa mua được.')
        # Dòng của bản mới với lý do khác vẫn đọc như trước.
        self.write_log(at(4, 'main-power=UPGRADE task=254 monster=418 count=1 lacking=0 why=slow name=Vô Ưu Tử'), mode='a')
        self.assertEqual(text(), 'Vô Ưu Tử (418) cần 20 giây để hạ, tối đa 2 phút. Đang nâng sức mạnh.')

    def test_going_back_and_forth_through_one_gate(self):
        # KiemTheMobile#490: qua lại một cổng mãi mà không đánh thì phải báo; đi vài lần hoặc có đánh thì không.
        add_bot(self.db, 'a', 11)
        now = time.time()
        stamp = lambda ago, text: f'{text} at={datetime.fromtimestamp(now - ago).astimezone().strftime("%Y-%m-%dT%H:%M:%S.000%z")} bot=a'
        pass_ = lambda i: stamp(100 - i * 5, f'main-portal=PASS task=0 from={(131, 3)[i % 2]} to={(3, 131)[i % 2]} entry=1,2 same-socket=1 generation=1')
        warned = lambda: [x[1] for x in self.alerts() if x[0] == 'a' and 'Qua lại' in x[1]]
        self.write_log(*map(pass_, range(11)))
        self.assertEqual(warned(), [])
        self.write_log(pass_(11), mode='a')
        self.assertEqual(len(warned()), 1)
        self.assertIn('giữa map 3 và 131 12 lần liền', warned()[0])
        self.write_log(stamp(30, 'main-step=QUEUED task=train kind=hunt-cast monster=2327'), mode='a')
        self.assertEqual(warned(), [])

    def test_resting_after_too_many_deaths(self):
        # KiemTheMobile#308: đủ revive_per_hour lần chết thì bot nghỉ ở thành; nói còn bao lâu, không báo là bot treo.
        add_bot(self.db, 'a', 11)
        add_intent(self.db, 'a', '1', 'b1.move', '', 'confirmed', age=400000)
        now = time.time()
        at = lambda ago, text: f'{text} at={datetime.fromtimestamp(now - ago).astimezone().isoformat(timespec="milliseconds")} bot=a'
        stamp = lambda ago, text: re.sub(r'([+-]\d\d):(\d\d) bot=', r'\1\2 bot=', at(ago, text))
        self.write_log(stamp(60, 'main-recovery=REST until-ms=600000'))
        rest = self.bot('a')['rest']
        self.assertAlmostEqual(rest['until'], (now + 540) * 1000, delta=1000)
        warned = [x[1] for x in self.alerts() if x[0] == 'a']
        self.assertEqual(len(warned), 1)
        self.assertIn('đang nghỉ ở thành tới', warned[0])
        self.write_log(stamp(1, 'main-step=QUEUED task=254 kind=hunt-cast monster=418 actor=1 skill=3'), mode='a')
        self.assertIsNone(self.bot('a')['rest'])
        self.write_log(stamp(700, 'main-recovery=REST until-ms=600000'))   # đã hết giờ nghỉ
        self.assertIsNone(self.bot('a')['rest'])
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertEqual(page.count('restText(b'), 2)

    def test_party_trip_follows_the_last_line(self):
        # KiemTheMobile#318: dòng main-party= gần nhất thành câu ở cột Trạng thái; DISBAND thì bỏ.
        add_bot(self.db, 'a', 11)
        at = lambda second, text: f'{text} at=2026-12-26T16:04:{second:02}.000+0700 bot=a'
        self.write_log(at(0, 'activity=main_quest bot=a'))
        self.assertIsNone(self.bot('a')['party'])
        steps = [
            ('SEEK task=254 monster=418 need=4 until=151800000 name=Vô Ưu Tử', 'Tìm đội hạ Vô Ưu Tử (418), cần 4 người.'),
            ('SEEK task=254 monster=418 need=4 have=1 until=151800000 name=Vô Ưu Tử', 'Tìm đội hạ Vô Ưu Tử (418): có 1 người, cần 4.'),
            ('SEEK task=254 monster=418 need=4 have=3 until=151800000 name=Vô Ưu Tử', 'Tìm đội hạ Vô Ưu Tử (418): có 3 người, cần 4.'),
            ('SQUAD size=4 leader=17 levels=32,32,33,40 role=stuck', 'Ở đội 4 người hạ trùm chính tuyến.'),
            ('LEAD task=254 monster=418 need=4 size=4 round=first name=Vô Ưu Tử', 'Dẫn đội 4 người đi hạ Vô Ưu Tử (418).'),
            ('RALLY present=3 size=4', 'Dẫn đội 4 người đi hạ Vô Ưu Tử (418). Đã tới 3/4 người.'),
            ('START task=254 monster=418 party=4 name=Vô Ưu Tử', 'Đội 4 người đang đánh Vô Ưu Tử (418).'),
            ('DOWN task=254 monster=418', 'Chết khi cùng đội đánh Vô Ưu Tử (418), hồi sinh rồi quay lại.'),
            ('MISSED task=254 monster=418', 'Vô Ưu Tử (418) chết lúc bot vắng nên không được tính, đánh con sau.'),
            ('STOLEN task=254 monster=418', 'Người khác hạ mất Vô Ưu Tử (418), đánh con sau.'),
            ('WIN task=254 monster=418 party=4 took-ms=112000 rate=1000 name=Vô Ưu Tử', 'Đội 4 người đã hạ Vô Ưu Tử (418) trong 1 phút 52 giây.'),
            ('LOSE task=254 monster=418 party=4 why=slow rate=700 need-ms=160000 name=Vô Ưu Tử',
             'Đội 4 người cần 2 phút 40 giây để hạ Vô Ưu Tử (418), quá lâu. Chờ đội đông hoặc mạnh hơn.'),
            ('LOSE task=254 monster=418 party=4 why=wipe rate=0 need-ms=0 name=Vô Ưu Tử',
             'Đội 4 người đã chết hết khi đánh Vô Ưu Tử (418). Chờ đội đông hoặc mạnh hơn.'),
            ('LOSE task=254 monster=418 party=4 why=leader rate=0 need-ms=0 name=Vô Ưu Tử',
             'Đội 4 người chưa hạ được Vô Ưu Tử (418). Chờ đội đông hoặc mạnh hơn.'),
            ('PASS to=18 reason=lost-same', 'Nhường đội trưởng cho người kế: đã thua với đội như vậy.'),
        ]
        for second, (line, text) in enumerate(steps, 1):
            self.write_log(at(second, 'main-party=' + line), mode='a')
            self.assertEqual(self.bot('a')['party'], {'text': text, 'since': 1798275840000 + second * 1000}, line)
            self.assertFalse([x for x in self.alerts() if 'Vô Ưu Tử' in x[1]], line)
        self.write_log(at(30, 'main-party=DISBAND reason=outing'), mode='a')
        self.assertIsNone(self.bot('a')['party'])
        # Bot đi giúp; dòng hỏng không làm hỏng trang; đăng nhập lại thì quên.
        self.write_log(at(31, 'main-party=SEEK task=0 monster=0 need=0 until=x name='), mode='a')
        self.assertEqual(self.bot('a')['party']['text'], 'Tìm đội để đi giúp.')
        self.write_log(at(31, 'main-party=SEEK task=0 monster=0 need=0 have=2 until=1 name='), mode='a')
        self.assertEqual(self.bot('a')['party']['text'], 'Tìm đội để đi giúp: có 2 người.')
        self.write_log(at(32, 'main-party=SQUAD size=6 leader=17 levels=1 role=help'), mode='a')
        self.assertEqual(self.bot('a')['party']['text'], 'Đi giúp đội 6 người hạ trùm chính tuyến.')
        self.write_log(at(33, 'main-party=LOSE need-ms=x'), mode='a')
        self.assertIn('Đội ? người', self.bot('a')['party']['text'])
        page = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertEqual(page.count(' partyText(b'), 2)

    def test_missing_db_and_writer_lock(self):
        empty = Source(self.folder / 'none.sqlite', 'x', 'y').snapshot(0)
        self.assertEqual(empty['db_error'], 'Chưa có file dữ liệu bot')
        self.assertFalse((self.folder / 'none.sqlite').exists())
        add_bot(self.db, 'a')
        self.db.execute('BEGIN IMMEDIATE')
        self.db.execute("UPDATE bots SET status='disconnected'")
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
        (self.folder / 'worker.log').write_text('bot-session=login-start bot=a world=w\nbot-session=login-start bot=ab world=w\nmain-loot=CONFIRMED role=111 x\nmain-loot=CONFIRMED role=11 x\n')
        detail = self.source.detail('a')
        self.assertEqual([l['text'] for l in detail['log']], ['bot-session=login-start bot=a world=w', 'main-loot=CONFIRMED role=11 x'])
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


SKILL_XML = """<SkillData>
<Skill ID="199" Name="Khốn Hổ Vân Tiếu" Type="1" IsArua="false" TargetType="enemy" IsDamageSkill="true" RequireLevel="30" MaxSkillLevel="10"/>
<Skill ID="196" Name="Minh Giáo Chùy Pháp" Type="3" IsArua="false" TargetType="" IsDamageSkill="false" RequireLevel="20" MaxSkillLevel="10"/>
<Skill ID="61" Name="Tôi Độc Thuật" Type="4" IsArua="true" TargetType="self" IsDamageSkill="false" RequireLevel="40" MaxSkillLevel="20"/>
<Skill ID="177" Name="Thanh Phong Phù" Type="2" IsArua="false" TargetType="self" IsDamageSkill="false" RequireLevel="40" MaxSkillLevel="20"/>
<Skill ID="41" Name="Đoạn Hồn Thích" Type="1" IsArua="false" TargetType="enemy" IsDamageSkill="false" RequireLevel="30" MaxSkillLevel="10"/>
</SkillData>"""


def behavior_state(schema, files=None, problems=()):
    """Trạng thái manager giả cho behavior.form: mọi khóa theo default."""
    defaults = json.loads((ROOT / 'config/behavior.default.json').read_text(encoding='utf-8'))
    blank = {'subject': 'x', 'sha': 's', 'json': {}}
    return {'schema': {'json': schema, 'sha': 'sha'},
            'effective': {'values': {k: {'value': defaults.get(k), 'origin': 'default'} for k in schema['properties']},
                          'sha': 'e', 'problems': list(problems)},
            'files': {scope: {**blank, **(files or {}).get(scope, {})} for scope in ('bot', 'group', 'world')},
            'history': []}


class BehaviorFormTest(unittest.TestCase):
    """Form hành vi sinh từ schema (scripts/dashboard/README.md): thêm khóa vào schema là hiện, không sửa Python/JS."""

    def setUp(self):
        self.schema = json.loads((ROOT / 'config/behavior.schema.json').read_text(encoding='utf-8'))

    def keys(self, view):
        return [r['key'] for g in view['groups'] for r in g['rows']] + [r['key'] for r in view['advanced']]

    def test_every_schema_key_once_grouped_in_order(self):
        view = behavior.form(behavior_state(self.schema), {'map_types': ['city', 'village']})
        props = self.schema['properties']
        self.assertEqual(sorted(self.keys(view)), sorted(props))
        self.assertEqual(len(self.keys(view)), len(set(self.keys(view))))
        order = [g['id'] for g in self.schema['x-groups']]
        self.assertEqual([g['id'] for g in view['groups']], [g for g in order if any(
            props[k]['x-group'] == g and props[k]['x-kind'] == 'behavior' for k in props)])
        self.assertEqual({r['key'] for r in view['advanced']}, {k for k, v in props.items() if v['x-kind'] == 'technical'})
        self.assertTrue(view['advanced_label'])
        for r in [r for g in view['groups'] for r in g['rows']] + view['advanced']:
            spec = props[r['key']]
            self.assertEqual((r['label'], r['description']), (spec['x-label'], spec['description']))
            labels = spec.get('x-enum-labels', {})
            self.assertEqual([o[1] for o in r['options']], [labels.get(v, v) for v in spec.get('enum') or spec.get('items', {}).get('enum', [])])
            if spec.get('x-suggest') == 'map_types':
                self.assertEqual(r['suggest'], ['city', 'village'])
            if spec['type'] in ('integer', 'number'):
                self.assertEqual((r['min'], r['max']), (spec['minimum'], spec['maximum']))

    def test_new_schema_key_shows_without_code_change(self):
        schema = json.loads(json.dumps(self.schema))
        schema['x-groups'].insert(0, {'id': 'nhom_moi', 'label': 'Nhóm thử'})
        schema['properties']['khoa_moi'] = {'type': 'integer', 'x-group': 'nhom_moi', 'x-kind': 'behavior', 'minimum': 1,
                                            'maximum': 9, 'x-label': 'Khóa thử', 'description': 'Chỉ để test'}
        view = behavior.form(behavior_state(schema, {'bot': {'json': {'khoa_moi': 3}}}))
        self.assertEqual(view['groups'][0]['id'], 'nhom_moi')
        row = view['groups'][0]['rows'][0]
        self.assertEqual((row['key'], row['label'], row['min'], row['max'], row['set_in']), ('khoa_moi', 'Khóa thử', 1, 9, ['bot']))
        self.assertEqual(behavior.patch_problems(schema, {'khoa_moi': 10})[0][0], 'khoa_moi')
        self.assertEqual(behavior.patch_problems(schema, {'khoa_moi': None}), [])

    def test_skill_panel(self):
        """Bảng kỹ năng (KiemTheMobile#340): tên, loại chiêu từ SkillData.xml; thiếu file thì hiện mã."""
        with tempfile.TemporaryDirectory() as folder:
            path, schools = Path(folder) / 'SkillData.xml', Path(folder) / 'Faction.xml'
            path.write_text(SKILL_XML, encoding='utf-8')
            schools.write_text('<F><Faction ID="8" Name="Minh Giáo"><Sub ID="1" Name="Chùy"><Skill ID="199"/></Sub></Faction></F>', encoding='utf-8')
            catalog, factions = skills.catalog(path), skills.factions(schools)
        self.assertEqual({i: s['kind'] for i, s in catalog.items()},
                         {199: 'attack', 196: 'passive', 61: 'aura', 177: 'support', 41: 'other'})
        found = {**skills.state('skills=STATE faction=8 route=1 points=3 rows=199:10:10:958:10:use,5:0:6:-1:0:idle'), 'at': 7}
        form = behavior.form(behavior_state(self.schema))
        form['values'][skills.KEYS['points']] = {'value': ['61:5'], 'origin': 'bot:a'}
        form['values'][skills.KEYS['bar']] = {'value': ['1:177'], 'origin': 'bot:a'}
        view = skills.panel(found, catalog, factions, form)
        self.assertEqual((view['faction_name'], view['route_name'], view['points'], view['at']), ('Minh Giáo', 'Chùy', 3, 7))
        self.assertEqual(view['rows'][0], {'id': 199, 'level': 10, 'cap': 10, 'damage': 958, 'hits': 10, 'state': 'use',
                                           'name': 'Khốn Hổ Vân Tiếu', 'kind': 'attack', 'require': 30, 'max': 10})
        self.assertEqual((view['rows'][1]['name'], view['rows'][1]['kind']), ('Chiêu 5', None))
        self.assertEqual(view['names'], {'61': 'Tôi Độc Thuật', '177': 'Thanh Phong Phù'})
        self.assertEqual(sorted(view['keys'].values()), sorted(
            k for k, v in self.schema['properties'].items() if v['x-group'] == 'ky_nang'), 'đúng bốn khóa của nhóm')
        # Không có file, bot chưa online, manager tắt hoặc schema cũ: vẫn trả đủ khung để trang ghi rõ.
        self.assertEqual((skills.catalog(None), skills.catalog('/khong-co'), skills.factions(None)), ({}, {}, {}))
        self.assertEqual(skills.panel(found, {}, {}, form)['rows'][0]['name'], 'Chiêu 199')
        self.assertEqual((skills.panel(None, catalog, factions, form)['rows'], skills.panel(None, catalog, factions, form)['at']), ([], None))
        self.assertIsNone(skills.panel(found, catalog, factions, None)['keys'])
        old = json.loads(json.dumps(self.schema))
        del old['properties'][skills.KEYS['bar']]
        self.assertIsNone(skills.panel(found, catalog, factions, behavior.form(behavior_state(old)))['keys'])
        for text in ('skills=STATE faction=8', 'skills=STATE faction=8 route=1 points=1 rows=1:2:3', 'activity=train'):
            self.assertIsNone(skills.state(text))

    def test_no_key_or_value_written_in_dashboard_code(self):
        # Phần đọc, sửa config hành vi (collector đếm thao tác trong log, không phải khóa hành vi).
        code = '\n'.join((ROOT / 'scripts/dashboard' / name).read_text(encoding='utf-8')
                         for name in ('behavior.py', 'server.py', 'cluster.py', 'static/app.js', 'static/skills.js'))
        found = [k for k in self.schema['properties'] if re.search(r"""['"`]%s['"`]""" % re.escape(k), code)]
        self.assertEqual(found, [], 'dashboard còn viết tên khóa hành vi trong code')

    def test_validation_matches_the_contract_rules(self):
        sys.path.insert(0, str(ROOT / 'tests'))
        import behavior_schema_test as contract
        samples = [True, False, 0, 1, -1, 2.5, 10**9, 'x', 'village', [], ['village'], ['village', 'village'], None, {}]
        for key, spec in self.schema['properties'].items():
            extra = (spec.get('enum') or spec.get('items', {}).get('enum') or [])[:2]
            for value in samples + extra + [extra] + [spec.get('minimum'), spec.get('maximum')]:
                self.assertEqual(behavior.value_problem(spec, value), contract.value_problem(spec, value), (key, value))
        self.assertEqual(behavior.validate_layer(self.schema, {'la': 1}, False), contract.validate_layer(self.schema, {'la': 1}, False))
        self.assertTrue(behavior.patch_problems(self.schema, {}))
        self.assertTrue(behavior.patch_problems(self.schema, {'la': None}))

    def test_problems_and_waiting(self):
        view = behavior.form(behavior_state(self.schema, problems=[{'origin': 'bot:a', 'key': 'k', 'reason': 'sai'}]))
        self.assertEqual(view['problems'][0]['reason'], 'sai')
        self.assertIsNone(behavior.form(None))
        stuck = ['main-step=QUEUED task=1', 'main-quest=BLOCKED reason=next task conditions not met at=2026-12-21T22:00:00.000+0700 bot=a']
        self.assertIn('Chờ đủ điều kiện', behavior.waiting(stuck))
        self.assertIsNone(behavior.waiting(stuck + ['main-step=QUEUED task=2']))
        # #249: dòng thử lại định kỳ không phải là tiến triển.
        hunt = ['main-quest=BLOCKED reason=no reachable hunt approach: route not found', 'main-hunt=UNREACHABLE actor=9 monster=2026']
        self.assertIn('Không có đường tới quái', behavior.waiting(hunt))
        self.assertIsNone(behavior.waiting(hunt + ['main-hunt=HIT skill=21']))

    def test_invalid_file_shows_running_values(self):
        # Ca 3b của PR #81: file bot sai, manager không hợp nhất được (values rỗng) nhưng worker báo bản đang chạy.
        props = self.schema['properties']
        defaults = json.loads((ROOT / 'config/behavior.default.json').read_text(encoding='utf-8'))
        values = {k: {'value': defaults[k], 'origin': 'default'} for k in props}
        values['potion_hp_percent'] = {'value': 90, 'origin': 'bot:a'}
        problem = {'origin': 'bot:a', 'key': 'potion_hp_percent', 'reason': 'potion_hp_percent phải từ 0 đến 99'}
        sha = 'c016d17f' + '0' * 56
        state = behavior_state(self.schema, problems=[problem])
        state['effective'].update(values={}, sha='', running={
            'sha': sha, 'values': values, 'worker': 'wk1', 'applied_ms': 1766567375971, 'checked_ms': 1766567339398,
            'file_ok': False, 'problems': [problem], 'matches': False})
        view = behavior.form(state)
        rows = {r['key']: r for g in view['groups'] for r in g['rows']}
        rows.update({r['key']: r for r in view['advanced']})
        self.assertEqual((rows['potion_hp_percent']['value'], rows['potion_hp_percent']['origin']), (90, 'bot:a'))
        self.assertEqual([k for k in props if rows[k]['value'] is None], [], 'không còn ô "chưa rõ"')
        self.assertEqual((view['running']['sha'], view['running']['file_ok']), (sha, False))
        self.assertIn('File config đang sai', view['warning'])
        self.assertIn('c016d17f', view['warning'])
        self.assertEqual(view['problems'][0]['reason'], problem['reason'])
        # Không có bản đang chạy (bot chưa chạy được): giữ "chưa rõ", không bịa giá trị.
        none = behavior_state(self.schema, problems=[problem])
        none['effective'].update(values={}, sha='', running=None)
        empty = behavior.form(none)
        self.assertIsNone(empty['running'])
        self.assertTrue(all(r['value'] is None for g in empty['groups'] for r in g['rows']))
        # File đúng, bot đang chạy đúng bản: không cảnh báo.
        same = behavior_state(self.schema)
        same['effective']['running'] = {'sha': 'e', 'values': values, 'worker': 'wk1', 'applied_ms': 1, 'checked_ms': 1,
                                        'file_ok': True, 'problems': [], 'matches': True}
        self.assertFalse(behavior.form(same)['warning'])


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
        self.write('SkillData.xml', SKILL_XML)
        self.write('config.json', json.dumps({
            'listen': [f'127.0.0.1:{self.web_port}'], 'run_folders': ['runs'], 'combat_skills_file': 'SkillData.xml',
            'clusters': [{'id': 'qa', 'name': 'QA', 'world': 'qa', 'manager': MANAGER, 'worker': WORKER, 'database': 'state/bots.sqlite',
                          'manager_port': self.port, 'manager_log': 'state/manager.log', 'worker_log': 'state/worker.log', 'env_file': 'secret.env',
                          'worker_env': {'KTM_BOT_SDK_PORT': closed, 'KTM_BOT_GS_PORT': closed}}]}))
        self.sdk_port = closed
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

    def silent_sdk(self):
        """SDK nhận kết nối mà không trả lời: bot đứng ở bước đăng nhập tới khi hết hạn."""
        server = socket.socket()
        self.addCleanup(server.close)
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind(('127.0.0.1', self.sdk_port))
        server.listen(16)
        return server

    def test_security(self):
        self.assertIn("default-src 'none'", (self.request('GET', '/'), self.last.headers['Content-Security-Policy'])[1])
        self.assertEqual(self.request('GET', '/api/state')[0], 200)
        for path in ('/api/bot-action', '/api/intent-release', '/api/bot-trace', '/api/bot-behavior', '/api/cluster-action'):
            self.assertEqual(self.request('POST', path, {'cluster': 'qa', 'action': 'start'})[0], 403, path)
        self.assertEqual(self.request('GET', '/api/session', headers={'Host': 'evil.example'})[0], 421)
        self.login()
        start = {'cluster': 'qa', 'action': 'start'}
        self.assertEqual(self.request('POST', '/api/cluster-action', start, {'X-Form-Token': 'x'})[0], 403)
        self.assertEqual(self.request('POST', '/api/cluster-action', start, {'Origin': 'http://evil.example'})[0], 403)
        self.assertEqual(self.request('POST', '/api/cluster-action', start, {'Content-Type': 'text/plain'})[0], 403)
        self.assertEqual(self.request('GET', '/api/state', headers={'Host': 'evil.example'})[0], 421)
        self.assertEqual(self.request('POST', '/api/cluster-action', raw='x' * 70000)[0], 413)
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
        # Kho bận lâu: nói rõ kho bận, chưa đổi gì, bấm lại thì được.
        lock = sqlite3.connect(self.folder / 'state/bots.sqlite', isolation_level=None, timeout=10)
        lock.execute('BEGIN IMMEDIATE')
        try:
            self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot2', 'action': 'pause'}), (409, {'error': 'Kho đang bận, thử lại'}))
        finally:
            lock.execute('ROLLBACK')
            lock.close()
        self.assertEqual(self.bot('bot2')['desired'], 'offline')
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot2', 'action': 'stop'})[0], 200)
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

        # Hành vi: form từ schema qua manager, sửa riêng bot, về mặc định, 409, 422, theo world, lịch sử và khôi phục.
        defaults = json.loads((ROOT / 'config/behavior.default.json').read_text(encoding='utf-8'))
        view = lambda bot='bot1': self.request('GET', f'/api/bot?cluster=qa&id={bot}')[1]['behavior']
        rows = lambda bot='bot1': {r['key']: r for g in view(bot)['groups'] for r in g['rows']} | {r['key']: r for r in view(bot)['advanced']}
        def behave(patch, base=None, scope='bot', bot='bot1'):
            base = view(bot)['files'][scope]['sha'] if base is None else base
            return self.request('POST', '/api/bot-behavior', {'cluster': 'qa', 'bot': bot, 'scope': scope, 'patch': patch, 'base': base})
        self.assertEqual(len(rows()), len(json.loads((ROOT / 'config/behavior.schema.json').read_text(encoding='utf-8'))['properties']))
        self.assertEqual((rows()['food_min']['value'], rows()['food_min']['origin']), (defaults['food_min'], 'default'))
        stale = view()['files']['bot']['sha']
        code, body = behave({'food_min': 4})
        self.assertEqual((code, body.get('json')), (200, {'food_min': 4}), body)
        self.assertEqual((rows()['food_min']['value'], rows()['food_min']['origin'], rows()['food_min']['set_in']), (4, 'bot:bot1', ['bot']))
        self.assertTrue((self.folder / 'state/bots.sqlite.behavior/bots/bot1.json').exists())
        self.assertEqual(rows('bot2')['food_min']['origin'], 'default')
        # 409: file đã đổi từ lúc tải.
        code, body = behave({'food_min': 3}, base=stale)
        self.assertEqual((code, body['error']), (409, 'Có người vừa sửa, tải lại'))
        # 422 do dashboard kiểm trước (cùng luật schema), lý do tiếng Việt theo đúng khóa.
        for patch, key, text in (({'food_min': 51}, 'food_min', 'từ 0 đến 50'), ({'food_buy': 'enabled'}, 'food_buy', 'true hoặc false'),
                                 ({'max_sessions': 5}, 'max_sessions', 'không có trong schema'), ({'food_money': 'gold'}, 'food_money', 'chỉ nhận')):
            code, body = behave(patch)
            self.assertEqual(code, 422, patch)
            self.assertEqual(body['problems'][0]['key'], key)
            self.assertIn(text, body['problems'][0]['reason'])
        # 422 do manager (ràng buộc x-checks trên bản hợp nhất: food_batch không nhỏ hơn food_min).
        code, body = behave({'food_batch': 1})
        self.assertEqual(code, 422, body)
        self.assertTrue(body['error'].startswith('Manager từ chối'), body)
        self.assertEqual(rows()['food_batch']['origin'], 'default')
        self.assertEqual(behave({'food_min': 3}, bot='nobody', base='')[0], 409)
        # Danh sách có thứ tự.
        order = list(reversed(defaults['activity_order']))
        self.assertEqual(behave({'activity_order': order})[0], 200)
        self.assertEqual(rows()['activity_order']['value'], order)
        # Theo world: bot2 cũng nhận, nguồn là world.
        self.assertEqual(behave({'potion': not defaults['potion']}, scope='world')[0], 200)
        self.assertEqual((rows('bot2')['potion']['value'], rows('bot2')['potion']['origin']), (not defaults['potion'], 'world:qa'))
        self.assertEqual(behave({'potion': None}, scope='world')[0], 200)
        # Về mặc định: patch null.
        self.assertEqual(behave({'food_min': None, 'activity_order': None})[0], 200)
        self.assertEqual((rows()['food_min']['value'], rows()['food_min']['origin']), (defaults['food_min'], 'default'))
        self.assertFalse((self.folder / 'state/bots.sqlite.behavior/bots/bot1.json').exists())
        # Lịch sử từ manager, khôi phục bản trước lần về mặc định.
        history = view()['history']
        mine = [h for h in history if h['subject'] == 'bot:bot1']
        self.assertEqual([h['detail']['patch'] for h in mine][:2], [{'food_min': None, 'activity_order': None}, {'activity_order': order}])
        self.assertTrue(all(h['detail']['actor'] == 'dashboard' for h in history))
        code, body = self.request('POST', '/api/bot-behavior-rollback', {'cluster': 'qa', 'bot': 'bot1', 'scope': 'bot', 'audit': mine[0]['id']})
        self.assertEqual(code, 200, body)
        self.assertEqual((rows()['food_min']['value'], rows()['activity_order']['value']), (4, order))
        self.assertEqual(behave({'food_min': None, 'activity_order': None})[0], 200)
        # Bảng kỹ năng (KiemTheMobile#340): bốn khóa gửi một lần, 409 như khóa khác, null là để bot tự chọn.
        table = lambda: self.request('GET', '/api/bot?cluster=qa&id=bot1')[1]['skills']
        self.assertEqual((table()['rows'], table()['at']), ([], None))
        self.assertEqual(self.request('GET', '/skills.js')[0], 200)
        with (self.folder / 'state/worker.log').open('a') as log:
            log.write('skills=STATE faction=8 route=1 points=0 rows=199:10:10:958:10:use at=2026-12-26T16:04:02.000+0700 bot=bot1\n')
        self.assertEqual(until(lambda: table()['rows'])[0]['name'], 'Khốn Hổ Vân Tiếu')
        keys, stale = table()['keys'], view()['files']['bot']['sha']
        wanted = {keys['off']: ['196'], keys['priority']: ['199', '194'], keys['points']: ['198:20', '194:0'], keys['bar']: ['1:199', '10:194']}
        self.assertEqual(behave(wanted)[0], 200)
        self.assertEqual({k: rows()[k]['value'] for k in wanted}, wanted)
        self.assertEqual(behave({keys['off']: []}, base=stale)[0], 409)
        self.assertEqual(behave({keys['points']: ['198']})[0], 422)
        self.assertEqual(behave({k: None for k in wanted})[0], 200)
        self.assertEqual({rows()[k]['origin'] for k in wanted}, {'default'})
        # File sửa tay sai: mục Hành vi báo lỗi theo nguồn và khóa.
        (self.folder / 'state/bots.sqlite.behavior/bots/bot1.json').write_text('{"food_min": "x"}')
        problems = view()['problems']
        self.assertTrue(problems and problems[0]['origin'] == 'bot:bot1' and problems[0]['key'] == 'food_min', problems)
        (self.folder / 'state/bots.sqlite.behavior/bots/bot1.json').unlink()

        # A bot is taken out only between two actions, unless told otherwise. Một SDK nhận kết nối mà không trả lời giữ bot
        # ở bước đăng nhập, nên thao tác treo là việc worker còn phải chờ (bot đã mất kết nối thì không chờ).
        silent = self.silent_sdk()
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
        self.assertEqual((self.bot()['desired'], self.bot()['state'], self.bot()['owned']), ('draining', 'stopping', True))
        settle('confirmed')
        until(lambda: self.bot()['state'] == 'paused', 5)
        until(lambda: not self.state()['leaving'])
        silent.close()
        # KiemTheMobile#250: thao tác treo không chặn Chạy (worker đối chiếu khi bot vào game). Bot mất kết nối thì Dừng
        # không phải chờ. Gỡ chính thức: phải dừng bot, có tên và ghi chú, lưu ai gỡ, lúc nào, lý do cách ly còn nguyên.
        with sqlite3.connect(self.folder / 'state/bots.sqlite', timeout=5) as db:
            db.execute("UPDATE intents SET operation='economy.craft',before_state='recipe=1',at_ms=1798198285515 WHERE bot_id='bot1'")
            db.execute("INSERT INTO audit(at_ms,action,bot_id,detail) VALUES(5,'quarantined','bot1',?)",
                       (json.dumps({'reason': 'thiếu nguyên liệu', 'worker': 'w', 'intents': ['i1']}, ensure_ascii=False),))
        db.close()
        settle('indeterminate')
        release = lambda **change: self.request('POST', '/api/intent-release', {
            'cluster': 'qa', 'id': 'bot1', 'intent': 'i1', 'actor': 'Huy', 'note': 'đã xem túi', **change})
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'resume'})[0], 200)
        self.assertEqual(release(), (409, {'error': 'Hãy bấm Dừng và chờ bot thoát hẳn rồi mới gỡ'}))
        until(lambda: self.bot()['status'] == 'disconnected', 30)
        began = time.monotonic()
        self.assertTrue(leave()[1]['waiting'])
        until(lambda: self.bot()['state'] == 'paused', 10)
        until(lambda: not self.state()['leaving'])
        self.assertLess(time.monotonic() - began, 10)
        code, held = self.request('GET', '/api/intents?cluster=qa&id=bot1')
        self.assertEqual((code, held['stopped'], [(i['intent'], i['operation'], i['at_ms'], i['before']) for i in held['intents']]),
                         (200, True, [('i1', 'economy.craft', 1798198285515, 'recipe=1')]))
        for change in ({'actor': ' '}, {'note': ''}, {'note': 'x' * 501}, {'actor': 'a' * 80}, {'intent': 'khác'}, {'id': 'nobody'}, {'note': 5}):
            self.assertEqual(release(**change)[0], 409, change)
        self.assertEqual(len(self.request('GET', '/api/intents?cluster=qa&id=bot1')[1]['intents']), 1)
        self.assertEqual(release()[0], 200)
        after = self.request('GET', '/api/intents?cluster=qa&id=bot1')[1]
        self.assertEqual(after['intents'], [])
        self.assertEqual([r['action'] for r in after['rows']], ['intent_released', 'quarantined'])
        self.assertEqual((after['rows'][0]['detail']['actor'], after['rows'][0]['detail']['note']), ('Huy@127.0.0.1', 'đã xem túi'))
        self.assertAlmostEqual(after['rows'][0]['at_ms'] / 1000, time.time(), delta=30)
        self.assertEqual(after['rows'][1]['detail']['reason'], 'thiếu nguyên liệu')
        self.assertEqual(release()[0], 409)
        settle('confirmed')
        silent = self.silent_sdk()
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot1', 'action': 'resume'})[0], 200)
        until(lambda: self.bot()['owned'])
        settle('pending')
        self.assertTrue(leave()[1]['waiting'])
        self.assertTrue(self.bot()['owned'])
        self.assertEqual(leave(now=True)[1], {'id': 'bot1', 'desired': 'paused'})
        until(lambda: self.bot()['state'] == 'paused', 5)
        silent.close()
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

        # Worker chết giữa một thao tác: Bật cụm vẫn bật (KiemTheMobile#250), thao tác treo còn nguyên cho tới khi đối chiếu hoặc gỡ.
        with sqlite3.connect(self.folder / 'state/bots.sqlite', timeout=5) as db:
            db.execute("INSERT INTO intents VALUES('bot2','i2','economy.buy','task=100','indeterminate','',1)")
        db.close()
        os.kill(self.pids('worker')[0], signal.SIGKILL)
        until(lambda: not self.pids('worker'))
        self.assertTrue(self.cluster('start')['ok'])
        self.assertEqual(len(self.pids('worker')), 1)
        self.assertEqual([i['intent'] for i in self.request('GET', '/api/intents?cluster=qa&id=bot2')[1]['intents']], ['i2'])
        self.assertEqual(self.request('POST', '/api/bot-action', {'cluster': 'qa', 'id': 'bot2', 'action': 'stop'})[0], 200)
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
        # Manager khác (DB khác, đã cài config hành vi) giữ cổng của cụm.
        (self.folder / 'other.sqlite.behavior').mkdir()
        for name in ('behavior.schema.json', 'behavior.default.json'):
            (self.folder / 'other.sqlite.behavior' / name).write_bytes((ROOT / 'config' / name).read_bytes())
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
