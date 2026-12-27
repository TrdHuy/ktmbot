#!/usr/bin/env python3
"""Tiêu chí xong của contract người điều khiển bot (#294) cho dashboard: vé riêng, Origin, chỉ xem thì không gửi được.
Hub giả, dashboard thật. scripts/dashboard/README.md, mục "Điều khiển bot từ trang xem"."""
import hashlib
import hmac
import http.client
import json
import re
import struct
import sys
import time
import unittest

import watch_test as base

sys.path.insert(0, str(base.ROOT / 'scripts'))
import control_client

HELLO, TAKE, PACKET, RETURN = 16, 17, 18, 19
MOVE = struct.pack('<H', 107) + b'x'


class ControlTest(unittest.TestCase):
    setUp, start, get, post, ticket = (getattr(base.WatchTest, name) for name in ('setUp', 'start', 'get', 'post', 'ticket'))

    def serve_hub(self, records):
        """Hub mới; bắt dashboard đọc lại log vì file mới cùng độ dài, chỉ khác số cổng."""
        hub = base.WatchTest.serve_hub(self, records)
        source = self.app.clusters['qa'].source
        source.cached = source.logs['worker'].inode = None
        return hub

    def control(self, body, origin='same'):
        """(mã HTTP, JSON) của POST /api/control-ticket."""
        form = json.loads(self.get('/api/session')[1])['form']
        headers = {'Content-Type': 'application/json', 'X-Form-Token': form}
        if origin:
            headers['Origin'] = f'http://127.0.0.1:{self.port}' if origin == 'same' else origin
        c = http.client.HTTPConnection('127.0.0.1', self.port, timeout=5)
        c.request('POST', '/api/control-ticket', json.dumps(body), headers)
        r = c.getresponse()
        data = r.read()
        c.close()
        return r.status, json.loads(data)

    def grant(self, **extra):
        status, body = self.control({'cluster': 'qa', 'bot': 'bot1', **extra})
        self.assertEqual(status, 200, body)
        return body

    def ws(self, ticket=None, origin='same'):
        client = base.Client(self.port, 'bot1', ['ktm-watch', ticket or self.ticket()],
                             origin=f'http://127.0.0.1:{self.port}' if origin == 'same' else origin)
        self.assertEqual(client.status, 101)
        self.addCleanup(client.close)
        return client

    def refused(self, client):
        """Đọc tới bản ghi loại 4 báo vé sai; kênh xem vẫn mở."""
        opcode, payload = client.message()
        self.assertEqual((opcode, payload[0]), (2, 4))
        note = json.loads(payload[5:])
        self.assertEqual((note['event'], note['code'], note['mine']), ('state', 'invalid_ticket', False))
        self.assertTrue(note['text'])
        client.send(9, b'hi')
        self.assertEqual(client.message(), (10, b'hi'))

    def secret(self):
        return hmac.new(base.SECRET.encode(), b'ktm-control:qa', hashlib.sha256).hexdigest()

    # --- vé ---
    def test_ticket_needs_origin_and_online_bot(self):
        self.serve_hub([])
        body = self.grant()
        self.assertGreaterEqual(len(body['ticket']), 40)
        self.assertRegex(body['key'], r'^[A-Za-z0-9_-]{43}$')
        self.assertEqual(body['expires_in'], 60)
        self.assertEqual(self.ws(body['watch_ticket']).status, 101)
        self.assertEqual(self.grant(key=body['key'])['key'], body['key'], 'nối lại giữ khóa của lượt')
        want = {'cluster': 'qa', 'bot': 'bot1'}
        self.assertEqual(self.control(want, origin=None)[0], 403, 'thiếu Origin')
        self.assertEqual(self.control(want, origin='http://evil.example')[0], 403)
        self.assertEqual(self.control({**want, 'bot': 'bot2'})[0], 409, 'bot đang dừng')
        self.assertEqual(self.control({**want, 'key': 'a\nb'})[0], 409, 'khóa sai dạng')

    def test_control_ticket_does_not_open_watch(self):
        self.serve_hub([])
        client = base.Client(self.port, 'bot1', ['ktm-watch', self.grant()['ticket']])
        self.addCleanup(client.close)
        self.assertEqual(client.status, 403)

    # --- cầu ---
    def test_take_then_packets_reach_hub(self):
        hub = self.serve_hub([])
        client, grant = self.ws(), self.grant()
        client.send(2, base.record(HELLO, b''))
        client.send(2, base.record(PACKET, MOVE))                       # chưa TAKE: bỏ
        client.send(2, base.record(TAKE, grant['ticket'].encode()))
        client.send(2, base.record(PACKET, MOVE))
        client.send(2, base.record(RETURN, b''))
        end = base.record(RETURN, b'')
        base.until(lambda: hub.received.endswith(end))
        line, _, raw = hub.received.partition(b'\n')
        self.assertEqual(line, b'WATCH bot1')
        self.assertEqual(raw, base.record(HELLO, b'') +
                         base.record(TAKE, f"{self.secret()}\n{grant['key']}\n127.0.0.1".encode()) +
                         base.record(PACKET, MOVE) + end)
        self.assertNotIn(grant['ticket'].encode(), hub.received)

    def test_bad_tickets_are_refused(self):
        for case in ('watch', 'used', 'unknown', 'no-origin'):
            with self.subTest(case):
                hub = self.serve_hub([])
                client = self.ws(origin=None if case == 'no-origin' else 'same')
                ticket = {'watch': self.ticket, 'unknown': lambda: 'khong-co'}.get(case, lambda: self.grant()['ticket'])()
                if case == 'used':
                    self.app_redeem(ticket)
                client.send(2, base.record(HELLO, b''))
                client.send(2, base.record(TAKE, ticket.encode()))
                self.refused(client)
                client.send(2, base.record(PACKET, MOVE))
                time.sleep(.2)
                self.assertEqual(hub.received, b'WATCH bot1\n' + base.record(HELLO, b''), 'TAKE sai vé và gói của người chỉ xem không tới hub')

    def app_redeem(self, ticket):
        """Dùng vé một lần trên kết nối khác."""
        other = self.ws()
        other.send(2, base.record(HELLO, b''))
        other.send(2, base.record(TAKE, ticket.encode()))
        time.sleep(.2)

    def nothing_forwarded(self, hub):
        """Hub giả chỉ nhận dòng WATCH của dashboard."""
        base.until(lambda: b'\n' in hub.received)   # trang đóng trước khi luồng của hub giả kịp đọc
        time.sleep(.2)                              # gói lọt qua thì kịp tới
        self.assertEqual(hub.received, b'WATCH bot1\n')

    def test_malformed_message_closes(self):
        for opcode, data in ((1, b'chu'), (2, b'xx'), (2, base.record(PACKET, MOVE) + b'thua'), (2, base.record(1, b'x')),
                             (2, base.record(PACKET, b'x' * 16385))):
            with self.subTest(data[:8]):
                hub = self.serve_hub([])
                client = self.ws()
                client.send(opcode, data)
                got, payload = client.message()
                self.assertEqual((got, struct.unpack('>H', payload[:2])[0]), (8, 1002))
                self.nothing_forwarded(hub)

    def test_one_message_split_into_frames_closes(self):
        hub = self.serve_hub([])
        client = self.ws()
        data = base.record(PACKET, MOVE)
        client.socket.sendall(bytes([0x02, 0x80 | len(data)]) + b'\0\0\0\0' + data)   # FIN = 0
        got, payload = client.message()
        self.assertEqual((got, struct.unpack('>H', payload[:2])[0]), (8, 1002))
        self.nothing_forwarded(hub)

    def test_texts_match_the_contract(self):
        header = (base.ROOT / 'libs/gametypes/src/contract/control.hpp').read_text()
        rows = dict(re.findall(r'ControlText\{ControlCode::\w+, "(\w+)", "([^"]+)"\}', header))
        self.assertGreater(len(rows), 10)
        self.assertEqual(base.watch.CONTROL_TEXTS, rows)

    def test_worker_gets_the_same_key_after_dashboard_restart(self):
        cluster = self.app.clusters['qa']
        self.assertEqual(cluster.worker_env['KTM_BOT_CONTROL_KEY'], self.secret())
        self.assertIn(self.secret(), cluster.source.secrets, 'khóa bị che trong log hiện trên dashboard')

    # --- client dòng lệnh ---
    def test_client_waits_past_notices_that_are_not_its_answer(self):
        """Worker, hub bản cũ trả lời HELLO kèm lý do của lượt trước; lượt người trước vừa hết cũng không phải lời từ chối."""
        def note(state, mine, code, text=''):
            return base.record(4, json.dumps({'event': 'state', 'state': state, 'mine': mine, 'code': code, 'text': text}).encode())

        for last, granted in ((note('human', True, ''), True), (note('human', False, 'taken', 'Người khác'), False),
                              (note('yielding', True, '') + note('bot', False, 'released'), False)):
            with self.subTest(last):
                hub = self.serve_hub([])
                hub.on_take = note('bot', False, 'link_lost') + note('returning', False, 'released') + note('bot', False, 'idle') + last
                client = control_client.Client(f'http://127.0.0.1:{self.port}', 'qa', 'bot1', say=lambda text: None)
                self.addCleanup(client.close)
                if granted:
                    client.run('take')
                else:
                    with self.assertRaises(control_client.Problem):
                        client.run('take')
                self.assertEqual(client.driving(), granted)
                client.control['mine'] = False           # hub giả không trả lời RETURN

    # --- trang và trạng thái ---
    def test_page_offers_control(self):
        self.serve_hub([])
        status, page = self.get('/watch-page/bot1?cluster=qa')
        self.assertEqual(status, 200)
        self.assertIn('watchControl', page)
        self.assertNotIn(self.secret(), page)

    def test_status_follows_worker_log(self):
        hub = self.serve_hub([])
        lines = [f'viewer-port={hub.port}', 'bot-control=yielding bot=bot1 by=10.0.0.5', 'bot-control=human bot=bot1 by=10.0.0.5 waited-ms=40']

        def bot():
            (self.folder / 'worker.log').write_text('worker-ready=PASS\n' + '\n'.join(lines) + '\n')
            self.app.clusters['qa'].source.cached = None
            return json.loads(self.get('/api/bot?cluster=qa&id=bot1')[1])['bot']

        now = bot()
        self.assertEqual((now['control']['state'], now['control']['by'], now['control']['linked']), ('human', '10.0.0.5', True))
        self.assertIsNone(now['control_last'])
        lines.append('bot-control=bot bot=bot1 by=10.0.0.5 code=idle held-ms=300000 packets=9')
        now = bot()
        self.assertIsNone(now['control'])
        self.assertEqual((now['control_last']['code'], now['control_last']['text']),
                         ('idle', 'Đã trả lại cho bot vì lâu không có thao tác.'))
        # Mất kết nối, người thứ hai bị từ chối, bot dừng.
        lines += ['bot-control=human bot=bot1 by=10.0.0.5 waited-ms=0', 'bot-control=link-lost bot=bot1 by=10.0.0.5']
        now = bot()['control']
        self.assertEqual((now['state'], now['linked']), ('human', False))
        lines += ['bot-control=link-back bot=bot1 by=10.0.0.5', 'bot-control=refused bot=bot1 by=10.0.0.9 code=taken waiting=none']
        now = bot()
        self.assertEqual((now['control']['by'], now['control']['linked'], now['control_last']['code']), ('10.0.0.5', True, 'taken'))
        lines.append('bot-stopped=bot1')
        self.assertIsNone(bot()['control'])
        lines += ['bot-control=yielding bot=bot1 by=10.0.0.5', 'bot-control=refused bot=bot1 by=10.0.0.5 code=busy waiting=b1.move']
        now = bot()
        self.assertEqual((now['control'], now['control_last']['code']), (None, 'busy'))


if __name__ == '__main__':
    unittest.main()
