"""Per-bot gameplay behavior shown and edited on the dashboard.

Keys, ranges and defaults mirror src/contracts/behavior.hpp; a test keeps the
two in step. The manager validates again before storing a value.
"""

SWITCH = ('enabled', 'disabled')
SPEC = [
    {'key': 'food_buy', 'label': 'Tự mua thức ăn ở Tửu Lầu', 'kind': 'switch', 'default': 'enabled'},
    {'key': 'food_min', 'label': 'Mua khi còn ít hơn (phần)', 'kind': 'number', 'default': '2', 'min': 0, 'max': 50},
    {'key': 'food_batch', 'label': 'Số phần mỗi lần mua', 'kind': 'number', 'default': '5', 'min': 1, 'max': 50},
    {'key': 'food_money', 'label': 'Trả bằng', 'kind': 'choice', 'default': 'bound',
     'options': [['bound', 'Chỉ bạc khóa'], ['bound_then_silver', 'Bạc khóa trước, hết thì bạc thường']]},
    {'key': 'food_eat', 'label': 'Tự ăn khi hết buff thức ăn', 'kind': 'switch', 'default': 'enabled'},
    {'key': 'potion', 'label': 'Tự uống bình máu', 'kind': 'switch', 'default': 'enabled'},
    {'key': 'potion_hp', 'label': 'Uống khi HP dưới (%)', 'kind': 'number', 'default': '', 'min': 1, 'max': 99,
     'note': 'Để trống: theo cấu hình đã duyệt của bản chạy'},
    {'key': 'revive', 'label': 'Tự hồi sinh về thành', 'kind': 'switch', 'default': 'enabled'},
    {'key': 'revive_per_hour', 'label': 'Số lần hồi sinh tối đa mỗi giờ', 'kind': 'number', 'default': '6', 'min': 0, 'max': 60},
]
KEYS = {row['key']: row for row in SPEC}


def problem(key, value):
    """Vietnamese reason a value is rejected, or None when it is valid."""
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


def view(effective, history):
    """Rows for the panel: current value, where it comes from, and recent changes."""
    effective = effective or {}
    rows = []
    for spec in SPEC:
        current = effective.get(spec['key'])
        value, origin = (current['value'], current['origin']) if current else (spec['default'], 'default')
        rows.append({**spec, 'value': value, 'origin': origin, 'own': origin.startswith('bot:')})
    # The store writes '' for "no earlier value" and NULL for a reset; both mean the default.
    changes = [{**h, 'old_value': h['old_value'] or None, 'new_value': h['new_value'] or None}
               for h in history if h['key'] in KEYS]
    return {'rows': rows, 'history': changes}
