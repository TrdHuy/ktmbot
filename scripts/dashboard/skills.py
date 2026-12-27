"""Bảng kỹ năng của một bot (KiemTheMobile#340; README mục cùng tên).

Số liệu từ dòng `skills=STATE` của worker (định dạng ở src/gameplay/combat/AGENTS.md), tên và loại chiêu từ `SkillData.xml`.
Không có danh sách chiêu ở đây hay trong JS. Bốn khóa của bảng chỉ viết ở file này, trang nhận chúng qua `keys`.
"""
import re
import xml.etree.ElementTree as ET

KEYS = {'off': 'skill_off', 'priority': 'skill_priority', 'points': 'skill_points', 'bar': 'skill_bar'}
STATE = re.compile(r'skills=STATE faction=(\d+) route=(\d+) points=(-?\d+) rows=(\S*)')
ROW = re.compile(r'(\d+):(\d+):(\d+):(-?\d+):(\d+):([a-z]+)')


def state(text):
    """{faction, route, points, rows} của một dòng log; None khi không phải dòng này hoặc dòng bị cắt."""
    match = STATE.fullmatch(text.rstrip())
    if not match:
        return None
    rows = [ROW.fullmatch(part) for part in match[4].split(',') if part]
    if not all(rows):
        return None
    return {'faction': int(match[1]), 'route': int(match[2]), 'points': int(match[3]),
            'rows': [{'id': int(r[1]), 'level': int(r[2]), 'cap': int(r[3]), 'damage': int(r[4]) if int(r[4]) >= 0 else None,
                      'hits': int(r[5]), 'state': r[6]} for r in rows]}


def kind(tag):
    """Loại chiêu, cùng cách phân của attack_skills và support_skills (src/gameplay/combat/skills.cpp)."""
    is_true = lambda name: (tag.get(name) or '').lower() == 'true'
    if tag.get('Type') == '3':
        return 'passive'
    if is_true('IsDamageSkill') and tag.get('TargetType') == 'enemy' and not is_true('IsArua'):
        return 'attack'
    if tag.get('TargetType') == 'self' and not is_true('IsDamageSkill'):
        return 'aura' if is_true('IsArua') else 'support'
    return 'other'


def catalog(path):
    """{mã: {name, kind, require, max}} từ SkillData.xml; rỗng khi không có file."""
    number = lambda text: int(text) if (text or '').isdigit() else None
    try:
        return {int(t.get('ID')): {'name': (t.get('Name') or '').strip(), 'kind': kind(t), 'require': number(t.get('RequireLevel')),
                                   'max': number(t.get('MaxSkillLevel'))}
                for t in ET.parse(path).iter('Skill') if (t.get('ID') or '').isdigit()} if path else {}
    except (OSError, ET.ParseError):
        return {}


def factions(path):
    """{mã phái: {name, routes: {mã nhánh: tên}}} từ Faction.xml; rỗng khi không có file."""
    try:
        return {int(f.get('ID')): {'name': f.get('Name') or '', 'routes': {int(r.get('ID')): r.get('Name') or '' for r in f.iter('Sub')}}
                for f in ET.parse(path).iter('Faction')} if path else {}
    except (OSError, ET.ParseError, TypeError, ValueError):
        return {}


def panel(found, skills, schools, form):
    """Dữ liệu bảng cho /api/bot. found: kết quả Source.skills. Chiêu không có trong SkillData.xml thì hiện mã, loại chưa rõ (None)."""
    props = {row['key'] for group in (form or {}).get('groups', []) for row in group['rows']}
    names = {}
    if form:   # chiêu đang ghim hay đặt điểm mà không có trong bảng (vd. của phái khác) cũng cần tên
        for key in KEYS.values():
            for text in (form['values'].get(key) or {}).get('value') or []:
                code = str(text).split(':')[1 if key == KEYS['bar'] and ':' in str(text) else 0]
                if code.isdigit() and int(code) in skills:
                    names[code] = skills[int(code)]['name']
    out = {'keys': KEYS if set(KEYS.values()) <= props else None, 'names': names, 'at': None, 'rows': []}
    if not found:
        return out
    school = schools.get(found['faction'], {})
    unknown = {'name': '', 'kind': None, 'require': None, 'max': None}
    return {**out, 'at': found['at'], 'faction': found['faction'], 'route': found['route'], 'points': found['points'],
            'faction_name': school.get('name', ''), 'route_name': school.get('routes', {}).get(found['route'], ''),
            'rows': [{**skills.get(row['id'], unknown), **row, 'name': skills.get(row['id'], unknown)['name'] or f'Chiêu {row["id"]}'}
                     for row in found['rows']]}
