#!/usr/bin/env python3
"""Điều khiển bot (KiemTheMobile#294) qua đúng đường thật: scripts/control_client.py -> dashboard -> hub -> worker -> server game.
Worker thật (chế độ chỉ online), dashboard thật; SDK và server game giả trên loopback, đọc từng byte worker gửi.

Đo hai điều: người chỉ xem không làm byte nào tới server; người có quyền thì đi, đánh, nói chuyện, mua đồ được rồi trả lại.

Chạy: python3 tests/control_end_to_end_test.py <ktmbot-worker>"""
import http.server
import os
import signal
import socket
import sqlite3
import struct
import subprocess
import sys
import threading
import time
import unittest
import zlib

import watch_test as base
sys.path.insert(0, str(base.ROOT / 'scripts'))
import control_client as cc

ROLE, NPC, MOB, MAP = 5, 900, 800, 38
SKILLS = {188: 0, 60: 1, 77: 1}                  # chưa học, đã học mà không phải chiêu đánh, chiêu đánh
MARK = 61234                                    # lệnh không ai dùng
MINE = b'goi-cua-nguoi-xem'                     # nằm trong mọi gói người chỉ xem gửi: thấy ở server là lọt
QUIET = {20, 100, 101, 104, 105, 106, 124, 23, 112, 613, 831, 28}   # bắt tay, nhịp tim, vị trí: session tự gửi


class Sdk(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        self.rfile.read(int(self.headers['Content-Length']))
        body = cc.encode([(1, '7001'), (2, 'ktt001'), (3, 1), (4, '1'), (5, 'tk')] if 'VerifyAccount' in self.path
                         else [(2, ''), (3, 'acc'), (4, 't'), (5, 'i')])
        self.send_response(200)
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


class Game:
    """Server game giả: đọc khung client (XOR 0x8c), ghi lại lệnh, trả lời đủ cho đăng nhập và các thao tác của người."""

    def __init__(self):
        self.listener = socket.create_server(('127.0.0.1', 0))
        self.port, self.got, self.peer = self.listener.getsockname()[1], [], None
        self.lock = threading.Lock()
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        while True:
            try:
                self.peer, _ = self.listener.accept()
                self.serve(self.peer)
            except OSError:
                if self.listener.fileno() < 0:
                    return

    def serve(self, peer):
        data = b''
        while chunk := peer.recv(65536):
            data += bytes(b ^ 0x8c for b in chunk)
            while len(data) >= 4 and len(data) >= 4 + (size := struct.unpack('<I', data[:4])[0]):
                command, body = struct.unpack('<H', data[4:6])[0], data[11:4 + size]
                data = data[4 + size:]
                self.got.append((command, body))
                self.answer(command, body)

    def send(self, command, body):
        body = body.encode() if isinstance(body, str) else body
        with self.lock:
            self.peer.sendall(struct.pack('<IH', len(body) + 2, command) + body)

    def answer(self, command, body):
        if command in (20, 100, 101, 105, 106):
            self.send(command, {20: '7001:acc:ticket:1', 100: '42:extra', 101: f'1:{ROLE}$0$2$Pt001$12$5$1_2_3_4_5', 105: f'{ROLE}:1:2', 106: str(ROLE)}[command])
        elif command == 104:
            self.send(104, zlib.compress(cc.encode([(1, ROLE), (2, 'Pt001'), (5, 12), (12, MAP), (13, 4000), (14, 4000), (16, 100), (17, 100),
                                                    *((28, cc.encode([(1, at), (2, skill), (3, level)])) for at, (skill, level) in enumerate(SKILLS.items(), 1)), (50, 60)])))
        elif command == 124:
            self.send(45019, cc.encode([(1, ROLE), (2, 60)]))
            self.send(408, cc.encode([(1, NPC), (2, 10), (3, 'Chủ tiệm'), (5, 4050), (6, 4000)]))
            self.send(122, cc.encode([(1, MOB), (2, 'Heo rừng'), (6, 4100), (7, 4000), (9, 50), (10, 50)]))
        elif command == 45009:
            skill = cc.integer(cc.decode(body), 1)
            if not SKILLS.get(skill):
                return self.peer.shutdown(socket.SHUT_RDWR)      # KT_TCPHandler_Skill.cs: chiêu chưa học thì RESULT_FAILED, đóng kết nối
            if skill == 77:
                self.send(45014, cc.encode([(1, ROLE), (2, MOB), (4, 20), (5, 30)]))
            self.send(45009, cc.encode([(1, 19 if skill == 77 else 5), (2, 4000), (3, 4000)]))
        elif command == 50004:
            self.send(50005, cc.encode([(1, 3), (2, NPC), (3, 'Mua gì?'), (4, cc.encode([(1, 7), (2, 'Cửa hàng')])), (6, 1)]))
        elif command == 50006:
            self.send(50032, cc.encode([(1, 'Tiệm'), (2, 12), (3, cc.encode([(1, 501), (2, 9001)]))]))
        elif command == 128:
            self.send(128, '0:9:501')

    def commands(self, since=0):
        return [command for command, _ in self.got[since:]]

    def body(self, command):
        return next(body for got, body in reversed(self.got) if got == command)


class EndToEnd(unittest.TestCase):
    get, post, start_dashboard = base.WatchTest.get, base.WatchTest.post, base.WatchTest.start

    def start(self):
        pass                                    # dashboard mở sau khi có worker

    def setUp(self):
        base.WatchTest.setUp(self)
        self.said = []
        with sqlite3.connect(self.folder / 'bots.sqlite') as db:
            db.execute('DELETE FROM leases')
            db.execute("DELETE FROM bots WHERE id='bot2'")
            db.execute("UPDATE bots SET account='ktt001',role_id=?,status='offline'", (ROLE,))
        db.close()
        sdk = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Sdk)
        threading.Thread(target=sdk.serve_forever, daemon=True).start()
        self.addCleanup(sdk.server_close)
        self.addCleanup(sdk.shutdown)
        self.game = Game()
        self.addCleanup(self.game.listener.close)
        self.start_dashboard()
        env = {**{k: v for k, v in os.environ.items() if not k.startswith('KTM_')},
               'KTM_BOT_CONTROL_KEY': self.app.clusters['qa'].control_key(), 'KTM_BOT_PASSWORD': 'not-a-secret',
               'KTM_BOT_OBSERVE_GAMEPLAY': '1',
               'KTM_BOT_SDK_PORT': str(sdk.server_address[1]), 'KTM_BOT_GS_PORT': str(self.game.port),
               'KTM_BOT_BEHAVIOR_DIR': str(base.ROOT / 'config')}
        log = open(self.folder / 'worker.log', 'w')
        self.addCleanup(log.close)
        self.worker = subprocess.Popen([WORKER, str(self.folder / 'bots.sqlite'), 'qa'], env=env, stdout=log, stderr=log)
        self.addCleanup(self.stop_worker)
        base.until(lambda: 'viewer-port=' in self.log() and 106 in self.game.commands(), 30)

    def stop_worker(self):
        if self._outcome.result.failures or self._outcome.result.errors:
            print(self.log(), self.game.commands(), self.said, sep='\n', file=sys.stderr)
        if self.worker.poll() is None:
            self.worker.send_signal(signal.SIGTERM)
            self.worker.wait(20)

    def log(self):
        return (self.folder / 'worker.log').read_text()

    def client(self):
        client = cc.Client(f'http://127.0.0.1:{self.port}', 'qa', 'bot1', say=self.said.append)
        self.addCleanup(client.close)
        base.until(lambda: self.opened(client), 20)
        client.until(lambda: client.world.npcs and client.world.monsters, 10, 'chưa có ảnh chụp')
        return client

    def opened(self, client):
        try:
            client.open()
            return True
        except cc.Problem:
            return False                        # dashboard chưa thấy bot online

    def test_viewer_without_right_sends_nothing(self):
        """Mọi thứ một client chỉ xem có thể ghi, thật lẫn cố tình: không lệnh nào của nó ra tới server."""
        client = self.client()
        self.assertFalse(client.driving())
        for command in ('move 4100 4000', 'attack', 'talk', 'stop', 'raw 61234 text x', 'return'):
            with self.assertRaises(cc.Problem):
                client.run(command)
        before = len(self.game.got)
        # Client bị sửa: bỏ qua kiểm tra của chính nó, gửi thẳng gói.
        for command in (MARK, 107, 112, 23, 413, 123, 45009, 50004, 128, 22):
            client.link.record(cc.PACKET, struct.pack('<H', command) + MINE)
        client.link.record(cc.TAKE, b'ticket-gia')
        client.link.record(cc.RETURN)
        client.link.record(cc.PACKET, struct.pack('<H', MARK) + MINE)
        time.sleep(3)
        base.until(lambda: len(self.game.got) > before, 15)      # bot vẫn sống và vẫn gửi phần của nó
        self.assertLessEqual(set(self.game.commands()), QUIET)
        self.assertFalse([command for command, body in self.game.got if MINE in body])
        self.assertNotIn('bot-control=human', self.log())
        # Đối chứng: đúng những gói đó tới server khi có quyền, nên phép đo trên không phải do dây đứt.
        client.run('take')
        client.link.record(cc.PACKET, struct.pack('<H', MARK) + MINE)
        base.until(lambda: (MARK, MINE) in self.game.got)

    def test_viewer_beside_the_driver_sends_nothing(self):
        driver, viewer = self.client(), self.client()
        driver.run('take')
        for _ in range(3):
            viewer.link.record(cc.PACKET, struct.pack('<H', MARK) + MINE)
        with self.assertRaises(cc.Problem):
            viewer.run('take')
        viewer.link.record(cc.PACKET, struct.pack('<H', MARK) + MINE)
        viewer.link.record(cc.RETURN)
        driver.run('move 4030 4000')
        self.assertTrue(driver.driving(), 'người khác không trả hộ được')
        self.assertNotIn(MARK, self.game.commands())
        driver.run('return')

    def test_take_play_return(self):
        client = self.client()
        for line in ('take', 'state', 'near', 'move 4060 4030', 'attack', 'talk', 'say 7'):
            client.run(line)
        client.until(lambda: client.world.shop, 5, 'chưa mở cửa hàng')
        client.run('buy 501 2')
        base.until(lambda: any('mua món 501: được' in line for line in self.said))
        self.assertEqual(self.game.body(107), cc.encode([(1, ROLE), (2, 4000), (3, 4000), (4, 4060), (5, 4030), (6, '4000_4000|4060_4030')]))
        self.assertEqual(self.game.body(45009), cc.encode([(1, 77), (2, client.heading(4100, 4000)), (3, MOB), (4, 4060), (5, 4030)]))
        self.assertEqual(self.game.body(50004), b'900')
        self.assertEqual(self.game.body(50006), cc.encode([(1, 3), (2, NPC), (3, 7)]))
        self.assertEqual(self.game.body(128), b'5:501:2:12:-1')
        self.assertTrue(any('Heo rừng' in line and '50 -> 30' in line for line in self.said), self.said)
        # Server đổi map: client trả lời 162 như client thật.
        self.game.send(162, f'{ROLE}:39:1000:2000:1:0')
        base.until(lambda: 123 in self.game.commands())
        self.assertEqual(self.game.body(123), cc.encode([(1, ROLE), (2, -1), (3, 39), (4, 1000), (5, 2000)]))
        self.game.send(123, cc.encode([(1, ROLE), (2, -1), (3, 39), (4, 1000), (5, 2000), (6, 1)]))
        client.until(lambda: client.world.role['map'] == 39, 5, 'chưa sang map')
        time.sleep(1)
        client.run('return')
        self.assertFalse(client.driving())
        base.until(lambda: 413 in self.game.commands())   # lệnh dừng dọn lượt của người, có thể tới sau khi trả xong
        since = len(self.game.got)
        time.sleep(1.5)
        self.assertLessEqual(set(self.game.commands(since)), QUIET, 'trả rồi thì không còn gói nào của người')
        self.assertEqual(self.game.commands().count(20), 1, 'cùng một phiên')
        text = self.log()
        self.assertIn('bot-control=human bot=bot1', text)
        for secret in (client.key, self.app.clusters['qa'].control_key()):
            self.assertNotIn(secret, text)
            self.assertNotIn(secret, '\n'.join(self.said))

    def test_unlearned_skill_and_gone_npc_are_not_sent(self):
        """Server cắt phiên khi nhận chiêu chưa học hoặc trả lời một NPC không còn trên map: client không gửi."""
        client = self.client()
        client.run('take')
        self.assertEqual(client.world.skills, {60: 1, 77: 1})
        with self.assertRaisesRegex(cc.Problem, 'Chưa học chiêu 188'):
            client.run('attack 800 188')
        client.run('attack')
        client.run('attack')
        used = [cc.integer(cc.decode(body), 1) for command, body in self.game.got if command == 45009]
        self.assertEqual(used[:2], [60, 77], 'chiêu không làm quái mất máu thì thử chiêu khác')
        self.assertEqual(used[2], 77, 'lần sau dùng ngay chiêu đã đánh trúng')
        # Server mới cho học 188 (45000): lúc đó mới dùng được.
        self.game.send(45000, cc.encode([(2, cc.encode([(1, 1), (2, 188), (3, 1)]))]))
        client.until(lambda: client.world.skills == {188: 1}, 5, 'chưa nhận bảng kỹ năng mới')
        client.run('talk')
        self.game.send(409, f'{NPC}:{MAP}')
        client.until(lambda: client.world.dialog is None, 5, 'hội thoại phải đóng')
        with self.assertRaises(cc.Problem):
            client.run('say 7')
        self.assertNotIn(50006, self.game.commands())
        self.assertNotIn('bot-session=logout', self.log())

    def test_next_viewer_takes_right_after_the_last_turn(self):
        """TAKE ngay sau HELLO khi lượt trước vừa hết: được giao, không nhầm lý do của lượt trước là lời từ chối."""
        self.client().close()
        for _ in range(3):
            client = self.client()
            client.run('take')
            self.assertTrue(client.driving())
            client.close()
        base.until(lambda: self.log().count('code=released held-ms=') == 3)

    def test_drop_keeps_the_turn_and_exit_returns(self):
        client = self.client()
        client.run('take')
        client.run('drop')
        base.until(lambda: 'bot-control=link-lost' in self.log())
        client.run('take')
        base.until(lambda: 'bot-control=link-back' in self.log())
        self.assertTrue(client.driving())
        client.close()
        base.until(lambda: 'code=released' in self.log())
        self.assertEqual(self.game.commands().count(20), 1)


if __name__ == '__main__':
    WORKER = os.path.abspath(sys.argv.pop(1))
    unittest.main()
