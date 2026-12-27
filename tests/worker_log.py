"""Đọc log của worker theo định dạng hiện tại (worker::run và bộ não gameplay).

Mỗi dòng có dạng `<thẻ>=<TRẠNG_THÁI> k=v k=v ... at=<giờ>[ bot=<id>]` (src/AGENTS.md, mục Log). Giá trị
`reason=` có thể chứa khoảng trắng: từ không có `=` được nối vào giá trị đứng trước. Mẫu lấy từ log thật
ktmbot-qa/moc-qa/ca/dat-137 và ca/nt-cfg (xem worker_log_test.py).

Định dạng cũ (trước khi dời module) bị từ chối rõ ràng thay vì đọc lệch: ví dụ `main-hunt=HIT task=...` không có
`skill=` và `kills=`, hay `progress=` thay cho `kills=`.
"""
import re

STAMP = re.compile(r'(?: at=\d{4}-\d\d-\d\dT[0-9:.]+[+-]\d{4})(?: bot=\S+)?$')
_HEAD = re.compile(r'([a-z][a-z0-9-]*)=([A-Z][A-Z_]*)$')


def require(value, message):
    if not value:
        raise RuntimeError(message)


def parse_line(line):
    """Trả (thẻ, trạng thái, trường) hoặc None nếu dòng không theo dạng `thẻ=TRẠNG_THÁI ...`."""
    text = STAMP.sub('', line.rstrip('\n'))
    words = text.split(' ')
    head = _HEAD.fullmatch(words[0]) if words else None
    if head is None:
        return None
    fields, last = {}, None
    for word in words[1:]:
        if '=' in word and re.fullmatch(r'[a-z_][a-z0-9_-]*', word.split('=', 1)[0]):
            key, value = word.split('=', 1)
            # Lý do đi (why) chép nguyên vào dòng main-step nên một khóa có thể lặp: giữ lần đầu.
            last = key if key not in fields else '\0' + key
            fields[last] = value
        elif last is not None:
            fields[last] += ' ' + word
        elif word:
            return None
    return head[1], head[2], fields


def events(log, tag, status=None):
    """Mọi dòng của một thẻ (và trạng thái nếu có), theo thứ tự, dạng dict trường."""
    out = []
    for line in log.splitlines():
        parsed = parse_line(line)
        if parsed and parsed[0] == tag and (status is None or parsed[1] == status):
            parsed = (parsed[0], parsed[1], {k: v for k, v in parsed[2].items() if not k.startswith('\0')})
            out.append(parsed[2] if status is not None else dict(parsed[2], status=parsed[1]))
    return out


def count(log, tag, status):
    return len(events(log, tag, status))


def _ints(fields, keys, what):
    require(all(k in fields for k in keys), f'{what}: thiếu trường {[k for k in keys if k not in fields]} '
            '(định dạng cũ trước khi dời module?)')
    try:
        return {k: int(fields[k]) for k in keys}
    except ValueError as exc:
        raise RuntimeError(f'{what}: trường số sai') from exc


HIT_FIELDS = ('skill', 'task', 'target', 'amount', 'hp', 'kills')


def hunt_hits(log):
    """main-hunt=HIT skill=<id> task= target= amount= hp= kills= (combat/hunter.cpp)."""
    return [_ints(f, HIT_FIELDS, 'main-hunt=HIT') for f in events(log, 'main-hunt', 'HIT')]


def hunt_skips(log):
    """main-hunt=SKIP skill=<id> ack=<mã> task=: server từ chối kỹ năng, bot thử kỹ năng kế."""
    return [_ints(f, ('skill', 'ack', 'task'), 'main-hunt=SKIP') for f in events(log, 'main-hunt', 'SKIP')]


def completed_tasks(log):
    return [_ints(f, ('task', 'count'), 'main-task=COMPLETE')['task'] for f in events(log, 'main-task', 'COMPLETE')]


def route_plans(log):
    """main-route=PLAN maps=6>1>38 legs=npc,gate task=137 [avoid=50]."""
    out = []
    for f in events(log, 'main-route', 'PLAN'):
        require('maps' in f and 'legs' in f and 'task' in f, 'main-route=PLAN thiếu maps/legs/task')
        maps = [int(x) for x in f['maps'].split('>')]
        legs = f['legs'].split(',')
        require(len(maps) == len(legs) + 1 and all(x in ('npc', 'gate') for x in legs),
                'main-route=PLAN: số chặng không khớp số map')
        out.append({'maps': maps, 'legs': legs, 'task': int(f['task']),
                    'avoid': [int(x) for x in f['avoid'].split(',')] if f.get('avoid') else []})
    return out


def travels(log):
    """main-travel=PASS npc= from= to= entry=x,y task= generation= (Xa Phu, movement/mover.cpp)."""
    out = []
    for f in events(log, 'main-travel', 'PASS'):
        row = _ints(f, ('npc', 'from', 'to', 'generation'), 'main-travel=PASS')
        require(re.fullmatch(r'\d+,\d+', f.get('entry', '')), 'main-travel=PASS thiếu entry=x,y')
        row['entry'] = tuple(map(int, f['entry'].split(',')))
        row['task'] = f.get('task', '')
        out.append(row)
    return out


def portals(log):
    """main-portal=PASS task= from= to= entry=x,y same-socket=1 generation=."""
    out = []
    for f in events(log, 'main-portal', 'PASS'):
        row = _ints(f, ('from', 'to', 'same-socket', 'generation'), 'main-portal=PASS')
        require(row['same-socket'] == 1, 'main-portal=PASS không cùng socket')
        out.append(row)
    return out


def behavior_configs(log):
    """behavior-config=APPLIED bot= sha= | behavior-config=INVALID origin= key= reason=."""
    out = []
    for line in log.splitlines():
        parsed = parse_line(line)
        if not parsed or parsed[0] != 'behavior-config':
            continue
        status, fields = parsed[1], parsed[2]
        if status == 'APPLIED':
            require(re.fullmatch('[0-9a-f]{64}', fields.get('sha', '')) and fields.get('bot'),
                    'behavior-config=APPLIED thiếu bot/sha')
        elif status == 'INVALID':
            require('reason' in fields, 'behavior-config=INVALID thiếu reason')
        else:
            raise RuntimeError('behavior-config: trạng thái lạ ' + status)
        out.append(dict(fields, status=status))
    return out


def game_sha(log):
    """SHA của config server mà worker đã nạp (gameplay=ON game_sha=). Mọi biên nhận *-source= dùng SHA này."""
    found = {f.get('game_sha') for f in events(log, 'gameplay', 'ON')}
    require(len(found) == 1 and re.fullmatch('[0-9a-f]{64}', next(iter(found)) or ''),
            'log cần đúng một dòng gameplay=ON game_sha=<sha>')
    return next(iter(found))


# Thao tác nhật ký không đi qua main-step (có dòng log riêng hoặc không log từng bước).
SIDE_OPERATIONS = ('b1.loot.take', 'b1.potion.use', 'build.skills', 'build.potential', 'economy.equip',
                   'b3.attributes.allocate')


def check_steps(log, receipts, recovery_operations=()):
    """Đối chiếu dòng main-step với nhật ký ý định (receipts: (bot, operation, status, receipt)).

    Mọi ý định của chính tuyến (mở, nhận, trả, săn, đi, qua cổng, Xa Phu, ăn) có đúng một QUEUED và một kết quả
    CONFIRMED / REJECTED / RECONCILED. Nhặt đồ, bình máu và hồi sinh có dòng riêng.
    """
    side = set(SIDE_OPERATIONS) | set(recovery_operations)
    quest = [r for r in receipts if r[1] not in side]
    queued = count(log, 'main-step', 'QUEUED')
    finished = sum(count(log, 'main-step', s) for s in ('CONFIRMED', 'REJECTED', 'RECONCILED'))
    require(len(quest) == queued == finished,
            f'send/receipt mismatch: journal={len(quest)} queued={queued} finished={finished}')
    rejected = sum(r[2] == 'rejected' and r[1] != 'b1.move' for r in quest)
    require(rejected <= count(log, 'main-step', 'REJECTED') + count(log, 'main-step', 'RECONCILED'),
            'rejection receipt mismatch')
    by_kind = {}
    for f in events(log, 'main-step', 'QUEUED'):
        by_kind[f.get('kind')] = by_kind.get(f.get('kind'), 0) + 1
    require(by_kind.get('travel', 0) == sum(r[1] == 'movement.travel' for r in quest),
            'travel send/receipt mismatch')
    require(by_kind.get('portal', 0) == sum(r[1] == 'b1.move.portal' for r in quest),
            'portal send/receipt mismatch')
    require(len(travels(log)) == sum(r[1] == 'movement.travel' and r[2] == 'confirmed' for r in quest),
            'main-travel=PASS khác số chặng Xa Phu đã xác nhận')
    require(len(portals(log)) == sum(r[1] == 'b1.move.portal' and r[2] == 'confirmed' for r in quest),
            'main-portal=PASS khác số lần qua cổng đã xác nhận')
    return {'quest_receipts': len(quest), 'queued': queued, 'kinds': by_kind}
