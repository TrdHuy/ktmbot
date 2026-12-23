"""Per-bot gameplay behavior shown and edited on the dashboard.

Keys, ranges and defaults mirror libs/gametypes/src/contract/behavior.hpp; a test keeps the
two in step. The manager validates again before storing a value.
"""

import re

SWITCH = ('enabled', 'disabled')
# Survival groups always run and are never ranked; only game activities have a priority.
GROUPS = [('food', 'Thức ăn'), ('potion', 'Bình máu'), ('revive', 'Hồi sinh')]
# id, label, playable: default priority order, same as libs/gametypes/src/contract/activity.hpp.
ACTIVITIES = [
    ('main_quest', 'Nhiệm vụ chính tuyến', True),
    ('army', 'Nghĩa Quân', False),
    ('pirate', 'Truy nã Hải Tặc', False),
    ('firm', 'Thương Hội', False),
    ('bai_hu_tang', 'Bạch Hổ Đường', False),
    ('military_camp', 'Quân Doanh', False),
    ('xoyo', 'Tiêu Dao Cốc', False),
    ('song_jin', 'Tống Kim', False),
    ('you_long', 'Du Long Các', False),
    ('mi_jing', 'Bí Cảnh', False),
    ('emperor_tomb', 'Tần Lăng', False),
]
PLAYABLE = {i for i, _, playable in ACTIVITIES if playable}
# Worker reasons worth telling the operator; short pauses such as cooldowns are left out.
WAITING = [
    ('next task conditions not met', 'Chờ đủ điều kiện cho nhiệm vụ kế tiếp (cấp, phái hoặc giới tính)'),
    ('no unique main quest frontier', 'Không còn nhiệm vụ chính tuyến phù hợp để nhận'),
    ('not yet dispatched', 'Bot chưa biết làm loại nhiệm vụ này'),
    ('not enabled for this map/monster', 'Bot chưa được cấu hình để đánh quái của nhiệm vụ này'),
    ('not reachable', 'Chưa có đường đi đã duyệt tới nơi làm nhiệm vụ'),
    ('waiting for visible quest monsters', 'Đang chờ quái xuất hiện'),
]
SPEC = [
    {'key': 'food_buy', 'group': 'food', 'label': 'Tự mua thức ăn ở Tửu Lầu', 'kind': 'switch', 'default': 'enabled'},
    {'key': 'food_min', 'group': 'food', 'label': 'Mua khi còn ít hơn (phần)', 'kind': 'number', 'default': '2', 'min': 0, 'max': 50},
    {'key': 'food_batch', 'group': 'food', 'label': 'Số phần mỗi lần mua', 'kind': 'number', 'default': '5', 'min': 1, 'max': 50},
    {'key': 'food_money', 'group': 'food', 'label': 'Trả bằng', 'kind': 'choice', 'default': 'bound',
     'options': [['bound', 'Chỉ bạc khóa'], ['bound_then_silver', 'Bạc khóa trước, hết thì bạc thường']]},
    {'key': 'food_eat', 'group': 'food', 'label': 'Tự ăn khi hết buff thức ăn', 'kind': 'switch', 'default': 'enabled'},
    {'key': 'potion', 'group': 'potion', 'label': 'Tự uống bình máu', 'kind': 'switch', 'default': 'enabled'},
    {'key': 'potion_hp', 'group': 'potion', 'label': 'Uống khi HP dưới (%)', 'kind': 'number', 'default': '', 'min': 1, 'max': 99,
     'note': 'Để trống: theo cấu hình đã duyệt của bản chạy'},
    {'key': 'revive', 'group': 'revive', 'label': 'Tự hồi sinh về thành', 'kind': 'switch', 'default': 'enabled'},
    {'key': 'revive_per_hour', 'group': 'revive', 'label': 'Số lần hồi sinh tối đa mỗi giờ', 'kind': 'number', 'default': '6', 'min': 0, 'max': 60},
]
KEYS = {row['key']: row for row in SPEC}
EDITABLE = {*KEYS, *PLAYABLE, 'activity_order'}


def problem(key, value):
    """Vietnamese reason a value is rejected, or None when it is valid."""
    if key in PLAYABLE:
        return None if value in SWITCH else 'Chỉ nhận bật hoặc tắt'
    if key == 'activity_order':
        order = value.split(',') if isinstance(value, str) else []
        known = {i for i, _, _ in ACTIVITIES}
        return None if order and known.issuperset(order) and len(set(order)) == len(order) else 'Thứ tự hoạt động không hợp lệ'
    row = KEYS.get(key)
    if row is None:
        return 'Không có mục hành vi này'
    if not isinstance(value, str):
        return 'Giá trị không hợp lệ'
    if row['kind'] == 'switch':
        return None if value in SWITCH else 'Chỉ nhận bật hoặc tắt'
    if row['kind'] == 'choice':
        return None if value in [o[0] for o in row['options']] else 'Lựa chọn không hợp lệ'
    if not value.isascii() or not value.isdecimal() or len(value) > 3 or not row['min'] <= int(value) <= row['max']:
        return f'Phải là số nguyên từ {row["min"]} đến {row["max"]}'
    return None


def waiting(lines):
    """Why the main quest is standing still, from this bot's newest log lines."""
    for line in reversed(lines):
        blocked = re.search(r'main-quest=BLOCKED reason=(.*?)(?: at=\S+)?(?: bot=\S+)?$', line)
        if blocked:
            return next((text for part, text in WAITING if part in blocked[1]), None)
        if re.search(r'main-(?:step|hunt|task|recovery)=', line):
            return None
    return None


def activities(effective, lines=()):
    """Activities in the order the worker ranks them."""
    saved = effective.get('activity_order')
    order = [i for i in saved['value'].split(',')] if saved else []
    default = [i for i, _, _ in ACTIVITIES]
    names = {i: (label, playable) for i, label, playable in ACTIVITIES}
    rows = []
    for i in [x for x in order if x in names] + [x for x in default if x not in order]:
        current = effective.get(i) if names[i][1] else None
        on = bool(current) and current['value'] == 'enabled'
        rows.append({'id': i, 'label': names[i][0], 'playable': names[i][1], 'on': on,
                     'origin': current['origin'] if current else 'default',
                     'note': waiting(lines) if on and i == 'main_quest' else None})
    return {'rows': rows, 'origin': saved['origin'] if saved else 'default'}


def view(effective, history, lines=()):
    """Rows for the panel: current value, where it comes from, and recent changes."""
    effective = effective or {}
    rows = []
    for spec in SPEC:
        current = effective.get(spec['key'])
        value, origin = (current['value'], current['origin']) if current else (spec['default'], 'default')
        rows.append({**spec, 'value': value, 'origin': origin, 'own': origin.startswith('bot:')})
    # The store writes '' for "no earlier value" and NULL for a reset; both mean the default.
    changes = [{**h, 'old_value': h['old_value'] or None, 'new_value': h['new_value'] or None}
               for h in history if h['key'] in EDITABLE]
    return {'rows': rows, 'groups': GROUPS, 'activities': activities(effective, lines), 'history': changes}
