#!/usr/bin/env python3
"""Local-only gameplay integration harness; never silently treats a reduced/old backend as acceptance.

Start a real isolated QA server first. Resource metadata is taken from the same
bundle the server runs. This harness writes only BotStore and per-bot behavior config
(config/README.md) through the normal Manager API; it does not seed GameDB or alter rules.

Worker hiện tại (worker::run + bộ não gameplay) lấy map, NPC, cổng, quái, nhiệm vụ thẳng từ KTM_BOT_GAME_CONFIG và
mọi ngưỡng từ config hành vi: harness không còn ghi policy.txt hay file luật ghim SHA (hunt-food.txt, ground-loot,
quest-shop, item-use...). Các tùy chọn QA cũ được đổi thành khóa config hành vi tương ứng của bot. Lane portal, party
và forced disconnect đã chuyển thành test hành vi C++ (tests/gameplay/s4_brain.cpp, src/gameplay/social/tests,
src/worker/tests/run_test.cpp) vì worker từ chối cờ QA của đường cũ.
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
from quest_shop_source import rules_for
from supply_oracle import tavern_rules
from quest_food_source import food_rules
from quest_loot_source import loot_rules
from loot_oracle import OPERATION as LOOT_OPERATION, read_loot_intents, validated_loot_ledger
from quest_potion_source import potion_rules
from potion_oracle import OPERATION as POTION_OPERATION, read_potion_intents, validated_potion_ledger
from movement_oracle import read_movement_intents, validated_movement_ledger
from food_oracle import OPERATION as FOOD_OPERATION, read_food_intents, validated_food_ledger
from quest_recovery_source import recovery_rules
import worker_log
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


def prepare_mainline(bundle, directory, count, resource_sha, max_shop_spend=100, map_ids=(6,), completed_prefix=0,
                     food_items=(), recovery_options=None, loot_options=None, potion_options=None,
                     movement_options=None, movement_cancel=None, food_shop=False):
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
    # Worker đọc SystemTasks.xml, map, NPC, cổng, quái thẳng từ KTM_BOT_GAME_CONFIG; ở đây chỉ dựng
    # chỉ mục để đối chiếu bằng chứng. Thư mục chỉ giữ bằng chứng nguồn (*.json), worker không đọc.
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
    config = digest(task_file)
    index_sha = hashlib.sha256((index + npcs).encode()).hexdigest()
    # Giới hạn lượt QA và công tắc từng phần: khóa config hành vi của bot (thay policy.txt và các file luật cũ).
    behavior = {'quest_max_completed': count-completed_prefix}
    shop_rules=rules_for(bundle,folder,6,[tasks[x] for x in expected])
    if shop_rules:
        require(0<max_shop_spend<=2147483647,'invalid isolated QA bound-silver spending cap')
        behavior['buy_max_spend'] = max_shop_spend
    hunts=[]
    for map_id in sorted(map_ids):
        hunts.extend(hunt_rules(bundle,map_metadata(bundle,map_id),map_id,[tasks[x] for x in expected]))
    food = None
    loot = None
    if loot_options is not None:
        require(hunts and completed_prefix == 0, 'ground-loot QA requires a fresh reviewed source hunt')
        selections = sorted({(row['map'], row['monster']) for row in hunts})
        loot = loot_rules(bundle, selections)
        behavior.update(loot=True, loot_radius=loot_options['radius'], loot_reply_ms=loot_options['reply_ms'],
                        loot_gap_ms=loot_options['request_gap_ms'], loot_max_requests=loot_options['max_requests'])
        (directory/'ground-loot-source.json').write_text(json.dumps(loot, indent=2)+'\n')
    else:
        behavior['loot'] = False
    if food_items:
        require(hunts, 'explicit food policy requires a reviewed source hunt')
        food = food_rules(bundle, food_items, sorted({row['map'] for row in hunts}))
        (directory/'hunt-food-source.json').write_text(json.dumps(food, indent=2)+'\n')
        behavior.update(food_eat=True, food_buy=bool(food_shop))
        if food_shop:
            # Mua lại ở tửu lâu theo GameData; bằng chứng nguồn chỉ để đối chiếu.
            shop = tavern_rules(bundle, food_items)
            (directory/'food-shop-source.json').write_text(json.dumps(shop, indent=2, ensure_ascii=False)+'\n')
    else:
        behavior.update(food_eat=False, food_buy=False)
    recovery = None
    if recovery_options is not None:
        require(hunts, 'recovery QA requires a reviewed source hunt')
        recovery = recovery_rules(bundle, **{k: v for k, v in recovery_options.items() if k != 'optional'})
        behavior.update(revive=True, revive_max=recovery_options['max_revives'],
                        sit_hp_percent=recovery_options['hp_percent'], sit_timeout_ms=recovery_options['sit_timeout_ms'])
        if 'sit_entry_settle_ms' in recovery_options:
            behavior['sit_entry_settle_ms'] = recovery_options['sit_entry_settle_ms']
        (directory/'hunt-recovery-source.json').write_text(json.dumps(recovery, indent=2)+'\n')
    else:
        behavior['revive'] = False
    potion = None
    if potion_options is not None:
        require(hunts and completed_prefix == 0, 'potion QA requires a fresh reviewed hunt')
        potion = potion_rules(bundle, potion_options['server_source'], potion_options['allowed_items'],
            potion_options['map_ids'], hp_percent=potion_options['hp_percent'],
            mp_percent=potion_options['mp_percent'], max_uses=potion_options['max_uses'],
            reply_ms=potion_options['reply_ms'])
        behavior.update(potion=True, potion_hp_percent=potion_options['hp_percent'],
                        potion_mp_percent=potion_options['mp_percent'], potion_max_uses=potion_options['max_uses'],
                        potion_reply_ms=potion_options['reply_ms'])
    else:
        behavior['potion'] = False
    if movement_options is not None:
        require(completed_prefix == 0 and
                all(movement_options[k] == v for k, v in
                    (('arrival_tolerance', 40), ('max_wait_ms', 120000), ('max_waypoints', 128))),
                'movement QA must match generated host route policy')
        behavior.update(stuck_recovery=True, stuck_max_repaths=movement_options['max_repaths'],
                        stuck_reload_timeout_ms=movement_options['reload_timeout_ms'],
                        stuck_retry_ms=movement_options['retry_delay_ms'],
                        arrival_tolerance=movement_options['arrival_tolerance'],
                        move_wait_ms=movement_options['max_wait_ms'], max_waypoints=movement_options['max_waypoints'])
        (directory/'movement-recovery-source.json').write_text(json.dumps({
            'options':movement_options, 'behavior':{k: v for k, v in behavior.items() if k.startswith('stuck_')},
            'source':'source-qualified normal C107/C413 + disconnect/fresh S104 reconciliation',
            'fresh104_payload_captured':False},indent=2)+'\n')
    require(movement_cancel is None, 'QA movement cancellation hook was removed with the old worker')
    print(json.dumps({'scenario': 'mainline', 'expected_tasks': expected, 'task_sha256': config,
                      'reviewed_hunt_rules':hunts,'completed_prefix':completed_prefix,
                      'map_index_sha256': index_sha, 'behavior': behavior,
                      'reviewed_shop_rules':shop_rules,'reviewed_food':food,'reviewed_recovery':recovery,
                      'reviewed_ground_loot':loot, 'reviewed_potions':potion,
                      'movement_options':movement_options, 'qa_movement_cancel':movement_cancel,
                      'map_ids':list(map_ids),'portal_index_sha256':hashlib.sha256(''.join(portals).encode()).hexdigest()}), flush=True)
    return expected, behavior


def terminal_receipt(operation, status, receipt, *, validated_movement=False):
    return bool(receipt) and (status == 'confirmed' or (status == 'rejected' and (
        (operation == 'b1.move' and validated_movement) or
        (operation == 'b1.combat.cast' and re.fullmatch(
            r'server hunt-rejected task=\d+;map=\d+;actor=\d+;ack=(?:0|1|2|3|4|5|6|7|10|11|12|13|14|15|16|17|18|19;target-dead=1)',receipt)))))


def check_food_receipts(bundle, before, chain, rows, contexts, items, maps, evidence, game_sha=None):
    """Preserve a concrete failure even if expected-state calculation raises."""
    try:
        proof = validated_food_ledger(bundle, before, chain, rows, contexts, items, maps, game_sha)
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
    if getattr(args, 'recovery_optional', False):
        options['optional'] = True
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


def check_recovery_receipts(bundle, before, chain, rows, contexts, options, capture, evidence, game_sha=None):
    """Keep wire/journal validation separate from the final persisted comparison."""
    try:
        proof = validated_recovery_ledger(bundle, before, chain, rows, contexts, options, capture, game_sha)
    except (RuntimeError, ValueError, TypeError, KeyError, OSError, ET.ParseError) as exc:
        (Path(evidence)/'recovery-oracle-fail.json').write_text(json.dumps({
            'result': 'FAIL', 'stage': 'recovery source/journal/raw-wire validation', 'error': str(exc),
            'coverage': 'INCOMPLETE' if any(row[2] == REVIVE for row in rows) else 'NOT_EXERCISED',
            'options': options, 'full_e2e_pass': False}, indent=2)+'\n')
        raise
    if proof is not None:
        (Path(evidence)/'recovery-journal-check.json').write_text(json.dumps({
            'result': 'WIRE_JOURNAL_VALIDATED' if proof['completed_cycles'] else 'NOT_EXERCISED', 'full_e2e_pass': False, 'proof': proof}, indent=2)+'\n')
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


def check_potion_receipts(bundle, before, chain, rows, contexts, options, capture, evidence, game_sha=None):
    try:
        proof = validated_potion_ledger(bundle, before, chain, rows, contexts, options, capture, game_sha)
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
                        capture, evidence, required=False, game_sha=None):
    try:
        proof = validated_loot_ledger(bundle, before, chain, rows, contexts,
                                      selections, capture, options, game_sha)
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
    # Worker hiện tại từ chối KTM_BOT_PARTY_DIR/KTM_BOT_QA_MOVE_DIR; lane party/portal là test hành vi C++.
    require(args.scenario == 'mainline', 'party/portal lanes moved to C++ behavior tests (s4_brain, social party_lane)')
    require(not args.allocate, '--allocate removed: build allocates potential from behavior config (potential_mode)')
    require(getattr(args, 'qa_recovery_exposure_ms', None) is None,
            '--qa-recovery-exposure-ms removed: worker QA admission hold was deleted with the old worker')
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
        proof=expected_mainline(bundle,resume['before'],prefix,prior_kills,prior_events)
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
    expected,behavior=prepare_mainline(bundle,directory,args.count,resource_sha,args.max_shop_spend,args.mainline_maps,seeded[2] if seeded else len(prefix),food_items,recovery_options,loot_options,potion_options,movement_options,movement_cancel,getattr(args,'food_shop',False))
    # Config hành vi của lượt: schema và mặc định của đúng bản repo này, ghi đè riêng bot qua API manager.
    behavior_dir=root/'behavior'; behavior_dir.mkdir()
    for name in ('behavior.schema.json','behavior.default.json'):
        (behavior_dir/name).write_bytes((Path(__file__).resolve().parent.parent/'config'/name).read_bytes())
    if movement_fault:
        (root/'qa-movement-fault-config.json').write_text(json.dumps({
            'enabled':True,'action':'DROP_FORWARD','command':107,'count':1,
            'scope':'first complete client C107 on isolated loopback QA relay only',
            'capture_boundary':'client_to_relay_receive','full_e2e_pass':False},indent=2)+'\n')
    food_maps = json.loads((directory/'hunt-food-source.json').read_text())['maps'] if food_items else ()
    loot_selections = json.loads((directory/'ground-loot-source.json').read_text())['selections'] if loot_options else ()
    if prefix:require(expected[:len(prefix)]==prefix,'resume chain differs from source')
    if seeded:expected=expected[seeded[2]:]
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
    def api(method,path,params=None,body=None):
        conn=http.client.HTTPConnection('127.0.0.1',port,timeout=3)
        try:
            conn.request(method,path+('?' + urllib.parse.urlencode(params) if params else ''),
                         body=None if body is None else json.dumps(body).encode(),
                         headers={'Authorization':'Bearer '+token})
            res=conn.getresponse(); payload=res.read(); require(res.status<400,f'API {path} {res.status} {payload[:300]!r}'); return json.loads(payload)
        finally: conn.close()
    def bot_behavior(bot,patch):
        """JSON merge patch lên bots/<bot>.json qua API manager (config/README.md, mục API manager)."""
        current=api('GET','/behavior',{'scope':'bot','subject':bot})
        api('POST','/behavior',{'scope':'bot','subject':bot,'base':current['sha'],'actor':'integration_b_local'},patch)
    try:
        manager=spawn('manager',[str(args.manager.resolve()),str(db),str(port)],
                      dict(os.environ,KTM_ADMIN_TOKEN=token,KTM_BOT_BEHAVIOR_DIR=str(behavior_dir)))
        for _ in range(100):
            try: api('GET','/health'); break
            except (OSError, RuntimeError):
                require(manager.poll() is None,'manager exited'); time.sleep(.05)
        else: raise RuntimeError('manager startup timeout')
        accounts=['kt'+resume['actual']['name'][1:]] if resume else ['ktb'+secrets.token_hex(4)]
        if seeded:accounts=[seeded[0]]
        for i,a in enumerate(accounts):
            if not resume:api('POST','/bot',{'id':a,'account':a,'world':'qa','group':'helpers','profile':'eco'})
            if seeded:
                with sqlite3.connect(db,timeout=5) as sql:
                    require(sql.execute('UPDATE bots SET role_id=? WHERE id=?',(seeded[1],a)).rowcount==1,'seeded bot not registered')
            # Có Oracle: giữ chính tuyến và hồi sinh tắt tới khi đã chụp trạng thái GameDB ban đầu.
            hold={'activity_main_quest':False,'revive':False} if oracle else {'activity_main_quest':True}
            bot_behavior(a,dict(behavior,**hold))
            api('POST','/start',{'id':a})
        env=dict(os.environ,KTM_BOT_MAX_SESSIONS=str(len(accounts)),KTM_BOT_MAX_AUTH=str(len(accounts)),KTM_BOT_OBSERVE_GAMEPLAY='1',KTM_BOT_RUN_SECONDS='0',
                 KTM_BOT_BEHAVIOR_DIR=str(behavior_dir),KTM_BOT_GAME_CONFIG=str(bundle/'resources/Config'))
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
            bot_behavior(accounts[0],{'activity_main_quest':True,'revive':behavior['revive']})
        terminal='main-quest=PASS'
        deadline=time.monotonic()+args.timeout
        while time.monotonic()<deadline:
            log=(root/'worker.log').read_text(errors='replace')
            require(worker.poll() is None and not any(x in log for x in ('main-quest=FAIL','main-loot=FAIL','combat-potion=FAIL','main-recovery=FAIL','behavior-config=INVALID')),'worker failed')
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
            check_food_receipts(bundle,before,expected,rows,food_contexts,food_items,food_maps,root,worker_log.game_sha(log))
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
        game_sha=worker_log.game_sha(log)
        (root/'worker-log-check.json').write_text(json.dumps({'game_sha':game_sha,
            'routes':worker_log.route_plans(log),'travels':worker_log.travels(log),'portals':worker_log.portals(log),
            'behavior':worker_log.behavior_configs(log)},indent=2)+'\n')
        completed=worker_log.completed_tasks(log)
        require(completed==expected[len(prefix):],'wrong quest chain')
        if args.require_hunt:
            hits=worker_log.hunt_hits(log)
            require(any(h['amount']>0 for h in hits) and any(h['amount']>0 and h['hp']==0 for h in hits),'missing positive server damage/kill proof')
        recovery_receipts=[r for r in receipts if r[1] in RECOVERY_OPERATIONS]
        loot_receipts=[r for r in receipts if r[1] == LOOT_OPERATION]
        potion_receipts=[r for r in receipts if r[1] == POTION_OPERATION]
        worker_log.check_steps(log,receipts,RECOVERY_OPERATIONS)
        require(len(recovery_receipts)==worker_log.count(log,'main-recovery','QUEUED')==worker_log.count(log,'main-recovery','CONFIRMED'),
                'recovery send/receipt mismatch')
        require(len(loot_receipts)==worker_log.count(log,'main-loot','QUEUED')==worker_log.count(log,'main-loot','CONFIRMED'),
                'ground-loot send/receipt mismatch')
        require(len(potion_receipts)==worker_log.count(log,'combat-potion','QUEUED')==
                worker_log.count(log,'combat-potion','CONFIRMED')+worker_log.count(log,'combat-potion','RECONCILED'),
                'potion send/receipt mismatch')
        if args.require_portal:
            revive_regions=sum(r[1] == REVIVE and ';map-transfer=1;region-entered=1;' in r[3] for r in recovery_receipts)
            # Xa Phu cũng vào vùng mới (main-portal-region=PASS) nên đếm cả chặng Xa Phu đã qua.
            regions=len(worker_log.portals(log))+len(worker_log.travels(log))+revive_regions
            require(worker_log.portals(log) and regions==worker_log.count(log,'main-portal-region','PASS'),
                    'normal portal plus distinct revival region confirmation required')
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
                                          game_sha=game_sha)
                        error=None
                        break
                    except RuntimeError as exc:
                        error=str(exc); time.sleep(.5)
                if error is not None:
                    (root/'server-money-ledger-fail.json').write_text(json.dumps({'error':error,'kill_counts':kills},indent=2)+'\n')
                    raise RuntimeError(error)
            try:
                check_recovery_receipts(bundle,before,expected,rows,recovery_contexts,recovery_options,wire_capture,root,game_sha)
                check_loot_receipts(bundle,before,expected,rows,loot_contexts,loot_selections,loot_options,
                                    wire_capture,root,getattr(args,'require_ground_loot',False),game_sha)
                check_potion_receipts(bundle,before,expected,rows,potion_contexts,potion_options,wire_capture,root,game_sha)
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
                                game_sha=game_sha)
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
    p.add_argument('--scenario',choices=['mainline'],default='mainline',
                   help='party/portal lanes are C++ behavior tests now (worker rejects their old QA flags)')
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
    p.add_argument('--recovery-optional',action='store_true',help='a run without any death is NOT_EXERCISED, not FAIL; any death must still complete a full cycle')
    p.add_argument('--recovery-max-revives',type=int,default=None,help='explicit bounded ordinary town revival count')
    p.add_argument('--recovery-sit-timeout-ms',type=int,default=None,help='explicit bounded sitting recovery timeout')
    p.add_argument('--recovery-entry-settle-ms',type=int,default=None,help='explicit bounded heuristic delay after fresh entry; actual server posture and HP receipts remain mandatory')
    p.add_argument('--recovery-server-source',type=Path,default=None,help='exact reviewed GameServer source; QA only, never sent to worker')
    p.add_argument('--qa-recovery-exposure-ms',type=int,default=None,
                   help='explicit one-use online QA admission hold after a confirmed nonlethal hit; requires fresh recovery QA, bounded own-death wait1000..1800000ms')
    p.add_argument('--mainline-maps',type=lambda x:tuple(map(int,x.split(','))),default=(6,),help='explicit bounded verified maps for this QA case; runtime chooses gates from config')
    p.add_argument('--require-portal',action='store_true',help='require a normal portal send and fresh destination proof for mainline')
    p.add_argument('--max-shop-spend',type=int,default=100,help='per-purchase bound silver cap for isolated QA only')
    p.add_argument('--allocate',action='store_true',help='removed: build allocates potential from behavior config')
    p.add_argument('--timeout',type=int,default=360)
    args=p.parse_args()
    run(args)
