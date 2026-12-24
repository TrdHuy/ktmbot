"""Tiêu chí xong "không còn hằng số hành vi trong code" của contract config hành vi (config/README.md).

Với từng module, tìm trong file không thuộc tests/: kênh cấu hình cũ (PolicyValues, policy.txt, file ngưỡng, Behavior,
bảng settings cho khóa hành vi) và các hằng số hành vi đã kiểm kê. Module đạt khi không còn dòng nào.
CTest behavior_hardcode chạy ở mọi lần build với danh sách module đã đạt (CMakeLists.txt gốc). Chạy tay:
python3 tests/behavior_hardcode_test.py [thư mục repo] [module...] để xem riêng module, không ghi module là xem tất cả.
"""

import json
import pathlib
import re
import sys

ROOT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[1])
ONLY = set(sys.argv[2:])
SUFFIXES = {'.cpp', '.hpp', '.h', '.py', '.js'}

# Kênh cấu hình cũ: không module nào còn dùng sau khi chuyển.
COMMON = [
    (r'\bPolicyValues\b', 'còn dùng PolicyValues'),
    (r'policy_values\.hpp', 'còn include bản chép policy_values.hpp'),
    (r'"resources_dir"|policy\.txt|"hunt-policy"|"npc-probe"|"movement-recovery"', 'còn đọc policy.txt/file ngưỡng'),
    (r'\bBehavior::(from|valid|known|hint)\b|contracts::Behavior\b|struct Behavior\b', 'còn dùng Behavior cứng'),
]

# Hằng số hành vi đã kiểm kê (config/README.md, mục "Kiểm kê"), theo module.
SPECIFIC = {
    'libs/gametypes': [
        (r'using PolicyValues', 'ports.hpp còn khai báo PolicyValues'),
        (r'inline std::vector<std::string> enabled_activities', 'activity.hpp còn đọc bật/tắt từ map settings'),
    ],
    'src/worker': [(r'enabled_activities\(', 'worker còn dựng danh sách hoạt động từ settings')],
    'src/worker_app.cpp': [(r'KTM_BOT_MAIN_QUEST_DIR', 'gốc còn đọc thư mục policy của đường cũ')],
    'src/persistence': [(r'"activity_order"|"main_quest"', 'bảng settings còn nhận khóa hành vi')],
    'src/manager': [(r'behavior\.hpp|activity_order', 'manager còn kiểm khóa hành vi theo Behavior')],
    'src/gameplay': [(r'now_ms\s*\+\s*1000\b', 'brain: nhịp chọn hoạt động 1000 viết cứng (activity_check_ms)')],
    'src/gameplay/survival': [
        (r'\bsafe_map\s*\(', 'survival: loại map ngồi hồi viết cứng (sit_map_types)'),
        (r'supply_backoff_ms\s*=', 'survival: chờ mua lại 60000 viết cứng (supply_retry_ms)'),
        (r'held\s*==\s*0', 'survival: chỉ mua bình khi hết viết cứng (potion_min)'),
    ],
    'src/gameplay/combat': [
        (r'attempts_\s*>=\s*\d', 'hunter: trần thao tác 1024 viết cứng (hunt_max_actions)'),
        (r'monster\s*,\s*\d{3,}\s*\)', 'hunter: bán kính tìm quái 6000 viết cứng (hunt_target_radius)'),
    ],
    'src/gameplay/build': [
        (r'role_\s*%\s*n', 'builder: chọn nhánh theo role_id viết cứng (build_branch_auto)'),
    ],
    'src/gameplay/movement': [
        (r'danger_margin\s*=\s*\d|max_travel_price\s*=\s*\d|bool travel\s*=\s*(true|false)',
         'RouteRules còn giá trị mặc định trong code (route_*)'),
    ],
    'scripts/dashboard': [(r"'default'\s*:", 'dashboard còn bảng mặc định riêng (SPEC)')],
}

MODULES = ['libs/gametypes', 'src/worker', 'src/worker_app.cpp', 'src/persistence', 'src/manager', 'src/gameplay',
           'src/gameplay/quest', 'src/gameplay/combat', 'src/gameplay/movement', 'src/gameplay/survival',
           'src/gameplay/economy', 'src/gameplay/loot', 'src/gameplay/build', 'src/gameplay/activities',
           'src/gameplay/social', 'scripts/dashboard']


def schema_keys():
    schema = json.loads((ROOT / 'config/behavior.schema.json').read_text(encoding='utf-8'))
    return list(schema['properties'])


def files(module):
    path = ROOT / module
    if path.is_file():
        return [path]
    if not path.exists():
        return []
    children = {ROOT / m for m in MODULES if m != module and m.startswith(module + '/')}
    out = []
    for f in sorted(path.rglob('*')):
        if f.suffix not in SUFFIXES or 'tests' in f.relative_to(path).parts:
            continue
        if any(c == f or c in f.parents for c in children):
            continue   # module con có dòng riêng trong bảng
        out.append(f)
    return out


def main():
    keys = schema_keys()
    # Khóa của schema đọc kèm giá trị dự phòng: get("loot_radius",1200,...), integer(values,"sell_free_slots",5).
    fallback = re.compile(r'"(' + '|'.join(map(re.escape, keys)) + r')"\s*,\s*(-?\d|"|\{|true|false)')
    failed = 0
    rows = []
    for module in MODULES:
        if ONLY and module not in ONLY:
            continue
        patterns = COMMON + SPECIFIC.get(module, [])
        hits = []
        for f in files(module):
            for n, line in enumerate(f.read_text(encoding='utf-8', errors='replace').splitlines(), 1):
                line = re.sub(r'\s(//|#).*$', '', line)   # bỏ chú thích cuối dòng
                if line.lstrip().startswith(('//', '#', '*', '"""')):
                    continue   # dòng chú thích nhắc tên khóa không phải hằng số trong code
                for pattern, why in patterns:
                    if re.search(pattern, line):
                        hits.append(f'{f.relative_to(ROOT)}:{n}: {why}')
                m = fallback.search(line)
                if m:
                    hits.append(f'{f.relative_to(ROOT)}:{n}: khóa {m.group(1)} có giá trị dự phòng trong code')
        rows.append((module, hits))
        failed += bool(hits)
    for module, hits in rows:
        print(f'{"PASS" if not hits else "FAIL"} {module} ({len(hits)})')
        for h in hits[:40]:
            print('   ', h)
        if len(hits) > 40:
            print(f'    ... thêm {len(hits) - 40} dòng')
    print(f'behavior_hardcode: {len(rows) - failed}/{len(rows)} module đạt')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
