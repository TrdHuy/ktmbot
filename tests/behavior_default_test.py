"""config/behavior.default.json đủ mọi khóa của schema, đúng kiểu, trong khoảng, qua x-checks (config/README.md).

Chạy: python3 tests/behavior_default_test.py [thư mục repo]. CTest: behavior_default.
Dùng cùng luật với tests/behavior_schema_test.py (validate_layer, merged_problems).
"""

import json
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import behavior_schema_test as contract  # noqa: E402


def main():
    root = contract.ROOT
    schema = contract.load_schema()
    text = (root / 'config' / 'behavior.default.json').read_text(encoding='utf-8')
    default = json.loads(text)
    problems = contract.validate_layer(schema, default, complete=True)
    if not problems:
        problems = contract.merged_problems(schema, default)
    if list(default) != list(schema['properties']):
        problems.append(('', 'khóa phải theo đúng thứ tự của schema để dễ đối chiếu khi duyệt'))
    for key, reason in problems:
        print('FAIL', key, reason)
    if problems:
        return 1
    print(f'behavior_default: PASS {len(default)} khóa')
    return 0


if __name__ == '__main__':
    sys.exit(main())
