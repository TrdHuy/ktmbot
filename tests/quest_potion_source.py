"""Source-only ordinary HP/MP potion policy for the reviewed c0f5 server.

No role/database state is read or changed. Selection and budgets are explicit.
StateEffectID=0 means these potions have no live45015: the runtime requires the
exact own inventory decrement and an independent fresh own166 vital increase.
The latter has no causal item ID and does not prove an exact healing amount.
"""
from pathlib import Path
import hashlib
import json
import re
import xml.etree.ElementTree as ET


def require(value, message):
    if not value:
        raise RuntimeError(message)


def integer(value, label, minimum=0, maximum=2147483647):
    require(isinstance(value, str) and value.isascii() and value.isdecimal(),
            'invalid potion source '+label)
    result = int(value)
    require(minimum <= result <= maximum, 'out-of-range potion source '+label)
    return result


def selection(values, label):
    require(values and all(type(v) is int and 0 < v <= 2147483647 for v in values)
            and len(set(values)) == len(values), 'invalid explicit potion '+label)
    return sorted(values)


def catalog(path, tag, key):
    result = {}
    for row in ET.parse(path).iter(tag):
        id_ = integer(row.get(key), key, 1)
        require(id_ not in result, 'duplicate potion source '+tag)
        result[id_] = row
    return result


def potion_rules(bundle, server_source, allowed_items, map_ids, *, hp_percent,
                 mp_percent, max_uses, reply_ms):
    """Derive supported rules. Acquiring those items is outside this capability.

    The caller pins the reviewed server source/build; hashes of the actual
    source producers are included so this rule set cannot imply a different
    executable's behavior. A fresh observed bag remains mandatory at runtime.
    """
    allowed_items = selection(allowed_items, 'item selection')
    map_ids = selection(map_ids, 'map selection')
    for value in (hp_percent, mp_percent):
        require(type(value) is int and 0 <= value <= 99, 'invalid potion threshold')
    require(type(max_uses) is int and 1 <= max_uses <= 4294967295,
            'invalid explicit potion use budget')
    require(type(reply_ms) is int and 0 < reply_ms <= 9223372036854775807,
            'invalid explicit potion receipt deadline')
    resources = (Path(bundle)/'resources').resolve()
    config = resources/'Config/Config'
    server = Path(server_source).resolve()
    medicine = config/'KT_Item/Other/medicine.xml'
    skills = config/'KT_Skill/SkillData.xml'
    properties = config/'KT_Skill/PropertyDictionary.xml'
    maps = config/'KT_Map/MapConfig.xml'
    tasks = config/'KT_Task/SystemTasks.xml'
    source_paths = [medicine, skills, properties, maps, tasks]
    producer_names = [
        'GameServer/KiemThe/KTGlobal.cs',
        'GameServer/KiemThe/Core/Item/ItemManager.cs',
        'GameServer/KiemThe/Core/Buff/BuffTree_Buff.cs',
        'GameServer/KiemThe/Core/Buff/BuffTree.cs',
        'GameServer/KiemThe/Logic/Core/KTAttributesModifier.cs',
        'GameServer/KiemThe/Core/GameObject/GameObject_Events.cs',
        'GameServer/KiemThe/Network/KT_TCPHandler_NPCAndItem.cs',
        'GameServer/KiemThe/Network/KT_TCPHandler_RoleFightProperties.cs',
        'GameServer/KiemThe/Network/Data/Sprite/SpriteLifeChangeData.cs',
    ]
    producers = [server/name for name in producer_names]
    click = re.findall(r'public\s+const\s+long\s+ItemClickDelay\s*=\s*([0-9]+)\s*;',
                       producers[0].read_text(encoding='utf-8-sig'))
    require(len(click) == 1, 'missing/ambiguous server item-click floor')
    item_click_ms = integer(click[0], 'item-click floor', 1)

    all_items = catalog(medicine, 'ItemData', 'ItemID')
    all_skills = catalog(skills, 'Skill', 'ID')
    all_properties = list(ET.parse(properties).iter('Property'))
    effects = {'lifepotion_v': (0, '139', 'magic_lifepotion_v'),
               'manapotion_v': (1, '140', 'magic_manapotion_v')}
    recovery_symbols = set(effects) | {'lifegrow_v', 'managrow_v'}
    for symbol, (_, id_, name) in effects.items():
        rows = [r for r in all_properties if r.get('SymbolName') == symbol]
        require(len(rows) == 1 and rows[0].get('ID') == id_ and rows[0].get('Name') == name
                and rows[0].get('IsPercent') == 'false'
                and rows[0].get('Type', 'KMagicAttrib') == 'KMagicAttrib'
                and sum(r.get('ID') == id_ for r in all_properties) == 1,
                'unreviewed potion property definition')
    excluded_buffs = set()
    for item in all_items.values():
        if item.get('Genre') != '17':
            continue
        if any(p.get('MagicName') in recovery_symbols and integer(p.get('Value'), 'recovery') > 0
               for p in item.findall('MedicineProp')):
            excluded_buffs.add(integer(item.get('BuffID'), 'excluded recovery buff', 1))
    require(excluded_buffs, 'missing source recovery-buff exclusion set')

    exact_skill = {'Type': '0', 'TargetType': 'self', 'Properties': 'empty',
                   'StateEffectID': '0', 'IsDamageSkill': 'false', 'IsExpSkill': 'false',
                   'IsArua': 'false', 'IsUseRage': 'false', 'StartSkillID': '0',
                   'BulletSkillID': '0', 'FinishSkillID': '0', 'VanishSkillID': '0',
                   'MaxSkillLevel': '0', 'IsStateNoClearOnDead': 'false'}
    ids = [0, 0]
    reviewed = []
    for id_ in allowed_items:
        require(id_ in all_items, 'selected potion absent from source')
        item = all_items[id_]
        require(item.get('Genre') == '17' and item.get('ScriptID') == '-1'
                and item.get('DeductOnUse') == 'true', 'selected item is not ordinary medicine')
        props = item.findall('MedicineProp')
        require(len(props) == 1 and props[0].get('MagicName') in effects,
                'only single-resource ordinary HP/MP potions reviewed')
        prop = props[0]
        resource = effects[prop.get('MagicName')][0]
        require(ids[resource] == 0, 'only one explicitly selected potion per resource')
        ids[resource] = id_
        buff = integer(item.get('BuffID'), 'potion buff', 1)
        skill = all_skills.get(buff)
        require(skill is not None and all(skill.get(k) == v for k, v in exact_skill.items()),
                'unreviewed hidden potion buff semantics')
        ticks = integer(prop.get('Time'), 'duration ticks', 1, 2147483)
        duration = ticks*1000//18
        require(duration > 0, 'empty potion duration')
        reviewed.append({'item': id_, 'resource': resource, 'buff': buff,
                         'min_level': integer(item.get('ReqLevel'), 'minimum level'),
                         'per_tick': integer(prop.get('Value'), 'replenish value', 1),
                         'duration_ms': duration, 'item_click_ms': item_click_ms,
                         'consumed': 1, 'live_buff_receipt': False})
    thresholds = [hp_percent, mp_percent]
    require(all((1 <= thresholds[i] <= 99) if ids[i] else thresholds[i] == 0 for i in range(2)),
            'threshold must enable exactly the selected potion resources')

    all_maps = catalog(maps, 'Map', 'ID')
    map_root = (resources/'Config/MapConfig').resolve()
    permissions = []
    for map_id in map_ids:
        require(map_id in all_maps, 'potion map metadata missing')
        folder = (map_root/all_maps[map_id].get('MapCode', '')).resolve()
        require(folder.is_relative_to(map_root), 'potion map path escapes resources')
        setting = folder/'MapSetting.xml'
        source_paths.append(setting)
        flags = list(ET.parse(setting).iter('Item'))
        require(len(flags) == 1, 'missing/ambiguous potion map item permission')
        if flags[0].get('AllowUseItem') == 'true' and not flags[0].get('BanItems', ''):
            permissions.extend({'map': map_id, 'item': item} for item in allowed_items)
    require(all(any(row['item'] == id_ for row in permissions) for id_ in allowed_items),
            'no reviewed map permits a selected potion')

    # Informational natural acquisition, never an inventory grant or task change.
    acquisition = []
    for task in catalog(tasks, 'Task', 'ID').values():
        for reward in filter(None, task.get('Taskaward', '').split('#')):
            pieces = reward.split(',')
            if len(pieces) == 3 and pieces[0].isdecimal() and int(pieces[0]) in allowed_items:
                acquisition.append({'task': integer(task.get('ID'), 'reward task', 1),
                                    'item': int(pieces[0]), 'count': integer(pieces[1], 'reward count', 1),
                                    'binding': integer(pieces[2], 'reward binding', 0, 1)})
    hashes = {'resources/'+p.relative_to(resources).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in source_paths}
    hashes.update({'gameserver-source/'+p.relative_to(server).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                   for p in producers})
    manifest = ''.join(f'{sha}  {name}\n' for name, sha in sorted(hashes.items()))
    source_sha = hashlib.sha256(manifest.encode()).hexdigest()
    for row in reviewed:
        row['source_sha'] = source_sha
    return {'items': reviewed, 'ids': ids, 'thresholds': thresholds, 'max_uses': max_uses,
            'reply_ms': reply_ms, 'excluded_buffs': sorted(excluded_buffs),
            'permissions': permissions, 'maps': map_ids, 'sources': hashes,
            'source_sha': source_sha, 'natural_task_rewards': acquisition,
            'proof_scope': 'exact-instance consumption plus fresh own selected-vital increase; no causal item ID',
            'source_review_pin': 'c0f5a92badd433269465bfd04811f2927a934676'}


def write_potion_policy(directory, rules):
    rows = [f'config {rules["ids"][0]} {rules["thresholds"][0]} '
            f'{rules["ids"][1]} {rules["thresholds"][1]} {rules["max_uses"]} {rules["reply_ms"]}\n']
    rows.extend(f'buff {buff}\n' for buff in rules['excluded_buffs'])
    for rule in rules['items']:
        rows.append('item '+' '.join(str(rule[k]) for k in (
            'item', 'resource', 'buff', 'min_level', 'per_tick', 'duration_ms',
            'item_click_ms', 'source_sha'))+'\n')
    rows.extend(f'map {row["map"]} {row["item"]}\n' for row in rules['permissions'])
    directory = Path(directory)
    data = ''.join(rows).encode()
    (directory/'combat-potions.txt').write_bytes(data)
    (directory/'combat-potions.sha256').write_text(hashlib.sha256(data).hexdigest()+'\n')
    (directory/'combat-potions-source.json').write_text(json.dumps(rules, ensure_ascii=False, indent=2)+'\n')
