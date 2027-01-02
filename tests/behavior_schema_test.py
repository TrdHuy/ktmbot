"""Test contract config hành vi (config/README.md): schema đúng tập con đã chốt, không có giá trị mặc định.

Chạy: python3 tests/behavior_schema_test.py [thư mục repo]. CTest: behavior_schema.
`validate_layer` dùng lại cho test của behavior.default.json và cho dashboard (cùng luật với bộ đọc C++).
"""

import json
import math
import pathlib
import re
import sys

ROOT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[1])
SCHEMA_PATH = ROOT / 'config' / 'behavior.schema.json'
SCHEMA_VERSION = 39   # kBehaviorSchemaVersion trong libs/gametypes/src/contract/behavior_config.hpp
TOP_KEYS = {'$schema', '$id', 'title', 'description', 'x-version', 'type', 'additionalProperties',
            'x-groups', 'x-checks', 'properties'}
KEY_FIELDS = {'type', 'description', 'x-label', 'x-group', 'x-kind', 'x-unit', 'minimum', 'maximum', 'enum',
              'x-enum-labels', 'items', 'uniqueItems', 'minItems', 'maxItems', 'x-ordered', 'x-suggest'}
OPS = {'>': lambda a, b: a > b, '>=': lambda a, b: a >= b, '<': lambda a, b: a < b, '<=': lambda a, b: a <= b}


def load_schema(path=SCHEMA_PATH):
    return json.loads(path.read_text(encoding='utf-8'))


def key_type(spec):
    """boolean, integer, number, choice hoặc list (như BehaviorType)."""
    if spec['type'] == 'string':
        return 'choice'
    if spec['type'] == 'array':
        return 'list'
    return spec['type']


def schema_problems(schema):
    """Lỗi của chính file schema (như parse_behavior_schema)."""
    out = []
    if schema.get('x-version') != SCHEMA_VERSION:
        out.append(f'x-version phải là {SCHEMA_VERSION}')
    if schema.get('type') != 'object' or schema.get('additionalProperties') is not False:
        out.append('schema phải là object với additionalProperties false')
    out += [f'từ khóa gốc không hỗ trợ: {k}' for k in set(schema) - TOP_KEYS]
    groups = [g['id'] for g in schema.get('x-groups', [])]
    if len(groups) != len(set(groups)) or any(not g.get('label') for g in schema.get('x-groups', [])):
        out.append('x-groups trùng id hoặc thiếu label')
    text = json.dumps(schema)
    if '"default"' in text:
        out.append('schema không được có từ khóa default: giá trị mặc định chỉ nằm trong behavior.default.json')
    props = schema.get('properties', {})
    if not props:
        out.append('schema không có khóa nào')
    for key, spec in props.items():
        where = f'{key}: '
        if not re.fullmatch(r'[a-z][a-z0-9_]{0,63}', key):
            out.append(where + 'tên khóa chỉ gồm chữ thường, số, gạch dưới')
        out += [where + f'trường không hỗ trợ {f}' for f in set(spec) - KEY_FIELDS]
        for f in ('type', 'description', 'x-label', 'x-group', 'x-kind'):
            if not spec.get(f):
                out.append(where + f'thiếu {f}')
        if spec.get('x-group') not in groups:
            out.append(where + f'nhóm {spec.get("x-group")} không có trong x-groups')
        if spec.get('x-kind') not in ('behavior', 'technical'):
            out.append(where + 'x-kind phải là behavior hoặc technical')
        if (spec.get('x-kind') == 'technical') != (spec.get('x-group') == 'ky_thuat'):
            out.append(where + 'khóa kỹ thuật nằm đúng nhóm ky_thuat và ngược lại')
        t = spec.get('type')
        if t in ('integer', 'number'):
            lo, hi = spec.get('minimum'), spec.get('maximum')
            if not isinstance(lo, (int, float)) or not isinstance(hi, (int, float)) or lo > hi:
                out.append(where + 'cần minimum <= maximum')
            if t == 'integer' and (lo != int(lo or 0) or hi != int(hi or 0)):
                out.append(where + 'integer cần minimum, maximum nguyên')
        elif t == 'string':
            if not spec.get('enum'):
                out.append(where + 'chuỗi phải có enum')
        elif t == 'array':
            items = spec.get('items', {})
            if items.get('type') != 'string' or not (items.get('enum') or items.get('pattern')):
                out.append(where + 'list cần items kiểu string có enum hoặc pattern')
            if set(items) - {'type', 'enum', 'pattern'}:
                out.append(where + 'items chỉ hỗ trợ type, enum, pattern')
            if spec.get('uniqueItems') is not True or not isinstance(spec.get('minItems'), int) or \
                    not isinstance(spec.get('maxItems'), int) or spec['minItems'] > spec['maxItems']:
                out.append(where + 'list cần uniqueItems true và minItems <= maxItems')
        elif t != 'boolean':
            out.append(where + f'kiểu {t} không hỗ trợ')
        enum = spec.get('enum') or spec.get('items', {}).get('enum')
        labels = spec.get('x-enum-labels')
        if enum and labels is not None and set(labels) != set(enum):
            out.append(where + 'x-enum-labels phải có đúng các giá trị của enum')
        if t == 'string' and not labels:
            out.append(where + 'lựa chọn cần x-enum-labels để hiện trên dashboard')
    for check in schema.get('x-checks', []):
        if set(check) - {'left', 'op', 'right', 'factor', 'value', 'when', 'message'}:
            out.append('x-checks chỉ hỗ trợ left, op, right, factor, value, when, message')
        left = check.get('left')
        names = (left if isinstance(left, list) else [left]) + ([check['right']] if 'right' in check else [])
        for name in names:
            if props.get(name, {}).get('type') not in ('integer', 'number'):
                out.append(f'x-checks: {name} không phải khóa số')
        if ('right' in check) == ('value' in check):
            out.append('x-checks cần đúng một trong right, value')
        if check.get('op') not in OPS or not isinstance(check.get('factor', 1), (int, float)) or \
                not isinstance(check.get('value', 0), (int, float)) or not check.get('message'):
            out.append('x-checks cần op (>, >=, <, <=), factor/value là số và message')
        when = check.get('when')
        if when is not None and (props.get(when.get('key'), {}).get('type') != 'string' or
                                 when.get('equals') not in props[when['key']].get('enum', [])):
            out.append('x-checks: when phải nhắc khóa choice và một giá trị trong enum của nó')
    return out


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


def merged_problems(schema, merged):
    """Lỗi x-checks trên bản hợp nhất."""
    out = []
    for c in schema.get('x-checks', []):
        when = c.get('when')
        if when and merged[when['key']] != when['equals']:
            continue
        left = c['left'] if isinstance(c['left'], list) else [c['left']]
        right = merged[c['right']] * c.get('factor', 1) if 'right' in c else c['value']
        if not OPS[c['op']](sum(merged[k] for k in left), right):
            out.append((left[0], c['message']))
    return out


def activity_ids():
    text = (ROOT / 'libs/gametypes/src/contract/activity.hpp').read_text(encoding='utf-8')
    return re.findall(r'Activity\{"([a-z_]+)"', text)


def main():
    schema = load_schema()
    failures = schema_problems(schema)
    props = schema['properties']
    # Danh mục hoạt động là code (activity.hpp), schema phải khớp.
    if props['activity_order']['items']['enum'] != activity_ids():
        failures.append('activity_order.items.enum khác danh mục hoạt động trong activity.hpp')
    # Luật kiểm hoạt động trên ví dụ, không dựa vào behavior.default.json (PR riêng).
    sample = {}
    for key, spec in props.items():
        t = key_type(spec)
        sample[key] = (True if t == 'boolean' else spec['maximum'] if t in ('integer', 'number') else
                       spec['enum'][0] if t == 'choice' else
                       list(spec['items']['enum'][:max(spec['minItems'], 1)]) if 'enum' in spec['items'] else
                       [next(v for v in ('village', '101', '198:20', '1:199') if re.fullmatch(spec['items']['pattern'], v))][:spec['maxItems']])
    if validate_layer(schema, sample, True):
        failures.append(f'mẫu đủ khóa bị từ chối: {validate_layer(schema, sample, True)}')
    if not any(k == 'food_min' for k, _ in validate_layer(schema, {'food_min': 51}, False)):
        failures.append('ngoài khoảng không bị bắt')
    if not any(k == 'la' for k, _ in validate_layer(schema, {'la': 1}, False)):
        failures.append('khóa lạ không bị bắt')
    if not any(k == 'food_buy' for k, _ in validate_layer(schema, {'food_buy': 'enabled'}, False)):
        failures.append('chuỗi enabled cho boolean không bị bắt (file JSON dùng true/false)')
    if not any(k == 'potion' for k, _ in validate_layer(schema, {}, True)):
        failures.append('lớp default thiếu khóa không bị bắt')
    if not any(k == 'sit_map_types' for k, _ in validate_layer(schema, {'sit_map_types': ['Thành Đô']}, False)):
        failures.append('pattern của list không bị bắt')
    bad = dict(sample, npc_probe_radius=10, arrival_tolerance=40)
    if not merged_problems(schema, bad):
        failures.append('x-checks không bị bắt')
    manual = {k: 0 for k in props if k.startswith('potential_manual_')}
    if not any(k.startswith('potential_manual_') for k, _ in
               merged_problems(schema, dict(sample, potential_mode='manual', **manual))):
        failures.append('x-checks có when không bị bắt')
    if any(k.startswith('potential_manual_') for k, _ in
           merged_problems(schema, dict(sample, potential_mode='weights', **manual))):
        failures.append('x-checks có when bị kiểm khi điều kiện sai')
    for f in failures:
        print('FAIL', f)
    if failures:
        return 1
    groups = {}
    for spec in props.values():
        groups[spec['x-group']] = groups.get(spec['x-group'], 0) + 1
    print(f'behavior_schema: PASS {len(props)} khóa,', ', '.join(f'{g} {n}' for g, n in groups.items()))
    return 0


if __name__ == '__main__':
    sys.exit(main())
