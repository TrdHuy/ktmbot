#!/usr/bin/env python3
"""Client giả dòng lệnh cho "điều khiển bot từ trang xem" (KiemTheMobile#294). Chỉ dùng thư viện chuẩn.

Đi đúng đường của client thật: lấy vé ở dashboard, mở WebSocket /watch/<bot>, HELLO, TAKE, PACKET, RETURN (giao thức ở
src/viewer/AGENTS.md, "Giao thức cho client"). Không nối thẳng worker hay GameServer, không cần mật khẩu.

    python3 scripts/control_client.py http://127.0.0.1:9196 <cụm> <bot>                     gõ lệnh từng dòng
    python3 scripts/control_client.py http://127.0.0.1:9196 <cụm> <bot> --run "take; near; talk; return"

Chưa gõ take thì chỉ xem. Thoát, Ctrl+C hay lỗi khi đang giữ quyền đều trả nhân vật cho bot. Lệnh: gõ help.
"""
import argparse
import base64
import http.client
import json
import math
import os
import queue
import shlex
import socket
import ssl
import struct
import sys
import threading
import time
import zlib
from urllib.parse import quote, urlsplit

HELLO, TAKE, PACKET, RETURN = 16, 17, 18, 19
REFUSALS = {'taken', 'busy', 'stopping', 'not_in_game', 'quarantined', 'invalid_ticket', 'disabled'}   # nhóm "Từ chối" của giao thức
SERVER, BOT, LIVE, END, CONTROL = 0, 1, 2, 3, 4
HELP = """  take                     xin điều khiển, chờ bot nhường
  return                   trả lại cho bot, chờ bot nhận
  state                    ai đang điều khiển, nhân vật ở đâu, máu
  near                     NPC và quái quanh đây, gần trước
  move <x> <y>             đi thẳng tới điểm (không tự tránh vật cản), chờ tới nơi
  stop                     đứng lại
  attack [mã quái] [chiêu] đánh một đòn; bỏ trống là con gần nhất, chiêu đã học nào làm nó mất máu
  talk [mã NPC]            nói chuyện; bỏ trống là NPC gần nhất
  say <số>                 chọn một câu trong hội thoại đang mở
  buy <mã món> [số]        mua món trong cửa hàng đang mở
  raw <lệnh> text <chữ>    gửi gói tùy ý, thân là chữ
  raw <lệnh> hex <thân>    gửi gói tùy ý, thân là hex
  wait <giây>              chờ
  drop                     ngắt kết nối đột ngột (thử mất mạng), rồi gõ take để nối lại
  quit                     trả quyền nếu đang giữ, rồi thoát"""


class Problem(Exception):
    """Việc không làm được; câu này hiện cho người dùng."""


# ----- Thân gói: các trường kiểu protobuf như server dùng -----
def varint(value):
    value &= (1 << 64) - 1
    out = bytearray()
    while value > 127:
        out.append(value & 127 | 128)
        value >>= 7
    return bytes(out + bytes([value]))


def encode(fields):
    """[(số trường, int | str | bytes)]; int 0 thì bỏ như client thật."""
    out = b''
    for number, value in fields:
        if isinstance(value, int):
            if value:
                out += varint(number << 3) + varint(value)
        else:
            data = value.encode() if isinstance(value, str) else value
            out += varint(number << 3 | 2) + varint(len(data)) + data
    return out


def decode(data):
    """{số trường: [giá trị]}; số nguyên có dấu, chuỗi và object con giữ nguyên bytes. Dữ liệu hỏng: ValueError."""
    out, at = {}, 0

    def number():
        nonlocal at
        value = shift = 0
        while True:
            if at >= len(data) or shift > 63:
                raise ValueError('gói bị cắt')
            value |= (data[at] & 127) << shift
            at += 1
            shift += 7
            if data[at - 1] < 128:
                return value - (1 << 64) if value >> 63 else value

    while at < len(data):
        key = number()
        kind = key & 7
        if kind == 0:
            value = number()
        else:
            size = number() if kind == 2 else {1: 8, 5: 4}.get(kind)
            if size is None or size < 0 or at + size > len(data):
                raise ValueError('gói bị cắt')
            value = data[at:at + size]
            at += size
        out.setdefault(key >> 3, []).append(value)
    return out


def integer(row, tag, default=0):
    value = row.get(tag, [default])[-1]
    return value if isinstance(value, int) else default


def words(row, tag):
    value = row.get(tag, [b''])[-1]
    return value.decode('utf-8', 'replace') if isinstance(value, bytes) else ''


class World:
    """Vừa đủ để lái: nhân vật, NPC, quái, hội thoại và cửa hàng đang mở. Đọc cả ảnh chụp lẫn live."""

    def __init__(self, say):
        self.say = say
        self.role = {'id': 0, 'map': 0, 'x': 0, 'y': 0, 'direction': 0, 'hp': 0, 'speed': 0}
        self.skills, self.npcs, self.monsters = {}, {}, {}   # skills: {mã: cấp}, chỉ chiêu đã học
        self.casts, self.verdict = [], None                  # chiêu bot đã dùng, mới nhất trước; mã trả lời 45009 cuối
        self.leaving = 0                                     # đã gửi 123 lúc nào mà chưa có trả lời
        self.dialog = self.shop = self.transfer = None
        self.travelled = 0          # số lần đổi map xong

    def learned(self, rows):
        """Bảng kỹ năng của server có cả chiêu chưa học (cấp 0). Gửi chiêu đó thì server cắt phiên, nên không giữ lại."""
        table = [decode(x) for x in rows]
        self.skills = {integer(x, 2): integer(x, 3) for x in table if integer(x, 2) > 0 and integer(x, 3) > 0}

    def health(self, who, hp):
        if who == self.role['id']:
            self.role['hp'] = hp
        elif who in self.monsters:
            self.monsters[who]['hp'] = hp

    def server(self, command, body):
        r = self.role
        if body[:1] == b'\x78' and command not in (128, 50005):      # server nén zlib những gói dài
            try:
                body = zlib.decompress(body)
            except zlib.error:
                pass
        if command == 104:
            row = decode(body)
            for name, tag in (('id', 1), ('map', 12), ('x', 13), ('y', 14), ('direction', 15), ('hp', 16), ('speed', 50)):
                r[name] = integer(row, tag)
            self.learned(row.get(28, []))
        elif command == 45000:
            self.learned(decode(body).get(2, []))
        elif command == 45009:
            self.verdict = integer(decode(body), 1)
        elif command == 123:
            row = decode(body)
            self.transfer, self.leaving = None, 0
            if integer(row, 1) == r['id'] and integer(row, 3) > 0:
                r['map'], r['x'], r['y'], r['direction'] = (integer(row, tag) for tag in (3, 4, 5, 6))
                self.npcs, self.monsters, self.dialog, self.shop = {}, {}, None, None
                self.travelled += 1
                self.say(f"đã sang map {r['map']} ({r['x']}, {r['y']})")
        elif command == 162:
            parts = body.decode('ascii', 'replace').split(':')
            if len(parts) == 6 and parts[0] == str(r['id']):
                self.transfer = [int(x) for x in parts[1:4]]
        elif command == 408:
            row = decode(body)
            self.npcs[integer(row, 1)] = {'name': words(row, 3), 'code': integer(row, 2), 'x': integer(row, 5), 'y': integer(row, 6)}
        elif command == 122:
            row = decode(body)
            self.monsters[integer(row, 1)] = {'name': words(row, 2), 'x': integer(row, 6), 'y': integer(row, 7), 'hp': integer(row, 9)}
        elif command == 107:
            row = decode(body)
            if (monster := self.monsters.get(integer(row, 1))) is not None:
                monster['x'], monster['y'] = integer(row, 4), integer(row, 5)
        elif command in (409, 127):      # NPC, quái rời tầm nhìn
            parts = body.decode('ascii', 'replace').split(':')
            if parts[0].lstrip('-').isdecimal():
                gone = int(parts[0])
                (self.npcs if command == 409 else self.monsters).pop(gone, None)
                if command == 409 and self.dialog and self.dialog['npc'] == gone:
                    self.dialog = None          # trả lời NPC không còn trên map thì server cắt phiên
                    self.say('hội thoại đã đóng: NPC biến mất')
        elif command == 183:                  # chết: chỉ có mã
            self.health(int(body), 0)
        elif command in (120, 166):           # hồi sinh, máu đổi
            row = decode(body)
            self.health(integer(row, 1), integer(row, 5 if command == 120 else 2))
        elif command in (45014, 45022):       # đòn đánh trúng: một, hoặc danh sách
            row = decode(body)
            for hit in [decode(x) for x in row.get(1, [])] if command == 45022 else [row]:
                self.health(integer(hit, 2), integer(hit, 5))
        elif command == 161:
            parts = body.decode('ascii', 'replace').split(':')
            if len(parts) == 4 and parts[0] == str(r['id']):
                r['x'], r['y'], r['direction'] = (int(x) for x in parts[1:])
        elif command == 50005:
            row = decode(body)
            pairs = [decode(x) for x in row.get(4, [])]
            self.dialog = {'id': integer(row, 1), 'npc': integer(row, 2), 'params': row.get(7, []),
                           'choices': {integer(p, 1): words(p, 2) for p in pairs}}
            self.say('hội thoại: ' + words(row, 3))
            for key, label in self.dialog['choices'].items():
                self.say(f'  {key}. {label}')
        elif command == 50033:
            self.dialog = None
            self.say('hội thoại đã đóng')
        elif command == 50032:
            row = decode(body)
            rows = [decode(x) for x in row.get(3, [])]
            self.shop = {'id': integer(row, 2), 'items': {integer(x, 1): integer(x, 2) for x in rows}}
            self.say(f"cửa hàng {self.shop['id']}: " + ', '.join(f'món {k} (vật phẩm {v})' for k, v in self.shop['items'].items()))
        elif command == 128:
            parts = body.decode('ascii', 'replace').split(':')
            self.say(f"mua món {parts[2]}: {'được' if parts[0] == '0' else 'bị từ chối, mã ' + parts[0]}" if len(parts) == 3 else 'trả lời mua: ' + ':'.join(parts))

    def bot(self, command, body):
        """Gói của bot lúc mình chỉ xem: cho biết nhân vật đang ở đâu."""
        row, r = decode(body), self.role
        if command == 107:
            r['x'], r['y'] = integer(row, 4), integer(row, 5)
        elif command == 413:
            r['x'], r['y'], r['direction'] = integer(row, 2), integer(row, 3), integer(row, 6)
        elif command == 112:
            r['x'], r['y'] = integer(row, 3), integer(row, 4)
        elif command == 45009:
            skill = integer(row, 1)
            self.casts = [skill] + [x for x in self.casts if x != skill]


class Link:
    """Một kết nối WebSocket tới dashboard. Mỗi message nhị phân là một bản ghi [u8 loại][u32 LE độ dài][nội dung]."""

    def __init__(self, url, bot, ticket, context):
        self.socket = connect(url, context)
        key = base64.b64encode(os.urandom(16)).decode()
        self.socket.sendall((f'GET /watch/{quote(bot)} HTTP/1.1\r\nHost: {url.netloc}\r\nOrigin: {origin(url)}\r\n'
                             f'Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n'
                             f'Sec-WebSocket-Protocol: ktm-watch, {ticket}\r\n\r\n').encode())
        self.buffer, self.lock = b'', threading.Lock()
        while b'\r\n\r\n' not in self.buffer:
            if len(self.buffer) > 65536:
                raise Problem('Dashboard trả lời lạ')
            self.fill()
        head, _, self.buffer = self.buffer.partition(b'\r\n\r\n')
        if head.split()[1:2] != [b'101']:
            raise Problem('Dashboard không mở kênh xem: ' + head.split(b'\r\n')[0].decode('latin1'))
        self.socket.settimeout(None)

    def fill(self):
        data = self.socket.recv(65536)
        if not data:
            raise ConnectionError('dashboard đóng kết nối')
        self.buffer += data

    def take(self, size):
        while len(self.buffer) < size:
            self.fill()
        data, self.buffer = self.buffer[:size], self.buffer[size:]
        return data

    def write(self, opcode, payload):
        size, mask = len(payload), os.urandom(4)
        length = bytes([128 | size]) if size < 126 else b'\xfe' + struct.pack('>H', size)
        with self.lock:
            self.socket.sendall(bytes([128 | opcode]) + length + mask + bytes(b ^ mask[i & 3] for i, b in enumerate(payload)))

    def record(self, kind, payload=b''):
        self.write(2, bytes([kind]) + struct.pack('<I', len(payload)) + payload)

    def read(self):
        """(loại, nội dung) kế tiếp, hoặc None khi dashboard đóng."""
        while True:
            head = self.take(2)
            opcode, size = head[0] & 15, head[1] & 127
            if size > 125:
                size = int.from_bytes(self.take(2 if size == 126 else 8), 'big')
            payload = self.take(size)
            if opcode == 8:
                return None
            if opcode == 9:
                self.write(10, payload)
            elif opcode == 2:
                return payload[0], payload[5:]

    def close(self):
        try:
            self.socket.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.socket.close()


def origin(url):
    return f'{url.scheme}://{url.netloc}'


def connect(url, context):
    raw = socket.create_connection((url.hostname, url.port or (443 if url.scheme == 'https' else 80)), timeout=10)
    return context.wrap_socket(raw, server_hostname=url.hostname) if context else raw


class Client:
    def __init__(self, base, cluster, bot, insecure=False, say=print):
        self.url, self.cluster, self.bot, self.say = urlsplit(base.rstrip('/')), cluster, bot, say
        if self.url.scheme not in ('http', 'https') or not self.url.hostname:
            raise Problem('Địa chỉ dashboard phải bắt đầu bằng http:// hoặc https://')
        self.context = None
        if self.url.scheme == 'https':
            self.context = ssl._create_unverified_context() if insecure else ssl.create_default_context()
        self.key = self.link = None
        self.world, self.control = World(say), {'state': 'bot', 'mine': False}
        self.notes, self.changed = queue.Queue(), threading.Condition()
        self.walk = None                      # (lúc bắt đầu, từ, tới, số giây)
        self.closing, self.misses = False, {}   # misses: số lần mỗi chiêu không làm quái mất máu
        threading.Thread(target=self.pulse, daemon=True).start()

    # --- dashboard ---
    def api(self, path, body=None):
        kind = http.client.HTTPSConnection if self.context else http.client.HTTPConnection
        c = kind(self.url.netloc, timeout=10, **({'context': self.context} if self.context else {}))
        try:
            if body is None:
                c.request('GET', path)
            else:
                form = self.api('/api/session')['form']
                c.request('POST', path, json.dumps(body), {'Content-Type': 'application/json', 'X-Form-Token': form, 'Origin': origin(self.url)})
            reply = c.getresponse()
            data = json.loads(reply.read())
        except (OSError, ValueError, http.client.HTTPException) as error:
            raise Problem(f'Không gọi được dashboard: {error}') from error
        finally:
            c.close()
        if reply.status != 200:
            raise Problem(data.get('error', f'Dashboard trả mã {reply.status}'))
        return data

    def open(self, ticket=None):
        """Mở kênh xem như trang xem vừa tải."""
        ticket = ticket or self.api('/api/watch-ticket', {'cluster': self.cluster, 'bot': self.bot})['ticket']
        self.world = World(self.say)
        self.link = link = Link(self.url, self.bot, ticket, self.context)
        link.record(HELLO)
        threading.Thread(target=self.listen, args=(link,), daemon=True).start()

    def listen(self, link):
        reason = 'kết nối đã đóng'
        try:
            while (got := link.read()) is not None:
                kind, payload = got
                with self.changed:
                    if kind in (SERVER, BOT) and len(payload) >= 6:
                        try:
                            (self.world.server if kind == SERVER else self.world.bot)(struct.unpack('<H', payload[4:6])[0], payload[6:])
                        except ValueError:
                            pass   # khung client này không đọc được: chỉ mất phần hiện ra
                    elif kind == CONTROL:
                        self.noticed(json.loads(payload))
                    elif kind == END:
                        reason = payload.decode('utf-8', 'replace')
                    self.changed.notify_all()
        except (OSError, ValueError, IndexError):
            pass
        with self.changed:
            if self.link is link:
                self.link, self.walk = None, None
                self.control = {'state': 'bot', 'mine': False}
                if not self.closing:
                    self.say('mất kênh xem: ' + reason)
            self.changed.notify_all()

    def noticed(self, note):
        if note.get('event') == 'dropped':
            self.say(f"gói {note.get('command')} không được gửi: {note.get('text')}")
            return
        self.control = note
        who = 'bạn' if note.get('mine') else note.get('by') or '-'
        self.say(f"điều khiển: {note.get('state')} ({who}) {note.get('text', '')}".rstrip())
        if self.driving():
            r = self.world.role
            if note.get('map') == r['map']:
                r['x'], r['y'] = note.get('x', r['x']), note.get('y', r['y'])
        else:
            self.walk = None
        self.notes.put(note)

    def driving(self):
        return self.control.get('state') == 'human' and bool(self.control.get('mine'))

    # --- gói game ---
    def packet(self, command, body=b''):
        if not self.driving() or self.link is None:
            raise Problem('Bạn đang chỉ xem, hãy gõ take trước')
        if self.world.leaving and time.monotonic() - self.world.leaving < 5:
            raise Problem('Đang chuyển bản đồ')
        self.link.record(PACKET, struct.pack('<H', command) + (body.encode() if isinstance(body, str) else body))

    def where(self):
        """Vị trí hiện tại theo đường đang đi, như client thật tự tính."""
        r = self.world.role
        if self.walk:
            began, (ax, ay), (bx, by), seconds = self.walk
            part = min(1, (time.monotonic() - began) / seconds)
            r['x'], r['y'] = round(ax + (bx - ax) * part), round(ay + (by - ay) * part)
            if part >= 1:
                self.walk = None
        return r['x'], r['y']

    def pulse(self):
        """Việc client thật tự làm khi được điều khiển: gửi vị trí mỗi 800 ms, trả lời gói đổi map 162."""
        while True:
            time.sleep(.8)
            with self.changed:
                if not self.driving() or self.link is None:
                    continue
                r = self.world.role
                try:
                    if self.world.transfer:
                        (place, x, y), self.world.transfer, self.walk = self.world.transfer, None, None
                        self.packet(123, encode([(1, r['id']), (2, -1), (3, place), (4, x), (5, y)]))
                        self.world.dialog = self.world.shop = None
                        self.world.leaving = time.monotonic()
                        continue
                    x, y = self.where()
                    self.packet(112, encode([(1, r['id']), (2, r['map']), (3, x), (4, y)]))
                except (OSError, Problem):
                    pass

    def until(self, check, seconds, failed):
        end = time.monotonic() + seconds
        with self.changed:
            while not check():
                if self.link is None:
                    raise Problem('Mất kênh xem')
                if (left := end - time.monotonic()) <= 0:
                    raise Problem(failed)
                self.changed.wait(min(left, .2))

    # --- lệnh ---
    def do_take(self):
        grant = self.api('/api/control-ticket', {'cluster': self.cluster, 'bot': self.bot, **({'key': self.key} if self.key else {})})
        self.key = grant['key']
        if self.link is None:
            self.open(grant['watch_ticket'])
        while not self.notes.empty():
            self.notes.get()
        self.link.record(TAKE, grant['ticket'].encode())
        asked, end, mine = time.monotonic(), time.monotonic() + 60, False
        while True:
            try:
                note = self.notes.get(timeout=max(.01, end - time.monotonic()))
            except queue.Empty:
                raise Problem('Không ai trả lời yêu cầu điều khiển; dashboard hoặc worker có thể là bản cũ') from None
            if note.get('mine') and note['state'] == 'human':
                break
            # Trả lời HELLO, lượt của người trước vừa hết: chưa phải trả lời cho mình.
            if not note.get('mine') and (note.get('code') in REFUSALS or (mine and note['state'] == 'bot')):
                raise Problem(note.get('text') or 'Yêu cầu đã bị hủy, hãy take lại')
            mine = mine or bool(note.get('mine'))
        self.say(f"nhận quyền sau {time.monotonic() - asked:.1f} giây")
        self.packet(831, f"{self.world.role['id']}:{int(time.time() * 1000) * 10000 + 621355968000000000}")

    def do_return(self):
        if self.link is None or not self.control.get('mine'):
            raise Problem('Bạn không giữ quyền điều khiển')
        self.walk = None
        self.link.record(RETURN)
        self.until(lambda: self.control.get('state') == 'bot', 15, 'Bot chưa nhận lại sau 15 giây')

    def do_state(self):
        x, y = self.where()
        r = self.world.role
        self.say(f"{'BẠN ĐANG LÁI' if self.driving() else 'chỉ xem'}; trạng thái {self.control.get('state')}; nhân vật {r['id']} map {r['map']} ({x}, {y}) "
                 f"máu {r['hp']}; chiêu đã học (mã: cấp) {self.world.skills}")

    def near(self, rows):
        x, y = self.where()
        return sorted((math.dist((x, y), (v['x'], v['y'])), k, v) for k, v in list(rows.items()) if v.get('hp', 1) > 0)

    def do_near(self):
        for name, rows in (('NPC', self.world.npcs), ('quái', self.world.monsters)):
            for far, key, v in self.near(rows)[:12]:
                self.say(f"  {name} {key}: {v['name']} ({v['x']}, {v['y']}) cách {far:.0f}")

    def heading(self, x, y):
        ax, ay = self.where()
        return (14 - math.floor((math.degrees(math.atan2(y - ay, x - ax)) + 22.5) / 45)) % 8

    def do_move(self, x, y):
        x, y, r = int(x), int(y), self.world.role
        ax, ay = self.where()
        if (ax, ay) == (x, y):
            return
        self.packet(107, encode([(1, r['id']), (2, ax), (3, ay), (4, x), (5, y), (6, f'{ax}_{ay}|{x}_{y}')]))
        seconds = max(.1, math.dist((ax, ay), (x, y)) / (max(1, r['speed']) * 15))
        r['direction'], place = self.heading(x, y), self.world.travelled
        self.walk = (time.monotonic(), (ax, ay), (x, y), seconds)
        self.until(lambda: self.walk is None or time.monotonic() - self.walk[0] >= self.walk[3], seconds + 5, 'Chưa tới nơi')
        if self.world.travelled == place:
            self.say(f'đã tới {self.where()}')

    def do_stop(self):
        x, y = self.where()
        self.walk = None
        r = self.world.role
        self.packet(413, encode([(1, r['id']), (2, x), (3, y), (4, int(time.time() * 1000) + 62135596800000), (6, r['direction'])]))

    def do_attack(self, target=None, skill=None):
        found = self.near(self.world.monsters)
        target = int(target) if target else found[0][1] if found else None
        if target not in self.world.monsters:
            raise Problem('Không thấy quái nào quanh đây')
        known = self.world.skills
        if skill and int(skill) not in known:
            raise Problem(f'Chưa học chiêu {skill}; đã học: {", ".join(map(str, known)) or "chưa có chiêu nào"}')
        # Server không báo chiêu nào là chiêu đánh: thử chiêu bot vẫn dùng trước, rồi các chiêu đã học khác, tới khi quái mất máu.
        order = [int(skill)] if skill else sorted((x for x in dict.fromkeys([*self.world.casts, *known]) if x in known),
                                                       key=lambda x: self.misses.get(x, 0))
        if not order:
            raise Problem('Chưa học chiêu nào')
        if self.walk:
            self.do_stop()
        for one in order[:4]:
            mob = self.world.monsters.get(target)
            if mob is None:
                break
            (x, y), before, self.world.verdict = self.where(), mob['hp'], None
            self.packet(45009, encode([(1, one), (2, self.heading(mob['x'], mob['y'])), (3, target), (4, x), (5, y)]))
            time.sleep(1.5)
            now, verdict = self.world.monsters.get(target), self.world.verdict
            self.say(f"đánh {mob['name']} bằng chiêu {one}: máu {before} -> {now['hp'] if now else 'đã chết hoặc biến mất'}"
                     + (f' (server trả mã {verdict})' if verdict and verdict < 19 else ''))   # UseSkillResult: 19 là được
            if now is None or now['hp'] < before:
                self.misses[one] = -1
                break
            self.misses[one] = self.misses.get(one, 0) + 1

    def do_talk(self, npc=None):
        found = self.near(self.world.npcs)
        npc = int(npc) if npc else found[0][1] if found else None
        if npc not in self.world.npcs:
            raise Problem('Không thấy NPC nào quanh đây')
        self.world.dialog = self.world.shop = None
        self.packet(50004, str(npc))
        self.say(f"nói chuyện với {self.world.npcs[npc]['name']}")
        self.until(lambda: self.world.dialog or self.world.shop, 5, 'NPC không trả lời, có thể đang đứng quá xa')

    def do_say(self, choice):
        dialog, choice = self.world.dialog, int(choice)
        if not dialog or choice not in dialog['choices']:
            raise Problem('Không có câu này trong hội thoại đang mở')
        self.world.dialog = None
        self.packet(50006, encode([(1, dialog['id']), (2, dialog['npc']), (3, choice)] + [(5, x) for x in dialog['params']]))

    def do_buy(self, offer, count=1):
        shop = self.world.shop
        if not shop or int(offer) not in shop['items']:
            raise Problem('Không có món này trong cửa hàng đang mở')
        if not 0 < int(count) < 10000:
            raise Problem('Số lượng từ 1 tới 9999')
        self.packet(128, f"{self.world.role['id']}:{int(offer)}:{int(count)}:{shop['id']}:-1")

    def do_raw(self, command, kind, *body):
        self.packet(int(command), bytes.fromhex(''.join(body)) if kind == 'hex' else ' '.join(body))

    def do_wait(self, seconds):
        time.sleep(float(seconds))

    def do_drop(self):
        if self.link:
            self.link.close()
            time.sleep(.3)

    def do_help(self):
        self.say(HELP)

    def run(self, line):
        """Chạy một dòng lệnh; False khi gõ quit."""
        parts = shlex.split(line)
        if not parts:
            return True
        if parts[0] in ('quit', 'exit'):
            return False
        action = getattr(self, 'do_' + parts[0], None)
        if action is None:
            raise Problem(f'Không có lệnh {parts[0]}, gõ help')
        try:
            action(*parts[1:])
        except (TypeError, ValueError) as error:
            raise Problem(f'Sai cách dùng {parts[0]}, gõ help ({error})') from error
        except OSError as error:
            raise Problem(f'Mất kết nối: {error}') from error
        return True

    def close(self):
        """Không bao giờ thoát mà còn giữ nhân vật."""
        self.closing = True
        if self.link is not None:
            try:
                if self.control.get('mine'):
                    self.do_return()
            except (Problem, OSError) as problem:
                self.say(f'chưa trả được quyền: {problem}; worker sẽ tự trả khi hết hạn giữ chỗ')
            if self.link is not None:
                self.link.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('dashboard', help='địa chỉ dashboard, ví dụ http://127.0.0.1:9196')
    parser.add_argument('cluster', help='mã cụm')
    parser.add_argument('bot', help='mã bot')
    parser.add_argument('--run', help='các lệnh cách nhau bằng dấu ; rồi thoát. Lệnh nào hỏng thì dừng, mã thoát 1')
    parser.add_argument('--insecure', action='store_true', help='không kiểm chứng chỉ TLS của dashboard')
    args = parser.parse_args()
    client = failed = None
    try:
        client = Client(args.dashboard, args.cluster, args.bot, args.insecure, lambda text: print(text, flush=True))
        client.open()
        client.until(lambda: client.world.role['id'], 15, 'Chưa nhận được nhân vật từ kênh xem')
        client.run('state')
        lines = args.run.split(';') if args.run is not None else iter(lambda: input('> '), None)
        for line in lines:
            try:
                if not client.run(line):
                    break
            except Problem as problem:
                print('KHÔNG ĐƯỢC:', problem, flush=True)
                if args.run is not None:
                    failed = True
                    break
    except (KeyboardInterrupt, EOFError):
        print()
    except (Problem, OSError) as problem:
        print('KHÔNG ĐƯỢC:', problem, flush=True)
        failed = True
    finally:
        if client:
            client.close()
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
