#!/usr/bin/env python3
"""Local-only gameplay integration harness; never silently treats a reduced/old backend as acceptance.

Start a real isolated QA server first. Resource metadata is taken from the same
bundle the server runs. This harness writes only worker policies and BotStore
through the normal Manager API; it does not seed GameDB or alter rules.
"""
import argparse
import hashlib
import http.client
import json
import math
import os
from pathlib import Path
import re
import secrets
import signal
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time
import urllib.parse
import xml.etree.ElementTree as ET
from gamedb_oracle import GameDBOracle, verify_mainline, expected_mainline, compare_mainline, hunt_kill_counts
from monster_drop_oracle import read_role_money_events
from quest_hunt_source import hunt_rules
from quest_map_source import group_table
from quest_objective_source import craft_rules, craft_table, faction_rule, faction_table
from quest_shop_source import rules_for
from supply_oracle import tavern_rules
from quest_food_source import food_rules, write_food_policy
from quest_loot_source import loot_rules, write_loot_policy
from loot_oracle import OPERATION as LOOT_OPERATION, read_loot_intents, validated_loot_ledger
from quest_potion_source import potion_rules, write_potion_policy
from potion_oracle import OPERATION as POTION_OPERATION, read_potion_intents, validated_potion_ledger
from movement_oracle import LOG_STAMP, read_movement_intents, validated_movement_ledger
from food_oracle import OPERATION as FOOD_OPERATION, read_food_intents, validated_food_ledger
from quest_recovery_source import recovery_rules, write_recovery_policy
from recovery_oracle import OPERATIONS as RECOVERY_OPERATIONS, REVIVE, read_recovery_intents, validated_recovery_ledger


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def resource_manifest(bundle):
    root = bundle / 'resources'
    return hashlib.sha256(''.join(digest(p) + '  ' + p.relative_to(root).as_posix() + '\n'
        for p in sorted(root.rglob('*')) if p.is_file()).encode()).hexdigest()


def map_metadata(bundle, map_id):
    root = bundle / 'resources/Config'
    maps = ET.parse(root / 'Config/KT_Map/MapConfig.xml').getroot()
    entry = [x for x in maps if x.tag == 'Map' and int(x.get('ID', '-1')) == map_id]
    require(len(entry) == 1, f'map {map_id} missing/ambiguous')
    return root / 'MapConfig' / entry[0].attrib['MapCode']


# Allow only reviewed script content, not a guessed dialog option. The script
# advances the objective at OnUse, but deducts the item only on successful
# OnSelection; the worker must observe both. IDs are resolved from XML below.
REVIEWED_USE_SCRIPTS = {
    '535d4254ee480a01c7e08de257088c90c3d9528c81dadf91e5714d139043e769': (-1, 'Đốt pháo'),
}


def prepare_item_use(bundle, directory, folder, map_id, tasks):
    resources = bundle / 'resources'
    flags = ET.parse(folder / 'MapSetting.xml').getroot().find('Item')
    if flags is None or flags.get('AllowUseItem') != 'true':
        return []
    # Do not guess the syntax of a nonempty deny list.
    if flags.get('BanItems', ''):
        return []
    items_file = resources / 'Config/Config/KT_Item/Other/scriptitem.xml'
    scripts_file = resources / 'LuaScripts/ScriptIndex.xml'
    items = {int(x.attrib['ItemID']): x.attrib for x in ET.parse(items_file).iter('ItemData')}
    scripts = {int(x.attrib['ID']): x.attrib['Dir'] for x in ET.parse(scripts_file).iter('Script')}
    rows, evidence = [], []
    for item_id in sorted({int(t['PropsName']) for t in tasks if t.get('TargetType') == '4'
                           and t.get('PropsName', '').isdigit()}):
        item = items.get(item_id)
        if not item or item.get('DeductOnUse') != 'false':
            continue
        relative = scripts.get(int(item['ScriptID']))
        if not relative:
            continue
        root = (resources / 'LuaScripts').resolve()
        script = (root / relative).resolve()
        require(script.is_relative_to(root) and script.is_file(), 'invalid item script path')
        sha = digest(script)
        if sha not in REVIEWED_USE_SCRIPTS:
            continue
        choice, label = REVIEWED_USE_SCRIPTS[sha]
        rows.append(f'{map_id} {item_id} {int(item["ReqLevel"])} {choice} {sha} {json.dumps(label, ensure_ascii=False)}\n')
        evidence.append({'item': item_id, 'script': relative, 'script_sha256': sha,
                         'item_config_sha256': digest(items_file), 'script_index_sha256': digest(scripts_file),
                         'map_setting_sha256': digest(folder / 'MapSetting.xml')})
    if rows:
        data = ''.join(rows).encode()
        (directory / 'item-use.txt').write_bytes(data)
        (directory / 'item-use.sha256').write_text(hashlib.sha256(data).hexdigest()+'\n')
    return evidence


def prepare_mainline(bundle, directory, count, resource_sha, max_shop_spend=100, map_ids=(6,), completed_prefix=0,
                     food_items=(), recovery_options=None, loot_options=None, potion_options=None,
                     movement_options=None, movement_cancel=None, food_shop=False, faction_options=None):
    task_file = bundle / 'resources/Config/Config/KT_Task/SystemTasks.xml'
    tasks = {int(t.attrib['ID']): t.attrib for t in ET.parse(task_file).iter('Task')}
    roots = [t for t in tasks.values() if t['TaskClass'] == '0' and int(t['PrevTask']) <= 0 and int(t['MinLevel']) <= 1]
    require(len(roots) == 1, 'unique starter quest required')
    t = roots[0]; expected = []
    for i in range(count):
        expected.append(int(t['ID']))
        if i + 1 < count:
            next_t = tasks[int(t['NextTask'])]
            require(int(next_t['PrevTask']) == expected[-1], 'mainline chain mismatch')
            t = next_t
    require(0<=completed_prefix<count,"invalid completed prefix")
    folder = map_metadata(bundle, 6)
    require(len(map_ids)<=16 and 6 in map_ids and len(set(map_ids))==len(map_ids),'invalid bounded map selection')
    directory.mkdir()
    (directory / 'SystemTasks.xml').write_bytes(task_file.read_bytes())
    map_config=bundle/'resources/Config/Config/KT_Map/MapConfig.xml'
    levels={int(x.attrib['ID']):int(x.attrib['MapLevel']) for x in ET.parse(map_config).iter('Map')}
    index,npcs,portals='', '', []
    masks={}
    for map_id in sorted(map_ids):
        source=map_metadata(bundle,map_id)
        size=ET.parse(source/'Obs.xml').getroot().attrib
        mask=source/'Obs.txt'; raw=mask.read_bytes()
        width,height=int(size['MapWidth']),int(size['MapHeight'])
        cols=1<<(((width+19)//20-1).bit_length()); rows=1<<(((height+19)//20-1).bit_length())
        require(len(raw)==cols*rows,'invalid collision mask length')
        masks[map_id]=(width,height,cols,rows,raw)
        (directory/f'obs-{map_id}.bin').write_bytes(raw)
        index+=f'{map_id} {width} {height} {digest(mask)}\n'
        npcs+=''.join(f"{map_id} {n.attrib['Code']} {n.attrib['X']} {n.attrib['Y']}\n" for n in ET.parse(source/'npcs.xml').iter('NPC'))
    def walkable(map_id,x,y):
        w,h,c,r,raw=masks[map_id]
        return 0<=x<w and 0<=y<h and x//20<c-1 and y//20<r-1 and raw[(x//20)*r+y//20]==1
    for map_id in sorted(map_ids):
        source=map_metadata(bundle,map_id)
        for t in ET.parse(source/'teleports.xml').iter('Teleport'):
            dest=int(t.attrib['To'])
            if dest not in masks or dest==map_id:continue
            setting=ET.parse(map_metadata(bundle,dest)/'MapSetting.xml').getroot().find('Base')
            if setting is None or setting.get('IsCopyScene')!='false':continue
            x,y,ex,ey,radius,gid=map(int,(t.attrib['X'],t.attrib['Y'],t.attrib['ToX'],t.attrib['ToY'],t.attrib['Radius'],t.attrib['Code']))
            if radius<=40 or not walkable(dest,ex,ey):continue
            candidates=[(x,y)]+[(x+dx,y+dy) for dx in range(-radius,radius+1,20) for dy in range(-radius,radius+1,20)]
            candidates=[p for p in candidates if math.hypot(p[0]-x,p[1]-y)+40<radius and walkable(map_id,*p)]
            if not candidates:continue
            ax,ay=min(candidates,key=lambda p:math.hypot(p[0]-x,p[1]-y))
            portals.append(f'{map_id} {gid} {dest} {levels[dest]} {x} {y} {ex} {ey} {radius} {ax} {ay}\n')
    (directory/'maps.txt').write_text(index)
    (directory/'npcs.txt').write_text(npcs)
    if portals:
        data=''.join(portals).encode()
        (directory/'portals.txt').write_bytes(data)
        (directory/'portals.sha256').write_text(hashlib.sha256(data).hexdigest()+'\n')
    config = digest(task_file)
    index_sha = hashlib.sha256((index + npcs).encode()).hexdigest()
    (directory / 'policy.txt').write_text(f'{config} {resource_sha} {index_sha} 750 120000 15000 100000 128 2 40 {count-completed_prefix}\n')
    (directory / 'npc-probe.txt').write_text('4 200\n')
    item_evidence = prepare_item_use(bundle, directory, folder, 6, [tasks[x] for x in expected])
    shop_rules=rules_for(bundle,folder,6,[tasks[x] for x in expected])
    if shop_rules:
        require(0<max_shop_spend<=2147483647,'invalid isolated QA bound-silver spending cap')
        rows=[]
        for r in shop_rules:
            rows.append(f'{r["map"]} {r["npc"]} {r["item"]} {r["offer"]} {r["tab"]} {r["choice"]} {r["price"]} {max_shop_spend} {r["config_sha"]} {json.dumps(r["label"],ensure_ascii=False)}\n')
        data=''.join(rows).encode()
        (directory/'quest-shop.txt').write_bytes(data)
        (directory/'quest-shop.sha256').write_text(hashlib.sha256(data).hexdigest()+'\n')
    def write_table(name, table):
        data=table.encode()
        (directory/f'{name}.txt').write_bytes(data)
        (directory/f'{name}.sha256').write_text(hashlib.sha256(data).hexdigest()+'\n')
    chain=[tasks[x] for x in expected]
    if any(int(t.get('TargetMapCode','0'))<0 for t in chain):write_table('map-groups',group_table(bundle))
    crafts=craft_rules(bundle,chain)
    if crafts:write_table('quest-craft',craft_table(crafts))
    faction=None
    if faction_options is not None:
        require(any(t['TargetType']=='9' for t in chain),'faction chosen but no faction quest in this chain')
        faction=faction_rule(bundle,**faction_options)
        require(faction['entry'][0] in map_ids,'faction map must be one of the selected maps')
        write_table('quest-faction',faction_table(faction))
    hunts=[]
    for map_id in sorted(map_ids):
        hunts.extend(hunt_rules(bundle,map_metadata(bundle,map_id),map_id,[tasks[x] for x in expected]))
    if hunts:
        data=''.join(f'{r["map"]} {r["skill"]} {r["monster"]} {r["range"]} {r["min_level"]} {r["x"]} {r["y"]} {r["sha"]}\n' for r in hunts).encode()
        (directory/'quest-hunt.txt').write_bytes(data)
        (directory/'quest-hunt.sha256').write_text(hashlib.sha256(data).hexdigest()+'\n')
        # Bounded QA recovery policy for reviewed explicit pre-action denials.
        (directory/'hunt-policy.txt').write_text('8\n')
    food = None
    loot = None
    if loot_options is not None:
        require(hunts and completed_prefix == 0, 'ground-loot QA requires a fresh reviewed source hunt')
        selections = sorted({(row['map'], row['monster']) for row in hunts})
        loot = loot_rules(bundle, selections)
        write_loot_policy(directory, loot, **loot_options)
        (directory/'ground-loot-source.json').write_text(json.dumps(loot, indent=2)+'\n')
    if food_items:
        require(hunts, 'explicit food policy requires a reviewed source hunt')
        food = food_rules(bundle, food_items, sorted({row['map'] for row in hunts}))
        write_food_policy(directory, food)
        (directory/'hunt-food-source.json').write_text(json.dumps(food, indent=2)+'\n')
        if food_shop:
            # Restock at the reviewed tavern; spending per purchase is bounded by the 50-portion batch cap.
            shop = tavern_rules(bundle, food_items)
            data = ''.join(f'{x["map"]} {x["npc"]} {x["item"]} {x["offer"]} {x["tab"]} {x["choice"]} {x["price"]} '
                           f'{50*x["price"]} {x["currency"]} {x["config_sha"]} {json.dumps(x["label"],ensure_ascii=False)}\n'
                           for x in shop).encode()
            (directory/'food-shop.txt').write_bytes(data)
            (directory/'food-shop.sha256').write_text(hashlib.sha256(data).hexdigest()+'\n')
            (directory/'food-shop-source.json').write_text(json.dumps(shop, indent=2, ensure_ascii=False)+'\n')
    recovery = None
    if recovery_options is not None:
        require(hunts, 'recovery QA requires a reviewed source hunt')
        recovery = recovery_rules(bundle, **recovery_options)
        write_recovery_policy(directory, recovery)
        (directory/'hunt-recovery-source.json').write_text(json.dumps(recovery, indent=2)+'\n')
    potion = None
    if potion_options is not None:
        require(hunts and completed_prefix == 0, 'potion QA requires a fresh reviewed hunt')
        potion = potion_rules(bundle, potion_options['server_source'], potion_options['allowed_items'],
            potion_options['map_ids'], hp_percent=potion_options['hp_percent'],
            mp_percent=potion_options['mp_percent'], max_uses=potion_options['max_uses'],
            reply_ms=potion_options['reply_ms'])
        write_potion_policy(directory, potion)
    if movement_options is not None:
        require(completed_prefix == 0 and
                all(movement_options[k] == v for k, v in
                    (('arrival_tolerance', 40), ('max_wait_ms', 120000), ('max_waypoints', 128))),
                'movement QA must match generated host route policy')
        (directory/'movement-recovery.txt').write_text(
            'limit {max_repaths} {reload_timeout_ms} {retry_delay_ms}\n'.format(**movement_options))
        (directory/'movement-recovery-source.json').write_text(json.dumps({
            'options':movement_options, 'policy_sha256':digest(directory/'policy.txt'),
            'source':'source-qualified normal C107/C413 + disconnect/fresh S104 reconciliation',
            'fresh104_payload_captured':False},indent=2)+'\n')
    if movement_cancel is not None:
        require(movement_options is not None, 'QA movement cancellation requires explicit movement policy')
        (directory/'qa-movement-cancel.txt').write_text(
            'once {delay_ms} {continue_after_reconcile}\n'.format(**movement_cancel))
    print(json.dumps({'scenario': 'mainline', 'expected_tasks': expected, 'task_sha256': config,
                      'reviewed_hunt_rules':hunts,'completed_prefix':completed_prefix,
                      'map_index_sha256': index_sha, 'reviewed_item_scripts': item_evidence,
                      'reviewed_shop_rules':shop_rules,'reviewed_crafts':crafts,'reviewed_faction':faction,'reviewed_food':food,'reviewed_recovery':recovery,
                      'reviewed_ground_loot':loot, 'reviewed_potions':potion,
                      'movement_options':movement_options, 'qa_movement_cancel':movement_cancel,
                      'map_ids':list(map_ids),'portal_index_sha256':hashlib.sha256(''.join(portals).encode()).hexdigest()}), flush=True)
    return expected


def prepare_party(bundle, directory, resource_sha, capacity, leave=False):
    folder = map_metadata(bundle, 6)
    flags = ET.parse(folder / 'MapSetting.xml').getroot().find('Team')
    require(flags is not None and flags.get('AllowTeam') == 'true', 'party disabled')
    permissions = [flags.attrib[x] for x in ('AllowCreateTeam','AllowInviteToTeam','AllowJoinTeam','AllowLeaveTeam')]
    require(all(x in ('true','false') for x in permissions), 'invalid map permissions')
    require(2 <= capacity <= 64, 'verify capacity from source first')
    directory.mkdir()
    (directory / 'party.txt').write_text(f"{resource_sha} 20000 1500 128 512 4 200\n6 {' '.join(str(int(x == 'true')) for x in permissions)} {capacity}\n")
    (directory / 'chat.txt').write_text('Hello party\nReady for quest\n')
    if leave:
        require(permissions[3]=='true','source does not permit party leave in this map')
        (directory / 'party-leave.txt').write_text('QA cooperative goal complete\n')


def prepare_portal(bundle, directory, resource_sha, destination):
    folder = map_metadata(bundle, 6)
    map_metadata(bundle, destination)
    gates = [x.attrib for x in ET.parse(folder / 'teleports.xml').iter('Teleport') if int(x.get('To', '-1')) == destination]
    require(len(gates) == 1, 'unique gate required')
    gate = gates[0]; x,y,ex,ey,radius,gid = map(int, (gate['X'],gate['Y'],gate['ToX'],gate['ToY'],gate['Radius'],gate['Code']))
    size = ET.parse(folder / 'Obs.xml').getroot().attrib
    width,height = int(size['MapWidth']),int(size['MapHeight'])
    cols = 1 << (((width+19)//20-1).bit_length()); rows = 1 << (((height+19)//20-1).bit_length())
    raw = (folder/'Obs.txt').read_bytes()
    require(len(raw) == cols*rows and radius > 40, 'invalid source gate/mask')
    points = [(x,y)] + [(x+dx,y+dy) for dx in range(-radius,radius+1,20) for dy in range(-radius,radius+1,20)]
    valid = [p for p in points if 0 <= p[0] < width and 0 <= p[1] < height and math.hypot(p[0]-x,p[1]-y)+40<radius and raw[(p[0]//20)*rows+p[1]//20]==1]
    require(valid, 'no walkable approach'); tx,ty=min(valid,key=lambda p:math.hypot(p[0]-x,p[1]-y))
    directory.mkdir(); (directory/'Obs.txt').write_bytes(raw)
    (directory/'move.txt').write_text(f'6 {width} {height} {tx} {ty} 50000 100000 128 2 40 {resource_sha}\n')
    (directory/'portal.txt').write_text(f'{gid} {destination} {ex} {ey} {radius} {x} {y}\n')


def terminal_receipt(operation, status, receipt, *, validated_movement=False):
    return bool(receipt) and (status == 'confirmed' or (status == 'rejected' and (
        (operation == 'b1.move' and validated_movement) or
        (operation == 'b1.combat.cast' and re.fullmatch(
            r'server hunt-rejected task=\d+;map=\d+;actor=\d+;ack=(?:0|1|2|3|4|5|6|7|10|11|12|13|14|15|16|17|18|19;target-dead=1)',receipt)))))


def check_food_receipts(bundle, before, chain, rows, contexts, items, maps, evidence):
    """Preserve a concrete failure even if expected-state calculation raises."""
    try:
        proof = validated_food_ledger(bundle, before, chain, rows, contexts, items, maps)
        if items:
            require(proof is not None and proof['confirmed_uses'] > 0,
                    'explicit food QA policy did not exercise a confirmed normal-food use')
    except (RuntimeError, ValueError, TypeError, KeyError, OSError, ET.ParseError) as exc:
        (Path(evidence)/'food-oracle-fail.json').write_text(json.dumps({
            'result': 'FAIL', 'stage': 'confirmed food journal/source validation',
            'error': str(exc), 'allowed_items': list(items), 'maps': list(maps),
            'full_e2e_pass': False}, indent=2)+'\n')
        raise
    if proof is not None:
        (Path(evidence)/'food-journal-check.json').write_text(json.dumps({
            'result': 'JOURNAL_VALIDATED', 'full_e2e_pass': False, 'proof': proof}, indent=2)+'\n')
    return proof


def recovery_qa_options(args, oracle):
    """Recovery coverage is explicit and requires its independent evidence inputs."""
    values = [getattr(args, key, None) for key in ('hunt_recovery_hp', 'recovery_max_revives',
              'recovery_sit_timeout_ms', 'recovery_server_source')]
    if all(value is None for value in values):
        require(getattr(args, 'recovery_entry_settle_ms', None) is None,
                'recovery entry settle requires the complete recovery QA policy')
        return None
    require(all(value is not None for value in values), 'all four recovery QA options must be explicit')
    require(oracle is not None and args.scenario == 'mainline' and args.require_hunt
            and args.wire_money_audit and not args.resume_oracle and not args.server_events,
            'recovery QA requires fresh mainline --db-oracle --require-hunt --wire-money-audit')
    options = {'server_source': str(Path(values[3]).resolve()), 'map_ids': args.mainline_maps,
               'hp_percent': values[0], 'max_revives': values[1], 'sit_timeout_ms': values[2]}
    settle = getattr(args, 'recovery_entry_settle_ms', None)
    if settle is not None:
        require(type(settle) is int and 1 <= settle <= 10000, 'recovery entry settle must be 1..10000ms')
        options['sit_entry_settle_ms'] = settle
    return options


def recovery_exposure_qa_options(args, recovery_options):
    """A separate opt-in client admission hold; never a server death command."""
    timeout = getattr(args, 'qa_recovery_exposure_ms', None)
    if timeout is None:
        return None
    require(recovery_options is not None,
            'QA recovery exposure requires the complete fresh recovery QA policy')
    require(type(timeout) is int and 1000 <= timeout <= 1800000,
            'QA recovery exposure timeout must be 1000..1800000 ms')
    return timeout


def prepare_recovery_exposure(directory, timeout, evidence):
    if timeout is None:
        return
    (Path(directory) / 'qa-recovery-exposure.txt').write_text(f'{timeout}\n')
    (Path(evidence) / 'qa-recovery-exposure.json').write_text(json.dumps({
        'mode': 'configured-one-use-client-admission-hold', 'timeout_ms': timeout,
        'arm': 'after confirmed positive nonlethal hunt cast and durable finalization',
        'release': 'authoritative own death; timeout is a coverage failure',
        'full_e2e_pass': False}, indent=2) + '\n')


def check_recovery_exposure(log, timeout, evidence):
    """Check the configured QA hold lifecycle, independently of recovery proof."""
    prefix = 'main-qa-recovery-exposure='
    lines = [line for line in log.splitlines() if line.startswith(prefix)]
    if timeout is None:
        require(not lines, 'unexpected QA recovery exposure without explicit opt-in')
        return None
    output = Path(evidence) / 'qa-recovery-exposure-check.json'
    try:
        require(len(lines) == 2 and lines[0].startswith(prefix + 'ARMED ') and
                lines[1].startswith(prefix + 'DEATH '),
                'QA recovery exposure requires exactly one arm and one own death, without failure')
        fields = []
        for line in lines:
            pairs = [part.split('=', 1) for part in line.split()[1:]]
            require(all(len(pair) == 2 and pair[0] and pair[1] for pair in pairs),
                    'malformed QA recovery exposure receipt')
            values = dict(pairs)
            require(len(values) == len(pairs), 'duplicate QA recovery exposure receipt field')
            fields.append(values)
        armed, death = fields
        identity = ('task', 'role', 'map', 'lease', 'generation', 'intent')
        require(all(armed.get(key) and armed.get(key) == death.get(key) for key in identity),
                'QA recovery exposure identity changed')
        require(all(int(armed[key]) > 0 for key in ('task', 'role', 'map', 'generation')) and
                int(armed['actor']) > 0 and int(armed['damage']) > 0 and int(armed['target_hp']) > 0,
                'QA recovery exposure lacks a positive nonlethal confirmed cast')
        start, end = int(armed['monotonic_ms']), int(death['monotonic_ms'])
        deadline = int(armed['deadline_ms'])
        require(int(armed['timeout_ms']) == timeout and deadline - start == timeout and
                int(death['deadline_ms']) == deadline and 0 <= start <= end < deadline,
                'QA recovery exposure death was outside its configured deadline')
        require(int(death['command']) in (166, 183) and int(death['hp']) == 0,
                'QA recovery exposure did not observe own death')
        proof = {'armed': armed, 'death': death, 'scope': 'worker QA admission-hold lifecycle only'}
    except (RuntimeError, ValueError, TypeError, KeyError) as exc:
        output.write_text(json.dumps({'result': 'FAIL', 'error': str(exc),
            'timeout_ms': timeout, 'lines': lines, 'full_e2e_pass': False}, indent=2) + '\n')
        raise
    output.write_text(json.dumps({'result': 'QA_LIFECYCLE_VALIDATED',
        'proof': proof, 'full_e2e_pass': False}, indent=2) + '\n')
    return proof


def check_recovery_receipts(bundle, before, chain, rows, contexts, options, capture, evidence):
    """Keep wire/journal validation separate from the final persisted comparison."""
    try:
        proof = validated_recovery_ledger(bundle, before, chain, rows, contexts, options, capture)
    except (RuntimeError, ValueError, TypeError, KeyError, OSError, ET.ParseError) as exc:
        (Path(evidence)/'recovery-oracle-fail.json').write_text(json.dumps({
            'result': 'FAIL', 'stage': 'recovery source/journal/raw-wire validation', 'error': str(exc),
            'coverage': 'INCOMPLETE' if any(row[2] == REVIVE for row in rows) else 'NOT_EXERCISED',
            'options': options, 'full_e2e_pass': False}, indent=2)+'\n')
        raise
    if proof is not None:
        (Path(evidence)/'recovery-journal-check.json').write_text(json.dumps({
            'result': 'WIRE_JOURNAL_VALIDATED', 'full_e2e_pass': False, 'proof': proof}, indent=2)+'\n')
    return proof


def check_recovery_opt_in(rows, contexts, options):
    require(options is not None or (not contexts and not any(row[2] in RECOVERY_OPERATIONS for row in rows)),
            'unexpected recovery evidence without explicit recovery QA policy')


def loot_qa_options(args, oracle):
    enabled = getattr(args, 'ground_loot', False)
    required = getattr(args, 'require_ground_loot', False)
    require(not required or enabled, '--require-ground-loot requires --ground-loot')
    if not enabled:
        return None
    require(oracle is not None and args.scenario == 'mainline' and args.require_hunt
            and args.wire_money_audit and not args.resume_oracle and not args.server_events,
            'ground-loot QA requires fresh mainline --db-oracle --require-hunt --wire-money-audit')
    return {'radius': 1200, 'reply_ms': 15000, 'request_gap_ms': 750, 'max_requests': 128}


def potion_qa_options(args, oracle):
    items = getattr(args, 'combat_potion', ())
    values = [getattr(args, key, None) for key in
              ('potion_hp_percent', 'potion_mp_percent', 'potion_max_uses',
               'potion_reply_ms', 'potion_server_source')]
    if not items and all(value is None for value in values):
        return None
    require(items and len(set(items)) == len(items) and all(type(x) is int and x > 0 for x in items)
            and all(value is not None for value in values), 'all potion QA options must be explicit')
    require(oracle is not None and args.scenario == 'mainline' and args.require_hunt
            and args.wire_money_audit and not args.resume_oracle and not args.server_events,
            'potion QA requires fresh wire-audited mainline Oracle hunt')
    hp, mp, uses, reply, source = values
    require(type(hp) is int and type(mp) is int and 0 <= hp <= 99 and 0 <= mp <= 99
            and hp + mp > 0 and type(uses) is int and 1 <= uses <= 128
            and type(reply) is int and 1000 <= reply <= 60000,
            'potion QA thresholds/budget/deadline outside explicit bounds')
    return {'server_source':str(Path(source).resolve()), 'allowed_items':list(items),
            'map_ids':args.mainline_maps, 'hp_percent':hp, 'mp_percent':mp,
            'max_uses':uses, 'reply_ms':reply,
            'isolated_no_food_sit':not getattr(args, 'hunt_food', ()) and getattr(args, 'hunt_recovery_hp', None) is None,
            **({'food_items':list(args.hunt_food)} if getattr(args, 'hunt_food', ()) else {})}


def faction_qa_options(args):
    """The case, never the harness, names the faction for quest 136."""
    faction, source = getattr(args, 'mainline_faction', None), getattr(args, 'faction_server_source', None)
    if faction is None and source is None:
        return None
    require(faction is not None and source is not None and args.scenario == 'mainline',
            'faction QA requires mainline with both --mainline-faction and --faction-server-source')
    return {'server_source': str(Path(source).resolve()), 'faction': faction, 'home': 6}


def movement_qa_options(args, oracle):
    values = [getattr(args, key, None) for key in
              ('movement_recovery_max_repaths', 'movement_recovery_reload_timeout_ms',
               'movement_recovery_retry_delay_ms')]
    cancel_values = [getattr(args, key, None) for key in
                     ('qa_movement_cancel_delay_ms', 'qa_movement_cancel_continue')]
    if all(value is None for value in values + cancel_values):
        return None, None
    require(all(value is not None for value in values), 'all movement recovery QA options must be explicit')
    require(oracle is not None and args.scenario == 'mainline' and args.wire_money_audit
            and not args.resume_oracle and not args.server_events,
            'movement recovery QA requires fresh wire-audited mainline Oracle')
    repaths, reload_ms, retry_ms = values
    require(all(type(x) is int for x in values) and 1 <= repaths <= 16
            and 1000 <= reload_ms <= 60000 and 1 <= retry_ms <= 60000,
            'movement recovery QA budget outside explicit bounds')
    options = {'max_repaths':repaths, 'reload_timeout_ms':reload_ms, 'retry_delay_ms':retry_ms,
               'arrival_tolerance':40, 'max_wait_ms':120000, 'max_waypoints':128}
    cancel = None
    if any(value is not None for value in cancel_values):
        delay, proceed = cancel_values
        require(type(delay) is int and 1 <= delay <= 60000 and type(proceed) is int and proceed in (0, 1),
                'QA movement cancellation requires explicit bounded delay and continue0/1')
        cancel = {'delay_ms':delay, 'continue_after_reconcile':proceed}
    return options, cancel


def movement_fault_qa_options(args, oracle, movement_options, movement_cancel):
    enabled = getattr(args, 'qa_drop_first_move', False)
    require(type(enabled) is bool, 'QA move fault requires an explicit boolean opt-in')
    if not enabled:
        return False
    require(oracle is not None and args.scenario == 'mainline' and args.count == 2
            and tuple(args.mainline_maps) == (6,) and args.wire_money_audit
            and not args.resume_oracle and not args.server_events
            and movement_options is not None and movement_cancel is None,
            'QA drop-first-move requires fresh2 map6 mainline Oracle with movement recovery and closed wire capture')
    require(not args.require_hunt and not args.require_portal and not args.allocate
            and not getattr(args, 'ground_loot', False) and not getattr(args, 'require_ground_loot', False)
            and not getattr(args, 'combat_potion', ()) and not getattr(args, 'hunt_food', ())
            and getattr(args, 'hunt_recovery_hp', None) is None
            and getattr(args, 'qa_recovery_exposure_ms', None) is None,
            'QA move fault must be separate from hunt/loot/potion/food/recovery/cancel cases')
    return True


def _fault_json_object(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, 'duplicate QA movement fault JSON field')
        result[key] = value
    return result


def check_movement_fault(capture, movement_proof, enabled, evidence):
    """Supplement the unchanged movement Oracle with explicit relay-loss proof.

    Client capture means received by relay. It never means upstream delivery.
    The full encoded-frame digest is a collector attestation; stripped capture
    independently binds its payload/record, not the omitted checksum/timing bytes.
    """
    artifact = Path(evidence) / 'qa-movement-fault.json'
    try:
        if not enabled:
            require(not artifact.exists(), 'unexpected movement fault without explicit QA opt-in')
            return None
        require(artifact.is_file(), 'movement fault NOT_EXERCISED: no dropped first C107')
        require(isinstance(capture, str) and capture.endswith('\n') and isinstance(movement_proof, dict)
                and movement_proof.get('trace', {}).get('closed') is True
                and movement_proof.get('wire_sha256') == hashlib.sha256(capture.encode()).hexdigest(),
                'movement fault requires the original validated complete closed trace')
        require(artifact.stat().st_size <= 8192, 'movement fault artifact exceeds bound')
        fault = json.loads(artifact.read_text(), object_pairs_hook=_fault_json_object)
        keys = {'schema','action','cmd','capture_boundary','forwarded','seq','conn','mono_ns',
                'capture_record_sha256','payload_sha256','wire_frame_sha256'}
        require(isinstance(fault, dict) and set(fault) == keys
                and type(fault['schema']) is int and fault['schema'] == 1
                and fault['action'] == 'DROP_FORWARD' and type(fault['cmd']) is int and fault['cmd'] == 107
                and fault['capture_boundary'] == 'client_to_relay_receive' and fault['forwarded'] is False,
                'invalid movement fault action/count/scope')
        require(all(type(fault[k]) is int and fault[k] > 0 for k in ('seq','conn','mono_ns'))
                and all(isinstance(fault[k], str) and re.fullmatch('[0-9a-f]{64}',fault[k])
                        for k in ('capture_record_sha256','payload_sha256','wire_frame_sha256')),
                'invalid movement fault identity/clock/hash')
        lines = capture.splitlines()
        require(all(len(line) <= 1024*1024 for line in lines), 'movement fault trace row exceeds bound')
        records = [json.loads(line,object_pairs_hook=_fault_json_object) for line in lines]
        require(records and records[-1]['kind'] == 'close'
                and len(records) == movement_proof['trace']['records'], 'movement fault trace not closed/exact')
        requests = [row for row in records if row.get('kind') == 'C' and row.get('cmd') == 107]
        require(len(requests) >= 2, 'movement fault lacks original move and distinct subsequent request')
        first = requests[0]
        require(all(fault[k] == first[k] for k in ('seq','conn','mono_ns','cmd')),
                'movement fault is not the exact first client C107')
        require(fault['capture_record_sha256'] == hashlib.sha256((lines[first['seq']-1]+'\n').encode()).hexdigest()
                and fault['payload_sha256'] == hashlib.sha256(bytes.fromhex(first['hex'])).hexdigest(),
                'movement fault record/payload provenance mismatch')
        actions = movement_proof.get('actions')
        require(isinstance(actions,list) and len(actions) >= 2
                and movement_proof.get('confirmed_cancellations') == 0
                and movement_proof.get('cancellation') is None and movement_proof.get('replans',0) >= 1,
                'movement fault requires nonarrival with bounded replan, not cancellation')
        original, following = actions[:2]
        require(original['move_seq'] == first['seq'] and original['connection'] == first['conn']
                and original['move_mono_ns'] == first['mono_ns'] and original['verdict'] == 'nonarrival'
                and original['status'] == 'rejected' and original['repath'] == 0,
                'dropped C107 does not match the original terminal nonarrival intent')
        require(original['started_ms']*1000000 <= fault['mono_ns'] < original['stop_mono_ns']
                < original['close_mono_ns'] < original['deadline_ms']*1000000
                and original['confirmed_ms'] < original['deadline_ms']
                and original['stop_delivery_ack'] == 'UNKNOWN',
                'movement fault lost original authority/deadline or claims a stop ACK')
        require(following['intent'] != original['intent'] and following['bot_id'] == original['bot_id']
                and following['authority'] == original['fresh_authority']
                and following['connection'] == original['fresh_connection']
                and following['origin'] == original['journal_fresh_position']
                and following['destination'] == original['destination']
                and all(following[k] == original[k] for k in ('task','map','purpose'))
                and following['repath'] == 1 <= movement_proof['options']['max_repaths']
                and following['started_ms'] >= original['confirmed_ms'] + movement_proof['options']['retry_delay_ms']
                and following['move_seq'] == requests[1]['seq'] > original['fresh_sync_request_seq'],
                'movement fault lacks a distinct bounded replan from exact fresh authority/origin')
        proof = {'basis':'explicit loopback relay loss + unchanged source/journal/closed-wire movement validation',
                 'dropped_client_moves':1,'fault':fault,'original_intent':original['intent'],
                 'replan_intent':following['intent'],'original_action':original,'next_action':following,
                 'replans':movement_proof['replans'],'wire_sha256':movement_proof['wire_sha256'],
                 'trace':movement_proof['trace'],
                 'movement_proof_sha256':hashlib.sha256(json.dumps(movement_proof,sort_keys=True,separators=(',',':')).encode()).hexdigest(),
                 'limits':['The first C107 was received by the QA relay and deliberately not forwarded; raw C107 is not proof of upstream delivery.',
                           'wire_frame_sha256 is the relay attestation of original encoded bytes; only retained payload and record hashes can be recomputed from this capture.',
                           'Fresh S104 position is the tested callback and durable journal, not a captured S104 payload. C413 delivery/ACK remains UNKNOWN.',
                           'Final GameDB remains a separate independent comparison; this component result does not establish full E2E PASS.']}
        (Path(evidence)/'movement-fault-oracle.json').write_text(json.dumps(
            {'result':'PASS','proof':proof,'full_e2e_pass':False},indent=2)+'\n')
        return proof
    except (RuntimeError,ValueError,TypeError,KeyError,IndexError,OSError) as exc:
        (Path(evidence)/'movement-fault-oracle-fail.json').write_text(json.dumps(
            {'result':'FAIL','error':str(exc),'enabled':enabled,
             'coverage':'NOT_EXERCISED' if 'NOT_EXERCISED' in str(exc) else 'FAILED',
             'full_e2e_pass':False},indent=2)+'\n')
        raise


def check_potion_receipts(bundle, before, chain, rows, contexts, options, capture, evidence):
    try:
        proof = validated_potion_ledger(bundle, before, chain, rows, contexts, options, capture)
        if proof is not None:
            require(proof['confirmed_uses'] > 0, 'potion NOT_EXERCISED')
            (Path(evidence)/'potion-oracle.json').write_text(json.dumps(
                {'result':'PASS', 'proof':proof, 'full_e2e_pass':False}, indent=2)+'\n')
        return proof
    except (RuntimeError, ValueError, TypeError, KeyError, OSError, ET.ParseError) as exc:
        (Path(evidence)/'potion-oracle-fail.json').write_text(json.dumps(
            {'result':'FAIL', 'error':str(exc), 'options':options,
             'coverage':'NOT_EXERCISED' if 'NOT_EXERCISED' in str(exc) else 'FAILED',
             'full_e2e_pass':False}, indent=2)+'\n')
        raise


def check_movement_receipts(bundle, before, chain, rows, contexts, options, cancel,
                            capture, worker_log, evidence):
    try:
        proof = validated_movement_ledger(bundle, before, chain, rows, contexts,
            wire_capture=capture, movement_options=options, movement_cancel=cancel, worker_log=worker_log)
        if proof is not None:
            require(proof['movements'] > 0, 'movement NOT_EXERCISED')
            (Path(evidence)/'movement-oracle.json').write_text(json.dumps(
                {'result':'PASS', 'proof':proof, 'full_e2e_pass':False}, indent=2)+'\n')
        return proof
    except (RuntimeError, ValueError, TypeError, KeyError, OSError, ET.ParseError) as exc:
        (Path(evidence)/'movement-oracle-fail.json').write_text(json.dumps(
            {'result':'FAIL', 'error':str(exc), 'options':options, 'cancel':cancel,
             'coverage':'NOT_EXERCISED' if 'NOT_EXERCISED' in str(exc) else 'FAILED',
             'full_e2e_pass':False}, indent=2)+'\n')
        raise


def check_loot_receipts(bundle, before, chain, rows, contexts, selections, options,
                        capture, evidence, required=False):
    try:
        proof = validated_loot_ledger(bundle, before, chain, rows, contexts,
                                      selections, capture, options)
        require(not required or proof is not None and proof['confirmed_pickups'] > 0,
                'ground-loot NOT_EXERCISED: no independently confirmed natural pickup')
        if proof is not None:
            (Path(evidence)/'ground-loot-oracle.json').write_text(json.dumps(
                {'result': 'PASS' if proof['confirmed_pickups'] else 'NOT_EXERCISED',
                 'proof': proof, 'full_e2e_pass': False}, indent=2)+'\n')
        return proof
    except (RuntimeError, ValueError, TypeError, KeyError, OSError, ET.ParseError) as exc:
        (Path(evidence)/'ground-loot-oracle-fail.json').write_text(json.dumps(
            {'result': 'FAIL', 'error': str(exc), 'selections': selections,
             'coverage': 'NOT_EXERCISED' if 'NOT_EXERCISED' in str(exc) else 'FAILED',
             'options': options, 'full_e2e_pass': False}, indent=2)+'\n')
        raise


def run(args):
    bundle = args.bundle.resolve(); manifest = json.loads((bundle/'components.json').read_text())
    resource_sha = resource_manifest(bundle)
    fixture = manifest.get('local_development_fixture')
    source_parity = manifest.get('mode') == 'direct-source-parity-qa-only' and not fixture
    if not source_parity:
        require(args.development_fixture, 'explicit --development-fixture required for old/reduced backend')
    else:
        require(resource_sha == manifest['resource_manifest_sha256'], 'resource hash mismatch')
    print(json.dumps({'source_parity':source_parity,'submodules':manifest.get('submodules'),
                      'fixture':fixture,'resource_sha256':resource_sha,'manager_sha256':digest(args.manager),
                      'worker_sha256':digest(args.worker)}),flush=True)
    require(os.environ.get('KTM_BOT_PASSWORD'), 'QA credential required')
    oracle=None
    if args.db_oracle:
        require(args.scenario=='mainline' and not args.allocate, 'DB oracle currently supports fixed-reward mainline only')
        oracle=GameDBOracle(bundle,args.db_oracle)
    food_items = getattr(args, 'hunt_food', ())
    if food_items:
        require(oracle is not None and args.scenario == 'mainline' and args.require_hunt and not args.resume_oracle,
                '--hunt-food requires fresh mainline --db-oracle --require-hunt')
    require(not getattr(args, 'food_shop', False) or food_items, '--food-shop requires --hunt-food')
    recovery_options = recovery_qa_options(args, oracle)
    recovery_exposure_timeout = recovery_exposure_qa_options(args, recovery_options)
    loot_options = loot_qa_options(args, oracle)
    potion_options = potion_qa_options(args, oracle)
    movement_options, movement_cancel = movement_qa_options(args, oracle)
    movement_fault = movement_fault_qa_options(args, oracle, movement_options, movement_cancel)
    before=None;resume=None;prefix=[];seeded=None
    if getattr(args,'seeded_role',None):
        match=re.fullmatch(r'(ktt[a-f0-9]{7}):(\d+):(\d+)',args.seeded_role)
        require(match and oracle is not None and args.wire_money_audit and not args.resume_oracle and
                potion_options is None and loot_options is None and 0<int(match[3])<args.count,
                'seeded role needs account:role:completed of a checkpointed QA role, and a wire-audited Oracle run')
        seeded=(match[1],int(match[2]),int(match[3]))
    if args.wire_money_audit:
        require(oracle is not None and not args.resume_oracle and not args.server_events,
                'wire money audit requires a fresh one-role mainline Oracle run, no alternate evidence')
    if args.resume_oracle:
        require(oracle is not None and args.scenario=='mainline' and not args.require_portal,
                'resume requires mainline DB oracle; a prior portal is not current-run proof')
        resume=json.loads(args.resume_oracle.read_text())
        require(resume.get('result')=='PASS','resume requires successful persisted oracle evidence')
        prefix=resume['expected']['chain']
        require(isinstance(prefix,list) and prefix and len(prefix)<args.count,'invalid prior completed chain')
        require(resume['before']['role']==resume['actual']['role'] and re.fullmatch(r'Pb[a-f0-9]{8}',resume['actual']['name']),
                'only previous isolated harness role can resume')
        # Independently recalculate prefix from original fresh baseline and
        # current resources, then prove the account still has that state.
        prior_kills=resume['expected'].get('kill_counts')
        require(not resume['expected'].get('food_consumption'),
                'resume after food use requires multi-run food authority review')
        require(not resume['expected'].get('recovery'),
                'resume after recovery requires multi-run recovery authority review')
        require(not prior_kills or 'wire_sha256' not in resume['expected'].get('monster_money',{}),
                'resume after wire-audited hunt requires multi-run wire attribution review')
        prior_events=(args.resume_oracle.parent/'server-money-events.tsv').read_text() if prior_kills else None
        proof=expected_mainline(bundle,resume['before'],prefix,prior_kills,prior_events,faction_options=faction_qa_options(args))
        if prior_kills:
            require(json.loads(json.dumps(proof['monster_money']))==resume['expected'].get('monster_money'), 'prior money evidence mismatch')
        compare_mainline(proof,resume['actual'])
        current=oracle.stable_snapshot(resume['actual']['role'],resume['actual']['name'])
        compare_mainline(proof,current)
        require(current==resume['actual'],'prior role state changed; no resume')
        before=resume['before']
    require(os.environ.get('KTM_BOT_HOST','127.0.0.1')=='127.0.0.1', 'loopback only')
    for port in (23011,23870):
        with socket.create_connection(('127.0.0.1',port),timeout=2): pass
    # Retain diagnostic logs and local BotStore evidence, not passwords.
    root=args.evidence.resolve(); root.mkdir(parents=True,exist_ok=False)
    directory=root/'knowledge'
    expected=None
    faction_options=faction_qa_options(args)
    if args.scenario=='mainline': expected=prepare_mainline(bundle,directory,args.count,resource_sha,args.max_shop_spend,args.mainline_maps,seeded[2] if seeded else len(prefix),food_items,recovery_options,loot_options,potion_options,movement_options,movement_cancel,getattr(args,'food_shop',False),faction_options)
    elif args.scenario=='party': prepare_party(bundle,directory,resource_sha,args.team_capacity,args.party_leave)
    else: prepare_portal(bundle,directory,resource_sha,args.destination)
    prepare_recovery_exposure(directory,recovery_exposure_timeout,root)
    if movement_fault:
        (root/'qa-movement-fault-config.json').write_text(json.dumps({
            'enabled':True,'action':'DROP_FORWARD','command':107,'count':1,
            'scope':'first complete client C107 on isolated loopback QA relay only',
            'capture_boundary':'client_to_relay_receive','full_e2e_pass':False},indent=2)+'\n')
    food_maps = json.loads((directory/'hunt-food-source.json').read_text())['maps'] if food_items else ()
    loot_selections = json.loads((directory/'ground-loot-source.json').read_text())['selections'] if loot_options else ()
    if prefix:require(expected[:len(prefix)]==prefix,'resume chain differs from source')
    if seeded:expected=expected[seeded[2]:]
    if args.allocate:
        require(args.scenario=='mainline','allocation requires naturally earned quest points')
        (directory/'attribute-policy.txt').write_text('1 1 1 1 4\n')
    db=root/'bots.sqlite'; token=secrets.token_hex(24); procs=[]
    prior_intents=set()
    prior_rows=set()
    if resume:
        # Resume the durable BotStore identity, not a new bot assigned an
        # existing higher-level role. Copy the stopped DB via SQLite backup.
        prior_db=args.resume_oracle.parent/'bots.sqlite'
        account='kt'+resume['actual']['name'][1:]
        with sqlite3.connect(prior_db.resolve().as_uri()+'?mode=ro',uri=True) as src:
            bots=src.execute('SELECT id,account,role_id,desired,status FROM bots').fetchall()
            require(bots==[(account,account,resume['actual']['role'],'offline','offline')], 'prior BotStore role or lifecycle mismatch')
            require(src.execute('SELECT COUNT(*) FROM leases WHERE expires<>0').fetchone()[0]==0,'prior BotStore lease still active')
            old=src.execute('SELECT bot_id,intent_id,operation,status,server_result FROM intents ORDER BY rowid').fetchall()
            require(old and all(x[0]==account and terminal_receipt(x[2],x[3],x[4]) for x in old),'prior BotStore contains unresolved intents')
            require(hunt_kill_counts(bundle,prefix,old)=={int(k):v for k,v in resume['expected'].get('kill_counts',{}).items()},'prior kill evidence mismatch')
            prior_rows=set(old)
            prior_intents={(x[0],x[1]) for x in old}
            with sqlite3.connect(db) as dest:src.backup(dest)
    with socket.socket() as s:
        s.bind(('127.0.0.1',0)); port=s.getsockname()[1]
    def spawn(name,argv,env):
        # Do not pass QA database credentials to Manager/Worker.
        env={k:v for k,v in env.items() if k!='MYSQL_PWD' and not k.startswith('KTM_QA_DB_')}
        log=(root/(name+'.log')).open('w')
        p=subprocess.Popen(argv,env=env,stdout=log,stderr=subprocess.STDOUT,start_new_session=True)
        procs.append((p,log)); return p
    def api(method,path,params=None):
        conn=http.client.HTTPConnection('127.0.0.1',port,timeout=3)
        try:
            conn.request(method,path+('?' + urllib.parse.urlencode(params) if params else ''),headers={'Authorization':'Bearer '+token})
            res=conn.getresponse(); payload=res.read(); require(res.status<400,f'API {path} {res.status}'); return json.loads(payload)
        finally: conn.close()
    try:
        manager=spawn('manager',[str(args.manager.resolve()),str(db),str(port)],dict(os.environ,KTM_ADMIN_TOKEN=token))
        for _ in range(100):
            try: api('GET','/health'); break
            except (OSError, RuntimeError):
                require(manager.poll() is None,'manager exited'); time.sleep(.05)
        else: raise RuntimeError('manager startup timeout')
        accounts=['kt'+resume['actual']['name'][1:]] if resume else ['ktb'+secrets.token_hex(4) for _ in range(2 if args.scenario=='party' else 1)]
        if seeded:accounts=[seeded[0]]
        for i,a in enumerate(accounts):
            if not resume:api('POST','/bot',{'id':a,'account':a,'world':'qa','group':'helpers','profile':'eco'})
            if seeded:
                with sqlite3.connect(db,timeout=5) as sql:
                    require(sql.execute('UPDATE bots SET role_id=? WHERE id=?',(seeded[1],a)).rowcount==1,'seeded bot not registered')
            settings=[]
            if args.scenario=='mainline': settings=[('main_quest','disabled' if oracle else 'enabled')]
            if args.scenario=='party': settings=[('party','lead' if i==0 else 'join'),('party_partner','P'+accounts[1-i][2:])]
            for key,value in settings: api('POST','/config',{'scope':'bot','subject':a,'key':key,'value':value})
            api('POST','/start',{'id':a})
        env=dict(os.environ,KTM_BOT_MAX_SESSIONS=str(len(accounts)),KTM_BOT_MAX_AUTH=str(len(accounts)),KTM_BOT_OBSERVE_GAMEPLAY='1',KTM_BOT_RUN_SECONDS='0',KTM_BOT_TEST_DISCONNECT_AFTER_SECONDS='0')
        key={'mainline':'KTM_BOT_MAIN_QUEST_DIR','party':'KTM_BOT_PARTY_DIR','portal':'KTM_BOT_QA_MOVE_DIR'}[args.scenario]
        env[key]=str(directory)
        if args.wire_money_audit:
            relay_command=[sys.executable,str(Path(__file__).with_name('wire_money_audit.py').resolve()),
                           '--output',str(root/'wire-money.jsonl'),'--ready',str(root/'wire-port.txt')]
            if movement_fault:
                relay_command += ['--qa-drop-first-move','--fault-output',str(root/'qa-movement-fault.json')]
            relay=spawn('wire-relay',relay_command,{})
            ready=root/'wire-port.txt'
            until=time.monotonic()+10
            while time.monotonic()<until:
                require(relay.poll() is None,'QA relay exited before ready')
                if ready.is_file():
                    port_text=ready.read_text().strip()
                    if port_text.isdigit() and 1<=int(port_text)<=65535:break
                time.sleep(.05)
            else:raise RuntimeError('QA relay startup timeout')
            env['KTM_BOT_GS_PORT']=port_text
        worker=spawn('worker',[str(args.worker.resolve()),str(db),'qa'],env)
        if oracle:
            # Create/enter through the normal protocol but hold quest policy
            # disabled until QA has independently sampled the fresh DB state.
            deadline=time.monotonic()+60
            while time.monotonic()<deadline:
                log=(root/'worker.log').read_text(errors='replace')
                match=re.search(r'async-bot-online=PASS bot='+re.escape(accounts[0])+r' role=(\d+) level=(\d+) map=(\d+)\b',log)
                require(worker.poll() is None,'worker exited before DB baseline')
                if match: break
                time.sleep(.2)
            else: raise RuntimeError('fresh role baseline not observed')
            current=oracle.stable_snapshot(int(match[1]),'P'+accounts[0][2:])
            if resume:
                require(current==resume['actual'],'resumed role differs from persisted proof')
                (root/'gamedb-resume.json').write_text(json.dumps(current,indent=2)+'\n')
            elif seeded:
                require(int(match[1])==seeded[1],'worker entered another role')
                before=dict(current,seeded=True)
            else:
                before=current
                require(before['level']==1 and before['xp']==0 and not before['history'] and before['main_task']==0 and int(match[2])==1 and int(match[3])==6,'not a fresh unseeded role in GameDB')
            (root/'gamedb-before.json').write_text(json.dumps(before,indent=2)+'\n')
            api('POST','/config',{'scope':'bot','subject':accounts[0],'key':'main_quest','value':'enabled'})
        terminal={'mainline':'main-quest=PASS','party':'b6-party=PASS','portal':'b1-portal=PASS'}[args.scenario]
        if args.party_leave: terminal='b6-party-leave=PASS'
        deadline=time.monotonic()+args.timeout
        while time.monotonic()<deadline:
            log=LOG_STAMP.sub('',(root/'worker.log').read_text(errors='replace'))
            require(worker.poll() is None and not any(x in log for x in ('main-quest=FAIL','main-loot=FAIL','combat-potion=FAIL','main-recovery=FAIL','main-qa-recovery-exposure=FAIL','b6-party=FAIL','b1-move=FAIL','b1-portal=FAIL')),'worker failed')
            if log.count(terminal)>=len(accounts):break
            time.sleep(.25)
        else: raise RuntimeError('gameplay proof timeout')
        with sqlite3.connect(db) as sql:
            rows=sql.execute('SELECT bot_id,intent_id,operation,status,server_result FROM intents ORDER BY rowid').fetchall()
            food_contexts=read_food_intents(sql)
            recovery_contexts=read_recovery_intents(sql)
            loot_contexts=read_loot_intents(sql) if loot_options or any(r[2] == LOOT_OPERATION for r in rows) else []
            potion_contexts=read_potion_intents(sql)
            movement_contexts=read_movement_intents(sql)
            require(prior_rows.issubset(set(rows)),'prior intent receipts changed')
            receipts=[(r[0],r[2],r[3],r[4]) for r in rows if (r[0],r[1]) not in prior_intents]
        check_recovery_opt_in(rows,recovery_contexts,recovery_options)
        check_recovery_exposure(log,recovery_exposure_timeout,root)
        require(not (seeded and recovery_options) or any(r[2]==REVIVE for r in rows),'checkpoint recovery run never died: NOT_EXERCISED')
        if food_items or food_contexts:
            (root/'food-intents.json').write_text(json.dumps({'intents': food_contexts,
                'rows': [r for r in rows if r[2] == FOOD_OPERATION]}, indent=2)+'\n')
            check_food_receipts(bundle,before,expected,rows,food_contexts,food_items,food_maps,root)
        if recovery_options is not None or recovery_contexts:
            (root/'recovery-intents.json').write_text(json.dumps({'intents': recovery_contexts,
                'rows': rows, 'options': recovery_options}, indent=2)+'\n')
        if loot_options is not None or any(r[2] == LOOT_OPERATION for r in rows):
            (root/'ground-loot-intents.json').write_text(json.dumps({'intents':loot_contexts,
                'rows':rows, 'selections':loot_selections, 'options':loot_options},indent=2)+'\n')
        if potion_options is not None or potion_contexts:
            (root/'potion-intents.json').write_text(json.dumps({'intents':potion_contexts,
                'rows':rows, 'options':potion_options},indent=2)+'\n')
        if movement_options is not None:
            (root/'movement-intents.json').write_text(json.dumps({'intents':movement_contexts,
                'rows':rows, 'options':movement_options, 'cancel':movement_cancel},indent=2)+'\n')
        require(receipts, 'missing journal receipts')
        # A cancelled/nonarriving move is not a server rejection. Its terminal
        # row is accepted only after the stopped, closed-trace validator below.
        if movement_options is None:
            require(all(terminal_receipt(op,status,receipt) for _,op,status,receipt in receipts),
                    'unresolved or missing journal receipts')
        if args.scenario=='mainline':
            completed=[int(x) for x in re.findall(r'main-task=COMPLETE task=(\d+)',log)]
            require(completed==expected[len(prefix):],'wrong quest chain')
            if args.require_hunt:
                hits=re.findall(r'main-hunt=HIT task=(\d+) target=(\d+) amount=(\d+) hp=(\d+) progress=(\d+)',log)
                require(any(int(h[2])>0 for h in hits) and any(int(h[2])>0 and int(h[3])==0 for h in hits),'missing positive server damage/kill proof')
            recovery_receipts=[r for r in receipts if r[1] in RECOVERY_OPERATIONS]
            loot_receipts=[r for r in receipts if r[1] == LOOT_OPERATION]
            potion_receipts=[r for r in receipts if r[1] == POTION_OPERATION]
            quest_receipts=[r for r in receipts if r[1] not in ('b3.attributes.allocate',LOOT_OPERATION,POTION_OPERATION) and r[1] not in RECOVERY_OPERATIONS]
            require(len(quest_receipts)==log.count('main-step=QUEUED')==log.count('main-step=CONFIRMED')+log.count('main-step=REJECTED')+log.count('main-step=RECONCILED'),'send/receipt mismatch')
            require(sum(r[2]=='rejected' and r[1]!='b1.move' for r in quest_receipts)==log.count('main-step=REJECTED'),'rejection receipt mismatch')
            require(sum(r[2]=='rejected' and r[1]=='b1.move' for r in quest_receipts)==log.count('main-step=RECONCILED'),
                    'movement reconciliation receipt mismatch')
            require(len(recovery_receipts)==log.count('main-recovery=QUEUED')==log.count('main-recovery=CONFIRMED'),
                    'recovery send/receipt mismatch')
            require(len(loot_receipts)==log.count('main-loot=QUEUED')==log.count('main-loot=CONFIRMED'),
                    'ground-loot send/receipt mismatch')
            require(len(potion_receipts)==log.count('combat-potion=QUEUED')==log.count('combat-potion=CONFIRMED'),
                    'potion send/receipt mismatch')
            if args.require_portal:
                revive_regions=sum(r[1] == REVIVE and ';map-transfer=1;region-entered=1;' in r[3] for r in recovery_receipts)
                require(log.count('main-portal=PASS')>0 and log.count('main-portal=PASS')+revive_regions==log.count('main-portal-region=PASS'),
                        'normal portal plus distinct revival region confirmation required')
            if args.allocate:
                require(len(receipts)==len(quest_receipts)+len(recovery_receipts)+len(loot_receipts)+len(potion_receipts)+1 and log.count('b3-attributes=QUEUED')==log.count('b3-attributes=PASS')==1,'missing real B3 allocation and fresh profile proof')
        elif args.scenario=='party':
            rows=re.findall(r'b6-party=PASS role=(\d+) peer=(\d+) team=(\d+) leader=(\d+) mode=(lead|join) members=(\d+) generation=(\d+)',log)
            require(len(rows)==2 and rows[0][0]!=rows[1][0] and rows[0][1]==rows[1][0] and rows[1][1]==rows[0][0] and rows[0][2:4]==rows[1][2:4] and all(r[5]=='2' for r in rows),'party membership mismatch')
            require(len(receipts)==(4 if args.party_leave else 3) and log.count('b6-chat=GREETING')==log.count('b6-chat=REPLY')==1,'missing party/chat proof')
            if args.party_leave:
                require(log.count('b6-party-goal=RELEASE_SIGNAL')==1 and log.count('b6-party-commitment=DENIED_EARLY_LEAVE')==1,'missing commitment gate proof')
                leaves=re.findall(r'b6-party-leave=PASS role=(\d+) peer=(\d+) old_team=(\d+) team=(-?\d+) members=(\d+) mode=(lead|join)',log)
                require(len(leaves)==2 and {r[5] for r in leaves}=={'lead','join'} and {r[0] for r in leaves}=={r[0] for r in rows} and
                        all(r[2]==rows[0][2] for r in leaves),'leave roster identity mismatch')
                follower=next(r for r in leaves if r[5]=='join');leader=next(r for r in leaves if r[5]=='lead')
                require(follower[3:5]==('-1','0') and leader[3:5] in (('-1','0'),(rows[0][2],'1')),'wrong post-leave server roster')
                require(sum('server team=-1;leader=' in r[3] and ';members=0;' in r[3] for r in receipts)==1,'missing durable leave receipt')
        else:
            require(log.count('b1-portal=QUEUED')==1 and log.count('b1-portal-region=PASS')==1 and len(receipts)==2,'same-socket + persistent portal proof required')
        if oracle:
            # Stop the session normally before checking persisted rows.
            api('POST','/stop',{'id':accounts[0]})
            end=time.monotonic()+10
            while time.monotonic()<end:
                if 'bot-stopped='+accounts[0] in (root/'worker.log').read_text(errors='replace'):break
                time.sleep(.2)
            else:raise RuntimeError('worker did not stop before DB assertion')
            kills=hunt_kill_counts(bundle,expected,rows)
            money_events=None; wire_capture=None
            if args.wire_money_audit:
                # Worker is stopped; await relay EOF/close for the final role connection.
                until=time.monotonic()+5
                while time.monotonic()<until:
                    require(relay.poll() is None,'QA relay exited during proof')
                    wire_capture=(root/'wire-money.jsonl').read_text()
                    if wire_capture.splitlines() and json.loads(wire_capture.splitlines()[-1]).get('kind')=='close':break
                    time.sleep(.1)
                else:raise RuntimeError('QA relay final connection not closed')
            elif kills:
                require(args.server_events is not None, 'hunt Oracle requires --server-events from the same isolated GameServer')
                # Await the asynchronously flushed source ledger. Retry only the
                # read, never any gameplay intent or expected value from DB.
                deadline=time.monotonic()+20; error=None
                while time.monotonic()<deadline:
                    try:
                        money_events=read_role_money_events(args.server_events,before['role'])
                        (root/'server-money-events.tsv').write_text(money_events)
                        expected_mainline(bundle,before,expected,kills,money_events,receipts=rows,
                                          food_intents=food_contexts,food_items=food_items,food_maps=food_maps,
                                          faction_options=faction_options)
                        error=None
                        break
                    except RuntimeError as exc:
                        error=str(exc); time.sleep(.5)
                if error is not None:
                    (root/'server-money-ledger-fail.json').write_text(json.dumps({'error':error,'kill_counts':kills},indent=2)+'\n')
                    raise RuntimeError(error)
            try:
                check_recovery_receipts(bundle,before,expected,rows,recovery_contexts,recovery_options,wire_capture,root)
                check_loot_receipts(bundle,before,expected,rows,loot_contexts,loot_selections,loot_options,
                                    wire_capture,root,getattr(args,'require_ground_loot',False))
                check_potion_receipts(bundle,before,expected,rows,potion_contexts,potion_options,wire_capture,root)
                movement_proof = check_movement_receipts(bundle,before,expected,rows,movement_contexts,
                    movement_options,movement_cancel,wire_capture,log,root)
                check_movement_fault(wire_capture,movement_proof,movement_fault,root)
                accepted_moves = set() if movement_proof is None else {
                    (a['bot_id'],a['intent'],a['status']) for a in movement_proof['actions']}
                require(all(terminal_receipt(r[2],r[3],r[4],
                    validated_movement=(r[0],r[1],r[3]) in accepted_moves) for r in rows),
                    'unresolved or independently unproven journal receipt')
                verify_mainline(oracle,before,expected,root,kill_counts=kills,money_events=money_events,
                                wire_capture=wire_capture,receipts=rows,food_intents=food_contexts,
                                food_items=food_items,food_maps=food_maps,recovery_intents=recovery_contexts,
                                recovery_options=recovery_options,loot_intents=loot_contexts,
                                loot_selections=loot_selections,loot_options=loot_options,
                                potion_intents=potion_contexts,potion_options=potion_options,
                                movement_intents=movement_contexts,movement_options=movement_options,
                                movement_cancel=movement_cancel,worker_log=log,food_shop=getattr(args,'food_shop',False),
                                faction_options=faction_options)
            except (RuntimeError, ValueError, TypeError, KeyError, OSError, ET.ParseError) as exc:
                if food_items:
                    (root/'food-oracle-fail.json').write_text(json.dumps({'result':'FAIL',
                        'stage':'mainline expected/persisted comparison with food', 'error':str(exc),
                        'allowed_items':list(food_items),'maps':list(food_maps),'full_e2e_pass':False},indent=2)+'\n')
                if recovery_options is not None and not (root/'recovery-oracle-fail.json').exists():
                    (root/'recovery-oracle-fail.json').write_text(json.dumps({'result':'FAIL',
                        'stage':'mainline expected/persisted comparison with recovery', 'error':str(exc),
                        'options':recovery_options,'full_e2e_pass':False},indent=2)+'\n')
                raise
        print(f'local-gameplay=PASS scenario={args.scenario} receipts={len(receipts)} source_parity={source_parity} db_oracle={bool(oracle)} start={"checkpoint" if seeded else "fresh"}',flush=True)
    except (Exception, KeyboardInterrupt) as exc:
        if movement_fault and not (root/'movement-fault-oracle-fail.json').exists():
            (root/'movement-fault-oracle-fail.json').write_text(json.dumps({
                'result':'FAIL','stage':'gameplay did not complete full fault/replan/persisted verification',
                'error':str(exc) or type(exc).__name__,
                'coverage':'INCOMPLETE' if (root/'qa-movement-fault.json').exists() else 'NOT_EXERCISED',
                'full_e2e_pass':False},indent=2)+'\n')
        for name, options in (('potion',potion_options),('movement',movement_options),('ground-loot',loot_options)):
            if options is not None and not (root/(name+'-oracle-fail.json')).exists():
                (root/(name+'-oracle-fail.json')).write_text(json.dumps({'result':'FAIL',
                    'stage':'gameplay did not complete full component verification',
                    'error':str(exc) or type(exc).__name__, 'options':options,
                    'full_e2e_pass':False},indent=2)+'\n')
        if recovery_options is not None and not (root/'recovery-oracle-fail.json').exists():
            (root/'recovery-oracle-fail.json').write_text(json.dumps({'result':'FAIL',
                'stage':'gameplay did not complete recovery verification',
                'error':str(exc) or type(exc).__name__, 'options':recovery_options,'full_e2e_pass':False},indent=2)+'\n')
        raise
    finally:
        for p,log in reversed(procs):
            if p.poll() is None:
                try: os.killpg(p.pid,signal.SIGTERM); p.wait(timeout=8)
                except subprocess.TimeoutExpired: os.killpg(p.pid,signal.SIGKILL); p.wait(timeout=3)
                except ProcessLookupError: pass
            log.close()
        if recovery_exposure_timeout is not None and not (root/'qa-recovery-exposure-check.json').exists():
            exposure_lines = [line for line in (root/'worker.log').read_text(errors='replace').splitlines()
                              if line.startswith('main-qa-recovery-exposure=')] if (root/'worker.log').exists() else []
            (root/'qa-recovery-exposure-check.json').write_text(json.dumps({
                'result': 'DIAGNOSTIC_ONLY', 'timeout_ms': recovery_exposure_timeout,
                'lines': exposure_lines, 'full_e2e_pass': False}, indent=2) + '\n')
        if food_items and db.is_file() and not (root/'food-intents.json').exists():
            try:
                with sqlite3.connect(db.resolve().as_uri()+'?mode=ro',uri=True) as sql:
                    contexts=read_food_intents(sql)
                    food_rows=sql.execute('SELECT bot_id,intent_id,operation,status,server_result FROM intents '
                                          'WHERE operation=? ORDER BY rowid',(FOOD_OPERATION,)).fetchall()
                (root/'food-intents.json').write_text(json.dumps({'result':'DIAGNOSTIC_ONLY',
                    'intents':contexts,'rows':food_rows},indent=2)+'\n')
            except (sqlite3.Error, OSError) as exc:
                print('food-intents diagnostic unavailable: '+type(exc).__name__,flush=True)
        if recovery_options is not None and db.is_file() and not (root/'recovery-intents.json').exists():
            try:
                with sqlite3.connect(db.resolve().as_uri()+'?mode=ro',uri=True) as sql:
                    contexts=read_recovery_intents(sql)
                    recovery_rows=sql.execute('SELECT bot_id,intent_id,operation,status,server_result FROM intents ORDER BY rowid').fetchall()
                (root/'recovery-intents.json').write_text(json.dumps({'result':'DIAGNOSTIC_ONLY',
                    'intents':contexts,'rows':recovery_rows,'options':recovery_options},indent=2)+'\n')
            except (sqlite3.Error, OSError) as exc:
                print('recovery-intents diagnostic unavailable: '+type(exc).__name__,flush=True)
        for name, enabled, reader, options in (
                ('ground-loot',loot_options is not None,read_loot_intents,loot_options),
                ('potion',potion_options is not None,read_potion_intents,potion_options),
                ('movement',movement_options is not None,read_movement_intents,movement_options)):
            if enabled and db.is_file() and not (root/(name+'-intents.json')).exists():
                try:
                    with sqlite3.connect(db.resolve().as_uri()+'?mode=ro',uri=True) as sql:
                        contexts=reader(sql)
                        diagnostic_rows=sql.execute('SELECT bot_id,intent_id,operation,status,server_result FROM intents ORDER BY rowid').fetchall()
                    (root/(name+'-intents.json')).write_text(json.dumps({'result':'DIAGNOSTIC_ONLY',
                        'intents':contexts,'rows':diagnostic_rows,'options':options},indent=2)+'\n')
                except (sqlite3.Error, OSError) as exc:
                    print(name+'-intents diagnostic unavailable: '+type(exc).__name__,flush=True)
        if oracle and before and not (root/'gamedb-oracle.json').exists():
            # Diagnostic state for a FAILED scenario; never promote partial
            # progress to PASS. Keep original test failure authoritative.
            try:
                actual=oracle.stable_snapshot(before['role'],before['name'])
                (root/'gamedb-diagnostic.json').write_text(json.dumps({'result':'DIAGNOSTIC_ONLY','actual':actual},indent=2)+'\n')
            except Exception as exc:
                print('gamedb-diagnostic unavailable: '+type(exc).__name__,flush=True)
        if (root/'worker.log').exists():
            lines=(root/'worker.log').read_text(errors='replace').splitlines()
            print('\n'.join(l for l in lines if any(x in l for x in ('main-','b6-','b1-','b3-','async-bot-online','worker-summary','gameplay-session-reload')))[-16000:],flush=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('bundle','manager','worker','evidence'): p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--scenario',choices=['mainline','party','portal'],required=True)
    p.add_argument('--development-fixture',action='store_true')
    p.add_argument('--db-oracle',type=Path,help='private 0600 loopback QA SELECT-only connection file (never passed to worker)')
    p.add_argument('--count',type=int,default=6)
    p.add_argument('--resume-oracle',type=Path,help='resume prior PASS role through normal login; count remains total chain length')
    p.add_argument('--seeded-role',metavar='ACCOUNT:ROLE:COMPLETED',help='start from an already loaded QA checkpoint after COMPLETED quests; --count stays the total chain length; never a level-1 proof')
    p.add_argument('--wire-money-audit',action='store_true',help='fresh isolated one-role QA TCP relay for independent raw wallet evidence')
    p.add_argument('--server-events',type=Path,help='QA-only real GameServer Events directory; full role money ledger required for hunt Oracle')
    p.add_argument('--require-hunt',action='store_true',help='require actual own damage and kill evidence in this run')
    p.add_argument('--ground-loot',action='store_true',help='explicit normal ground-drop pickup policy for fresh wire-audited source hunt')
    p.add_argument('--require-ground-loot',action='store_true',help='require at least one independently proven natural pickup; RNG absence is NOT_EXERCISED')
    p.add_argument('--combat-potion',type=int,action='append',default=[],metavar='ITEM_ID',help='explicit ordinary potion item; earned through normal source rewards')
    p.add_argument('--potion-hp-percent',type=int,default=None)
    p.add_argument('--potion-mp-percent',type=int,default=None)
    p.add_argument('--potion-max-uses',type=int,default=None)
    p.add_argument('--potion-reply-ms',type=int,default=None)
    p.add_argument('--potion-server-source',type=Path,default=None,help='exact reviewed server source; QA only')
    p.add_argument('--movement-recovery-max-repaths',type=int,default=None)
    p.add_argument('--movement-recovery-reload-timeout-ms',type=int,default=None)
    p.add_argument('--movement-recovery-retry-delay-ms',type=int,default=None)
    p.add_argument('--qa-movement-cancel-delay-ms',type=int,default=None)
    p.add_argument('--qa-movement-cancel-continue',type=int,default=None,choices=(0,1))
    p.add_argument('--qa-drop-first-move',action='store_true',help='separate fresh2 map6 QA: drop forwarding of exactly the first complete C107, then require source/journal-proven nonarrival and distinct bounded replan')
    p.add_argument('--hunt-food',type=int,action='append',default=[],metavar='ITEM_ID',
                   help='explicit reviewed food item, repeatable; disabled by default; requires fresh mainline Oracle hunt')
    p.add_argument('--food-shop',action='store_true',
                   help='let the bot restock --hunt-food items at the reviewed tavern (bound silver, then silver if allowed)')
    p.add_argument('--hunt-recovery-hp',type=int,default=None,metavar='PERCENT',
                   help='explicit ordinary recovery HP target; requires the other recovery options and fresh wire-audited Oracle hunt')
    p.add_argument('--recovery-max-revives',type=int,default=None,help='explicit bounded ordinary town revival count')
    p.add_argument('--recovery-sit-timeout-ms',type=int,default=None,help='explicit bounded sitting recovery timeout')
    p.add_argument('--recovery-entry-settle-ms',type=int,default=None,help='explicit bounded heuristic delay after fresh entry; actual server posture and HP receipts remain mandatory')
    p.add_argument('--recovery-server-source',type=Path,default=None,help='exact reviewed GameServer source; QA only, never sent to worker')
    p.add_argument('--qa-recovery-exposure-ms',type=int,default=None,
                   help='explicit one-use online QA admission hold after a confirmed nonlethal hit; requires fresh recovery QA, bounded own-death wait1000..1800000ms')
    p.add_argument('--mainline-maps',type=lambda x:tuple(map(int,x.split(','))),default=(6,),help='explicit bounded verified maps for this QA case; runtime chooses gates from config')
    p.add_argument('--mainline-faction',type=int,default=None,help='explicit faction ID for the JoinFaction quest; no default')
    p.add_argument('--faction-server-source',type=Path,default=None,help='exact GameServer source for the faction gifts; QA only, never sent to worker')
    p.add_argument('--require-portal',action='store_true',help='require a normal portal send and fresh destination proof for mainline')
    p.add_argument('--max-shop-spend',type=int,default=100,help='per-purchase bound silver cap for isolated QA only')
    p.add_argument('--allocate',action='store_true',help='B3 opt-in: allocate 4 naturally earned points after mainline, verify persistence')
    p.add_argument('--party-leave',action='store_true',help='isolated QA: prove commitment gate and both server rosters after release/leave')
    p.add_argument('--team-capacity',type=int,default=0,help='verified from exact source KTTeamManager.MaxTeamSize')
    p.add_argument('--destination',type=int,default=28)
    p.add_argument('--timeout',type=int,default=360)
    args=p.parse_args()
    if args.party_leave and args.scenario!='party':p.error('--party-leave requires party scenario')
    run(args)
