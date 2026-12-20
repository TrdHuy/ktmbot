"""QA policy from ordinary monster drops and the actual server item registry.

Reviewed against GameServer c0f5a92 ItemManager.Initialize/LoadItemFromPath/
KD_ISEQUIP and ItemDropManager.GetDropItem/CreateGoodDataFromItemData.
The selection is explicit; no database, actor or observed bag is an input.
The normal solo path emits one unenhanced item per selected profile row.
Quest grants, money grants, other players' packs and special drops are not
ground-loot proof. Picking a scripted item does not authorize using it.
"""
from pathlib import Path
import hashlib
import xml.etree.ElementTree as ET


ITEM_FILES = tuple('KT_Item/BasicItem/' + name + '.xml' for name in (
    'amulet', 'armor', 'belt', 'book', 'boots', 'chop', 'cuff', 'helm', 'horse',
    'mantle', 'meleeweapon', 'necklace', 'pendant', 'rangeweapon', 'ring',
    'signet', 'zhen')) + tuple('KT_Item/Crafting/' + name + '.xml' for name in (
    'amulet', 'armor', 'belt', 'boots', 'cuff', 'helm', 'meleeweapon',
    'necklace', 'pendant', 'rangeweapon', 'ring')) + (
    'KT_Item/SetItem/greenequip.xml', 'KT_Item/Other/medicine.xml',
    'KT_Item/Other/scriptitem.xml', 'KT_Item/Other/stuffitem.xml',
    'KT_Item/Other/taskquest.xml')


def require(value, message):
    if not value:
        raise RuntimeError(message)


def integer(value, label, minimum=0, maximum=2147483647):
    require(isinstance(value, str) and value.isascii() and value.isdecimal(),
            'invalid ground-loot source ' + label)
    result = int(value)
    require(minimum <= result <= maximum, 'out-of-range ground-loot ' + label)
    return result


def loot_rules(bundle, selections):
    """Return reviewed item catalog and map/monster permissions for QA.

    ItemManager loads these 33 files, not TotalItem, old *_ files or backups.
    MapDropProfile uses its first matching MonsterID, including when later
    duplicates differ. Explicit override drops require their own review.
    """
    require(selections and len(selections) <= 64, 'explicit loot selections required')
    require(all(isinstance(pair, (tuple, list)) and len(pair) == 2 and
                all(type(v) is int and 0 < v <= 2147483647 for v in pair)
                for pair in selections), 'invalid explicit loot map/monster selection')
    selected = sorted(tuple(pair) for pair in selections)
    require(len(set(selected)) == len(selected), 'duplicate loot selection')
    resources = (Path(bundle) / 'resources').resolve()
    config = resources / 'Config/Config'
    sources = [config / name for name in ITEM_FILES]
    catalog = {}
    for path in sources:
        for row in ET.parse(path).iter('ItemData'):
            item = integer(row.get('ItemID'), 'item ID', 1)
            require(item not in catalog, 'duplicate active item registry ID')
            catalog[item] = row
    fixed = ['KT_Drop/MapDropProfile.xml', 'KT_Drop/DropBuild.xml',
             'KT_Drop/MonsterDropRate.xml', 'KT_Monster/Monsters.xml',
             'KT_Map/MapConfig.xml']
    sources.extend(config / name for name in fixed)
    mapping, profiles, overrides, monsters, maps = [ET.parse(config / name)
                                                   for name in fixed]
    monster_catalog, map_catalog = {}, {}
    for row in monsters.iter('Monster'):
        key = integer(row.get('ID'), 'monster ID', 1)
        require(key not in monster_catalog, 'duplicate source monster ID')
        monster_catalog[key] = row
    for row in maps.iter('Map'):
        key = integer(row.get('ID'), 'map ID', 1)
        require(key not in map_catalog, 'duplicate source map ID')
        map_catalog[key] = row
    selected_items = set()
    permissions = []
    normal_profiles = []
    map_root = (resources / 'Config/MapConfig').resolve()
    for map_id, monster in selected:
        template = monster_catalog.get(monster)
        require(template is not None and template.get('MonsterType') == '0',
                'loot selection must use a normal source monster')
        require(map_id in map_catalog, 'loot map metadata missing')
        folder = (map_root / map_catalog[map_id].attrib['MapCode']).resolve()
        require(folder.is_relative_to(map_root), 'loot map path escapes resources')
        spawn_path, settings_path = folder / 'Monsters.xml', folder / 'MapSetting.xml'
        sources.extend((spawn_path, settings_path))
        base = list(ET.parse(settings_path).iter('Base'))
        require(len(base) == 1 and base[0].get('IsCopyScene') == 'false',
                'ordinary loot requires a reviewed overworld map')
        spawns = [row for row in ET.parse(spawn_path).iter('Monster')
                  if integer(row.get('Code'), 'spawn code', 1) == monster]
        require(any(integer(row.get('Num'), 'spawn count') > 0 for row in spawns),
                'selected monster has no natural spawn on selected map')
        require(not any(integer(row.get('MonsterID'), 'override monster', 1) == monster
                        for row in overrides.iter('DropInfo')),
                'special monster drop override requires separate review')
        entry = next((row for row in mapping.iter('MapDropInfo')
                      if integer(row.get('MonsterID'), 'profile monster', 1) == monster), None)
        require(entry is not None and entry.get('DropProfile'), 'normal drop profile missing')
        profile = entry.get('DropProfile')
        rows = [row for row in profiles.iter('DropProfile')
                if row.get('DropProfileID') == profile]
        require(rows, 'referenced ordinary drop profile is empty')
        allowed = set()
        for row in rows:
            item = integer(row.get('ItemID'), 'drop item')
            rate = integer(row.get('Rate'), 'drop weight')
            money = integer(row.get('Money'), 'drop silver')
            bound = integer(row.get('BindMoney'), 'drop bound silver')
            require(not (item and (money or bound)), 'combined money/item row needs review')
            if not item or not rate:
                continue
            require(item in catalog, 'drop item absent from active server registry')
            # Random property/series values remain observed evidence. They are
            # not predicted from the item ID or equated with a quest reward.
            allowed.add(item)
        require(allowed, 'selected normal monster has no enabled item outcome')
        selected_items.update(allowed)
        permissions.extend({'map': map_id, 'monster': monster, 'item': item,
                            'profile': profile} for item in sorted(allowed))
        normal_profiles.append({'map': map_id, 'monster': monster, 'profile': profile,
                                'items': sorted(allowed), 'max_items_per_kill': 1})
    hashes = {p.relative_to(resources).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in sorted(set(sources))}
    manifest = ''.join(f'{sha}  {path}\n' for path, sha in sorted(hashes.items()))
    source_sha = hashlib.sha256(manifest.encode()).hexdigest()
    items = []
    for item in sorted(selected_items):
        row = catalog[item]
        genre = integer(row.get('Genre'), 'item genre', 1)
        stack = integer(row.get('Stack'), 'item stack', 1)
        equipment = 1 <= genre <= 4  # KE_ITEM_GENRE and KD_ISEQUIP, pinned source.
        require(not equipment or stack == 1, 'stackable equipment requires review')
        items.append({'item': item, 'equipment': equipment, 'max_stack': stack,
                      'source_sha': source_sha})
    return {'selections': [list(pair) for pair in selected], 'items': items,
            'permissions': permissions, 'profiles': normal_profiles,
            'sources': hashes, 'source_sha': source_sha}


def write_loot_policy(directory, rules, *, radius=1200, reply_ms=15000,
                      request_gap_ms=750, max_requests=128):
    require(all(type(v) is int for v in (radius, reply_ms, request_gap_ms, max_requests))
            and 0 < radius <= 6000 and 1000 <= reply_ms <= 60000
            and 700 <= request_gap_ms <= 60000 and 0 < max_requests <= 1024,
            'invalid bounded ground-loot policy')
    require(rules['items'] and rules['permissions'], 'empty ground-loot source policy')
    # All reviewed equipment (including zero-star) and ordinary items; crystal
    # classification is deliberately disabled in this normal-item slice.
    rows = [f'limit {radius} {reply_ms} {request_gap_ms} {max_requests}\n',
            'filter 0 0 1 -1 1\n']
    rows.extend(f'item {r["item"]} {int(r["equipment"])} {r["max_stack"]} {r["source_sha"]}\n'
                for r in rules['items'])
    pairs = sorted({(r['map'], r['item']) for r in rules['permissions']})
    rows.extend(f'map {map_id} {item}\n' for map_id, item in pairs)
    data = ''.join(rows).encode()
    directory = Path(directory)
    (directory / 'ground-loot.txt').write_bytes(data)
    (directory / 'ground-loot.sha256').write_text(hashlib.sha256(data).hexdigest() + '\n')
