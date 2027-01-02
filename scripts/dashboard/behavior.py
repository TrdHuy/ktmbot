"""Hành vi từng bot trên dashboard: form sinh từ schema lấy qua manager (GET /behavior/schema).

Không có danh sách khóa, nhãn, khoảng hay giá trị nào ở đây (config/README.md, scripts/dashboard/README.md mục
"Hành vi từng bot"). Thêm khóa vào config/behavior.schema.json là khóa hiện trên form.
`key_type`, `value_problem`, `validate_layer` chép từ tests/behavior_schema_test.py (cùng luật với bộ đọc C++); test
dashboard so hai bản.
"""

import math
import re
import time

# Lý do worker báo khi chính tuyến đứng yên, lấy từ log; không phải khóa hành vi. Mỗi dòng: regex, câu báo
# (\1, \2 là số hay chữ lấy từ lý do). Dòng khớp đầu tiên thắng.
WAITING = [
    (r'next task conditions not met', 'Chờ đủ điều kiện cho nhiệm vụ kế tiếp (cấp, phái hoặc giới tính)'),
    (r'no unique main quest frontier', 'Không còn nhiệm vụ chính tuyến phù hợp để nhận'),
    (r'not yet dispatched|unsupported_server_target_type', 'Bot chưa biết làm loại nhiệm vụ này'),
    (r'not enabled for this map/monster', 'Bot chưa được cấu hình để đánh quái của nhiệm vụ này'),
    # Đứng trước 'not reachable': lý do đi kèm của Mover có thể chứa chữ đó.
    (r'no reachable hunt approach', 'Không có đường tới quái nhiệm vụ, bot thử lại định kỳ'),
    (r'not reachable', 'Chưa có đường đi đã duyệt tới nơi làm nhiệm vụ'),
    (r'waiting for visible quest monsters', 'Đang chờ quái xuất hiện'),
    (r'no consume service for item (\d+)', r'Bot chưa biết dùng vật phẩm nhiệm vụ \1'),
    (r'consume service for item (\d+) malformed', r'Cấu hình dùng vật phẩm \1 bị sai'),
    (r'item (\d+) not usable on map (\d+)', r'Không dùng được vật phẩm \1 ở map \2'),
    (r'item (\d+) dialog needs', r'Bot không trả lời được hội thoại khi dùng vật phẩm \1'),
    (r'item use preconditions not verified|core refused item use packet', 'Chưa đủ điều kiện dùng vật phẩm nhiệm vụ'),
    (r'needs exactly one target item', 'Bot chưa làm được nhiệm vụ cần nhiều loại vật phẩm'),
    (r'use position needs a map', 'Nhiệm vụ không ghi map để dùng vật phẩm'),
    (r'transfer items absent', 'Thiếu vật phẩm để trả nhiệm vụ'),
    (r'craft refused: (.*)', r'Không chế được đồ nhiệm vụ: \1'),
    (r'gather refused: (.*)', r'Không thu thập được: \1'),
    (r'purchase refused: (.*)', r'Không mua được đồ: \1'),
    (r'activity switched off', 'Nhiệm vụ chính đang bị tắt trong config'),
    (r'hunt requires current-map monster/skill metadata|current map lacks verified collision metadata',
     'Thiếu dữ liệu map, quái hoặc kỹ năng ở map hiện tại'),
    (r'question_answer_not_unambiguous_in_config', 'Không biết chắc đáp án câu hỏi nhiệm vụ'),
    (r'unknown_npc_template|invalid_\w+_target_template', 'Dữ liệu nhiệm vụ thiếu NPC hoặc quái đích'),
]
# Lý do chưa có câu dịch: hiện nguyên văn sau tiền tố này, và chỉ khi kéo dài quá RAW_AFTER giây không có bước
# nào tiến thêm. Nhờ vậy các lần chờ ngắn (hồi chiêu, chờ server) không làm dashboard nhấp nháy.
RAW = 'Lý do chưa có câu dịch: '
RAW_AFTER = 60
BLOCKED = re.compile(r'main-quest=BLOCKED reason=(.*?)(?: at=\S+)?(?: bot=\S+)?$')
# Hunter bỏ một con quái không tới được (#249); còn quái khác thì ngay sau đó có dòng main-step.
UNREACHABLE = 'main-hunt=UNREACHABLE'
# Thiếu ô túi nhận thưởng (#284): chính tuyến báo số ô; Outfitter báo đang đi bán hay vì sao không bán được.
REWARD_SPACE = re.compile(r'(?:main-quest=BLOCKED reason=reward capacity/shape not verified|main-outfit=BAG-FULL) '
                          r'(?:.*? )?free=(-?\d+) need=(\d+)(?: .*?action=([a-z-]+))?')
# Câu thiếu ô chỉ hết khi đã qua được chỗ trả thưởng; chết, hồi phục, đi lại, đánh quái không làm túi bớt đầy.
BAG_SHORT = 'Túi thiếu ô để nhận thưởng nhiệm vụ'
BAG_SOLVED = re.compile(r'main-task=COMPLETE|main-step=QUEUED task=\S+ kind=(?:complete|answer)\b|main-outfit=BAG-OK')
SELLING = {'selling': 'đang đi bán đồ thừa', 'no-junk': 'không có đồ thừa để bán',
           'no-shop': 'không tới được nơi bán đồ', 'off': 'bot đang tắt bán đồ'}
# Ăn khi đang đứng yên không phải là làm nhiệm vụ tiếp (ca #249: bot bị chặn vẫn ăn mỗi 30 phút).
# Bãi trống, bot đi tìm quái đi lạc (KiemTheMobile#297): mỗi chặng một dòng, seconds là số giây từ lúc bãi trống.
SEARCH = re.compile(r'main-hunt=SEARCH monster=(\d+) map=(\d+) x=(\d+) y=(\d+) .*?seconds=(\d+) task=.*? name=(.*)$')
# Việc khác của Hunter và chính tuyến là hết tìm; chặng đi bộ (main-step kind=move) là đang đi tìm.
SEARCH_OVER = re.compile(r'main-(?:hunt=(?!SEARCH)|quest=|task=|recovery=|step(?!=.* kind=(?:move|food) ))')
PROGRESS = re.compile(r'main-(?:step(?!=.* kind=food )|hunt|task|recovery)=')
# Quái quá sức (KiemTheMobile#298, định dạng ở src/gameplay/quest/AGENTS.md). REFUSE của Hunter có số đo, các dòng sau của hoạt động.
PARTY = re.compile(r'main-party=(SEEK|SQUAD|LEAD|RALLY|START|WIN|LOSE|STOLEN|MISSED|DOWN|PASS|DISBAND)( .*)?$')
PASS_WHY = {'no-boss': 'không kẹt trùm nào', 'need-more': 'chưa đủ người', 'lost-same': 'đã thua với đội như vậy', 'rally': 'chờ quá lâu'}
POWER = re.compile(r'main-power=(REFUSE|UPGRADE|SHELVE|RETRY|CLEAR) (.*)$')
REST = re.compile(r'main-recovery=REST until-ms=(\d+)')
GEAR = {'head': 'nón', 'body': 'áo', 'belt': 'thắt lưng', 'weapon': 'vũ khí', 'foot': 'giày', 'cuff': 'hộ uyển', 'amulet': 'hộ thân phù',
        'ring': 'nhẫn', 'necklace': 'dây chuyền', 'pendant': 'ngọc bội'}
# Hoạt động ngày tự tạm thôi (daily_quest.cpp). Bot chuyển sang làm việc khác thì bước kế tiếp xóa câu này.
PAUSED = re.compile(r'^([a-z_]+)=PAUSE reason=(.*) until=\d+')
PAUSED_TEXT = 'Tạm thôi '
ACTIVITY_NAMES = {'army': 'Nghĩa Quân', 'firm': 'Thương Hội'}
NEXT_TASK = 'next task conditions not met'
SCOPES = ('bot', 'group', 'world')


def key_type(spec):
    """boolean, integer, number, choice hoặc list (như BehaviorType)."""
    if spec['type'] == 'string':
        return 'choice'
    if spec['type'] == 'array':
        return 'list'
    return spec['type']


def value_problem(spec, value):
    """Lý do tiếng Việt một giá trị sai, hoặc None (cùng luật với check_behavior_layer)."""
    t = key_type(spec)
    if t == 'boolean':
        return None if isinstance(value, bool) else 'chỉ nhận true hoặc false'
    if t in ('integer', 'number'):
        ok_type = isinstance(value, int) if t == 'integer' else isinstance(value, (int, float))
        if isinstance(value, bool) or not ok_type or (isinstance(value, float) and not math.isfinite(value)):
            return 'phải là số nguyên' if t == 'integer' else 'phải là số'
        if not spec['minimum'] <= value <= spec['maximum']:
            return f'phải từ {spec["minimum"]} đến {spec["maximum"]}'
        return None
    if t == 'choice':
        return None if value in spec['enum'] else 'chỉ nhận ' + ', '.join(spec['enum'])
    if not isinstance(value, list) or not all(isinstance(v, str) for v in value):
        return 'phải là danh sách chuỗi'
    items = spec['items']
    bad = [v for v in value if ('enum' in items and v not in items['enum']) or
           ('pattern' in items and not re.fullmatch(items['pattern'], v))]
    if bad:
        return 'giá trị không hợp lệ: ' + ', '.join(bad)
    if len(set(value)) != len(value):
        return 'không được trùng'
    if not spec['minItems'] <= len(value) <= spec['maxItems']:
        return f'số phần tử phải từ {spec["minItems"]} đến {spec["maxItems"]}'
    return None


def validate_layer(schema, layer, complete):
    """[(khóa, lý do)] của một lớp; complete = True cho lớp default (đủ mọi khóa)."""
    if not isinstance(layer, dict):
        return [('', 'file phải là JSON object')]
    props = schema['properties']
    out = [(k, f'khóa {k} không có trong schema') for k in layer if k not in props]
    out += [(k, f'{k} {p}') for k, v in layer.items() if k in props and (p := value_problem(props[k], v))]
    if complete:
        out += [(k, f'thiếu khóa {k}') for k in props if k not in layer]
    return out


def patch_problems(schema, patch):
    """Lỗi của một merge patch trước khi gửi manager: null là bỏ ghi đè, giá trị khác kiểm như một lớp."""
    if not isinstance(patch, dict) or not patch:
        return [('', 'patch phải là JSON object có ít nhất một khóa')]
    props = schema['properties']
    unknown = [(k, f'khóa {k} không có trong schema') for k, v in patch.items() if v is None and k not in props]
    return unknown + validate_layer(schema, {k: v for k, v in patch.items() if v is not None}, False)


def waiting(lines):
    """Why the main quest is standing still, from this bot's log lines, oldest first."""
    state = (None, None)
    for line in lines:
        state = follow(state, line)
    return state[0]


def translated(reason):
    """Lý do để hiện ngay; lý do nguyên văn thì None vì chưa biết đã kéo dài bao lâu."""
    return None if reason and reason.startswith(RAW) else reason


def follow(state, line):
    """(lý do đang hiện, câu Outfitter báo gần nhất về thiếu ô) sau khi đọc thêm một dòng log của bot."""
    reason, selling = state
    paused = PAUSED.search(line)
    if paused:
        return f'{PAUSED_TEXT}{ACTIVITY_NAMES.get(paused[1], paused[1])}: {paused[2][:200]}', selling
    if reason and reason.startswith(PAUSED_TEXT) and NEXT_TASK in line:
        return reason, selling   # hết chính tuyến không phải lý do bot chờ khi hoạt động đang tạm thôi
    short = bool(reason) and reason.startswith(BAG_SHORT)
    if BAG_SOLVED.search(line):
        selling = None
        if short:
            return None, None
    about, text = standstill(line)
    if not about:
        return reason, selling
    enough = short and REWARD_SPACE.search(line)   # đã đủ ô nhưng vẫn bị chặn: câu thiếu ô không còn đúng
    if text and text.startswith(RAW) and reason and not reason.startswith(RAW) and not enough:
        return reason, selling   # lần chờ ngắn (vd. trước khi ăn) không xóa lý do bị chặn đang hiện
    if 'main-outfit=BAG-FULL' in line:
        selling = text
    elif short and text is None and not REWARD_SPACE.search(line):
        return reason, selling
    elif text and selling and selling.startswith(text):
        text = selling   # cùng số ô: giữ phần đang bán hay không bán được
    return text, selling


def standstill(line):
    """(dòng này có nói về chính tuyến không, lý do đứng yên hoặc None khi đang làm hay lý do không cần báo)."""
    space = REWARD_SPACE.search(line)
    if space:
        free, need, action = space.groups()
        if int(free) >= int(need):   # đủ ô mà vẫn bị chặn: lý do khác, hiện nguyên văn (KiemTheMobile#238)
            blocked = BLOCKED.search(line)
            return True, RAW + blocked[1][:200] if blocked else None
        text = f'{BAG_SHORT} (còn {free} ô, cần {need})'
        return True, f'{text}: {SELLING[action]}' if action in SELLING else text
    if UNREACHABLE in line:
        reason = 'no reachable hunt approach'
    else:
        blocked = BLOCKED.search(line)
        if not blocked:
            return bool(PROGRESS.search(line)), None
        reason = blocked[1]
    found = next(((m, text) for part, text in WAITING if (m := re.search(part, reason))), None)
    return True, found[0].expand(found[1]) if found else RAW + reason[:200]


def mount_need(line):
    """Bot còn thiếu gì để mua ngựa, từ dòng main-mount của worker; None khi không thiếu."""
    v = dict(part.split('=', 1) for part in line.split() if '=' in part)
    if v.get('main-mount') != 'NEED':
        return None
    why = {'prestige': 'cần {prestige-need} uy danh để đổi bạc khóa, đang có {prestige}',
           'bound_silver': 'cần {bound-need} bạc khóa để đổi, đang có {bound}',
           'far': 'tiệm Ngựa hoặc Chủ Thương Hội ngoài tầm đi mua',
           'refused': 'Chủ Thương Hội không đổi bạc trong phiên này',
           'off': 'config không cho đổi bạc khóa hoặc dùng bạc thường'}.get(v.get('reason'), '')
    try:
        lack = 'đủ tiền' if v['short'] == '0' else 'thiếu {short} bạc thường (giá {price}, đang có {have})'
        return (f'Chưa có ngựa: {lack}; {why}').format_map(v)
    except KeyError:
        return None


FARM = re.compile(r'train=(SPOT|STATE|IDLE)\b')


def farming(was, text):
    """Bot đang farm ở đâu (KiemTheMobile#331): {map, area, level, elite, bottles, limit}. None: chưa có bãi. was là kết quả của dòng trước."""
    match = FARM.match(text)
    if not match:
        return was
    row = dict(re.findall(r'(\w+)=(\S+)', text[match.end():]))
    try:
        if match[1] == 'SPOT':
            return {'map': int(row['map']), 'area': int(row['area']), 'level': int(row['level']), 'elite': row['mode'] == 'elite',
                    'bottles': was and was['bottles'], 'limit': was and was['limit']}
        if match[1] == 'STATE' and was:
            return {**was, 'bottles': int(row['bottles']), 'limit': int(row['limit'])}
    except (KeyError, ValueError):   # dòng log bị cắt
        return was
    return None


# Hoạt động có công tắc riêng và tự ghi vì sao chưa đi (KiemTheMobile#386): id -> (tên trong log, tên cho người đọc). Khóa bật tắt là
# activity_<id>; worker chưa có khóa đó thì không hiện. Thêm hoạt động mới chỉ cần thêm một dòng.
ACTIVITIES = {'firm': ('firm', 'Thương Hội'), 'xoyo': ('xoyo', 'Tiêu Dao Cốc'), 'you_long': ('you-long', 'Du Long Các'), 'song_jin': ('song-jin', 'Tống Kim'),
              'faction_battle': ('faction-battle', 'Thi đấu môn phái'), 'mi_jing': ('mi_jing', 'Bí Cảnh'),
              'bai_hu_tang': ('bai_hu_tang', 'Bạch Hổ Đường'), 'emperor_tomb': ('emperor_tomb', 'Tần Lăng'),
              'family_fuben': ('family_fuben', 'Vượt ải gia tộc'),
              'military_camp': ('military_camp', 'Quân doanh'),
              'guild_war': ('guild_war', 'Tranh đoạt lãnh thổ'),
              'lantern': ('lantern', 'Đoán hoa đăng'), 'dojo': ('dojo', 'Thiên Võ Đường')}
ACTIVITY_TAGS = {tag: name for name, (tag, _) in ACTIVITIES.items()}
ACTIVITY_NOTE = re.compile(f"({'|'.join(ACTIVITY_TAGS)})=([A-Z]+)(?: (.*))?$")
ACTIVITY_STEPS = {'SEEK': 'đang đi báo danh, lập đội', 'SQUAD': 'đã có đội, chờ vào', 'REGISTER': 'đã báo danh, chờ vào', 'ENTER': 'đang tham gia'}
# Chữ chỉ đúng với một hoạt động: hoạt động khác ghi cùng chữ đó với nghĩa khác.
ACTIVITY_OWN_STEPS = {('lantern', 'GO'): 'đang tới làng có sự kiện', ('lantern', 'ASK'): 'đang trả lời câu hỏi',
                      ('dojo', 'CHOOSE'): 'đang chọn phái để thử', ('dojo', 'STAGE'): 'đang tham gia', ('dojo', 'JOIN'): 'đang bái sư'}
ACTIVITY_CODES = {'not-enough-people': 'không gom đủ người', 'too-few': 'đội không còn đủ người', 'nobody-starts': 'trưởng nhóm không báo danh',
                  'nobody-leads': 'không ai nhận làm trưởng nhóm', 'nobody-has-ticket': 'cả đội không ai có vé', 'team-gone': 'đội đã tan',
                  'cannot-hand-over': 'không chuyển được trưởng nhóm', 'refused': 'server từ chối', 'npc-silent': 'NPC không trả lời',
                  'switched-off': 'đã chuyển sang việc khác', 'too-late': 'tới muộn, hết giờ báo danh'}
# Chỉ đúng trong vài giây đầu sau khi vào game. Khi có giờ server mà không còn gì vướng thì worker không ghi thêm dòng nào,
# nên giữ câu này lại sẽ thành câu sai.
ACTIVITY_PASSING = ('chờ giờ máy chủ', 'chưa nhận config hành vi hoặc trạng thái server')


def chose(notes, activity):
    """Bộ não vừa đổi sang hoạt động activity: việc cũ thôi là "đang làm", lý do chưa đi của việc mới không còn đúng."""
    kept = {k: v for k, v in notes.items() if k == activity or not v['doing']}
    if activity in ACTIVITIES and not kept.get(activity, {}).get('doing'):
        kept[activity] = {'text': 'đang làm', 'doing': True}
    return kept


def noted(notes, line, chosen):
    """{id hoạt động: {text, doing}} sau một dòng log của hoạt động đó; doing là đang làm, không thì text là lý do chưa đi. chosen: việc đang chọn."""
    match = ACTIVITY_NOTE.match(line)
    if not match:
        return notes
    who, what, rest = ACTIVITY_TAGS[match[1]], match[2], match[3] or ''
    left = {k: v for k, v in notes.items() if k != who}
    why = re.search(r'(?:^| )(?:reason|text)=(.*)', rest)
    why = why[1].strip() if why else ''
    step = ACTIVITY_OWN_STEPS.get((who, what)) or ACTIVITY_STEPS.get(what)
    if step:
        return {**left, who: {'text': step, 'doing': True}}
    if (who, what) == ('dojo', 'STUCK'):   # vẫn đang làm, chỉ là chưa tiến triển được
        return {**left, who: {'text': 'kẹt: ' + (why or 'không rõ lý do'), 'doing': True}}
    if (who, what) == ('dojo', 'MISMATCH'):
        return {**left, who: {'text': 'config của bot khác của server', 'doing': True}}
    if (who, what) == ('dojo', 'DONE'):
        return left
    if what in ('END', 'LEAVE'):
        return {**left, who: {'text': 'vừa xong một lượt', 'doing': True}} if chosen == who else left
    if what == 'DISBAND':
        code = why.partition(' size=')[0]
        if code == 'refused' and who in notes and not notes[who]['doing']:
            return notes   # dòng REFUSED ngay trước đã có nguyên văn câu của server
        return {**left, who: {'text': 'bỏ chuyến vừa rồi: ' + ACTIVITY_CODES.get(code, code), 'doing': False}}
    if what in ('SKIP', 'WAIT', 'REFUSED', 'FAIL'):
        if why in ACTIVITY_PASSING:
            return left
        if what == 'SKIP' and why == 'refused' and who in notes and not notes[who]['doing']:
            return notes
        why = ACTIVITY_CODES.get(why, why) or 'không rõ lý do'
        return {**left, who: {'text': {'REFUSED': 'server từ chối: ', 'FAIL': 'lỗi: '}.get(what, '') + why, 'doing': False}}
    return notes


def activity_notes(notes, running):
    """[{id, name, state, text}] cho dashboard. state: doing đang làm, waiting có lý do chưa đi, ready đang bật mà worker không báo vướng gì,
    off đang tắt. running là values_json của behavior_running: {khóa: {value, origin}}."""
    rows = []
    for who, (_, name) in ACTIVITIES.items():
        switch = running.get('activity_' + who)
        if not switch:
            continue
        note = notes.get(who)
        if who == 'dojo' and not note:   # chuỗi người mới: bot không ở trong đó thì không có gì để nói
            continue
        if note and note['doing']:
            state = 'doing'
        elif switch.get('value') is False and who != 'dojo':   # tắt giữa chuỗi thì bot đứng yên ở đó: phải thấy lý do
            state, note = 'off', None
        else:
            state = 'waiting' if note else 'ready'
        rows.append({'id': who, 'name': name, 'state': state, 'text': note['text'] if note else None})
    return rows


GIFT = re.compile(r'gift=STATE page=(\w+) claimed=(\d+) total=(\d+) wait=(\w+) next_ms=(\d+)(?: free=(-?\d+) need=(\d+))?')
GIFT_PAGES = {'online': 'Quà online', 'login': 'Quà đăng nhập', 'total': 'Quà tích lũy ngày đăng nhập', 'level': 'Quà thăng cấp'}
GIFT_WAITS = {'time': 'chưa tới mốc kế', 'bag': 'chờ túi có đủ ô trống', 'refused': 'server từ chối, thử lại khi sang ngày',
              'silent': 'server không trả lời, thử lại khi sang ngày', 'closed': 'trang đang đóng'}


def gifts(was, line, at):
    """Quà hằng ngày theo trang (KiemTheMobile#386): {trang: {text, until}} sau một dòng gift=STATE; until là lúc mốc kế mở (ms), None khi không biết giờ."""
    match = GIFT.match(line)
    if not match or match[1] not in GIFT_PAGES:
        return was
    page, claimed, total, wait, left, free, need = match.groups()
    known = f'{GIFT_PAGES[page]} {claimed}/{total}' if total != '0' else GIFT_PAGES[page]
    why = 'đã nhận hết' if wait == 'none' and claimed == total else 'đang nhận' if wait == 'none' else GIFT_WAITS.get(wait, wait)
    if free is not None:
        why += f' (còn {free} ô, cần {need})'
    until = at + int(left) if wait == 'time' and int(left) else None
    return {**(was or {}), page: {'text': known + (': ' if wait != 'time' else ', ') + why, 'name': known, 'until': until}}


def craft_state(before, line):
    """Điểm, cấp nghề và lý do đang chờ của bot, từ các dòng craft= của worker (KiemTheMobile#331); trả before khi dòng không nói gì mới."""
    v = dict(part.split('=', 1) for part in line.split() if '=' in part)
    now = dict(before or {'gather': None, 'make': None, 'skills': [], 'wait': None})
    try:
        if v.get('craft') == 'POINTS':
            now.update(gather=int(v['gather']), make=int(v['make']),
                       skills=[[int(x) for x in pair.split(':')] for pair in v['skills'].split(',') if pair])
        elif v.get('craft') == 'WAIT':
            now['wait'] = {'points': 'Chờ điểm', 'silver': 'Thiếu bạc thường', 'slots': 'Túi đầy', 'skill': 'Chưa đủ cấp nghề'}[v['reason']]
        elif v.get('craft') in ('STOCK', 'PRACTICE') or v.get('main-craft') == 'QUEUED':
            now['wait'] = None
        else:
            return before
    except (KeyError, ValueError):
        return before
    return now


def searching(line):
    """(dòng này có nói về việc tìm quái không, chữ báo và số giây đã tìm, hoặc None khi đã thôi tìm)."""
    match = SEARCH.search(line)
    if not match:
        return bool(SEARCH_OVER.search(line + ' ')), None
    monster, map_id, x, y, seconds, name = match.groups()
    return True, (f'{name or "quái"} ({monster}), đang tới {x},{y} ở map {map_id}', int(seconds))


def how_long(ms):
    """Thời gian cho người đọc, làm tròn lên giây: 370500 là "6 phút 11 giây"."""
    minutes, seconds = divmod((int(ms) + 999) // 1000, 60)
    return ' '.join([f'{minutes} phút'] * bool(minutes) + [f'{seconds} giây'] * bool(seconds or not minutes))


def raised(changed):
    """Đã nâng gì, từ trường changed của dòng main-power=SHELVE."""
    out, skills = [], 0
    for key, old, new in re.findall(r'([a-z]+)\d*:([\d+-]+)>([\d+-]+)', changed):
        (was, _, _), (item, _, forge) = old.partition('+'), new.partition('+')
        if key == 'level':
            out.append(f'cấp {old} lên {new}')
        elif key == 'skill':
            skills += int(new) > int(old)
        else:
            name = GEAR.get(key, 'đồ khác')
            out.append(f'{name} +{forge}' if item == was else f'{"tháo" if item == "0" else "đổi"} {name}')
    if skills:
        out.append(f'{skills} chiêu lên cấp')
    return f'Đã nâng: {", ".join(out)}.' if out else 'Chưa nâng được gì.'


def too_strong(known, line):
    """{nhiệm vụ: {text, shelved, ...}} những con quái quá sức của một bot sau khi đọc thêm một dòng log; None khi dòng không nói tới."""
    match = POWER.search(line)
    if not match:
        return None
    what, rest = match.groups()
    rest, _, name = rest.partition(' name=')
    v = dict(part.split('=', 1) for part in rest.split() if '=' in part)
    task = v.get('task', '0')
    out = {k: x for k, x in known.items() if k != task}
    if what in ('RETRY', 'CLEAR'):
        return out
    old = known.get(task, {})
    need, limit = v.get('need-ms', old.get('need')), v.get('limit-ms', old.get('limit'))
    if not all(x is None or x.isdigit() for x in (need, limit)):
        return known
    who = f'{name.strip() or "Quái"} ({v.get("monster", "?")})'
    if v.get('why') == 'defeat':
        # Bot chết khi đánh con đó (KiemTheMobile#308). Cùng câu với PowerWall::reason (src/gameplay/quest/too_strong.cpp).
        missing = v.get('short-dps', '0')
        text = f'{who} đã hạ bot. Đang nâng sức mạnh.' if what != 'SHELVE' else ''.join((
            f'Để lại {who}: đã hạ bot', f', còn thiếu {missing} sát thương mỗi giây' if missing != '0' else '', f'. {raised(v.get("changed", ""))} ',
            'Cần lên cấp, đồ hoặc cường hóa tốt hơn rồi mới quay lại.',
            ' Đang thiếu bình hoặc thức ăn, chưa mua được.' if v.get('lacking') == '1' else ''))
        out[task] = {'text': text, 'shown': what != 'REFUSE', 'shelved': what == 'SHELVE', 'need': need, 'limit': limit}
        return out
    why = 'quá sức' if need is None or limit is None else 'máu không giảm vì nó hồi nhanh' if need == '0' else \
        f'cần {how_long(need)} để hạ, tối đa {how_long(limit)}'
    text = f'{who} {why}. Đang nâng sức mạnh.' if what != 'SHELVE' else \
        (f'Để lại {who}: {why}, còn thiếu {v.get("short-dps", "?")} sát thương mỗi giây. {raised(v.get("changed", ""))} '
         'Làm việc khác, mạnh lên thì quay lại.')
    # REFUSE chỉ có số đo; hoạt động nào không dừng vì con đó (Hải Tặc) thì không có dòng UPGRADE theo sau.
    out[task] = {'text': text, 'shown': what != 'REFUSE', 'shelved': what == 'SHELVE', 'need': need, 'limit': limit}
    return out


def resting(line):
    """Số mili giây bot còn nghỉ ở thành vì chết nhiều lần trong một giờ (KiemTheMobile#308); None khi dòng không nói tới."""
    match = REST.search(line)
    return int(match[1]) if match else None


def party(known, line):
    """Chuyến đi hạ trùm cùng đội (KiemTheMobile#318): {text, lead, who} sau khi đọc thêm một dòng log main-party=; {} khi không ở chuyến nào,
    None khi dòng không nói tới."""
    match = PARTY.search(line)
    if not match:
        return None
    what, rest = match.groups()
    rest, _, name = (rest or '').partition(' name=')
    v = dict(part.split('=', 1) for part in rest.split() if '=' in part)
    number = lambda key: int(v[key]) if v.get(key, '').isdigit() else None
    if what == 'DISBAND':
        return {}
    who, lead = known.get('who') or 'trùm', known.get('lead', '')
    if number('monster'):
        # STOLEN, MISSED, DOWN không có tên: giữ tên đã biết của đúng con đó.
        code = f'({number("monster")})'
        who = f'{name.strip()} {code}' if name.strip() else who if who.endswith(code) else f'Quái {code}'
    team = f'Đội {v.get("party", "?")} người'
    if what == 'SEEK':
        # until tính theo đồng hồ từ lúc bật máy (GameIo::now_ms), không đổi ra giờ trong ngày được.
        have, need = number('have'), v.get('need', '?')   # log của worker cũ không có have
        if number('monster'):
            text = f'Tìm đội hạ {who}, cần {need} người.' if have is None else f'Tìm đội hạ {who}: có {have} người, cần {need}.'
        else:
            text = 'Tìm đội để đi giúp.' if have is None else f'Tìm đội để đi giúp: có {have} người.'
    elif what == 'SQUAD':
        text = f'{"Đi giúp" if v.get("role") == "help" else "Ở"} đội {v.get("size", "?")} người hạ trùm chính tuyến.'
    elif what == 'LEAD':
        text = lead = f'Dẫn đội {v.get("size", "?")} người đi hạ {who}.'
    elif what == 'RALLY':
        text = f'{lead} Đã tới {v.get("present", "?")}/{v.get("size", "?")} người.'.strip()
    elif what == 'START':
        text = f'{team} đang đánh {who}.'
    elif what == 'WIN':
        text = f'{team} đã hạ {who}' + (f' trong {how_long(number("took-ms"))}.' if number('took-ms') is not None else '.')
    elif what == 'LOSE':
        why = (f'đã chết hết khi đánh {who}' if v.get('why') == 'wipe' else
               f'chưa hạ được {who}' if v.get('why') == 'leader' and not number('need-ms') else f'đánh không lại phần máu hồi của {who}'
               if v.get('why') == 'healing' or not number('need-ms') else f'cần {how_long(number("need-ms"))} để hạ {who}, quá lâu')
        text = f'{team} {why}. Chờ đội đông hoặc mạnh hơn.'
    elif what == 'PASS':
        text = f'Nhường đội trưởng cho người kế: {PASS_WHY.get(v.get("reason"), "không rõ lý do")}.'
    else:
        text = {'STOLEN': f'Người khác hạ mất {who}, đánh con sau.', 'MISSED': f'{who} chết lúc bot vắng nên không được tính, đánh con sau.',
                'DOWN': f'Chết khi cùng đội đánh {who}, hồi sinh rồi quay lại.'}[what]
    return {'text': text, 'who': who, 'lead': lead}


def row(key, spec, current, files, suggest):
    """Một dòng form: mô tả khóa từ schema, giá trị hiệu lực, nguồn và lớp nào đang ghi đè."""
    t = key_type(spec)
    labels = spec.get('x-enum-labels') or {}
    enum = spec.get('enum') or spec.get('items', {}).get('enum') or []
    out = {'key': key, 'type': t, 'label': spec['x-label'], 'description': spec['description'],
           'unit': spec.get('x-unit', ''), 'technical': spec['x-kind'] == 'technical',
           'options': [[v, labels.get(v, v)] for v in enum],
           'value': current.get('value') if current else None, 'origin': current.get('origin', '') if current else '',
           'set_in': [scope for scope in SCOPES if key in files.get(scope, {}).get('json', {})]}
    if t in ('integer', 'number'):
        out.update(min=spec['minimum'], max=spec['maximum'])
    if t == 'list':
        out.update(ordered=spec.get('x-ordered') is True, min_items=spec['minItems'], max_items=spec['maxItems'],
                   pattern=spec['items'].get('pattern', ''), suggested=spec.get('x-suggest', ''),
                   suggest=list(suggest.get(spec.get('x-suggest'), [])) if spec.get('x-suggest') else [])
    return out


def running_warning(problems, running, status):
    """Cảnh báo đầu mục Hành vi (contract bản config đang chạy, config/README.md "Bản đang chạy"); rỗng khi không có gì."""
    if not problems:
        return ''
    if running:
        at = time.strftime('%H:%M:%S ngày %d/%m/%Y', time.localtime(running.get('applied_ms', 0) / 1000))
        return (f'File config đang sai, bot vẫn chạy bản áp lúc {at} (sha {str(running.get("sha", ""))[:8]}). '
                'Sửa các ô báo đỏ rồi bấm Lưu.')
    return 'Bot chưa chạy được vì file config sai' if status == 'config_invalid' else ''


def form(state, suggest=None, lines=(), status=None):
    """Form hành vi của một bot từ trạng thái manager (Cluster.behavior_state): nhóm theo x-groups đúng thứ tự,
    khóa x-kind technical gom vào mục "Nâng cao". suggest: {tên x-suggest: [giá trị]} (map_types từ maps_file).
    status: trạng thái bot (BotRecord::status) để báo bot chưa chạy được vì file sai."""
    if not state:
        return None
    schema = state['schema']['json']
    effective = state['effective']
    values = effective.get('values') or {}
    running = effective.get('running') or None
    problems = effective.get('problems') or []
    # File sai mà worker còn giữ bản đang chạy: hiện đúng giá trị bot đang dùng thay vì "chưa rõ".
    if problems and running and isinstance(running.get('values'), dict):
        values = running['values']
    files = state['files']
    suggest = suggest or {}
    rows = [row(k, spec, values.get(k), files, suggest) for k, spec in schema['properties'].items()]
    groups = [{'id': g['id'], 'label': g['label'],
               'rows': [r for r in rows if not r['technical'] and schema['properties'][r['key']]['x-group'] == g['id']]}
              for g in schema.get('x-groups', [])]
    return {'schema_sha': state['schema']['sha'], 'sha': effective.get('sha', ''), 'values': values,
            'file': files['bot'].get('json', {}), 'file_sha': files['bot']['sha'],
            'groups': [g for g in groups if g['rows']],
            'advanced': [r for r in rows if r['technical']],
            'advanced_label': next((g['label'] for g in schema.get('x-groups', []) for r in rows
                                    if r['technical'] and schema['properties'][r['key']]['x-group'] == g['id']), ''),
            'problems': problems, 'running': running, 'warning': running_warning(problems, running, status),
            'files': {scope: {'subject': f['subject'], 'sha': f['sha'], 'json': f.get('json', {}),
                              'problems': f.get('problems') or []} for scope, f in files.items()},
            'history': state['history'], 'note': translated(waiting(lines))}
