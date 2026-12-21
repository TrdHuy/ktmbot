"""Đối soát độc lập, thuần Python, cho phái, nhánh, điểm và cấp kỹ năng trong GameDB.

Module này chỉ so sánh hai ảnh chụp (trước và sau) với luật lấy từ source GameServer và
cấu hình bundle; không mở kết nối, không đọc DB, không nhận mật khẩu. Ảnh chụp do harness
lấy bằng truy vấn SELECT (xem SNAPSHOT_SQL) trên bản sao QA sau khi worker đã dừng.

Dẫn chứng luật (GameServer, nhánh pin trong ktmbot-gs):
  * Vào phái: KiemThe/Logic/Player/PlayerManager.cs JoinFaction -> KPlayerFaction.ChangeFaction ->
    ProcessFactionRouteChange: route về 0, xóa kỹ năng phái cũ, thêm MỌI kỹ năng của mọi nhánh trong
    phái mới ở cấp 0 (KFaction.GetFactionSkills -> SkillTree_Skill.AddSkills, bỏ kỹ năng không có
    trong SkillData). Lưu t_roles.occupation / sub_id qua CMD_DB_EXECUTECHANGEOCCUPATION
    (GameDBServer DBWriter.UpdateRoleFactionAndRoute) và t_skills qua CMD_DB_ADDSKILL.
  * Giới tính: Faction.xml thuộc tính Gender (-1: không giới hạn), KFaction.nSexLimit.
  * Cộng điểm: KT_TCPHandler_Skill.cs ResponseDistributeSkillPoints: kỹ năng phải thuộc nhánh, cộng
    tối đa min(MaxSkillLevel, cấp - RequireLevel + 1); nhánh được gán khi route == 0.
    Mỗi kỹ năng ghi t_skills.skilllevel (CMD_DB_UPSKILLINFO, DBWriter.UpdateSkillInfo).
  * Điểm kỹ năng còn lại = tổng SkillRemainPoint (RoleLevelUpAttributes.xml) tới cấp hiện tại
    + điểm thưởng - tổng cấp đã cộng của kỹ năng IsCanAddPoint (KPlayer_Events.RefreshSkillPoints).
    Nếu âm, server tự tẩy nhánh và cấp kỹ năng: oracle coi là lỗi.
"""
from pathlib import Path
import xml.etree.ElementTree as ET

SNAPSHOT_SQL = {
    'role': 'SELECT rid,level,occupation,sub_id FROM t_roles WHERE rid={role}',
    'skills': 'SELECT skillid,skilllevel FROM t_skills WHERE rid={role} ORDER BY skillid',
}


def require(value, message):
    if not value:
        raise RuntimeError(message)


def parse_snapshot(role_rows, skill_rows, role):
    """Chuyển kết quả SELECT (danh sách chuỗi) thành ảnh chụp đã kiểm tra kiểu."""
    require(type(role) is int and role > 0, 'invalid role ID')
    require(len(role_rows) == 1 and len(role_rows[0]) == 4, 'QA role missing or ambiguous')
    rid, level, faction, route = (int(x) for x in role_rows[0])
    require(rid == role, 'QA role identity mismatch')
    require(level > 0 and faction >= 0 and route >= 0, 'invalid role row')
    skills = {}
    for row in skill_rows:
        require(len(row) == 2, 'invalid skill row')
        skill, value = int(row[0]), int(row[1])
        require(skill > 0 and value >= 0, 'invalid skill values')
        require(skill not in skills, 'duplicate skill row')
        skills[skill] = value
    return {'role': role, 'level': level, 'faction': faction, 'route': route, 'skills': skills}


def faction_catalog(bundle):
    """{faction: {'gender': int, 'routes': {route: [skill ids]}}} từ Config/KT_Faction/Faction.xml."""
    root = ET.parse(Path(bundle)/'resources/Config/Config/KT_Faction/Faction.xml').getroot()
    out = {}
    for f in root.iter('Faction'):
        fid = int(f.get('ID'))
        require(fid not in out, 'duplicate faction')
        routes = {}
        for sub in f.iter('Sub'):
            rid = int(sub.get('ID'))
            require(rid > 0 and rid not in routes, 'invalid or duplicate route')
            routes[rid] = [int(s.get('ID')) for s in sub.iter('Skill')]
        out[fid] = {'gender': int(f.get('Gender')), 'routes': routes}
    require(out, 'empty faction catalog')
    return out


def skill_rules(bundle):
    """{skill: {'require', 'max', 'addable'}} từ KT_Skill/SkillData.xml, chỉ đúng các thuộc tính server dùng."""
    root = ET.parse(Path(bundle)/'resources/Config/Config/KT_Skill/SkillData.xml').getroot()
    out = {}
    for s in root.iter('Skill'):
        sid = int(s.get('ID'))
        require(sid not in out, 'duplicate skill')
        out[sid] = {'require': int(s.get('RequireLevel')), 'max': int(s.get('MaxSkillLevel')),
                    'addable': s.get('IsCanAddPoint') == 'true' and int(s.get('MaxSkillLevel')) > 0}
    require(out, 'empty skill data')
    return out


def base_skill_points(bundle, level):
    """Tổng SkillRemainPoint tới `level` (KPlayerSetting.GetLevelFightSkillPoint)."""
    root = ET.parse(Path(bundle)/'resources/Config/Config/KT_Setting/RoleLevelUpAttributes.xml').getroot()
    return sum(int(a.get('SkillRemainPoint')) for a in root.iter('Attribute') if int(a.get('Level')) <= level)


def spent_points(skills, rules):
    return sum(v for k, v in skills.items() if rules.get(k, {}).get('addable'))


def remaining_points(bundle, snapshot, rules, bonus=0):
    """Điểm kỹ năng chưa dùng theo công thức server. `bonus` là điểm thưởng từ Lua; không có trong
    t_roles nên harness phải cung cấp (mặc định 0, chưa rõ nguồn lưu)."""
    return base_skill_points(bundle, snapshot['level']) + bonus - spent_points(snapshot['skills'], rules)


def expected_join(catalog, before, faction, sex=None, known_skills=None):
    """Trạng thái mong đợi sau khi vào phái `faction` từ phái 0."""
    require(before['faction'] == 0, 'join expects a role without faction (Lua rejects members)')
    require(faction in catalog and faction > 0, 'faction absent from Faction.xml')
    limit = catalog[faction]['gender']
    if limit != -1:
        require(sex is not None and sex == limit, 'gender not allowed by Faction.xml')
    skills = dict(before['skills'])
    for route_skills in catalog[faction]['routes'].values():
        for sid in route_skills:
            if known_skills is None or sid in known_skills:
                skills.setdefault(sid, 0)
    return {'role': before['role'], 'level': before['level'], 'faction': faction, 'route': 0, 'skills': skills}


def expected_allocation(bundle, catalog, rules, before, branch, additions, bonus=0):
    """Trạng thái mong đợi sau một lần cộng điểm {skill: số cấp thêm}. Từ chối mọi yêu cầu mà server
    sẽ đóng kết nối (kỹ năng ngoài nhánh, vượt trần cấp) hoặc tự tẩy (vượt tổng điểm)."""
    faction = before['faction']
    require(faction in catalog and faction > 0, 'role has no faction')
    require(branch in catalog[faction]['routes'], 'branch absent from faction')
    require(before['route'] in (0, branch), 'branch respec is not an allocation')
    require(additions and all(type(v) is int and v > 0 for v in additions.values()), 'empty or non-positive additions')
    skills = dict(before['skills'])
    for sid, delta in additions.items():
        require(sid in catalog[faction]['routes'][branch], f'skill {sid} is not in the branch')
        require(sid in skills and rules.get(sid, {}).get('addable'), f'skill {sid} cannot receive points')
        rule = rules[sid]
        cap = min(rule['max'], before['level']-rule['require']+1)
        require(skills[sid]+delta <= cap, f'skill {sid} exceeds level cap {cap}')
        skills[sid] += delta
    left = remaining_points(bundle, {'level': before['level'], 'skills': skills}, rules, bonus)
    require(left >= 0, 'allocation exceeds available points (server would reset the build)')
    return {'role': before['role'], 'level': before['level'], 'faction': faction, 'route': branch,
            'skills': skills, 'points_left': left}


def compare(expected, actual, *, allow_level_up=False):
    """Đối chiếu ảnh chụp sau với mong đợi; nêu rõ mọi sai lệch."""
    require(expected['role'] == actual['role'], 'different role')
    problems = []
    for key in ('faction', 'route'):
        if expected[key] != actual[key]:
            problems.append(f'{key}: expected {expected[key]} got {actual[key]}')
    if not allow_level_up and expected['level'] != actual['level']:
        problems.append(f"level: expected {expected['level']} got {actual['level']}")
    for sid in sorted(set(expected['skills']) | set(actual['skills'])):
        e, a = expected['skills'].get(sid), actual['skills'].get(sid)
        if e != a:
            problems.append(f'skill {sid}: expected {e} got {a}')
    require(not problems, '; '.join(problems))


def verify_join(before, after, catalog, faction, sex=None, known_skills=None):
    compare(expected_join(catalog, before, faction, sex, known_skills), after)


def verify_allocation(bundle, before, after, branch, additions, bonus=0):
    catalog, rules = faction_catalog(bundle), skill_rules(bundle)
    expected = expected_allocation(bundle, catalog, rules, before, branch, additions, bonus)
    compare(expected, after)
    left = remaining_points(bundle, after, rules, bonus)
    require(left == expected['points_left'], f"points: expected {expected['points_left']} got {left}")
    return left
