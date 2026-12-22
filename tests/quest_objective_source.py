"""Reviewed Crafting (10) recipes and the JoinFaction (9) route from server source.

Everything here is derived from the bundle the server runs plus, for the two
faction gifts hard-coded in C#, the matching GameServer checkout. Unreviewed
scripts and shapes fail closed. Which faction to join is never decided here.
"""
import hashlib
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

# ChuongMon.lua: selection 1 joins the faction of the current map and adds 3x336.
# TruyenTongMonPhai.lua: 102 lists villages, the village key travels there.
REVIEWED_MASTER = '60739e0d7b5c21d3a43269c7e1bd0a11b2cf4567e6d619f997b6875628496d45'
REVIEWED_PORTER = '2564578930416330a11aba5f01a0d73f56103709614fe1ae1a1281190d5072cf'
TOKEN = (336, 3)


def require(value, message):
    if not value:
        raise RuntimeError(message)


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def craft_rules(bundle, tasks):
    """{product: rule} for every Crafting quest whose product has one certain recipe."""
    path = Path(bundle)/'resources/Config/Config/KT_Item/LifeSkill.xml'
    wanted = {int(t['PropsName']) for t in tasks if t.get('TargetType') == '10' and t.get('PropsName', '').isdigit()}
    if not wanted:
        return {}
    root = ET.parse(path).getroot()
    genes = {int(s.attrib['Belong']): int(s.attrib['Gene']) for s in root.iter('TotalSkill')}
    recipes = {}
    for r in root.iter('TotalRecipe'):
        for product in {int(x.attrib['ItemTemplateID']) for x in r.findall('ListProduceOut')} & wanted:
            recipes.setdefault(product, []).append(r)
    out = {}
    for product, found in sorted(recipes.items()):
        if len(found) != 1:
            continue
        r = found[0]
        made, used = r.findall('ListProduceOut'), r.findall('ListStuffRequest')
        if len(made) != 1 or len(used) != 1 or made[0].get('Rate') != '100':
            continue
        out[product] = {'item': product, 'recipe': int(r.attrib['ID']), 'profession': int(r.attrib['Belong']),
                        'gene': genes[int(r.attrib['Belong'])], 'skill_level': int(r.attrib['SkillLevel']),
                        'cost': int(r.attrib['Cost']), 'material': int(used[0].attrib['ItemTemplateID']),
                        'material_count': int(used[0].attrib['Number']),
                        'make_ms': int(r.attrib['MakeTime'])*1000//18, 'sha': digest(path)}
    return out


def craft_table(rules):
    keys = ('item', 'recipe', 'profession', 'gene', 'skill_level', 'cost', 'material', 'material_count', 'make_ms', 'sha')
    return ''.join(' '.join(str(rules[item][k]) for k in keys)+'\n' for item in sorted(rules))


def lua_table(text, name):
    """{key: fields} of a flat Global_* table of maps in ScriptGlobal.lua."""
    match = re.search(r'^'+name+r'\s*=\s*\{(.*?)^\}', text, re.S | re.M)
    require(match, f'{name} missing')
    out = {}
    for key, body in re.findall(r'\[(\d+)\]\s*=\s*\{([^{}]*)\}', match[1]):
        fields = dict(re.findall(r'(\w+)\s*=\s*(\d+)', body))
        label = re.search(r'Name\s*=\s*"([^"]*)"', body)
        require(int(key) not in out and label and fields.get('ID') == key, f'invalid {name} entry')
        out[int(key)] = {**{k: int(v) for k, v in fields.items()}, 'Name': label[1]}
    return out


def faction_gifts(server_source, faction):
    """The two bound items ItemManager.AddFactionItem creates for this faction."""
    path = Path(server_source)/'GameServer/KiemThe/Core/Item/ItemManager.cs'
    source = path.read_text(encoding='utf-8-sig')
    body = source[source.index('public static void AddFactionItem('):]
    case = re.search(r'case '+str(faction)+r':\s*\{(.*?)break;', body, re.S)
    require(case, 'faction gifts missing from GameServer source')
    items = [(int(i), int(n)) for i, n in re.findall(r'CreateItem\([^,]+, client, (\d+), (\d+),', case[1])]
    require(len(items) == 2 and len({i for i, _ in items}) == 2, 'unexpected faction gifts')
    return dict(items), digest(path)


def faction_rule(bundle, server_source, faction, home):
    root = Path(bundle)/'resources'
    config, lua = root/'Config/Config', root/'LuaScripts'
    maps = {int(m.attrib['ID']): m.attrib['MapCode'] for m in ET.parse(config/'KT_Map/MapConfig.xml').getroot() if m.tag == 'Map'}
    scripts = {int(s.attrib['ID']): lua/s.attrib['Dir'] for s in ET.parse(lua/'ScriptIndex.xml').iter('Script')}
    info = [f for f in ET.parse(config/'KT_Faction/Faction.xml').iter('Faction') if f.get('ID') == str(faction)]
    require(faction > 0 and len(info) == 1, 'unknown faction')
    text = (lua/'ScriptGlobal.lua').read_text(encoding='utf-8-sig')
    entry = [m for m, v in lua_table(text, 'Global_NameMapItemPhaiID').items() if v.get('FactionID') == faction]
    require(len(entry) == 1, 'faction has no unique map')
    entry = entry[0]
    exit_ = lua_table(text, 'Global_NameMapPhaiID')[entry]
    village = lua_table(text, 'Global_NameMapThonID')[home]

    def npcs(map_id):
        path = root/'Config/MapConfig'/maps[map_id]/'npcs.xml'
        return [(int(n.attrib['Code']), scripts.get(int(n.get('ScriptID') or 0))) for n in ET.parse(path).iter('NPC')], path

    here, here_path = npcs(home)
    there, there_path = npcs(entry)
    envoys = []
    for code, script in here:
        if script is None or not script.is_file():
            continue
        source = script.read_text(encoding='utf-8-sig')
        options = re.findall(r'AddSelection\(\s*(\d+)\s*,\s*"([^"]*)"\s*\)', source)
        # The envoy scripts travel by Global_NameMapPhaiID; the general porter asks more first.
        label = [l for i, l in options if int(i) == entry]
        if len(options) == 2 and len(label) == 1 and 'Global_NameMapPhaiID[' in source:
            envoys.append((code, label[0], script))
    masters = [(c, s) for c, s in there if s is not None and s.is_file() and digest(s) == REVIEWED_MASTER]
    porters = [(c, s) for c, s in there if s is not None and s.is_file() and digest(s) == REVIEWED_PORTER]
    require(len(envoys) == len(masters) == len(porters) == 1, 'faction route needs one reviewed envoy, master and porter')
    gifts, gifts_sha = faction_gifts(server_source, faction)
    require(TOKEN[0] not in gifts, 'unexpected faction gifts')
    gifts = {TOKEN[0]: TOKEN[1], **gifts}
    sources = [config/'KT_Faction/Faction.xml', lua/'ScriptIndex.xml', lua/'ScriptGlobal.lua', here_path, there_path,
               envoys[0][2], masters[0][1], porters[0][1]]
    manifest = ''.join(f'{digest(p)}  {p.relative_to(root).as_posix()}\n' for p in sources)+f'{gifts_sha}  ItemManager.cs\n'
    return {'faction': faction, 'sex_limit': int(info[0].attrib['Gender']), 'free_slots': sum(gifts.values()), 'home': home,
            'envoy': envoys[0][0], 'travel': (-entry, envoys[0][1]),
            'entry': (entry, exit_['PosX'], exit_['PosY']),
            'master': masters[0][0], 'join': (-1, 'Sư Phụ, xin nhận của đệ tử một lạy'),
            'porter': porters[0][0], 'villages': (-102, 'Tân Thủ Thôn'), 'village': (-home, village['Name']),
            'back': (home, village['PosX'], village['PosY']), 'gifts': gifts,
            'sha': hashlib.sha256(manifest.encode()).hexdigest()}


def faction_table(r):
    """quest-faction.txt: one line, read by FactionRule::parse."""
    pick = lambda c: f'{c[0]} {json.dumps(c[1], ensure_ascii=False)}'
    spot = lambda p: ' '.join(map(str, p))
    return (f'{r["faction"]} {r["sex_limit"]} {r["free_slots"]} {r["home"]} {r["envoy"]} {pick(r["travel"])} {spot(r["entry"])} '
            f'{r["master"]} {pick(r["join"])} {r["porter"]} {pick(r["villages"])} {pick(r["village"])} {spot(r["back"])} '
            f'{r["sha"]} '+' '.join(f'{i} {n}' for i, n in r['gifts'].items())+'\n')
