"""Source-qualified ordinary town revival and sitting for isolated QA.

Selection and thresholds are explicit. The worker receives only a bounded
policy, never GameDB access or a guessed instance identifier. Reviewed C#
bytes are pinned before interpreting their constants/config selectors; new
server behavior requires a new review. A map flag alone is insufficient:
the copy-scene factories can also instantiate ordinary maps.
"""
import hashlib
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET


REVIEW = json.loads(Path(__file__).with_name('recovery-source-review.json').read_text())
REVIEWED_SERVER_SHA256 = REVIEW['files']

# These are the selectors used by the pinned constructors/loaders, not a
# list of runtime map IDs. The actual IDs are read from this run's bundle.
COPY_CONFIGS = {
    'KT_CopyScenes/MiJing.xml': (('MapInfo',), 'ID'),
    'KT_CopyScenes/YouLong.xml': (('Map',), 'ID'),
    'KT_CopyScenes/XoYo.xml': (('Map',), 'ID'),
    'KT_CopyScenes/FamilyFuBen.xml': (('Map',), 'MapID'),
    'KT_CopyScenes/MilitaryCamp.xml': (
        ('FootHills/Config', 'MountainPeak/Config', 'RoyalTomb/Config'), 'MapID'),
    'KT_GameEvents/TeamBattle.xml': (('Battle/Config',), 'MapID'),
}


def require(value, message):
    if not value:
        raise RuntimeError(message)


def _int(value, label, minimum=0, maximum=2147483647):
    require(isinstance(value, str) and value.isascii() and value.isdecimal(),
            'invalid recovery source ' + label)
    n = int(value)
    require(minimum <= n <= maximum, 'out-of-range recovery source ' + label)
    return n


def _policy_int(value, label, minimum, maximum):
    require(type(value) is int and minimum <= value <= maximum,
            'invalid explicit recovery ' + label)
    return value


def _one(pattern, text, label):
    found = re.findall(pattern, text)
    require(len(found) == 1, 'missing/ambiguous reviewed recovery ' + label)
    return found[0]


def _source_contract(server_source):
    root = Path(server_source).resolve()
    texts, hashes = {}, {}
    require(REVIEWED_SERVER_SHA256, 'missing reviewed recovery source manifest')
    for relative, expected in REVIEWED_SERVER_SHA256.items():
        path = (root / relative).resolve()
        require(path.is_relative_to(root), 'recovery source path escapes checkout')
        data = path.read_bytes()
        actual = hashlib.sha256(data).hexdigest()
        require(actual == expected, 'unreviewed recovery server source: ' + relative)
        hashes['server/' + relative] = actual
        texts[relative] = data.decode('utf-8-sig')
    prefix = 'GameServer/KiemThe/'
    cutoff = _int(_one(r'if\s*\(this\.m_Level\s*<\s*(\d+)\)\s*\{\s*return;',
                      texts[prefix + 'Core/GameObject/GameObject_FightProperties.cs'],
                      'no-penalty level ceiling'), 'no-penalty ceiling', 2)
    hp = _int(_one(r'public const int DefaultReliveHPPercent\s*=\s*(\d+)\s*;',
                  texts[prefix + 'KTGlobal.cs'], 'revive HP percent'), 'revive HP percent', 1, 100)
    peace = _int(_one(r'\bPeace\s*=\s*(\d+)\s*,', texts[prefix + 'Entities/Enumeration.cs'],
                     'Peace PK mode'), 'Peace PK mode')
    require(peace == 0 and cutoff <= 50, 'unreviewed recovery level/PK contract')
    kuafu = _int(_one(r'if\s*\(GameManager\.ServerLineID\s*>\s*(\d+)\)',
                     texts['GameServer/Program.cs'], 'KuaFu line boundary'), 'KuaFu line boundary', 1)
    song = _one(r'public static bool IsInBattle\(KPlayer client\)\s*\{\s*if\s*\(([^)]+)\)',
                texts[prefix + 'GameEvents/SongJin/Battel_SongJin_Manager.cs'], 'SongJin predicate')
    song_maps = []
    for clause in song.split('||'):
        match = re.fullmatch(r'\s*client\.MapCode\s*==\s*(\d+)\s*', clause)
        require(match is not None, 'unreviewed SongJin recovery predicate')
        song_maps.append(_int(match[1], 'SongJin map', 1))
    faction = _one(r'public static bool IsInFactionBattle\(KPlayer player\)\s*\{\s*if\s*\(([^)]+)\)',
                   texts[prefix + 'GameEvents/FactionBattle/FactionBattleManager.cs'],
                   'faction battle predicate')
    match = re.fullmatch(r'\s*player\.MapCode\s*>=\s*(\d+)\s*&&\s*player\.MapCode\s*<=\s*(\d+)\s*', faction)
    require(match is not None, 'unreviewed faction recovery predicate')
    low, high = (_int(v, 'faction map', 1) for v in match.groups())
    require(low <= high, 'invalid faction recovery map interval')
    return {'max_level': cutoff - 1, 'revive_hp_percent': hp, 'pk_mode': peace,
            'kuafu_line_boundary': kuafu, 'songjin_maps': sorted(set(song_maps)),
            'faction_maps': [low, high], 'sources': hashes}


def recovery_rules(bundle, server_source, map_ids, *, hp_percent, max_revives, sit_timeout_ms,
                   sit_entry_settle_ms=0):
    """Build an optional policy without reading character state or GameDB.

    Initial support requires one default village, explicit loaded normal maps,
    Peace PK mode, a source-qualified no-penalty level, and an ordinary server
    line. Known map event overrides and all configured copy factories fail
    closed, even when IsCopyScene=false. KnowledgeChallenge is not excluded:
    its pinned inherited revive callback returns false.
    """
    require(map_ids and len(map_ids) <= 16 and len(set(map_ids)) == len(map_ids),
            'invalid explicit recovery map selection')
    maps_selected = sorted(_policy_int(n, 'map ID', 1, 2147483647) for n in map_ids)
    hp_percent = _policy_int(hp_percent, 'HP threshold', 1, 100)
    max_revives = _policy_int(max_revives, 'revive limit', 1, 16)
    sit_timeout_ms = _policy_int(sit_timeout_ms, 'sit timeout', 1000, 300000)
    sit_entry_settle_ms = _policy_int(sit_entry_settle_ms, 'sit entry settle', 0, 10000)
    contract = _source_contract(server_source)
    sources = dict(contract['sources'])
    bundle = Path(bundle).resolve()
    resources = bundle / 'resources'
    config = resources / 'Config/Config'

    def read_xml(path):
        data = path.read_bytes()
        sources['resources/' + path.relative_to(resources).as_posix()] = hashlib.sha256(data).hexdigest()
        return ET.fromstring(data)

    app = bundle / 'gameserver/EngineConfig/AppConfig.xml'
    app_data = app.read_bytes()
    servers = list(ET.fromstring(app_data).iter('Server'))
    require(len(servers) == 1, 'missing/ambiguous recovery server line')
    line = _int(servers[0].get('LineID'), 'server line', 1)
    require(line <= contract['kuafu_line_boundary'], 'KuaFu recovery is unsupported')
    sources['runtime/gameserver/EngineConfig/AppConfig.xml'] = hashlib.sha256(app_data).hexdigest()

    denied, copy_maps = set(contract['songjin_maps']), {}
    low, high = contract['faction_maps']
    denied.update(range(low, high + 1))
    for relative, (selectors, attribute) in COPY_CONFIGS.items():
        root = read_xml(config / relative)
        selected = set()
        for selector in selectors:
            entries = root.findall(selector)
            require(entries, 'missing recovery copy-scene selector: ' + relative + '/' + selector)
            selected.update(_int(x.get(attribute), 'copy-scene map', 1) for x in entries)
        copy_maps[relative] = sorted(selected)
        denied.update(selected)
    bai = read_xml(config / 'KT_GameEvents/BaiHuTang.xml')
    event_maps = {}
    for stage in ('Prepare', 'Round1', 'Round2', 'Round3'):
        entries = bai.findall(stage + '/Activity')
        require(entries, 'missing BaiHuTang recovery scope')
        selected = set()
        for entry in entries:
            raw = entry.get('MapIDs')
            require(isinstance(raw, str) and raw, 'missing BaiHuTang recovery map set')
            selected.update(_int(value, 'BaiHuTang map', 1) for value in raw.split(';'))
        event_maps['BaiHuTang/' + stage] = sorted(selected)
        denied.update(selected)
    tomb = read_xml(config / 'KT_GameEvents/EmperorTomb.xml').findall('Event/Stage')
    require(tomb, 'missing EmperorTomb recovery scope')
    event_maps['EmperorTomb'] = sorted({_int(x.get('MapID'), 'EmperorTomb map', 1) for x in tomb})
    denied.update(event_maps['EmperorTomb'])

    entries = list(read_xml(config / 'KT_Map/MapConfig.xml').iter('Map'))
    catalog = {}
    for entry in entries:
        map_id = _int(entry.get('ID'), 'map ID', 1)
        require(map_id not in catalog, 'duplicate recovery source map ID')
        catalog[map_id] = entry
    village_root = read_xml(config / 'KT_Setting/NewbieVillages.xml')
    villages = list(village_root)
    # GetPlayerDefaultRelivePos randomly chooses from every active entry.
    # A single destination rule cannot honestly represent multiple choices.
    require(len(villages) == 1 and villages[0].tag == 'Village',
            'recovery requires one reviewed default village')
    village = villages[0]
    town = _int(village.get('ID'), 'town map', 1)
    x, y = (_int(village.get(k), 'town ' + k) for k in ('PosX', 'PosY'))
    require(town in maps_selected, 'default recovery town is not explicitly loaded')
    map_root = (resources / 'Config/MapConfig').resolve()
    folders, settings = {}, {}
    for map_id in maps_selected:
        require(map_id in catalog, 'recovery map absent from source index')
        require(map_id not in denied, 'copy/event override recovery map is unsupported')
        entry = catalog[map_id]
        require(entry.get('MapType') in ('village', 'city', 'fight'), 'unsupported recovery map type')
        require(_int(entry.get('MapLevel'), 'map level') <= contract['max_level'],
                'recovery map requires unsupported penalty level')
        code = entry.get('MapCode')
        require(isinstance(code, str) and code, 'missing recovery map folder')
        folder = (map_root / code).resolve()
        require(folder.is_relative_to(map_root), 'recovery map path escapes resources')
        folders[map_id] = folder
        base = read_xml(folder / 'MapSetting.xml').findall('Base')
        require(len(base) == 1 and base[0].get('IsCopyScene') == 'false'
                and base[0].get('FreePK') == 'false' and base[0].get('AllowPK') == 'false',
                'unreviewed copy/PK recovery map settings')
        settings[map_id] = base[0]
    require(catalog[town].get('MapType') in ('village', 'city'), 'default recovery destination is not a town')
    sit_heal = _int(settings[town].get('SitHealHP'), 'town sitting HP', 1)
    size = read_xml(folders[town] / 'Obs.xml')
    width, height = (_int(size.get(k), k, 1) for k in ('MapWidth', 'MapHeight'))
    cols = 1 << (((width + 19) // 20 - 1).bit_length())
    rows = 1 << (((height + 19) // 20 - 1).bit_length())
    mask_file = folders[town] / 'Obs.txt'
    mask = mask_file.read_bytes()
    sources['resources/' + mask_file.relative_to(resources).as_posix()] = hashlib.sha256(mask).hexdigest()
    require(len(mask) == cols * rows and 0 <= x < width and 0 <= y < height
            and x // 20 < cols - 1 and y // 20 < rows - 1 and mask[(x // 20) * rows + y // 20] == 1,
            'source default revival point is not walkable')
    manifest = ''.join(f'{sha}  {path}\n' for path, sha in sorted(sources.items()))
    source_sha = hashlib.sha256(manifest.encode()).hexdigest()
    towns = [{'from_map': origin, 'to_map': town, 'x': x, 'y': y,
              'max_level': contract['max_level'], 'source_sha': source_sha} for origin in maps_selected]
    sitting = [{'map': town, 'start_hp_percent': hp_percent, 'target_hp_percent': hp_percent,
                'source_sha': source_sha}]
    return {'maps': maps_selected, 'max_revives': max_revives, 'sit_timeout_ms': sit_timeout_ms,
            **({'sit_entry_settle_ms': sit_entry_settle_ms} if sit_entry_settle_ms else {}),
            'towns': towns, 'sitting': sitting, 'revive_method': 1,
            'revive_hp_percent': contract['revive_hp_percent'], 'pk_mode': contract['pk_mode'],
            'max_level': contract['max_level'], 'town_sit_hp_per_tick': sit_heal,
            'server_line_id': line, 'server_commit': REVIEW['server_commit'],
            'excluded_maps': sorted(denied), 'copy_scene_maps': copy_maps,
            'revive_override_maps': event_maps, 'sources': dict(sorted(sources.items())),
            'source_sha': source_sha,
            'scope': 'Pinned ordinary server/maps; runtime must observe Peace PK0 and enforce level/authority. '
                     'No observed CopyMapID, no generic event-map support, no live recovery claim.'}


def write_recovery_policy(directory, rules):
    rows = [f'limit {rules["max_revives"]} {rules["sit_timeout_ms"]}\n']
    settle = _policy_int(rules.get('sit_entry_settle_ms', 0), 'sit entry settle', 0, 10000)
    if settle:
        # A configured scheduling heuristic, not a claim that the nearby-player
        # cache is ready. Real own posture and HP receipts remain mandatory.
        rows.append(f'settle {settle}\n')
    for row in rules['towns']:
        rows.append('town ' + ' '.join(str(row[k]) for k in
                    ('from_map', 'to_map', 'x', 'y', 'max_level', 'source_sha')) + '\n')
    for row in rules['sitting']:
        rows.append('sit ' + ' '.join(str(row[k]) for k in
                    ('map', 'start_hp_percent', 'target_hp_percent', 'source_sha')) + '\n')
    data = ''.join(rows).encode()
    directory = Path(directory)
    (directory / 'hunt-recovery.txt').write_bytes(data)
    (directory / 'hunt-recovery.sha256').write_text(hashlib.sha256(data).hexdigest() + '\n')
