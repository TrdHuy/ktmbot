"""Independent ordinary-potion consumption and observed-recovery proof.

Inputs are source, original intent/authority, initial SELECT snapshot and closed
raw capture. Final GameDB state is never read here. Cmd166 has no causal item ID:
this establishes consumption plus own selected-vital rise, never exact healing.
"""
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET
import zlib

from quest_food_source import food_rules
from quest_potion_source import potion_rules
from recovery_oracle import _protobuf, _ints
from wire_money_audit import CLIENT_PAYLOAD_COMMANDS, SERVER_PAYLOAD_COMMANDS

OPERATION = 'b1.potion.use'
HOST = ('task', 'started-ms', 'deadline-ms', 'reply-ms')
BEFORE = ('item', 'db', 'count-before', 'slot', 'forge', 'site', 'binding', 'index',
          'resource', 'map', 'level', 'hp-before', 'mp-before', 'max-hp', 'max-mp',
          'threshold', 'buff', 'duration', 'source-per-tick', 'potion-source')
AFTER = ('count-after', 'consumed', 'own-vital-rise', 'hp-after', 'mp-after',
         'causal-item-id', 'proof')
AUTHORITY = ('bot-hex', 'world-hex', 'role', 'lease', 'generation')
OPTIONS = {'server_source', 'allowed_items', 'map_ids', 'hp_percent', 'mp_percent',
           'max_uses', 'reply_ms', 'isolated_no_food_sit'}
# Optional: reviewed food items eaten in the same run. With a food buff active an
# HP potion is proven by one own raw 166 rising more than that food's tick, or, when
# too little HP is missing for such a tick, by own HP reaching its maximum.
FOOD_OPTION = 'food_items'
FED_PROOFS = ('consumption-and-tick-above-food', 'consumption-and-full-under-food')
PROOFS = ('consumption-and-own-vital-rise',) + FED_PROOFS
PULSES = {23, 112, 613, 831}
COMPRESSED = {107, 119, 122, 123, 130, 147, 166, 413, 45009, 45014, 45022}
MAX_INFLATED = 4 * 1024 * 1024


def require(value, message):
    if not value:
        raise RuntimeError(message)


def read_potion_intents(sql):
    """SELECT original ordered potion contexts/authority from a stopped BotStore."""
    columns = ('bot_id', 'intent_id', 'operation', 'before_state', 'world',
               'role_id', 'lease_epoch', 'connection_generation')
    rows = sql.execute(
        'SELECT i.bot_id,i.intent_id,i.operation,i.before_state,a.world,a.role_id,'
        'a.lease_epoch,a.connection_generation FROM intents i '
        'LEFT JOIN gameplay_intent_authority a '
        'ON a.bot_id=i.bot_id AND a.intent_id=i.intent_id '
        'WHERE i.operation=? ORDER BY i.rowid', (OPERATION,)).fetchall()
    return [dict(zip(columns, row)) for row in rows]


def _fields(text, names, prefix=''):
    require(isinstance(text, str) and text.startswith(prefix), 'invalid potion journal text')
    parts = [part.split('=', 1) for part in text[len(prefix):].split(';')]
    require(all(len(p) == 2 for p in parts) and tuple(k for k, _ in parts) == names,
            'invalid potion journal fields/order')
    result = {}
    for key, value in parts:
        if key == 'potion-source':
            require(re.fullmatch('[0-9a-f]{64}', value), 'invalid potion source digest')
        elif key in ('bot-hex', 'world-hex'):
            require(re.fullmatch('(?:[0-9a-f]{2})+', value), 'invalid potion authority encoding')
            try:
                value = bytes.fromhex(value).decode('utf-8')
            except (ValueError, UnicodeError) as exc:
                raise RuntimeError('invalid potion authority encoding') from exc
        elif key == 'proof':
            require(value in PROOFS, 'unreviewed causal potion proof claim')
        else:
            require(re.fullmatch(r'-?(?:0|[1-9][0-9]*)', value, re.ASCII), 'invalid potion journal integer')
            value = int(value)
            require(-1 <= value <= 9223372036854775807, 'out-of-range potion journal integer')
        result[key] = value
    return result


def _journal(before, chain, receipts, contexts, rules, tasks, food_growth=None, game_sha=None):
    require(chain and len(set(chain)) == len(chain) and all(type(x) is int for x in chain),
            'invalid potion quest chain')
    require(type(before.get('role')) is int and before['role'] > 0 and before.get('level') == 1
            and before.get('xp') == 0 and before.get('main_task') == 0 and before.get('history') == [],
            'potion oracle requires original unseeded level1 SELECT baseline')
    require(all(isinstance(r, (tuple, list)) and len(r) == 5 for r in receipts)
            and len({r[0] for r in receipts}) <= 1 and len({(r[0], r[1]) for r in receipts}) == len(receipts),
            'duplicate/foreign potion journal')
    authorities = {}
    for row in contexts:
        key = (row.get('bot_id'), row.get('intent_id'))
        require(all(isinstance(v, str) and v for v in key) and key not in authorities
                and row.get('operation') == OPERATION and isinstance(row.get('world'), str) and row['world']
                and all(type(row.get(k)) is int and 0 < row[k] <= 9223372036854775807
                        for k in ('role_id', 'lease_epoch', 'connection_generation')),
                'missing/duplicate/invalid original potion authority')
        authorities[key] = row
    items = {row['item']: row for row in rules['items']}
    permissions = {(row['map'], row['item']) for row in rules['permissions']}
    actions, used, worlds = [], set(), set()
    last_authority = last_confirmed = last_rule = None
    last_task = -1
    for index, (bot, intent, operation, status, receipt) in enumerate(receipts):
        if operation != OPERATION:
            continue
        key = (bot, intent)
        require(key in authorities and status == 'confirmed', 'unresolved/missing original potion intent')
        context = authorities[key]; used.add(key); worlds.add(context['world'])
        original = _fields(context.get('before_state'), HOST + BEFORE)
        fed = isinstance(receipt, str) and any(f';proof={p};' in receipt for p in FED_PROOFS)
        result = _fields(receipt, ('task', 'confirmed-ms') + BEFORE + AFTER + (('food-margin',) if fed else ()) + AUTHORITY,
                         'server potion ')
        require(not fed or (food_growth and result['food-margin'] > 0), 'food-aware potion proof without reviewed food')
        require(all(result[k] == original[k] for k in BEFORE + ('task',)),
                'potion receipt changed original context/instance/vitals')
        authority = (bot, context['world'], context['role_id'], context['lease_epoch'], context['connection_generation'])
        require(tuple(result[k] for k in AUTHORITY) == authority and context['role_id'] == before['role'],
                'stale/foreign potion authority')
        require(last_authority is None or authority[3:] >= last_authority[3:], 'potion authority moved backwards')
        last_authority = authority
        rule = items.get(result['item'])
        require(rule and result['potion-source'] == game_sha and
                (result['map'], result['item']) in permissions and result['resource'] == rule['resource']
                and result['buff'] == rule['buff'] and result['duration'] == rule['duration_ms']
                and result['source-per-tick'] == rule['per_tick'] and result['level'] >= max(1, rule['min_level'])
                and result['threshold'] == rules['thresholds'][rule['resource']],
                'potion contradicts source-qualified item/map/effect rule')
        require(result['db'] > 0 and 0 < result['count-before'] <= 2147483647
                and result['count-after'] == result['count-before'] - 1 and result['consumed'] == 1
                and result['slot'] == -1 and result['site'] == 0 and result['forge'] == 0
                and result['binding'] in (0, 1) and 0 <= result['index'] <= 2147483647
                and result['own-vital-rise'] == 1 and result['causal-item-id'] == 0,
                'invalid exact potion instance/consumption proof')
        require(0 < result['hp-before'] <= result['max-hp'] <= 2147483647
                and 0 <= result['mp-before'] <= result['max-mp'] <= 2147483647 and result['max-mp'] > 0
                and 0 < result['hp-after'] <= result['max-hp']
                and 0 <= result['mp-after'] <= result['max-mp'], 'invalid potion vital bounds')
        vital = 'hp' if rule['resource'] == 0 else 'mp'
        require((fed or result[vital+'-after'] > result[vital+'-before']) and
                result[vital+'-before']*100//result['max-'+vital] <= result['threshold'],
                'potion lacks selected-vital deficit and observed rise')
        require(not fed or (rule['resource'] == 0 and result['food-margin'] < rule['per_tick']),
                'food-aware proof needs an HP potion whose tick exceeds the food tick')
        require(result['proof'] != FED_PROOFS[1] or result['hp-after'] == result['max-hp'],
                'full-HP potion proof without full HP')
        require(0 < original['started-ms'] < original['deadline-ms']
                and original['reply-ms'] == rules['reply_ms']
                and original['deadline-ms'] - original['started-ms'] == original['reply-ms']
                and original['started-ms'] <= result['confirmed-ms'] < original['deadline-ms'],
                'potion host confirmation outside original deadline')
        if last_confirmed is not None:
            require(original['started-ms'] >= last_confirmed + last_rule['duration_ms'] + last_rule['item_click_ms'],
                    'potion reused before source duration/click gap')
        last_confirmed, last_rule = result['confirmed-ms'], rule
        task = tasks.get(result['task'], {})
        require(result['task'] in chain and task.get('TargetType') in ('1', '2')
                and int(task.get('TargetMapCode', '-1')) in (-4, -1, 0, result['map']),
                'potion is outside source hunt task/map')
        require(chain.index(result['task']) >= last_task, 'potion task order moved backwards')
        last_task = chain.index(result['task'])
        actions.append({'intent': intent, 'journal_index': index, 'authority': authority,
                        'original': original, 'fields': result, 'rule': rule})
    require(used == set(authorities) and len(worlds) <= 1, 'orphan potion authority or multiple worlds')
    require(actions, 'potion NOT_EXERCISED')
    require(len(actions) <= rules['max_uses'], 'potion configured use budget exceeded')
    # Derive narrow availability before each hunt from source rewards, not final
    # DB counts. The full mainline oracle independently handles all other items.
    available = Counter()
    for row in before.get('goods', ()):
        require(isinstance(row, (list, tuple)) and len(row) == 5 and all(type(x) is int for x in row),
                'invalid initial potion bag')
        _, item, count, binding, slot = row
        require(count > 0 and binding in (0, 1) and slot >= -1, 'invalid initial potion bag values')
        require(item not in items, 'selected potion present before natural source reward')
        available[item] += count
    for i, task_id in enumerate(chain):
        task = tasks.get(task_id)
        require(task and task.get('TaskClass') == '0' and (i == 0 or int(task.get('PrevTask', '-1')) == chain[i-1]),
                'broken source potion acquisition chain')
        for action in actions:
            f = action['fields']
            if f['task'] == task_id:
                require(available[f['item']] >= f['count-before'], 'potion consumed before source-derived acquisition')
                available[f['item']] -= 1
        for reward in filter(None, task.get('Taskaward', '').split('#')):
            pieces = reward.split(',')
            if len(pieces) == 3 and pieces[0].isdecimal() and int(pieces[0]) in items:
                require(pieces[1].isdecimal() and int(pieces[1]) > 0, 'invalid source potion reward')
                available[int(pieces[0])] += int(pieces[1])
    return actions


def _inflate(data, command):
    if command not in COMPRESSED or len(data) < 3 or data[0] != 0x78 or (data[0]*256+data[1]) % 31:
        return data
    try:
        stream = zlib.decompressobj(); decoded = stream.decompress(data, MAX_INFLATED+1)
        require(len(decoded) <= MAX_INFLATED and stream.eof and not stream.unused_data and not stream.unconsumed_tail,
                'oversized/truncated/concatenated potion compressed payload')
        return decoded
    except zlib.error as exc:
        raise RuntimeError('invalid potion compressed payload') from exc


def _mixed(data, numbers, strings=(), repeated=(), longs=()):
    out = {}
    for tag, value in _protobuf(data):
        require(tag in numbers or tag in strings or tag in repeated, 'unexpected potion protobuf field')
        require(tag not in out or tag in repeated, 'duplicate potion protobuf field')
        if tag in numbers:
            require(type(value) is int, 'wrong potion protobuf numeric type')
            if value >= 1 << 63: value -= 1 << 64
            require(-2147483648 <= value <= (9223372036854775807 if tag in longs else 2147483647),
                    'out-of-range potion wire value')
        else:
            require(isinstance(value, bytes), 'wrong potion protobuf container type')
        out[tag] = value
    return out


def _addition(data):
    f = _mixed(data, {1,2,3,4,5,6,7,8,10,11,13,15}, {9,14}, {12})
    row = dict(role=f.get(1,0), db=f.get(2,0), item=f.get(3,0), forge=f.get(4,0), count=f.get(5,0),
               binding=f.get(6,0), site=f.get(7,0), index=f.get(11,0), slot=f.get(13,-1), complete=True)
    require(row['role'] > 0 and row['db'] > 0 and row['item'] > 0 and row['count'] > 0 and row['forge'] >= 0
            and row['binding'] in (0,1) and row['slot'] >= -1 and row['index'] >= 0, 'invalid raw potion bag addition')
    return row


def _use(data):
    role = None; ids = []
    for tag, value in _protobuf(data):
        require(tag in (1,2) and type(value) is int and 0 < value <= 2147483647, 'invalid raw item use')
        if tag == 1:
            require(role is None, 'duplicate item-use actor'); role = value
        else: ids.append(value)
    require(role is not None and 1 <= len(ids) <= 2 and len(set(ids)) == len(ids), 'invalid item-use instance list')
    return role, ids


def _wire(before, actions, rules, recovery_items, capture, food_growth=None):
    require(isinstance(capture, str) and capture and capture.endswith('\n'), 'missing/truncated potion trace')
    position = before.get('position', '').split(':')
    require(len(position) == 4 and all(re.fullmatch('[0-9]+', x) for x in position), 'missing initial potion map')
    current_map = int(position[0]); require(current_map > 0, 'invalid initial potion map')
    role = before['role']; bag = {}
    for db, item, count, binding, slot in before.get('goods', ()):
        require(db > 0 and db not in bag, 'duplicate/invalid initial potion instance')
        bag[db] = dict(db=db, item=item, count=count, binding=binding, slot=slot, site=0, complete=False)
    selected = set(r['item'] for r in rules['items'])
    excluded = set(rules['excluded_buffs']); active_buffs = {}
    food_growth = food_growth or {}
    last_seq, last_stamp, cursor = 0, -1, 0
    active = pending = health = None
    sitting = False
    opened, connections, authorities = set(), {}, {}
    proofs = []

    def finish():
        nonlocal pending
        if pending is None: return
        action = pending['action']; f = action['fields']; original = action['original']
        require('bag_seq' in pending and 'health_seq' in pending, 'incomplete independent potion receipts')
        require(max(pending['bag_mono_ns'], pending['health_mono_ns'])//1000000 <= f['confirmed-ms'],
                'potion host confirmed before raw receipts')
        current = bag.get(f['db'])
        require((current is None if f['count-after'] == 0 else current is not None and current['count'] == f['count-after']),
                'raw potion bag count disagrees with confirmed result')
        require(health and health['hp'] == f['hp-after'] and health['mp'] == f['mp-after']
                and health['max_hp'] == f['max-hp'] and health['max_mp'] == f['max-mp'] and current_map == f['map'],
                'raw potion vital/map closure differs from receipt')
        proof = {k:v for k,v in pending.items() if k != 'action'}
        proof.update(intent=action['intent'], task=f['task'], map=f['map'], item=f['item'], db=f['db'],
                     count_before=f['count-before'], count_after=f['count-after'], consumed=1,
                     resource=f['resource'], hp_before=f['hp-before'], mp_before=f['mp-before'],
                     hp_after=f['hp-after'], mp_after=f['mp-after'], authority=action['authority'],
                     started_ms=original['started-ms'], deadline_ms=original['deadline-ms'], confirmed_ms=f['confirmed-ms'])
        proofs.append(proof); pending = None

    def fence(stamp):
        original = pending['action']['original']
        require(original['started-ms']*1000000 <= stamp < original['deadline-ms']*1000000,
                'raw potion receipt/request outside original deadline')

    for line in capture.splitlines():
        try: row = json.loads(line)
        except (ValueError, TypeError) as exc: raise RuntimeError('malformed potion trace JSON') from exc
        seq, conn, kind, stamp = (row.get(k) for k in ('seq','conn','kind','mono_ns'))
        require(type(seq) is int and seq == last_seq+1 and type(conn) is int and conn > 0
                and type(stamp) is int and stamp >= 0 and stamp >= last_stamp, 'potion trace sequence/clock gap')
        last_seq, last_stamp = seq, stamp
        # Host time is persisted at millisecond precision; do not accidentally
        # count later unrelated gameplay as part of an already confirmed use.
        if pending and stamp//1000000 > pending['action']['fields']['confirmed-ms']:
            finish()
        if kind == 'open':
            require(active is None and conn not in opened and set(row) == {'seq','conn','kind','mono_ns'},
                    'overlapping/invalid potion connection')
            opened.add(conn); active=conn; health=None; sitting=False; continue
        require(conn == active, 'potion trace event outside active connection')
        if kind == 'close':
            require(set(row) == {'seq','conn','kind','mono_ns'}, 'invalid potion close record')
            if pending:
                require(stamp//1000000 >= pending['action']['fields']['confirmed-ms'], 'potion connection closed before confirmation')
            finish(); active=None; continue
        require(kind in ('C','S'), 'potion relay error/unrecognized event')
        cmd = row.get('cmd'); require(type(cmd) is int and 0 < cmd <= 65535, 'invalid potion command')
        allowed = cmd in (CLIENT_PAYLOAD_COMMANDS if kind == 'C' else SERVER_PAYLOAD_COMMANDS)
        expected = {'seq','conn','kind','mono_ns','cmd'} | ({'hex'} if allowed else set())
        require((kind == 'C' or allowed) and set(row) == expected, 'potion capture whitelist/privacy mismatch')
        data = b''
        if allowed:
            require(isinstance(row['hex'], str) and re.fullmatch('(?:[0-9a-f]{2})*', row['hex'])
                    and len(row['hex']) <= 262142, 'invalid bounded potion payload')
            data = bytes.fromhex(row['hex'])
            if kind == 'S': data = _inflate(data, cmd)
        if kind == 'C':
            if cmd not in PULSES and pending:
                require(stamp//1000000 >= pending['action']['fields']['confirmed-ms'], 'another side effect before potion confirmation')
                finish()
            if cmd == 50008:
                f = _ints(data, 5, long_fields=(5,))
                if f.get(4,0) == 8: sitting=True
            if cmd != 160: continue
            actor, ids = _use(data)
            require(actor == role and all(db in bag for db in ids), 'raw use lacks known own inventory')
            potion = [db for db in ids if bag[db]['item'] in selected]
            if not potion:
                require(not any(bag[db]['item'] in recovery_items for db in ids),
                        'unreviewed competing recovery item use in isolated potion trace')
                continue
            require(len(ids) == 1 and len(potion) == 1 and cursor < len(actions), 'unjournaled/combined raw potion request')
            action=actions[cursor]; cursor+=1; f=action['fields']; current=bag[ids[0]]
            require(current.get('complete') and all(current[k] == f[v] for k,v in
                    (('db','db'),('item','item'),('count','count-before'),('binding','binding'),('slot','slot'),
                     ('forge','forge'),('site','site'))), 'potion before instance differs from prior raw addition/ledger')
            # The server renumbers bag cells after every login in a reply the relay does not
            # retain. The cell is not identity: it must only match the raw 131 receipt below.
            current['index'] = f['index']
            require(current_map == f['map'] and health and health['hp'] == f['hp-before'] and health['mp'] == f['mp-before']
                    and health['max_hp'] == f['max-hp'] and health['max_mp'] == f['max-mp'],
                    'potion original vitals/map differ from prior raw state')
            require(not sitting, 'sitting during potion')
            if active_buffs:
                margin = 0
                for buff in active_buffs:
                    eligible = [hp for level, hp in food_growth.get(buff, ()) if f['level'] >= level]
                    require(eligible, 'competing known recovery buff during potion')
                    margin = max(margin, max(eligible))
                require(f.get('food-margin') == margin, 'food-aware potion margin differs from raw buffs and source')
            else:
                require('food-margin' not in f, 'food-aware potion proof without a raw food buff')
            authority=action['authority']
            require(connections.get(conn,authority) == authority and authorities.get(authority,conn) == conn,
                    'potion connection contradicts original full authority')
            connections[conn],authorities[authority]=authority,conn
            pending={'action':action,'conn':conn,'request_seq':seq,'request_mono_ns':stamp,
                     'baseline_health_seq':health['seq']}; fence(stamp)
            require(stamp//1000000 <= f['confirmed-ms'], 'potion host confirmed before request')
            continue
        if cmd == 123:
            f=_ints(data,8,unsigned_fields=(8,))
            if f.get(1,0) == role and f.get(7,0) == -1:
                require(pending is None and f.get(3,0)>0, 'map transfer during potion');current_map=f[3];sitting=False
        elif cmd == 45015:
            f=_mixed(data,set(range(1,8)),{8},longs={4,5})
            if f.get(1,0) == role and f.get(2,0) in excluded:
                require(f.get(7,0) in (0,1), 'invalid recovery buff transition')
                if f.get(7,0) == 1:
                    # Neither a new nor a refreshed recovery buff may overlap a pending potion.
                    require(pending is None, 'competing recovery buff appeared during potion')
                    active_buffs[f[2]] = f.get(6,0)
                else: active_buffs.pop(f[2], None)
        elif cmd == 50007:
            f=_ints(data,5)
            if f.get(1,0) == role:
                # G2C: actor,direction,x,y,action (C2G places action at4).
                sitting=f.get(5,0)==8
                require(pending is None or not sitting, 'sitting appeared during potion')
        elif cmd == 183:
            require(re.fullmatch(rb'[1-9][0-9]*',data), 'malformed raw death actor')
            require(pending is None or int(data) != role, 'own death during potion')
        elif cmd in (45014, 45022):
            messages = [data]
            if cmd == 45022:
                fields = _protobuf(data)
                require(all(tag == 1 and isinstance(value, bytes) for tag, value in fields),
                        'invalid potion incoming hit batch')
                messages = [value for _, value in fields]
            for message in messages:
                hit = _ints(message, 5)
                # Source/core resolve_hit writes only incoming, nonzero-kind
                # own-target HP. It supplies neither MP nor vital maxima and
                # cannot replace the independent post-use own166 proof.
                if hit.get(2, 0) == role and hit.get(1, 0) != role and hit.get(3, 0) != 0:
                    hp = hit.get(5, 0)
                    require(0 <= hp <= 2147483647, 'invalid own hit HP baseline')
                    require(pending is None or hp > 0, 'own killing hit during potion')
                    if health is not None:
                        health = dict(health, hp=hp, seq=seq)
        elif cmd == 166:
            f=_ints(data,7)
            if f.get(1,0) == role:
                if set(f)=={1}:
                    # Role still loading after entry: the server reports no vitals at all.
                    require(pending is None,'own vitals missing during potion');health=None
                    continue
                hp,mp,mhp,mmp=(f.get(k,0) for k in (2,3,5,6))
                require(0<=hp<=mhp<=2147483647 and mhp>0 and 0<=mp<=mmp<=2147483647 and mmp>0,
                        'invalid own raw potion vitals')
                previous=None if health is None else health['hp']
                health=dict(hp=hp,mp=mp,max_hp=mhp,max_mp=mmp,seq=seq)
                if pending:
                    fence(stamp); target=pending['action']['fields']
                    require(hp>0 and (mhp,mmp)==(target['max-hp'],target['max-mp']), 'potion vital maxima or life changed')
                    vital='hp' if target['resource']==0 else 'mp'
                    if 'food-margin' in target:
                        if previous is not None and hp-previous > target['food-margin']: pending['rise']=True
                        if (pending.get('rise') if target['proof']==FED_PROOFS[0] else hp==mhp) and (hp,mp)==(target['hp-after'],target['mp-after']):
                            pending['health_seq']=seq;pending['health_mono_ns']=stamp
                    elif health[vital] > target[vital+'-before'] and (hp,mp)==(target['hp-after'],target['mp-after']):
                        pending['health_seq']=seq;pending['health_mono_ns']=stamp
        elif cmd in (130,131):
            if cmd==130:
                changed=_addition(data);require(changed['role']==role,'foreign raw bag addition')
                old=bag.get(changed['db'])
                if old:
                    require(pending is None and all(old[k]==changed[k] for k in ('item','count','binding','slot','site')),
                            'duplicate/conflicting bag addition during potion')
            else:
                f=_ints(data,8)
                require(f.get(1,0)>=0,'raw inventory refusal')
                old=bag.get(f.get(3,0));require(old is not None,'bag delta lacks known original instance')
                changed=old.copy();changed.update(count=f.get(6,0),slot=f.get(4,0),site=f.get(5,0),index=f.get(7,0))
                if f.get(2,0)==1:changed['binding']=1
                require(changed['count']>=0,'negative raw inventory count')
                if pending and changed['db']==pending['action']['fields']['db']:
                    fence(stamp); target=pending['action']['fields']
                    require('bag_seq' not in pending and f.get(1,0)==0 and f.get(2,0)==3 and f.get(8,0)==0
                            and changed['count']==old['count']-1==target['count-after']
                            and all(changed.get(k)==old.get(k)==target[v] for k,v in
                                    (('db','db'),('item','item'),('slot','slot'),('site','site'),('forge','forge'),
                                     ('binding','binding'),('index','index'))), 'conflicting/duplicate exact potion decrement')
                    pending['bag_seq']=seq;pending['bag_mono_ns']=stamp
            if changed['count']>0 and changed['site']==0:bag[changed['db']]=changed
            else:bag.pop(changed['db'],None)
    require(active is None and opened and pending is None and cursor==len(actions) and len(proofs)==len(actions),
            'unclosed/incomplete potion trace or missing raw action')
    return proofs, {'records':last_seq,'connections':len(opened),'closed':True}


def validated_potion_ledger(bundle, before, chain, receipts, contexts=(), potion_options=None, wire_capture=None, game_sha=None):
    selected=[r for r in receipts if isinstance(r,(list,tuple)) and len(r)==5 and r[2]==OPERATION]
    if potion_options is None:
        require(not selected and not contexts,'potion receipts without explicit policy')
        return None
    require(isinstance(potion_options,dict) and set(potion_options)-{FOOD_OPTION}==OPTIONS
            and type(potion_options['isolated_no_food_sit']) is bool,'missing/invalid potion options')
    options=potion_options
    food_items=list(options.get(FOOD_OPTION) or ())
    require(not (food_items and options['isolated_no_food_sit']), 'potion isolation flag contradicts food options')
    food_growth={}
    if food_items:
        food=food_rules(bundle,food_items,options['map_ids'])
        for row in food['items']:
            food_growth.setdefault(row['buff'],[]).append((row['min_level'],row['life_growth']))
    rules=potion_rules(bundle,options['server_source'],options['allowed_items'],options['map_ids'],
        hp_percent=options['hp_percent'],mp_percent=options['mp_percent'],max_uses=options['max_uses'],reply_ms=options['reply_ms'])
    config=Path(bundle)/'resources/Config/Config'
    tasks={int(t.get('ID')):t.attrib for t in ET.parse(config/'KT_Task/SystemTasks.xml').iter('Task')}
    # potion-source= là SHA config server worker đã nạp (dòng gameplay=ON game_sha= của log worker).
    require(isinstance(game_sha,str) and re.fullmatch(r'[0-9a-f]{64}',game_sha),
            'potion oracle needs the worker game_sha (gameplay=ON game_sha=)')
    actions=_journal(before,chain,receipts,contexts,rules,tasks,food_growth,game_sha)
    recovery_items={int(item.get('ItemID')) for item in ET.parse(config/'KT_Item/Other/medicine.xml').iter('ItemData')
                    if item.get('Genre')=='17' and any(p.get('MagicName') in
                        ('lifepotion_v','manapotion_v','lifegrow_v','managrow_v') and int(p.get('Value','0'))>0
                        for p in item.findall('MedicineProp'))}
    # Eating a reviewed food is not a competing potion; its buff is checked per use.
    proofs,trace=_wire(before,actions,rules,recovery_items-set(food_items),wire_capture,food_growth)
    consumed=Counter(p['item'] for p in proofs)
    return {'basis':'source + original authority/deadline + closed raw160/131/166; final DB is comparison only',
            'confirmed_uses':len(proofs),'consumed':dict(sorted(consumed.items())),'uses':proofs,'source':rules,
            'wire_sha256':hashlib.sha256(wire_capture.encode()).hexdigest(),'trace':trace,
            'proof_scope':'exact-instance consumption and own selected-vital increase; no causal item ID or exact heal amount',
            'limitations':['Raw104 is intentionally not retained. Initial known-buff absence is enforced by the tested runtime snapshot gate, not independently reconstructed by this decoder.',
                           'Known live recovery buffs and sitting during the admitted window are rejected. Other server regeneration/modifiers are not causally identifiable in166.',
                           'Host time is checked at recorded millisecond precision against floor(mono_ns/1e6).',
                           'The relay verified framing before retaining payloads; this ledger cannot recheck stripped frame bytes or unobserved traffic after close.']}
