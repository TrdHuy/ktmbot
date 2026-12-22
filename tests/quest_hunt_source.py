"""Build the narrow basic-attack capability from pinned server XML, not actor IDs."""
import hashlib
from pathlib import Path
import xml.etree.ElementTree as ET
from quest_map_source import admits


def hunt_rules(bundle, folder, map_id, tasks):
    root = Path(bundle)/'resources/Config/Config'
    skill_path = root/'KT_Skill/SkillData.xml'
    props_path = root/'KT_Skill/SkillPropertiesLua.xml'
    mobs_path = root/'KT_Monster/Monsters.xml'
    spawns_path = folder/'Monsters.xml'
    settings_path = folder/'MapSetting.xml'
    flags = ET.parse(settings_path).getroot().find('Skill')
    if flags is None or flags.get('AllowUseSkill')!='true' or flags.get('AllowUseOffensiveSkill')!='true' or flags.get('BanSkills',''):
        return []
    # One physical single-target basic unarmed attack. No arbitrary skill curve,
    # mana cost, triggered skill, rage, teleport or buff in this capability.
    candidates=[]
    exact={'Type':'5','FactionID':'0','SubID':'0','WeaponLimit':'11','TargetType':'enemy','IsBasicWeaponSkill':'true',
           'IsMelee':'true','IsPhysical':'true','IsDamageSkill':'true','IsArua':'false','IsSkillNoTarget':'false',
           'IsUseRage':'false','StartSkillID':'0','BulletSkillID':'0','FinishSkillID':'0','VanishSkillID':'0',
           'MaxSkillLevel':'1','SkillCostType':'1','BulletCount':'1','IgnoreDistance':'false'}
    props={x.get('Name'):x for x in ET.parse(props_path).iter('Skill')}
    for s in ET.parse(skill_path).iter('Skill'):
        if any(s.get(k)!=v for k,v in exact.items()):continue
        curve=props.get(s.get('Properties'))
        if curve is None or len(curve)!=1 or curve[0].tag!='Symbol' or curve[0].get('Name')!='physicsenhance_p':continue
        values=list(curve.iter('SkillLevelValue'))
        if not values or any(v.get('Value')!='0' for v in values):continue
        if not 20<int(s.attrib['AttackRadius'])<=1000:continue
        candidates.append(s.attrib)
    if len(candidates)!=1:return []
    s=candidates[0]
    catalog={int(m.attrib['ID']):m.attrib for m in ET.parse(mobs_path).iter('Monster')}
    codes={int(t['TargetNPC']) for t in tasks if t.get('TargetType') in ('1','2') and int(t.get('TargetNum','0'))>0 and admits(bundle,int(t.get('TargetMapCode','0')),map_id)}
    sha=hashlib.sha256(b''.join(p.read_bytes() for p in (skill_path,props_path,mobs_path,spawns_path,settings_path))).hexdigest()
    rows=[]
    for m in ET.parse(spawns_path).iter('Monster'):
        code=int(m.attrib['Code']); template=catalog.get(code)
        if code not in codes or not template or template.get('MonsterType')!='0' or int(m.attrib['Num'])<=0:continue
        rows.append({'map':map_id,'skill':int(s['ID']),'monster':code,'range':int(s['AttackRadius']),
                     'min_level':int(s['RequireLevel']),'x':int(m.attrib['X']),'y':int(m.attrib['Y']),'sha':sha})
    return rows
