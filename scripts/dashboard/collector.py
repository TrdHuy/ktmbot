"""Read-only view of a ktmbot manager/worker pair: BotStore, logs and /proc.

Bot facts come from the per-bot intent journal, because most worker log lines do
not name their bot. Anything the sources do not say stays None; it is never guessed.
"""
from collections import deque
from datetime import datetime
import json
import os
from pathlib import Path
import re
import sqlite3
import threading
import time
import xml.etree.ElementTree as ET

import skills
from behavior import (ACTIVITY_TAGS, RAW, RAW_AFTER, activity_notes, chose, craft_state, farming, follow, gifts, mount_need, noted, party, resting,
                      searching, too_strong)

TICKS = os.sysconf('SC_CLK_TCK')
PAGE = os.sysconf('SC_PAGE_SIZE')
FIRST_READ = 4 * 1024 * 1024
LINE_LIMIT = 2000
BOT_ID = re.compile(r'[A-Za-z0-9_.:-]{1,128}')
ONLINE = re.compile(r'async-bot-online=PASS bot=(\S+) role=(\d+) level=(\d+) map=(\d+)')
# Nhật ký vòng đời phiên (src/worker/AGENTS.md): lần ra khỏi game gần nhất của bot, kèm ai/cái gì gây ra.
SESSION_END = re.compile(r'bot-session=(?:logout|login-failed) bot=(\S+).*? cause=(\S+) code=(-?\d+).*? reason="(.*)"')
SESSION_START = re.compile(r'bot-session=login-start bot=(\S+)')
# Người điều khiển bot (#294; src/worker/AGENTS.md, bảng dòng log của mục cùng tên). Mọi dòng khác của bot-control là kết thúc lượt.
CONTROL = re.compile(r'bot-control=([a-z-]+) bot=(\S+) by=(\S*)(?:.*? code=([a-z_]+))?')
CONTROL_OPEN = {'yielding': ('yielding', True), 'human': ('human', True), 'link-lost': ('human', False), 'link-back': ('human', True),
                'returning': ('returning', None)}
# Câu cho người chơi và người vận hành, chép từ kControlTexts (contract/control.hpp); tests/watch_control_test.py giữ cho khớp.
CONTROL_TEXTS = {
    'taken': 'Người khác đang điều khiển nhân vật này.',
    'busy': 'Bot chưa làm xong việc đang dở. Hãy bấm Điều khiển lại sau ít giây.',
    'stopping': 'Bot đang được cho dừng.',
    'not_in_game': 'Nhân vật chưa vào game.',
    'quarantined': 'Bot còn thao tác chưa rõ kết quả. Hãy gỡ trên dashboard trước.',
    'invalid_ticket': 'Yêu cầu điều khiển đã hết hạn. Hãy bấm Điều khiển lại.',
    'disabled': 'Bot này chưa bật tính năng điều khiển.',
    'released': 'Đã trả nhân vật lại cho bot.',
    'idle': 'Đã trả lại cho bot vì lâu không có thao tác.',
    'link_lost': 'Đã trả lại cho bot vì mất kết nối quá lâu.',
    'stopped': 'Bot đã được cho dừng nên lượt điều khiển kết thúc.',
    'session_ended': 'Nhân vật đã mất kết nối với game.',
    'forbidden': 'Không dùng được lệnh này khi đang điều khiển bot.',
    'malformed': 'Lệnh vừa rồi không hợp lệ nên không được gửi.',
    'changing_map': 'Đang chuyển bản đồ, hãy đợi một chút.',
    'too_fast': 'Thao tác quá nhanh, một số lệnh không được gửi.',
    'not_controller': 'Bạn đang chỉ xem. Hãy bấm Điều khiển trước.'}
# Qua lại đúng một cặp map nhiều lần mà không đánh lần nào là bot bị lặp (#490); đi làm việc bình thường chỉ vài lần.
GATE_PASS = re.compile(r'main-portal=PASS .*\bfrom=(\d+) to=(\d+)')
GATE_LOOP, GATE_GAP = 12, 180   # số lần; số giây không qua cổng thì thôi tính là lặp
CONTROL_OVER = re.compile(r'bot-(?:session=(?:logout|login-start) bot=|stopped=)(\S+)')
# Dòng cho biết bot đang ở map nào: lúc vào game, mỗi lần đổi map (to=) và lúc ra khỏi game. Dòng sau cùng thắng.
MAP_LINE = r'(?:async-bot-online=PASS|bot-session=(?:login-ok|map-change|logout)) bot=(\S+)[^"\n]*? (?:map|to)=([1-9]\d*)'
PLACE, PLACES = re.compile(MAP_LINE), re.compile(('^' + MAP_LINE).encode(), re.M)
RUNNING = ('starting', 'online')   # statuses only a worker holding the lease may write (#107 bỏ recovering)
HEARTBEAT = re.compile(r'worker-heartbeat=OK active=(\d+) online=(\d+) pending-auth=(\d+)')
VIEWER = re.compile(r'(?:^|\s)viewer-port=(\d{1,5})(?:\s|$)')
FAILURE = re.compile(r'^(?:[a-z0-9-]+=FAIL\b|manager-error=|worker-fenced=)')
# Newer workers end each line with its time and bot; older ones print neither.
STAMP = re.compile(r' at=(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}[+-]\d{4})(?: bot=([A-Za-z0-9_-]{1,64}))?$')
TRACE_TAIL, TRACE_DOWNLOAD = 512 * 1024, 64 * 1024 * 1024
TRACE_FILES = {'live': 'trace', 'fault': 'fault'}
# Nhật ký từng bot (contract nhat-ky-bot, README "Nhật ký từng bot"): <bot>/<YYYY-MM-DD>.<n>.log, mỗi dòng
# "<giờ> <loại> <sự kiện> <nội dung>". Tên loại theo journal_kind_name (libs/gametypes/src/contract/journal.hpp).
JOURNAL_KINDS = ('session', 'decision', 'intent', 'result', 'error', 'config')
JOURNAL_ID = re.compile(r'[A-Za-z0-9_-][A-Za-z0-9_.-]{0,63}')
JOURNAL_FILE = re.compile(r'(\d{4}-\d{2}-\d{2})\.(\d{1,9})\.log')
JOURNAL_LINE = re.compile(r'(\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}[+-]\d{4}) (\S+) (\S+) ?(.*)')
JOURNAL_LIMIT = 5000
FIELD = re.compile(r'(?:^|[ ;])(task|map|level|xp|kind|monster|item)=(-?\d+)(?=;|$)')

OPERATIONS = {'b1.move': 'đi bộ', 'b1.move.portal': 'qua cổng', 'movement.travel': 'đi Xa Phu', 'b1.combat.cast': 'ra đòn',
              'b1.loot.take': 'nhặt đồ', 'loot.gather': 'hái vật', 'b4.food.use': 'ăn', 'b1.potion.use': 'uống bình',
              'main.quest.use-item': 'dùng vật phẩm', 'main.quest.turnin': 'trả nhiệm vụ', 'main.quest.complete': 'hoàn thành nhiệm vụ',
              'economy.buy': 'mua', 'main.quest.buy-item': 'mua', 'main.supply.buy-food': 'mua thức ăn', 'economy.sell': 'bán',
              'economy.equip': 'mặc đồ', 'economy.enhance': 'cường hóa', 'economy.craft': 'chế đồ', 'b1.revive.town': 'hồi sinh về thành',
              'gift.claim': 'nhận quà hằng ngày'}


# Ăn, uống, nhận quà không phải là chơi: bot đứng im vẫn làm đều (KiemTheMobile#298, #386).
SELF_CARE = ('b4.food.use', 'b1.potion.use', 'gift.claim')
ACTIVITY = re.compile(r'activity=(\S+)(?: (?:reason=(\S+)|bot=(\S+)))?')
# Các dòng cần để biết bot đang làm hoạt động nào hoặc vì sao chưa làm; worker chỉ ghi khi có thay đổi nên có thể nằm rất xa cuối file.
ACTIVITY_LINES = re.compile((r'^(?:worker-ready=|bot-session=login-start |activity=|(?:' + '|'.join(ACTIVITY_TAGS) + r')=)[^\n]*').encode(), re.M)


GIFTS_OFF = {'text': 'Nhận quà hằng ngày đang tắt', 'name': 'Nhận quà hằng ngày', 'until': None}


def running_values(db):
    """{bot: {khóa: {value, origin}}} theo config mà worker báo đã nạp."""
    if not db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='behavior_running'").fetchone():
        return {}
    return {row['bot_id']: json.loads(row['values_json']) for row in db.execute('SELECT bot_id,values_json FROM behavior_running')}


class Intents:
    """Số thao tác của từng bot, chỉ đọc các dòng mới của bảng intents: bảng có hàng triệu dòng, đếm lại cả bảng mỗi lần làm mới trang mất vài giây.
    Bảng chỉ thêm dòng, và BotStore chỉ đổi trạng thái của dòng còn OPEN, nên mỗi lần chỉ cần xem lại các dòng OPEN đã biết và dòng sau `seen`."""

    OPEN = ('pending', 'indeterminate')   # chưa rõ kết quả

    def __init__(self):
        self.file = None
        self.forget()

    def forget(self):
        self.seen, self.open = 0, set()
        self.settled = {}   # (bot, operation, status) -> số dòng đã có kết quả
        self.newest, self.played, self.first = {}, {}, {}   # bot -> rowid mới nhất; rowid thao tác chơi mới nhất; at_ms sớm nhất

    def read(self, db, path):
        """Đọc phần mới. Trả ({(bot, operation, status): n}, {bot: [thao tác chưa rõ kết quả, cũ trước]})."""
        stat = os.stat(path)
        top = db.execute('SELECT MAX(rowid) FROM intents').fetchone()[0] or 0
        if self.file != (stat.st_dev, stat.st_ino) or top < self.seen:   # đổi sang file khác, hoặc trả lại bản sao lưu
            self.file = (stat.st_dev, stat.st_ino)
            self.forget()
        columns = 'SELECT rowid,bot_id,intent_id,operation,status,at_ms FROM intents WHERE rowid'
        # Đọc xong hết rồi mới ghi vào sổ: DB bận giữa chừng thì lần sau đọc lại từ đầu, không đếm hai lần.
        known = [db.execute(columns + '=?', (row,)).fetchone() for row in sorted(self.open)]
        known += db.execute(columns + ">? AND rowid<=? AND status IN ('pending','indeterminate')", (self.seen, top)).fetchall()
        fresh = db.execute('SELECT bot_id,operation,status,COUNT(*) AS n,MAX(rowid) AS last,MIN(at_ms) AS first FROM intents '
                           'WHERE rowid>? AND rowid<=? GROUP BY 1,2,3', (self.seen, top)).fetchall()
        still, waiting, left = set(), {}, {}
        for r in fresh:
            bot = r['bot_id']
            self.newest[bot] = max(self.newest.get(bot, 0), r['last'])
            self.first[bot] = min(self.first.get(bot, r['first']), r['first'])
            if r['operation'] not in SELF_CARE:
                self.played[bot] = max(self.played.get(bot, 0), r['last'])
            if r['status'] not in self.OPEN:
                key = (bot, r['operation'], r['status'])
                self.settled[key] = self.settled.get(key, 0) + r['n']
        for r in known:
            key = (r['bot_id'], r['operation'], r['status'])
            if r['status'] in self.OPEN:
                still.add(r['rowid'])
                waiting[key] = waiting.get(key, 0) + 1
                left.setdefault(r['bot_id'], []).append({'id': r['intent_id'], 'operation': r['operation'], 'status': r['status'], 'at': r['at_ms']})
            else:
                self.settled[key] = self.settled.get(key, 0) + 1
        self.seen, self.open = top, still
        for actions in left.values():
            actions.sort(key=lambda action: action['at'])
        return {**self.settled, **waiting}, left


def describe(actions):
    return '; '.join(f"{OPERATIONS.get(a['operation'], a['operation'])} ({a['id']}) từ "
                     f"{time.strftime('%H:%M:%S %d/%m/%Y', time.localtime(a['at'] / 1000))}" for a in actions[:3])


def process_table():
    """Own ktmbot processes as {(binary name, resolved DB path): info}."""
    found = {}
    for entry in Path('/proc').iterdir():
        if not entry.name.isdigit():
            continue
        try:
            if entry.stat().st_uid != os.getuid():
                continue
            argv = (entry / 'cmdline').read_bytes().split(b'\0')
            name = os.path.basename(os.fsdecode(argv[0]))
            if name not in ('ktmbot-manager', 'ktmbot-worker') or len(argv) < 3:
                continue
            stat = (entry / 'stat').read_text()
            fields = stat[stat.rindex(')') + 2:].split()
            if fields[0] in 'ZX':
                continue
            database = os.path.realpath(os.path.join(os.readlink(entry / 'cwd'), os.fsdecode(argv[1])))
        except (OSError, ValueError, IndexError):
            continue
        found.setdefault((name, database), []).append({
            'pid': int(entry.name), 'start': int(fields[19]),
            'cpu_ticks': int(fields[11]) + int(fields[12]), 'rss': int(fields[21]) * PAGE})
    return found


def uptime():
    return float(Path('/proc/uptime').read_text().split()[0])


class Log:
    """Incremental reader: survives partial lines, truncation and replacement."""

    def __init__(self, path, secrets=(), keep=600):
        self.path = Path(path)
        self.secrets = [s for s in secrets if s]
        self.lines = deque(maxlen=keep)
        self.sequence = 0
        self.inode = None
        self.offset = 0
        self.partial = b''
        self.live = False
        self.reset_facts()

    def reset_facts(self):
        self.online, self.ended, self.named = {}, {}, False
        self.mount = {}     # bot -> còn thiếu gì để mua ngựa (KiemTheMobile#287)
        self.craft = {}     # bot -> tinh lực, hoạt lực, cấp nghề, đang chờ gì (KiemTheMobile#331)
        self.blocked = {}   # bot -> lý do chính tuyến đứng yên và từ lúc nào (#249)
        self.control, self.control_last = {}, {}   # bot -> lượt điều khiển đang có; lượt gần nhất đã kết thúc hoặc bị từ chối
        self.searching = {}   # bot -> đang tìm quái nào, ở đâu, từ lúc nào (#297)
        self.power, self.activity = {}, {}   # bot -> quái quá sức theo nhiệm vụ; bot -> việc đang làm, có đang hết việc vì quá sức không (#298)
        self.party = {}   # bot -> chuyến đi hạ trùm cùng đội (#318)
        self.rest = {}   # bot -> nghỉ ở thành vì chết nhiều, tới lúc nào (#308)
        self.gates = {}   # bot -> đang qua lại hai map nào, mấy lần liền mà không đánh, từ lúc nào (#490)
        self.notes = {}   # bot -> hoạt động -> đang làm gì hoặc vì sao chưa đi (#386)
        self.gifts = {}   # bot -> trang quà hằng ngày -> câu cho người đọc (#386)
        self.train = {}   # bot -> đang farm ở đâu, bình hôm nay (#331)
        self.skills = {}   # bot -> bảng kỹ năng gần nhất, giữ cả khi bot đã thoát (KiemTheMobile#340)
        self.skills_sought = set()   # bot đã tìm trong phần đầu file
        self.selling = {}   # bot -> câu báo thiếu ô gần nhất của Outfitter (#284)
        self.maps, self.unread = {}, 0   # unread: số byte đầu file nằm trước phần đuôi, chưa tìm map trong đó
        self.start = 0   # số byte đầu file không đọc
        self.heartbeat = None
        self.viewer_port = None
        self.failures = deque(maxlen=20)

    def poll(self):
        try:
            with self.path.open('rb') as stream:
                info = os.fstat(stream.fileno())
                if self.inode != info.st_ino or info.st_size < self.offset:
                    self.live = False
                    self.inode, self.partial = info.st_ino, b''
                    self.offset = max(0, info.st_size - FIRST_READ)
                    self.lines.clear()
                    self.reset_facts()
                    skip = self.offset > 0
                else:
                    skip = False
                start = self.offset if skip else None
                stream.seek(self.offset)
                data = stream.read(FIRST_READ)
                self.offset += len(data)
                self.modified = info.st_mtime
        except OSError:
            self.modified = None
            return
        chunks = (self.partial + data).split(b'\n')
        self.partial = chunks.pop()[-LINE_LIMIT:]
        if skip:
            self.unread = start + len(chunks[0]) + 1 if chunks else self.offset   # gồm cả dòng bị cắt đôi, đã bỏ
            self.start = self.unread
            if not any(raw.startswith(b'worker-ready=') for raw in chunks):
                for raw in earlier_activity(self.path, self.unread):
                    self.acted(raw)
        for raw in chunks[1 if skip else 0:]:
            self.line(raw[:LINE_LIMIT].decode('utf-8', 'replace').rstrip('\r'))
        if skip and self.viewer_port is None:
            # Worker chạy lâu: dòng viewer-port nằm trước phần đuôi vừa đọc (vd. dashboard khởi động lại).
            self.viewer_port = earlier_viewer_port(self.path, start)
        self.live = True

    def acted(self, text, owner=None):
        """Một dòng log nói về hoạt động của bot. Dòng đọc bù từ phần đầu file còn nguyên đuôi giờ và bot nên không có owner."""
        for secret in self.secrets:
            text = text.replace(secret, '***')
        stamp = STAMP.search(text)
        if stamp:
            owner, text = stamp[2], text[:stamp.start()]
        match = SESSION_START.match(text)
        if match:
            self.activity.pop(match[1], None)
            self.notes.pop(match[1], None)
            return
        match = ACTIVITY.match(text)
        if match and (owner or match[3]):
            who, (chosen, why, _) = owner or match[3], match.groups()
            before, was_stuck = self.activity.get(who, ('', False))
            # Worker ghi "activity=none" ngay sau dòng có lý do của bộ não: vẫn là một lần hết việc.
            self.activity[who] = (chosen, chosen == 'none' and (why == 'too-strong' or was_stuck))
            if chosen != before:   # mỗi lần đổi có hai dòng, của bộ não rồi của worker
                self.notes[who] = chose(self.notes.get(who, {}), chosen)
        elif owner:
            self.notes[owner] = noted(self.notes.get(owner, {}), text, self.activity.get(owner, ('', False))[0])

    def line(self, text):
        for secret in self.secrets:
            text = text.replace(secret, '***')
        stamp = STAMP.search(text)
        at, owner = time.time() if self.live else None, None
        if stamp:
            at, owner, text = datetime.strptime(stamp[1], '%Y-%m-%dT%H:%M:%S.%f%z').timestamp(), stamp[2], text[:stamp.start()]
            self.named = True
        beat = HEARTBEAT.match(text)
        if beat:
            self.heartbeat = dict(zip(('active', 'online', 'pending_auth'), map(int, beat.groups())))
            return
        match = VIEWER.search(text)
        if match and 0 < int(match[1]) < 65536:
            self.viewer_port = int(match[1])
        match = PLACE.match(text)
        if match:
            self.maps[match[1]] = int(match[2])
        match = ONLINE.match(text)
        if match:
            bot, role, level, _ = match.groups()
            self.online[bot] = {'role': int(role), 'level': int(level)}
        match = SESSION_START.match(text)
        if match:
            self.ended.pop(match[1], None)
            self.blocked.pop(match[1], None)
            self.searching.pop(match[1], None)
            self.selling.pop(match[1], None)
            self.power.pop(match[1], None)
            self.party.pop(match[1], None)
            self.rest.pop(match[1], None)
            self.gates.pop(match[1], None)
            self.train.pop(match[1], None)
            self.craft.pop(match[1], None)
            self.gifts.pop(match[1], None)
        if owner:
            if text.startswith('main-mount='):
                self.mount[owner] = mount_need(text)
            if text.startswith(('craft=', 'main-craft=QUEUED')):
                self.craft[owner] = craft_state(self.craft.get(owner), text)
            old = self.blocked.get(owner, {}).get('reason')
            reason, self.selling[owner] = follow((old, self.selling.get(owner)), text)
            if reason is None:
                self.blocked.pop(owner, None)
            elif reason != old:
                # Đổi qua lại giữa các lý do nguyên văn vẫn là một lần đứng yên: giữ mốc đầu.
                same = old and old.startswith(RAW) and reason.startswith(RAW)
                self.blocked[owner] = {'reason': reason, 'since': self.blocked[owner]['since'] if same else int(at * 1000)}
            if text.startswith('skills=STATE'):
                found = skills.state(text)
                if found:
                    self.skills[owner] = {**found, 'at': int(at * 1000)}
            if text.startswith('gift=STATE'):
                self.gifts[owner] = gifts(self.gifts.get(owner), text, int(at * 1000))
            if text.startswith('train='):
                self.train[owner] = farming(self.train.get(owner), text)
            about, search = searching(text)
            if search:
                self.searching[owner] = {'text': search[0], 'since': int(at * 1000) - search[1] * 1000}
            elif about:
                self.searching.pop(owner, None)
            power = too_strong({k: v for k, v in self.power.get(owner, {}).items()}, text)
            if power is not None:
                for task, now in power.items():
                    was = self.power.get(owner, {}).get(task)
                    now['since'] = was['since'] if was and was['shelved'] == now['shelved'] and was['shown'] else int(at * 1000)
                self.power[owner] = power
            left = resting(text)
            if left is not None:
                self.rest[owner] = int(at * 1000) + left
            elif 'kind=hunt-cast' in text:   # đánh lại rồi (vd. người vận hành nâng hạn mức): thôi nghỉ
                self.rest.pop(owner, None)
            crossed = GATE_PASS.match(text)
            if crossed:
                pair, moment = sorted(map(int, crossed.groups())), int(at * 1000)
                seen = self.gates.get(owner)
                if not seen or seen['maps'] != pair or moment - seen['at'] > GATE_GAP * 1000:
                    seen = {'maps': pair, 'count': 0, 'since': moment}
                self.gates[owner] = {**seen, 'count': seen['count'] + 1, 'at': moment}
            elif 'kind=hunt-cast' in text:
                self.gates.pop(owner, None)
            trip = party(self.party.get(owner, {}), text)
            if trip is not None:
                self.party[owner] = {**trip, 'since': int(at * 1000)} if trip else {}
        self.acted(text, owner)
        match = SESSION_END.match(text)
        if match:
            self.ended[match[1]] = {'cause': match[2], 'code': int(match[3]), 'reason': match[4]}
        match = CONTROL.match(text)
        if match:
            self.controlled(match, int(at * 1000) if at else None)
        match = CONTROL_OVER.match(text)
        if match:
            self.control.pop(match[1], None)
        if text.startswith(('manager-ready=', 'worker-ready=')):
            self.failures.clear()
            self.control.clear()
        if FAILURE.match(text):
            self.failures.append(text)
        self.sequence += 1
        # An unstamped line gets a time only when it was seen arriving.
        self.lines.append((self.sequence, at, text, owner))

    def controlled(self, match, at):
        what, bot, by, code = match.groups()
        if what in CONTROL_OPEN:
            state, linked = CONTROL_OPEN[what]
            now = self.control.get(bot)
            if not now or now['by'] != by or what in ('yielding', 'human'):
                now = {'since': at}
            self.control[bot] = {'state': state, 'by': by, 'since': now['since'], 'linked': now.get('linked', True) if linked is None else linked}
            return
        self.control_last[bot] = {'code': code or '', 'text': CONTROL_TEXTS.get(code, ''), 'at': at}
        if code != 'taken':   # người thứ hai bị từ chối không đụng tới người đang giữ
            self.control.pop(bot, None)

    def recall_maps(self, bots):
        """Map cuối của những bot mà phần đuôi đã đọc không nhắc tới. Chỉ quét một lần sau khi mở file."""
        missing = set(bots) - self.maps.keys()
        if self.unread and missing:
            self.maps.update(earlier_maps(self.path, self.unread, missing))
            self.unread = 0

    def recall_skills(self, bot):
        """Bảng kỹ năng của bot; phần đuôi đã đọc không có thì tìm một lần trong phần đầu file."""
        if bot not in self.skills and self.start and bot not in self.skills_sought:
            self.skills_sought.add(bot)
            found = earlier_skills(self.path, self.start, bot)
            if found:
                self.skills[bot] = found
        return self.skills.get(bot)

    def tail(self, after=0, limit=300, wanted=None):
        rows = [r for r in self.lines if r[0] > after and (wanted is None or wanted(r[2], r[3]))]
        return [{'n': n, 'at': at, 'text': text, 'bot': owner} for n, at, text, owner in rows[-limit:]]


def earlier_viewer_port(path, end, chunk=1 << 20):
    """Cổng hub của worker đang chạy, tìm ngược từ `end`; gặp dòng kết thúc lượt worker trước thì không có."""
    try:
        with path.open('rb') as stream:
            tail = b''
            while end > 0:
                begin = max(0, end - chunk)
                stream.seek(begin)
                block = stream.read(end - begin) + tail
                lines = block.split(b'\n')
                tail = lines.pop(0) if begin > 0 else b''
                for raw in reversed(lines):
                    text = raw[:LINE_LIMIT].decode('utf-8', 'replace')
                    if text.startswith('worker-summary='):
                        return None
                    match = VIEWER.search(text)
                    if match and 0 < int(match[1]) < 65536:
                        return int(match[1])
                end = begin
    except OSError:
        pass
    return None


def earlier_activity(path, end, chunk=1 << 20):
    """Các dòng ACTIVITY_LINES trước `end` của lượt worker đang chạy (tính từ worker-ready= gần nhất), theo thứ tự trong file."""
    found = []
    try:
        with path.open('rb') as stream:
            tail = b''
            while end > 0:
                begin = max(0, end - chunk)
                stream.seek(begin)
                block = stream.read(end - begin) + tail
                first = block.find(b'\n') + 1 if begin > 0 else 0   # dòng đầu khối có thể bị cắt, để khối sau
                tail = block[:first] if first else block[:LINE_LIMIT] if begin > 0 else b''
                if first or begin == 0:
                    lines = ACTIVITY_LINES.findall(block, first)
                    fresh = next((i for i in range(len(lines) - 1, -1, -1) if lines[i].startswith(b'worker-ready=')), None)
                    found.append(lines[fresh or 0:])
                    if fresh is not None:
                        break
                end = begin
    except OSError:
        pass
    return [raw[:LINE_LIMIT].decode('utf-8', 'replace').rstrip('\r') for lines in reversed(found) for raw in lines]


def earlier_maps(path, end, bots, chunk=1 << 20):
    """{bot: map} mới nhất trước `end`, đọc ngược từng khối và dừng khi đã đủ các bot cần tìm."""
    found, wanted = {}, {b.encode(): b for b in bots}
    try:
        with path.open('rb') as stream:
            tail = b''
            while end > 0 and wanted:
                begin = max(0, end - chunk)
                stream.seek(begin)
                block = stream.read(end - begin) + tail
                first = block.find(b'\n') + 1 if begin > 0 else 0   # dòng đầu khối có thể bị cắt, để khối sau
                tail = block[:first] if first else block[:LINE_LIMIT] if begin > 0 else b''
                if first or begin == 0:
                    for bot, place in reversed(PLACES.findall(block, first)):
                        name = wanted.pop(bot, None)
                        if name is not None:
                            found[name] = int(place)
                end = begin
    except OSError:
        pass
    return found


def earlier_skills(path, end, bot, chunk=1 << 20):
    """Dòng skills=STATE mới nhất của bot trước `end`, đọc ngược từng khối."""
    mark, owner = b'skills=STATE', b' bot=' + bot.encode()
    try:
        with path.open('rb') as stream:
            tail = b''
            while end > 0:
                begin = max(0, end - chunk)
                stream.seek(begin)
                block = stream.read(end - begin) + tail
                first = block.find(b'\n') + 1 if begin > 0 else 0   # dòng đầu khối có thể bị cắt, để khối sau
                tail = block[:first] if first else block[:LINE_LIMIT] if begin > 0 else b''
                at = block.rfind(mark) if first or begin == 0 else -1
                while at >= first:
                    raw = block[at:].split(b'\n', 1)[0].rstrip(b'\r')
                    if (at == 0 or block[at - 1:at] == b'\n') and raw.endswith(owner):
                        text = raw.decode('utf-8', 'replace')
                        stamp = STAMP.search(text)
                        found = skills.state(text[:stamp.start()]) if stamp else None
                        if found:
                            return {**found, 'at': int(datetime.strptime(stamp[1], '%Y-%m-%dT%H:%M:%S.%f%z').timestamp() * 1000)}
                    at = block.rfind(mark, 0, at)
                end = begin
    except OSError:
        pass
    return None


def facts(*texts):
    """Last value of every known integer field in journal text."""
    out = {}
    for text in texts:
        for key, value in FIELD.findall(text or ''):
            out[key] = int(value)
    return out


def xml_names(path, tag, attribute):
    if not path:
        return {}
    try:
        return {int(t.get('ID')): t.get(attribute) or '' for t in ET.parse(path).iter(tag)
                if (t.get('ID') or '').isdigit()}
    except (OSError, ET.ParseError):
        return {}


def xml_values(path, tag, attribute):
    """Các giá trị khác nhau của một thuộc tính (ví dụ MapType của MapConfig.xml), sắp theo chữ."""
    if not path:
        return []
    try:
        return sorted({t.get(attribute) for t in ET.parse(path).iter(tag) if t.get(attribute)})
    except (OSError, ET.ParseError):
        return []


class Source:
    """One manager/worker pair sharing a BotStore."""

    def __init__(self, database, manager_log, worker_log, secrets=(), idle_seconds=300, trace_folder=None,
                 journal_folder=None):
        self.database = os.path.realpath(database)
        self.trace_folder = Path(trace_folder or self.database + '.trace')
        self.journal_folder = Path(journal_folder or self.database + '.journal')
        self.secrets = [s for s in secrets if s]
        self.logs = {'manager': Log(manager_log, secrets), 'worker': Log(worker_log, secrets)}
        self.idle_seconds = idle_seconds
        self.cpu = {}
        self.lock = threading.Lock()
        self.intents = Intents()
        self.cached = None
        self.cached_at = 0

    def open(self):
        db = sqlite3.connect(f'{Path(self.database).as_uri()}?mode=ro', uri=True, timeout=1)
        db.row_factory = sqlite3.Row
        db.execute('PRAGMA query_only=ON')
        return db

    def process(self, role, table):
        rows = table.get(('ktmbot-' + role, self.database), [])
        if not rows:
            self.cpu.pop(role, None)
            return None
        row = rows[0]
        now = uptime()
        before = self.cpu.get(role)
        percent = None
        if before and before[0] == (row['pid'], row['start']) and now > before[1]:
            percent = round(100 * (row['cpu_ticks'] - before[2]) / TICKS / (now - before[1]), 1)
        self.cpu[role] = ((row['pid'], row['start']), now, row['cpu_ticks'])
        return {'pid': row['pid'], 'uptime': round(now - row['start'] / TICKS), 'rss': row['rss'],
                'cpu': percent, 'count': len(rows)}

    def snapshot(self, max_age=1.0):
        with self.lock:
            if self.cached is None or time.monotonic() - self.cached_at >= max_age:
                self.cached = self.collect()
                self.cached_at = time.monotonic()
            return self.cached

    def collect(self):
        for log in self.logs.values():
            log.poll()
        table = process_table()
        worker = self.process('worker', table)
        out = {'manager': self.process('manager', table), 'worker': worker,
               'heartbeat': self.logs['worker'].heartbeat if worker else None,
               'bots': [], 'alerts': [], 'db_error': None, 'at': time.time()}
        try:
            out['bots'] = self.bots()
        except sqlite3.Error as error:
            out['db_error'] = str(error) if os.path.exists(self.database) else 'Chưa có file dữ liệu bot'
        self.alerts(out)
        return out

    def bots(self):
        now = int(time.time() * 1000)
        db = self.open()
        try:
            db.execute('BEGIN')
            rows = db.execute(
                'SELECT b.*,l.worker AS owner,COALESCE(l.expires,0) AS expires FROM bots b '
                'LEFT JOIN leases l ON l.bot_id=b.id ORDER BY b.id').fetchall()
            counted, left = self.intents.read(db, self.database)
            totals, newest, played = {}, self.intents.newest, self.intents.played
            for (bot, operation, status), n in counted.items():
                totals.setdefault(bot, {}).setdefault(operation, {})[status] = n
            intents = {bot: db.execute('SELECT * FROM intents WHERE rowid=?', (row,)).fetchone()
                       for bot, row in newest.items()}
            # Thao tác chơi gần nhất; chưa từng chơi mà chỉ ăn, uống thì tính từ lần ăn, uống đầu tiên.
            played = {bot: db.execute('SELECT at_ms FROM intents WHERE rowid=?', (played[bot],)).fetchone()[0] if bot in played else
                      self.intents.first[bot] for bot in newest}
            traced = self.traced(db, rows)
            running = running_values(db)
            settled = {}
            for bot, row in newest.items():
                # The newest receipts; a pending action has none yet.
                settled[bot] = db.execute(
                    "SELECT server_result FROM intents WHERE rowid BETWEEN ? AND ? AND bot_id=? AND server_result LIKE 'server %' "
                    'ORDER BY rowid DESC LIMIT 8', (row - 2000, row, bot)).fetchall()
        finally:
            db.close()
        result = []
        worker = self.logs['worker']
        worker.recall_maps(row['id'] for row in rows)
        for row in rows:
            bot, last = row['id'], intents.get(row['id'])
            log = worker.online.get(bot, {})
            known = facts(*[r['server_result'] for r in reversed(settled.get(bot, []))])
            count = lambda name: totals.get(bot, {}).get(name, {}).get('confirmed', 0)
            levels = [x for x in (known.get('level'), log.get('level')) if x]
            item = {
                'id': bot, 'world': row['world'], 'group': row['group_name'], 'account': row['account'],
                'role': row['role_id'] or None, 'profile': row['profile'], 'desired': row['desired'],
                'status': row['status'], 'updated_at': row['updated_at'], 'owned': row['expires'] > now,
                'level': max(levels) if levels else None, 'xp': known.get('xp'),
                'map': worker.maps.get(bot) or known.get('map'), 'task': None, 'action': None, 'played_at': played.get(bot),
                # Normal while a worker owns the bot (a step waits for its server reply), unresolved once nobody does.
                'stuck': left.get(bot, []) if row['expires'] <= now or row['status'] == 'quarantined' else [],
                'ended': worker.ended.get(bot), 'trace': traced.get(bot, False),
                'counts': {'tasks': count('main.quest.complete') + count('main.quest.answer'), 'hits': count('b1.combat.cast'),
                           'loot': count('b1.loot.take'), 'potions': count('b1.potion.use'),
                           'revives': count('b1.revive.town'), 'rests': count('b1.recover.sit')}}
            if last:
                item['task'] = facts(last['before_state']).get('task') or known.get('task')
                item['action'] = {'operation': last['operation'], 'status': last['status'], 'at': last['at_ms']}
            item['state'] = self.state(item)
            item['stale'] = self.stale(item)
            blocked = worker.blocked.get(bot) if item['state'] == 'online' else None
            if blocked and blocked['reason'].startswith(RAW) and time.time() * 1000 - blocked['since'] < RAW_AFTER * 1000:
                blocked = None
            item['blocked'] = blocked
            gates = worker.gates.get(bot) if item['state'] == 'online' else None
            item['gates'] = gates if gates and gates['count'] >= GATE_LOOP and time.time() * 1000 - gates['at'] < GATE_GAP * 1000 else None
            item['control'] = worker.control.get(bot) if item['owned'] else None
            item['control_last'] = worker.control_last.get(bot)
            item['mount'] = worker.mount.get(bot) if item['state'] == 'online' else None
            item['craft'] = worker.craft.get(bot) if item['state'] == 'online' else None
            # Tắt khóa thì bot thôi ghi gift=STATE, câu cũ không còn đúng (#386).
            item['gifts'] = [] if item['state'] != 'online' else [GIFTS_OFF] if running.get(bot, {}).get('gift_claim', {}).get('value') is False else list((worker.gifts.get(bot) or {}).values())
            item['activities'] = activity_notes(worker.notes.get(bot, {}), running.get(bot, {})) if item['state'] == 'online' else []
            power = [v for v in worker.power.get(bot, {}).values() if v['shown']] if item['state'] == 'online' else []
            chosen, stuck = worker.activity.get(bot, ('', False))
            # Quái quá sức: các câu cho người đọc, từ lúc nào; waiting là không còn việc nào khác, đang đứng ở thành chờ người quyết.
            item['power'] = {'text': ' '.join(v['text'] for v in power), 'since': min(v['since'] for v in power),
                             'waiting': stuck} if power else None
            trip = worker.party.get(bot) if item['state'] == 'online' else None
            item['party'] = {'text': trip['text'], 'since': trip['since']} if trip else None
            until = worker.rest.get(bot, 0) if item['state'] == 'online' else 0
            item['rest'] = {'until': until} if until > time.time() * 1000 else None
            item['training'] = item['state'] == 'online' and chosen == 'train'
            item['train'] = worker.train.get(bot) if item['training'] else None
            item['searching'] = worker.searching.get(bot) if item['state'] == 'online' else None
            item['watch'] = item['state'] == 'online' and worker.viewer_port is not None   # nút Xem trong game
            result.append(item)
        return result

    @staticmethod
    def traced(db, rows):
        """The trace switch as the worker resolves it: world, profile, group, then bot."""
        try:
            found = {(r['scope'], r['subject'], r['key']): r['value'] for r in db.execute(
                "SELECT scope,subject,key,value FROM settings WHERE key IN ('trace','profile')")}
        except sqlite3.Error:
            return {}
        out = {}
        for row in rows:
            own = (('world', row['world']), ('group', row['group_name']), ('bot', row['id']))
            profile = row['profile']
            for scope in own:
                profile = found.get((*scope, 'profile'), profile)
            value = None
            for scope in (own[0], ('profile', profile), *own[1:]):
                value = found.get((*scope, 'trace'), value)
            out[row['id']] = value == 'enabled'
        return out

    def trace_path(self, bot_id, kind):
        """Only files of a bot in this store; the name never comes straight from the request."""
        if kind not in TRACE_FILES or not BOT_ID.fullmatch(bot_id or '') or \
                all(b['id'] != bot_id for b in self.snapshot()['bots']):
            return None
        return self.trace_folder / f'{bot_id}.{TRACE_FILES[kind]}.log'

    def trace_bytes(self, path, limit):
        """The newest bytes over both generations, from whole lines, without secrets."""
        parts, cut = [], False
        for part in (path, path.with_name(path.name + '.1')):
            if limit <= 0:
                cut = cut or part.exists()
                break
            try:
                with part.open('rb') as stream:
                    size = os.fstat(stream.fileno()).st_size
                    stream.seek(max(0, size - limit))
                    data = stream.read(limit)
            except OSError:
                continue
            cut = cut or size > limit
            limit -= len(data)
            parts.insert(0, data)
        data = b''.join(parts)
        if cut:
            data = data[data.find(b'\n') + 1:]
        for secret in self.secrets:
            data = data.replace(secret.encode(), b'***')
        return data, cut

    def trace(self, bot_id, kind, limit=3000):
        path = self.trace_path(bot_id, kind)
        if path is None:
            return None
        data, cut = self.trace_bytes(path, TRACE_TAIL)
        lines = data.decode('utf-8', 'replace').splitlines()
        return {'lines': lines[-limit:], 'cut': cut or len(lines) > limit}

    def trace_files(self, bot_id):
        out = {}
        for kind in TRACE_FILES:
            path = self.trace_path(bot_id, kind)
            try:
                info = path.stat()
                out[kind] = {'at': info.st_mtime, 'size': sum(p.stat().st_size for p in (path, path.with_name(path.name + '.1')) if p.exists())}
            except (OSError, AttributeError):
                out[kind] = None
        return out

    def journal_dir(self, bot_id):
        """Thư mục nhật ký của một bot trong store này; tên không bao giờ lấy thẳng từ request."""
        if not isinstance(bot_id, str) or not JOURNAL_ID.fullmatch(bot_id) or \
                all(b['id'] != bot_id for b in self.snapshot()['bots']):
            return None
        return self.journal_folder / bot_id

    @staticmethod
    def journal_files(folder):
        """[(ngày, số, đường dẫn)] cũ trước; chỉ file đúng mẫu tên."""
        try:
            names = [(m.group(1), int(m.group(2)), entry) for entry in folder.iterdir()
                     if (m := JOURNAL_FILE.fullmatch(entry.name)) and entry.is_file() and not entry.is_symlink()]
        except OSError:
            return []
        return sorted(names, key=lambda x: (x[0], x[1]))

    def journal_lines(self, path):
        """Mọi dòng của một file, cũ trước, đã che bí mật. Dòng hỏng giữ nguyên, giờ lấy từ dòng trước.
        Giữ kết quả của vài file gần nhất theo (mtime, kích thước): trang bot hỏi lại mỗi 3 s."""
        try:
            info = path.stat()
        except OSError:
            return []
        key = (str(path), info.st_mtime_ns, info.st_size)
        cache = self.__dict__.setdefault('journal_cache', {})
        if key in cache:
            return cache[key]
        lines = self.journal_parse(path)
        if len(cache) >= 4:
            cache.pop(next(iter(cache)))
        cache[key] = lines
        return lines

    def journal_parse(self, path):
        try:
            data = path.read_bytes()
        except OSError:
            return []
        for secret in self.secrets:
            data = data.replace(secret.encode(), b'***')
        out, at = [], None
        for raw in data.decode('utf-8', 'replace').splitlines():
            m = JOURNAL_LINE.fullmatch(raw)
            if m and m.group(2) in JOURNAL_KINDS:
                try:
                    at = int(datetime.strptime(m.group(1), '%Y-%m-%dT%H:%M:%S.%f%z').timestamp() * 1000)
                    out.append({'at': at, 'kind': m.group(2), 'event': m.group(3), 'text': m.group(4)})
                    continue
                except ValueError:
                    pass
            if raw:
                out.append({'at': at, 'kind': 'decision', 'event': 'log', 'text': raw})
        return out

    @staticmethod
    def journal_match(line, kinds, q, since, until):
        if kinds is not None and line['kind'] not in kinds:
            return False
        if q and q not in (line['event'] + ' ' + line['text']).lower():
            return False
        at = line['at']
        return (since is None or (at is not None and at >= since)) and (until is None or (at is not None and at <= until))

    @staticmethod
    def journal_day_ms(day, end=False):
        start = datetime.strptime(day, '%Y-%m-%d').timestamp() * 1000
        return int(start + (86400000 - 1 if end else 0))

    def journal_select(self, folder, kinds, q, since, until, limit):
        """Dòng khớp mới nhất, cũ trước; đọc từ file mới nhất lùi về, bỏ file ngoài khoảng ngày."""
        q = (q or '').lower()
        picked, cut = [], False
        for day, _, path in reversed(self.journal_files(folder)):
            # Dòng hỏng đầu file mượn giờ của file trước, nên chỉ bỏ file khi cả ngày nằm ngoài khoảng (lệch một ngày).
            if since is not None and self.journal_day_ms(day, True) + 86400000 < since:
                break
            if until is not None and self.journal_day_ms(day) - 86400000 > until:
                continue
            for line in reversed(self.journal_lines(path)):
                if not self.journal_match(line, kinds, q, since, until):
                    continue
                if limit is not None and len(picked) >= limit:
                    cut = True
                    break
                picked.append(line)
            if cut:
                break
        picked.reverse()
        return picked, cut

    def journal(self, bot_id, kinds=None, q='', since=None, until=None, limit=1000):
        folder = self.journal_dir(bot_id)
        if folder is None:
            return None
        limit = max(1, min(int(limit or 1000), JOURNAL_LIMIT))
        lines, cut = self.journal_select(folder, set(kinds) if kinds is not None else None, q, since, until, limit)
        files = self.journal_files(folder)
        size = 0
        for _, _, path in files:
            try:
                size += path.stat().st_size
            except OSError:
                pass
        oldest = None
        for _, _, path in files[:1]:
            try:
                with path.open('rb') as stream:
                    head = stream.read(8192).decode('utf-8', 'replace')
            except OSError:
                head = ''
            m = JOURNAL_LINE.match(head)
            if m:
                try:
                    oldest = int(datetime.strptime(m.group(1), '%Y-%m-%dT%H:%M:%S.%f%z').timestamp() * 1000)
                except ValueError:
                    pass
        usage = {'files': len(files), 'bytes': size, 'oldest': oldest, 'keep_days': None, 'max_mb': None}
        usage.update(self.journal_limits(files))
        return {'lines': lines, 'cut': cut, 'usage': usage}

    def journal_limits(self, files):
        """Giới hạn worker đang áp: dòng config journal-limits mới nhất (không đọc tên khóa config)."""
        for _, _, path in reversed(files):
            for line in reversed(self.journal_lines(path)):
                if line['kind'] != 'config' or line['event'] != 'journal-limits':
                    continue
                values = dict(part.split('=', 1) for part in line['text'].split() if '=' in part)
                if values.get('keep_days', '').isdecimal() and values.get('max_mb', '').isdecimal():
                    return {'keep_days': int(values['keep_days']), 'max_mb': int(values['max_mb'])}
        return {}

    def journal_file(self, bot_id, kinds=None, q='', since=None, until=None):
        """(tên file, bytes) của các dòng khớp, cũ trước; giữ phần mới nhất trong TRACE_DOWNLOAD."""
        folder = self.journal_dir(bot_id)
        if folder is None:
            return None
        lines, _ = self.journal_select(folder, set(kinds) if kinds is not None else None, q, since, until, None)
        stamp = lambda ms: datetime.fromtimestamp(ms / 1000).strftime('%Y%m%d-%H%M') if ms is not None else 'unknown'
        text = []
        for l in lines:
            at = datetime.fromtimestamp(l['at'] // 1000).astimezone() if l['at'] is not None else None
            head = (at.strftime('%Y-%m-%dT%H:%M:%S.') + f"{l['at'] % 1000:03d}" + at.strftime('%z')) if at else '-'
            text.append(f"{head} {l['kind']} {l['event']} {l['text']}\n")
        data = ''.join(text).encode()
        if len(data) > TRACE_DOWNLOAD:
            data = data[-TRACE_DOWNLOAD:]
            data = data[data.find(b'\n') + 1:]
        name = f"{bot_id}-journal-{stamp(lines[0]['at'] if lines else None)}-{stamp(lines[-1]['at'] if lines else None)}.log"
        return name, data

    @staticmethod
    def state(bot):
        """What is true now. A dead worker leaves its last status in the DB, so the lease decides."""
        if bot['status'] == 'quarantined' and bot['desired'] == 'online':
            return 'quarantined'
        if bot['owned']:
            return bot['status'] if bot['desired'] == 'online' else 'stopping'
        return 'lost' if bot['desired'] == 'online' else bot['desired']

    @staticmethod
    def stale(bot):
        """The running status a worker left behind when it died or was killed: no lease holds the bot any more,
        yet the DB still says it plays. Shown beside the real state so nobody reads it as running."""
        return bot['status'] if not bot['owned'] and bot['status'] in RUNNING else None

    def alerts(self, out):
        for bot in out['bots']:  # just started: give a live worker time to pick it up
            if bot['state'] == 'lost' and out['worker'] and time.time() * 1000 - bot['updated_at'] < 10000:
                bot['state'] = 'starting'
        def add(level, text, bot=None):
            out['alerts'].append({'level': level, 'text': text, 'bot': bot})
        if out['db_error']:
            add('error', 'Không đọc được dữ liệu bot: ' + out['db_error'])
        wanted = [b for b in out['bots'] if b['desired'] == 'online']
        for role in ('manager', 'worker'):
            if out[role] and out[role]['count'] > 1:
                add('error', f"Có {out[role]['count']} tiến trình {role} dùng chung dữ liệu")
        if wanted and not out['worker']:
            add('error', f'Worker đã tắt, {len(wanted)} bot đang cần chạy')
        elif out['worker'] and self.logs['worker'].modified and out['worker']['uptime'] > 15 \
                and time.time() - self.logs['worker'].modified > 10:
            add('error', 'Worker còn chạy nhưng không ghi log hơn 10 giây, có thể bị treo')
        for role, log in self.logs.items():
            if log.failures and (role == 'worker' or not out['manager']):
                add('error', f'{role}: {log.failures[-1]}')
        now = time.time() * 1000
        for bot in out['bots']:
            if bot['state'] == 'quarantined':
                add('error', 'Bộ não ngừng chơi, bot đứng yên trong game', bot['id'])
            elif bot['state'] == 'disconnected':
                # Bot không tự vào lại game (contract luôn ở trong game): người vận hành tắt rồi bật.
                why = bot['ended']
                text = f"{why['cause']} mã {why['code']}: {why['reason']}" if why else 'không rõ lý do'
                add('error', f'Mất kết nối ({text}). Tắt rồi bật bot để vào lại game', bot['id'])
            elif bot['state'] == 'lost' and out['worker']:
                add('warn', 'Chưa được worker nào nhận', bot['id'])
            elif bot['state'] == 'online' and bot['power'] and bot['power']['waiting']:
                add('warn', f"Không còn việc nào vừa sức, đang đứng chờ ở thành. {bot['power']['text']}", bot['id'])
            elif bot['state'] == 'online' and bot['rest']:
                add('warn', f"Chết nhiều lần trong một giờ, đang nghỉ ở thành tới {datetime.fromtimestamp(bot['rest']['until'] / 1000):%H:%M:%S %d/%m}", bot['id'])
            elif bot['gates']:
                loop = bot['gates']
                add('warn', f"Qua lại giữa map {loop['maps'][0]} và {loop['maps'][1]} {loop['count']} lần liền mà không đánh quái, "
                            f"từ {datetime.fromtimestamp(loop['since'] / 1000):%H:%M:%S %d/%m}", bot['id'])
            elif bot['state'] == 'online' and bot['played_at'] and now - bot['played_at'] > self.idle_seconds * 1000:
                text = f"Không có thao tác chơi nào trong {int((now - bot['played_at']) / 60000)} phút (không tính ăn, uống)"
                if bot['blocked']:
                    text += f". {bot['blocked']['reason']}, từ {datetime.fromtimestamp(bot['blocked']['since'] / 1000):%H:%M:%S %d/%m}"
                add('warn', text, bot['id'])
            if bot['stuck']:
                add('warn', f"Có {len(bot['stuck'])} thao tác chưa rõ kết quả: {describe(bot['stuck'])}. " + (
                    'Trạng thái server không đủ để kết luận: bấm Dừng, kiểm nhân vật rồi gỡ ở trang của bot' if bot['state'] == 'quarantined' else
                    'Bấm Chạy để bot vào game và tự đối chiếu với server'), bot['id'])

    def detail(self, bot_id, limit=60):
        bot = next((b for b in self.snapshot()['bots'] if b['id'] == bot_id), None)
        if bot is None:
            return None
        db = self.open()
        try:
            rows = db.execute('SELECT intent_id,operation,before_state,status,server_result,at_ms FROM intents '
                              'WHERE bot_id=? ORDER BY rowid DESC LIMIT ?', (bot_id, limit)).fetchall()
            audit = db.execute("SELECT at_ms,action,detail FROM audit WHERE bot_id=? AND action<>'role' "
                               'ORDER BY id DESC LIMIT 20', (bot_id,)).fetchall()
            try:
                history = db.execute("SELECT at_ms,scope,subject,key,old_value,new_value,actor FROM config_history "
                                     "WHERE (scope='bot' AND subject=?) OR scope='world' OR (scope='group' AND subject=?) "
                                     'ORDER BY revision DESC LIMIT 40', (bot_id, bot['group'])).fetchall()
            except sqlite3.OperationalError:  # older store without history
                history = []
        finally:
            db.close()
        steps = [{'id': r['intent_id'], 'operation': r['operation'], 'status': r['status'], 'at': r['at_ms'],
                  'before': r['before_state'][:600], 'result': r['server_result'][:600]} for r in rows]
        with self.lock:
            alone = len(self.cached['bots']) == 1
            names = re.compile(r'(?<![\w.:-])(?:%s%s)(?![\w.:-])' % (
                re.escape(bot_id), f"|role={bot['role']}" if bot['role'] else ''))
            named = self.logs['worker'].named
            log = self.logs['worker'].tail(limit=200, wanted=None if alone else
                                           lambda text, owner: owner == bot_id if owner else names.search(text))
            table = self.logs['worker'].recall_skills(bot_id)
        return {'bot': bot, 'skills': table, 'steps': steps, 'audit': [dict(r) for r in audit], 'log': log,
                'config_history': [dict(r) for r in history],
                'log_complete': alone or named, 'trace_files': self.trace_files(bot_id)}

    def log_tail(self, role, after):
        self.snapshot()
        with self.lock:
            return self.logs[role].tail(after)


class Runs:
    """View-only test runs: <folder>/<run>/{bots.sqlite,worker.log,manager.log}, optional <run>.exit."""
    NAME = re.compile(r'[A-Za-z0-9][A-Za-z0-9_.-]{0,99}')

    def __init__(self, folders, idle_seconds=300, limit=40):
        self.folders = [Path(f) for f in folders]
        self.idle_seconds, self.limit = idle_seconds, limit
        self.sources = {}
        self.verdicts = {}
        self.lock = threading.Lock()

    def path(self, name):
        if not self.NAME.fullmatch(name or ''):
            return None
        return next((f / name for f in self.folders if (f / name / 'bots.sqlite').is_file()), None)

    def source(self, name):
        path = self.path(name)
        if path is None:
            return None
        with self.lock:
            if name not in self.sources:
                if len(self.sources) >= 8:
                    self.sources.pop(next(iter(self.sources)))
                self.sources[name] = Source(path / 'bots.sqlite', path / 'manager.log', path / 'worker.log',
                                            idle_seconds=self.idle_seconds)
            return self.sources[name]

    def list(self):
        table = process_table()
        found = []
        for folder in self.folders:
            try:
                entries = [e for e in folder.iterdir() if self.NAME.fullmatch(e.name) and (e / 'bots.sqlite').is_file()]
            except OSError:
                continue
            found += [(e.stat().st_mtime, e) for e in entries]
        found.sort(reverse=True)
        return [self.describe(path, table) for _, path in found[:self.limit]]

    def describe(self, path, table):
        alive = ('ktmbot-worker', os.path.realpath(path / 'bots.sqlite')) in table
        log = path / 'worker.log'
        try:
            stamp = log.stat()
        except OSError:
            return {'name': path.name, 'result': 'unknown', 'reason': 'Không có log', 'tasks': 0, 'at': None}
        code = path.with_name(path.name + '.exit')
        key = (stamp.st_mtime_ns, stamp.st_size, alive, code.exists())
        saved = self.verdicts.get(path)
        if saved and saved[0] == key:
            return saved[1]
        text = log.read_text(errors='replace')
        out = {'name': path.name, 'tasks': text.count('main-task=COMPLETE'), 'at': stamp.st_mtime}
        failed = [l for l in text.splitlines() if FAILURE.match(l)]
        oracle = []
        for file in sorted(path.glob('*-oracle-fail.json')):
            try:
                reason = str(json.loads(file.read_text()).get('error', ''))
            except (OSError, ValueError, AttributeError):
                continue
            if reason and reason not in oracle:
                oracle.append(reason)
        exit_code = code.read_text().strip() if code.exists() else None
        try:
            passed = json.loads((path / 'gamedb-oracle.json').read_text()).get('result') == 'PASS'
        except (OSError, ValueError, AttributeError):
            passed = False
        if alive:
            out.update(result='running', reason='')
        elif exit_code == '0' or (exit_code is None and passed):
            out.update(result='passed', reason='')
        elif failed or (oracle and oracle != ['KeyboardInterrupt']):
            out.update(result='failed', reason=' · '.join(failed[:1] + oracle)[:300])
        elif exit_code == '130' or oracle == ['KeyboardInterrupt']:
            out.update(result='stopped', reason='Dừng giữa chừng')
        else:
            out.update(result='unknown', reason='Không có kết quả cuối')
        self.verdicts[path] = (key, out)
        return out
