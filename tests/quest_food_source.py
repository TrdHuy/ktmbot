"""Reviewed ordinary food metadata for the explicit, isolated QA policy.

GameServer c0f5a92 ItemManager.UseItem creates level-1 custom-property buffs
from MedicineProp, uses the first Time * 1000 / 18, and deducts exactly one
when DeductOnUse is true. It does not make a successful AddBuff a condition
of that deduction. The runtime must therefore require an absent food buff
before sending, then both a fresh own buff and the exact bag decrement.
No role state or database observation is an input to these source rules.
"""
from pathlib import Path
import hashlib
import xml.etree.ElementTree as ET


def require(value, message):
    if not value:
        raise RuntimeError(message)


def _integer(value, label, minimum=0, maximum=2147483647):
    require(isinstance(value, str) and value.isascii() and value.isdecimal(),
            'invalid food source '+label)
    number = int(value)
    require(minimum <= number <= maximum, 'out-of-range food source '+label)
    return number


def _selection(values, label):
    require(values and all(type(x) is int and 0 < x <= 2147483647 for x in values)
            and len(set(values)) == len(values), 'invalid explicit food '+label)
    return sorted(values)


def food_rules(bundle, allowed_items, map_ids):
    """Derive permitted foods and the complete food-buff exclusion set.

    Selection is explicit; discovering a food in source never enables it.
    Missing/ambiguous or unreviewed semantics fail closed. A banned/unknown
    map item permission produces no permission pair for that map.
    """
    allowed_items = _selection(allowed_items, 'item selection')
    map_ids = _selection(map_ids, 'map selection')
    resources = (Path(bundle)/'resources').resolve()
    config = resources/'Config/Config'
    medicine = config/'KT_Item/Other/medicine.xml'
    skills = config/'KT_Skill/SkillData.xml'
    properties = config/'KT_Skill/PropertyDictionary.xml'
    maps = config/'KT_Map/MapConfig.xml'
    sources = [medicine, skills, properties, maps]
    entries = list(ET.parse(medicine).iter('ItemData'))
    catalog = {}
    for entry in entries:
        item = _integer(entry.get('ItemID'), 'item ID', 1)
        require(item not in catalog, 'duplicate food source item ID')
        catalog[item] = entry

    growth = {'lifegrow_v': ('190', 'magic_lifegrow_v'),
              'managrow_v': ('191', 'magic_managrow_v')}
    definitions = list(ET.parse(properties).iter('Property'))
    for symbol, (id_, name) in growth.items():
        matches = [x for x in definitions if x.get('SymbolName') == symbol]
        require(len(matches) == 1 and matches[0].get('ID') == id_ and
                matches[0].get('Name') == name and matches[0].get('IsPercent') == 'false' and
                matches[0].get('Type', 'KMagicAttrib') == 'KMagicAttrib' and
                sum(x.get('ID') == id_ for x in definitions) == 1,
                'unreviewed food property definition')
    skill_catalog = {}
    for entry in ET.parse(skills).iter('Skill'):
        id_ = _integer(entry.get('ID'), 'buff skill ID', 1)
        require(id_ not in skill_catalog, 'duplicate food buff skill ID')
        skill_catalog[id_] = entry
    # DetailType alone is not food classification: potions share those values.
    # Include every positive-growth food, even ones not permitted for use.
    food_catalog = {}
    for item, entry in catalog.items():
        props = entry.findall('MedicineProp')
        if entry.get('Genre') == '17' and any(
                p.get('MagicName') in growth and _integer(p.get('Value'), 'growth') > 0
                for p in props):
            food_catalog[item] = _integer(entry.get('BuffID'), 'food buff ID', 1)
    buffs = sorted(set(food_catalog.values()))
    require(buffs, 'missing complete source food-buff set')

    reviewed = []
    exact_skill = {'Type': '0', 'TargetType': 'self', 'Properties': 'empty',
                   'IsDamageSkill': 'false', 'IsExpSkill': 'false', 'IsArua': 'false',
                   'IsUseRage': 'false', 'StartSkillID': '0', 'BulletSkillID': '0',
                   'FinishSkillID': '0', 'VanishSkillID': '0', 'MaxSkillLevel': '0'}
    for item in allowed_items:
        require(item in food_catalog, 'explicit item is not reviewed ordinary food')
        entry = catalog[item]
        buff = food_catalog[item]
        require(entry.get('ScriptID') == '-1' and entry.get('DeductOnUse') == 'true',
                'food requires ordinary upfront consumption')
        skill = skill_catalog.get(buff)
        require(skill is not None and all(skill.get(k) == v for k, v in exact_skill.items()),
                'unreviewed food buff skill semantics')
        props = entry.findall('MedicineProp')
        require(1 <= len(props) <= 2 and len({x.get('MagicName') for x in props}) == len(props)
                and all(x.get('MagicName') in growth for x in props),
                'unreviewed food medicine properties')
        # C# int multiplication precedes division; do not silently turn
        # an overflowing duration into a long-duration supported food.
        ticks = _integer(props[0].get('Time'), 'duration ticks', 1, 2147483)
        require(all(_integer(x.get('Time'), 'duration ticks', 1) == ticks for x in props),
                'inconsistent food property duration')
        values = {x.get('MagicName'): _integer(x.get('Value'), 'growth') for x in props}
        require(any(values.values()), 'food has no positive regeneration')
        reviewed.append({'item': item, 'buff': buff, 'buff_level': 1,
                         'min_level': _integer(entry.get('ReqLevel'), 'minimum level'),
                         'life_growth': values.get('lifegrow_v', 0),
                         'mana_growth': values.get('managrow_v', 0),
                         'duration_ms': ticks * 1000 // 18, 'consumed': 1})

    map_catalog = {}
    for entry in ET.parse(maps).iter('Map'):
        id_ = _integer(entry.get('ID'), 'map ID', 1)
        require(id_ not in map_catalog, 'duplicate source map ID')
        map_catalog[id_] = entry
    permissions = []
    map_root = (resources/'Config/MapConfig').resolve()
    for map_id in map_ids:
        require(map_id in map_catalog, 'food map metadata missing')
        folder = (map_root/map_catalog[map_id].attrib['MapCode']).resolve()
        require(folder.is_relative_to(map_root), 'food map path escapes resources')
        settings = folder/'MapSetting.xml'
        sources.append(settings)
        flags = list(ET.parse(settings).iter('Item'))
        require(len(flags) == 1, 'missing/ambiguous food map item permissions')
        if flags[0].get('AllowUseItem') == 'true' and not flags[0].get('BanItems', ''):
            permissions.extend({'map': map_id, 'item': item} for item in allowed_items)
    require(all(any(x['item'] == item for x in permissions) for item in allowed_items),
            'no reviewed map permits an explicitly selected food')
    hashes = {p.relative_to(resources).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in sources}
    manifest = ''.join(f'{value}  {path}\n' for path, value in sorted(hashes.items()))
    source_sha = hashlib.sha256(manifest.encode()).hexdigest()
    for row in reviewed:
        row['source_sha'] = source_sha
    return {'allowed_items': allowed_items, 'maps': map_ids, 'buffs': buffs,
            'items': reviewed, 'permissions': permissions, 'sources': hashes,
            'source_sha': source_sha}


def write_food_policy(directory, rules):
    rows = [f'buff {buff}\n' for buff in rules['buffs']]
    for row in rules['items']:
        rows.append('item ' + ' '.join(str(row[k]) for k in (
            'item', 'buff', 'buff_level', 'min_level', 'life_growth', 'mana_growth',
            'duration_ms', 'source_sha')) + '\n')
    rows.extend(f'map {row["map"]} {row["item"]}\n' for row in rules['permissions'])
    data = ''.join(rows).encode()
    directory = Path(directory)
    (directory/'hunt-food.txt').write_bytes(data)
    (directory/'hunt-food.sha256').write_text(hashlib.sha256(data).hexdigest()+'\n')
