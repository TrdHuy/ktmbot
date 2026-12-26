"""Hành vi từng bot trên dashboard: form sinh từ schema lấy qua manager (GET /behavior/schema).

Không có danh sách khóa, nhãn, khoảng hay giá trị nào ở đây (config/README.md, scripts/dashboard/README.md mục
"Hành vi từng bot"). Thêm khóa vào config/behavior.schema.json là khóa hiện trên form.
`key_type`, `value_problem`, `validate_layer` chép từ tests/behavior_schema_test.py (cùng luật với bộ đọc C++); test
dashboard so hai bản.
"""

import math
import re
import time

# Lý do worker báo khi chính tuyến đứng yên, lấy từ log; không phải khóa hành vi.
WAITING = [
    ('next task conditions not met', 'Chờ đủ điều kiện cho nhiệm vụ kế tiếp (cấp, phái hoặc giới tính)'),
    ('no unique main quest frontier', 'Không còn nhiệm vụ chính tuyến phù hợp để nhận'),
    ('not yet dispatched', 'Bot chưa biết làm loại nhiệm vụ này'),
    ('not enabled for this map/monster', 'Bot chưa được cấu hình để đánh quái của nhiệm vụ này'),
    ('not reachable', 'Chưa có đường đi đã duyệt tới nơi làm nhiệm vụ'),
    ('waiting for visible quest monsters', 'Đang chờ quái xuất hiện'),
    ('no reachable hunt approach', 'Không có đường tới quái nhiệm vụ, bot thử lại định kỳ'),
]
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
# Thua quái nhiệm vụ rồi mạnh lên (KiemTheMobile#308, src/gameplay/quest/AGENTS.md): đánh lại, trả xong nhiệm vụ, hoặc bộ não dựng
# lại sau khi người trả nhân vật thì hết.
FIGHT = re.compile(r'main-fight=(LOSE|WEAK|STOP) task=(\d+) monster=(\d+) (.*?)(?: name=(.*))?$')
FIGHT_OVER = ('main-fight=RETRY', 'main-task=COMPLETE', 'brain-replanned=control-returned')
LACKS = {'hp-potion': 'bình máu', 'mana': 'nội lực', 'food': 'thức ăn', 'points': 'điểm chưa cộng'}
TRIED = dict(refill='đã bù đồ thiếu', gear='đã đổi trang bị', enhance='đã cường hóa', level='đã lên cấp', none='chưa mạnh lên được')
# Việc khác của Hunter và chính tuyến là hết tìm; chặng đi bộ (main-step kind=move) là đang đi tìm.
SEARCH_OVER = re.compile(r'main-(?:hunt=(?!SEARCH)|quest=|task=|recovery=|step(?!=.* kind=(?:move|food) ))')
PROGRESS = re.compile(r'main-(?:step(?!=.* kind=food )|hunt|task|recovery)=')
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


def follow(state, line):
    """(lý do đang hiện, câu Outfitter báo gần nhất về thiếu ô) sau khi đọc thêm một dòng log của bot."""
    reason, selling = state
    short = bool(reason) and reason.startswith(BAG_SHORT)
    if BAG_SOLVED.search(line):
        selling = None
        if short:
            return None, None
    about, text = standstill(line)
    if not about:
        return reason, selling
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
        if int(free) >= int(need):   # không kiểm được phần thưởng vì lý do khác
            return True, None
        text = f'{BAG_SHORT} (còn {free} ô, cần {need})'
        return True, f'{text}: {SELLING[action]}' if action in SELLING else text
    if UNREACHABLE in line:
        reason = 'no reachable hunt approach'
    else:
        blocked = BLOCKED.search(line)
        if not blocked:
            return bool(PROGRESS.search(line)), None
        reason = blocked[1]
    return True, next((text for part, text in WAITING if part in reason), None)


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


def searching(line):
    """(dòng này có nói về việc tìm quái không, chữ báo và số giây đã tìm, hoặc None khi đã thôi tìm)."""
    match = SEARCH.search(line)
    if not match:
        return bool(SEARCH_OVER.search(line + ' ')), None
    monster, map_id, x, y, seconds, name = match.groups()
    return True, (f'{name or "quái"} ({monster}), đang tới {x},{y} ở map {map_id}', int(seconds))


def number(text):
    return f'{int(text):,}'.replace(',', '.')


def fight(old, line):
    """Bot thua quái nhiệm vụ và đang mạnh lên hay đã dừng nhiệm vụ đó, sau khi đọc thêm một dòng log; None là không có (#308)."""
    if line.startswith(FIGHT_OVER):
        return None
    match = FIGHT.match(line)
    if not match:
        return old
    state, task, monster, rest, name = match.groups()
    v = dict(part.split('=', 1) for part in rest.split() if '=' in part)
    name = name or (old or {}).get('name') or 'quái'   # dòng WEAK không ghi tên
    who = f'{name} ({monster})'
    power = f'sức mạnh {number(v["strength"])}, cần {number(v["need"])}' if v.keys() >= {'strength', 'need'} else ''
    if state == 'LOSE':
        text = f'thua {who} ở nhiệm vụ {task}, lần {v.get("attempt", "?")}'
    elif state == 'WEAK':
        lack = [LACKS.get(x, x) for x in v.get('missing', 'none').split(',') if x != 'none']
        text = f'thua {who} ở nhiệm vụ {task}; ' + (f'đang bù {", ".join(lack)}; ' if v.get('step') == 'refill' else '') + power
        if v.get('train-map'):
            text += f'; luyện cấp với quái {v.get("train-monster")} ở map {v["train-map"]}'
    else:
        done = ', '.join(TRIED.get(x, x) for x in v.get('tried', 'none').split(','))
        text = f'nhiệm vụ {task}: thua {who} {v.get("losses", "?")} lần, {done}; {power}'
    return {'name': name, 'text': text, 'stopped': state == 'STOP'}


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
                   pattern=spec['items'].get('pattern', ''),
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
            'history': state['history'], 'note': waiting(lines)}
