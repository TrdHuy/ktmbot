"""Independent B1 ground-pickup proof from closed raw capture and original intents.

Định dạng hiện tại (gameplay/loot/evidence.hpp, combat/hunter.cpp): biên nhận nhặt `server loot ...`, trường
`loot-source=` là SHA config server worker đã nạp (`gameplay=ON game_sha=`); ý định đánh ghi
`task;map;monster;actor;hp;skill` và biên nhận đánh có `;skill=`. Nhặt đồ là hoạt động riêng của bộ não (không gắn
nhiệm vụ: `task=0`), nên ràng buộc theo map săn đã chọn thay cho nhiệm vụ. Giới hạn nhặt lấy từ config hành vi
(`loot_reply_ms`, `loot_gap_ms`, `loot_max_requests`), không còn file luật ground-loot ghim SHA.

The final GameDB snapshot is deliberately not an input. Only source-qualified,
owned, one-item normal drops become expected additions. Other mainline rewards
and consumption are validated by the caller's independent source ledger.
"""
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET
import zlib

from recovery_oracle import _protobuf, _ints, _CAST, _REJECT
from wire_money_audit import CLIENT_PAYLOAD_COMMANDS, SERVER_PAYLOAD_COMMANDS

OPERATION = 'b1.loot.take'
CAST = 'b1.combat.cast'
HOST = ('task', 'started-ms', 'deadline-ms', 'reply-ms')
BEFORE = ('map', 'auto', 'item', 'count', 'drop-owner', 'drop-x', 'drop-y',
          'drop-created', 'drop-stars', 'drop-forge', 'item-count-before', 'loot-source')
AFTER = ('item-count-after', 'db', 'db-count-before', 'db-count-after', 'binding',
         'bag-index', 'slot', 'forge', 'site', 'own-drop-removed', 'own-pickup', 'inventory-positive')
AUTHORITY = ('bot-hex', 'world-hex', 'role', 'lease', 'generation')
CLIENT = CLIENT_PAYLOAD_COMMANDS | {150}
SERVER = SERVER_PAYLOAD_COMMANDS | {122, 130, 147, 148, 150}
PULSES = {23, 112, 613, 831}
COMPRESSED = {107, 119, 122, 123, 130, 147, 166, 413, 45009, 45014, 45022}
MAX_INFLATED = 4 * 1024 * 1024


def require(value, message):
    if not value:
        raise RuntimeError(message)


def read_loot_intents(sql):
    """SELECT original ordered loot AND combat authority; never final GameDB."""
    columns = ('bot_id', 'intent_id', 'operation', 'before_state', 'world', 'role_id',
               'lease_epoch', 'connection_generation')
    rows = sql.execute(
        'SELECT i.bot_id,i.intent_id,i.operation,i.before_state,a.world,a.role_id,'
        'a.lease_epoch,a.connection_generation FROM intents i '
        'LEFT JOIN gameplay_intent_authority a '
        'ON a.bot_id=i.bot_id AND a.intent_id=i.intent_id '
        'WHERE i.operation IN (?,?) ORDER BY i.rowid', (OPERATION, CAST)).fetchall()
    return [dict(zip(columns, row)) for row in rows]


def _fields(text, names, prefix=''):
    require(isinstance(text, str) and text.startswith(prefix), 'invalid loot journal text')
    parts = [p.split('=', 1) for p in text[len(prefix):].split(';')]
    require(all(len(p) == 2 for p in parts) and tuple(k for k, _ in parts) == names,
            'invalid loot journal fields/order')
    result = {}
    for key, value in parts:
        if key == 'loot-source':
            require(re.fullmatch('[0-9a-f]{64}', value), 'invalid loot source digest')
        elif key in ('bot-hex', 'world-hex'):
            require(re.fullmatch('(?:[0-9a-f]{2})+', value), 'invalid loot identity encoding')
            try:
                value = bytes.fromhex(value).decode('utf-8')
            except (ValueError, UnicodeError) as exc:
                raise RuntimeError('invalid loot identity encoding') from exc
        else:
            require(re.fullmatch(r'-?(?:0|[1-9][0-9]*)', value, re.ASCII), 'invalid loot journal integer')
            value = int(value)
            require(-1 <= value <= 9223372036854775807, 'out-of-range loot journal integer')
        result[key] = value
    return result


def _inflate(data, command):
    if command not in COMPRESSED or len(data) < 3 or data[0] != 0x78 or (data[0] * 256 + data[1]) % 31:
        return data
    try:
        stream = zlib.decompressobj()
        decoded = stream.decompress(data, MAX_INFLATED + 1)
        require(len(decoded) <= MAX_INFLATED and stream.eof and not stream.unused_data
                and not stream.unconsumed_tail, 'oversized/truncated/concatenated loot compressed payload')
        return decoded
    except zlib.error as exc:
        raise RuntimeError('invalid loot compressed payload') from exc


def _mixed(data, numbers, strings=(), repeated=(), longs=()):
    """Strict source-shaped protobuf; descriptive text is never copied into reports."""
    result = {}
    for tag, value in _protobuf(data):
        require(tag in numbers or tag in strings or tag in repeated, 'unexpected loot protobuf field')
        require(tag not in result or tag in repeated, 'duplicate loot protobuf field')
        if tag in numbers:
            require(type(value) is int, 'wrong loot numeric wire type')
            if value >= 1 << 63:
                value -= 1 << 64
            high = 9223372036854775807 if tag in longs else 2147483647
            require(-2147483648 <= value <= high, 'out-of-range loot wire integer')
            result[tag] = value
        else:
            require(isinstance(value, bytes), 'wrong loot text/container wire type')
            result[tag] = value
    return result


def _pack(data):
    f = _mixed(data, {1, 2, 3, 4, 5, 6, 7, 9, 10, 11}, {8}, longs={6})
    result = dict(zip(('owner', 'auto', 'x', 'y', 'item', 'created', 'team', 'count', 'stars', 'forge'),
                      (f.get(k, 0) for k in (1, 2, 3, 4, 5, 6, 7, 9, 10, 11))))
    require(result['auto'] > 0 and result['item'] > 0 and result['count'] > 0
            and result['created'] > 0 and result['x'] >= 0 and result['y'] >= 0,
            'invalid raw ground pack')
    return result


def _addition(data):
    f = _mixed(data, {1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 13, 15}, {9, 14}, {12})
    row = {'role': f.get(1, 0), 'db': f.get(2, 0), 'item': f.get(3, 0), 'forge': f.get(4, 0),
           'count': f.get(5, 0), 'binding': f.get(6, 0), 'site': f.get(7, 0),
           'hint': f.get(8, 0), 'index': f.get(11, 0), 'slot': f.get(13, -1)}
    require(row['role'] > 0 and row['db'] > 0 and row['item'] > 0 and row['count'] > 0
            and row['binding'] in (0, 1) and row['slot'] >= -1 and row['forge'] >= 0,
            'invalid raw bag addition')
    return row


def _journal(before, chain, receipts, contexts, rules, tasks, options, game_sha):
    require(receipts and len({r[0] for r in receipts}) == 1
            and len({(r[0], r[1]) for r in receipts}) == len(receipts), 'duplicate/foreign loot journal')
    require(isinstance(options, dict) and type(options.get('reply_ms')) is int
            and 1000 <= options['reply_ms'] <= 60000 and type(options.get('request_gap_ms')) is int
            and 500 <= options['request_gap_ms'] <= 60000 and type(options.get('max_requests')) is int
            and 1 <= options['max_requests'] <= 1024, 'missing/invalid explicit loot limits')
    source = rules.get('source_sha')
    require(isinstance(source, str) and re.fullmatch('[0-9a-f]{64}', source), 'invalid source loot rules')
    require(isinstance(game_sha, str) and re.fullmatch('[0-9a-f]{64}', game_sha),
            'loot oracle needs the worker game_sha (gameplay=ON game_sha=)')
    items = {r['item']: r for r in rules['items']}
    require(len(items) == len(rules['items']) and items and all(type(k) is int and k > 0
            and type(v['equipment']) is bool and type(v['max_stack']) is int and v['max_stack'] > 0
            and v['source_sha'] == source for k, v in items.items()), 'invalid source loot item metadata')
    permissions = {(r['map'], r['item'], r['monster']): r['profile'] for r in rules['permissions']}
    require(len(permissions) == len(rules['permissions']) and permissions
            and all(m > 0 and i in items and n > 0 and p for (m, i, n), p in permissions.items()),
            'invalid source loot permissions')
    authorities = {}
    for row in contexts:
        key = (row.get('bot_id'), row.get('intent_id'))
        require(all(isinstance(x, str) and x for x in key) and key not in authorities
                and row.get('operation') in (OPERATION, CAST) and isinstance(row.get('world'), str)
                and row['world'] and all(type(row.get(k)) is int and 0 < row[k] <= 9223372036854775807
                    for k in ('role_id', 'lease_epoch', 'connection_generation')),
                'missing/duplicate/invalid loot or kill authority')
        authorities[key] = row
    actions, used = [], set()
    previous_authority = previous_start = None
    worlds = set()
    for index, (bot, intent, operation, status, receipt) in enumerate(receipts):
        if operation not in (OPERATION, CAST):
            continue
        key = (bot, intent)
        require(key in authorities, 'missing original loot/kill authority')
        context = authorities[key]; used.add(key)
        require(context['operation'] == operation and context['role_id'] == before['role'], 'wrong original loot/kill role')
        worlds.add(context['world'])
        authority = (bot, context['world'], context['role_id'], context['lease_epoch'], context['connection_generation'])
        require(previous_authority is None or authority[3:] >= previous_authority[3:], 'loot authority moved backwards')
        previous_authority = authority
        action = {'bot': bot, 'intent': intent, 'operation': operation, 'journal_index': index, 'authority': authority}
        if operation == CAST:
            hit = _CAST.fullmatch(receipt or '') if status == 'confirmed' else None
            reject = _REJECT.fullmatch(receipt or '') if status == 'rejected' else None
            require(hit or reject, 'unresolved/invalid original kill receipt')
            original = _fields(context.get('before_state'), ('task', 'map', 'monster', 'actor', 'hp', 'skill'))
            v = list(map(int, (hit or reject).groups()))
            action.update(task=v[0], map=v[1], actor=v[5] if hit else v[2],
                          monster=v[4] if hit else original['monster'], ack=19 if hit else v[3],
                          hit=(v[5], v[9], v[8], v[7]) if hit else None)
            require((original['task'], original['map'], original['monster'], original['actor']) ==
                    (action['task'], action['map'], action['monster'], action['actor'])
                    and original['hp'] > 0 and (not hit or (original['hp'] == v[6] and original['skill'] == v[10])),
                    'kill receipt changed original intent')
        else:
            require(status == 'confirmed', 'unresolved/rejected ground pickup')
            original = _fields(context.get('before_state'), HOST + BEFORE)
            f = _fields(receipt, ('confirmed-ms',) + BEFORE + AFTER + AUTHORITY, 'server loot ')
            require(all(f[k] == original[k] for k in BEFORE), 'pickup receipt changed original pack/baseline')
            require(tuple(f[k] for k in AUTHORITY) == authority, 'stale/foreign ground pickup authority')
            require(f['loot-source'] == game_sha and f['item'] in items and f['count'] == 1
                    and f['drop-owner'] == before['role'] and f['drop-forge'] == 0 and f['auto'] > 0
                    and f['drop-x'] >= 0 and f['drop-y'] >= 0 and f['drop-created'] > 0 and f['drop-stars'] >= 0,
                    'pickup contradicts source-owned single normal pack')
            require(f['db'] > 0 and f['db-count-before'] >= 0 and f['db-count-after'] == f['db-count-before'] + 1
                    and f['db-count-after'] <= items[f['item']]['max_stack'] and f['binding'] in (0, 1)
                    and f['bag-index'] >= 0 and f['slot'] == -1 and f['forge'] == f['site'] == 0
                    and f['item-count-after'] == f['item-count-before'] + 1
                    and f['own-drop-removed'] == f['own-pickup'] == f['inventory-positive'] == 1,
                    'pickup receipt lacks exact positive inventory/own deletion proof')
            require(0 < original['started-ms'] < original['deadline-ms']
                    and original['deadline-ms'] - original['started-ms'] == original['reply-ms'] == options['reply_ms']
                    and (previous_start is None or original['started-ms'] >= previous_start + options['request_gap_ms']),
                    'pickup original deadline or request interval invalid')
            require(original['started-ms'] <= f['confirmed-ms'] < original['deadline-ms'],
                    'actual host confirmation outside original pickup deadline')
            previous_start = original['started-ms']
            action.update(task=original['task'], map=f['map'], fields=f, original=original)
        if operation == CAST:
            task = tasks.get(action['task'], {})
            require(action['task'] in chain and task.get('TargetType') in ('1', '2')
                    and int(task.get('TargetMapCode', '-1')) in (-4, -1, 0, action['map']),
                    'loot/kill action is not a source mainline hunt')
            require(int(task.get('TargetNPC', '-1')) == action['monster'], 'kill template differs from source hunt')
        else:
            # Looter không gắn nhiệm vụ (task=0 hoặc nhiệm vụ đang mở); chỉ nhặt ở map săn đã chọn.
            require(original['task'] == 0 or original['task'] in chain, 'pickup names a task outside the chain')
            require(any(m == action['map'] for m, _, _ in permissions), 'pickup outside the selected hunt maps')
        actions.append(action)
    require(used == set(authorities) and len(worlds) == 1, 'orphan authority or multiple loot worlds')
    count = sum(a['operation'] == OPERATION for a in actions)
    require(count > 0, 'ground loot NOT_EXERCISED: no pickup')
    require(count <= options['max_requests'], 'ground loot configured budget exceeded')
    return actions, items, permissions


def _validate(before, chain, receipts, contexts, rules, tasks, capture, options, game_sha):
    """Pure validation entry for synthetic source-rule unit fixtures."""
    actions, items, permissions = _journal(before, chain, receipts, contexts, rules, tasks, options, game_sha)
    require(isinstance(capture, str) and capture and capture.endswith('\n'), 'missing/truncated closed loot trace')
    position = before.get('position', '').split(':')
    require(len(position) == 4 and all(re.fullmatch('[0-9]+', x) for x in position), 'missing initial persisted map')
    current_map = int(position[0]); require(current_map > 0, 'invalid initial map')
    role = before['role']; bag = {}
    for db, item, count, binding, slot in before.get('goods', ()):
        require(db > 0 and item > 0 and count > 0 and db not in bag and binding in (0, 1), 'invalid initial persisted bag')
        bag[db] = dict(db=db, item=item, count=count, binding=binding, slot=slot, site=0)
    opened, connection_authority, authority_connection = set(), {}, {}
    active = cast = pickup = None
    actors, packs, drops = {}, {}, {}
    last_seq, last_stamp, next_action = 0, -1, 0
    proofs, cast_proofs, used_kills, protected = [], {}, set(), {}

    def finish_cast():
        nonlocal cast
        if cast is None:
            return
        require(cast.get('ack') == cast['action']['ack'] and
                cast.get('hit') == cast['action']['hit'], 'raw cast ACK/hit differs from original journal')
        cast['complete'] = True
        cast_proofs[cast['action']['intent']] = cast
        cast = None

    def fence(stamp):
        require(pickup['action']['original']['started-ms'] * 1000000 <= stamp <
                pickup['action']['original']['deadline-ms'] * 1000000, 'raw pickup outside original deadline')

    def finish_pickup():
        nonlocal pickup
        if pickup is None:
            return
        require(all(k in pickup for k in ('bag_seq', 'remove_seq', 'echo_seq')), 'incomplete raw pickup receipt triple')
        # ProcessGetThing waits for CreateItem (130/131), then sends the
        # own-recipient148 and finally the echoed150 on the same connection.
        require(pickup['request_seq'] < pickup['bag_seq'] < pickup['remove_seq'] < pickup['echo_seq'],
                'raw pickup receipt order contradicts normal server source')
        f = pickup['action']['fields']; current = bag.get(f['db'])
        require(f['confirmed-ms'] >= max(pickup[k] // 1000000 for k in
                ('request_mono_ns', 'bag_mono_ns', 'remove_mono_ns', 'echo_mono_ns')),
                'actual host confirmation precedes required raw pickup receipt')
        require(current and all(current[k] == f[v] for k, v in
                (('item', 'item'), ('count', 'db-count-after'), ('binding', 'binding'), ('slot', 'slot'),
                 ('forge', 'forge'), ('site', 'site'), ('index', 'bag-index'))), 'final raw pickup inventory differs')
        require(pickup['pack']['removed'] and sum(r['count'] for r in bag.values()
                if r['item'] == f['item'] and r['site'] == 0 and r['slot'] == -1) == f['item-count-after'],
                'raw pickup total/count closure inconsistent')
        protected[f['db']] = {key: current[key] for key in ('db', 'item', 'count', 'binding', 'slot', 'forge', 'site', 'index')}
        proofs.append({k: v for k, v in pickup.items() if k not in ('action', 'pack')}
                      | {'intent': pickup['action']['intent'], 'task': pickup['action']['task'],
                         'map': f['map'], 'item': f['item'], 'quantity': 1, 'db': f['db'],
                         'binding': f['binding'], 'slot': f['slot'], 'count_before': f['item-count-before'],
                         'count_after': f['item-count-after'], 'db_count_before': f['db-count-before'],
                         'db_count_after': f['db-count-after'], 'confirmed_ms': f['confirmed-ms'],
                         'started_ms': pickup['action']['original']['started-ms'],
                         'deadline_ms': pickup['action']['original']['deadline-ms'],
                         'authority': pickup['action']['authority']})
        pickup = None

    def admit(operation, row):
        nonlocal next_action
        require(next_action < len(actions), 'unjournaled raw loot/cast request')
        action = actions[next_action]; next_action += 1
        require(action['operation'] == operation and action['map'] == current_map, 'raw joint action/map order differs from journal')
        authority = action['authority']; conn = row['conn']
        require(connection_authority.get(conn, authority) == authority and
                authority_connection.get(authority, conn) == conn, 'raw connection contradicts original full authority')
        connection_authority[conn], authority_connection[authority] = authority, conn
        return action

    for line in capture.splitlines():
        try:
            row = json.loads(line)
        except (ValueError, TypeError) as exc:
            raise RuntimeError('malformed loot trace JSON') from exc
        seq, conn, kind, stamp = (row.get(k) for k in ('seq', 'conn', 'kind', 'mono_ns'))
        require(type(seq) is int and seq == last_seq + 1 and type(conn) is int and conn > 0
                and type(stamp) is int and stamp >= 0 and stamp >= last_stamp, 'loot trace sequence/clock gap')
        last_seq, last_stamp = seq, stamp
        if kind == 'open':
            require(active is None and conn not in opened and set(row) == {'seq', 'conn', 'kind', 'mono_ns'}, 'overlapping/invalid loot connection')
            opened.add(conn); active=conn; actors={}; packs={}; continue
        require(conn == active, 'loot trace event outside active connection')
        if kind == 'close':
            require(set(row) == {'seq', 'conn', 'kind', 'mono_ns'}, 'invalid loot close record')
            finish_cast(); finish_pickup(); active=None; continue
        require(kind in ('C', 'S'), 'loot trace error/unrecognized event')
        cmd = row.get('cmd'); require(type(cmd) is int and 0 < cmd <= 65535, 'invalid loot command')
        allowed = cmd in (CLIENT if kind == 'C' else SERVER)
        require((kind == 'C' or allowed) and set(row) == ({'seq', 'conn', 'kind', 'mono_ns', 'cmd', 'hex'}
                if allowed else {'seq', 'conn', 'kind', 'mono_ns', 'cmd'}), 'loot capture whitelist/privacy mismatch')
        data = b''
        if allowed:
            require(isinstance(row['hex'], str) and re.fullmatch('(?:[0-9a-f]{2})*', row['hex'])
                    and len(row['hex']) <= 262142, 'invalid bounded raw loot payload')
            data = bytes.fromhex(row['hex'])
            if kind == 'S': data = _inflate(data, cmd)
        if kind == 'C':
            if cmd not in PULSES:
                finish_cast(); finish_pickup()
            if cmd == 45009:
                action = admit(CAST, row); f = _ints(data, 5); mob = actors.get(f.get(3, 0))
                require(f.get(1, 0) > 0 and f.get(3, 0) == action['actor'] and mob
                        and mob['template'] == action['monster'] and mob['type'] == 0 and mob['hp'] > 0,
                        'raw cast lacks matching observed normal monster122')
                cast = {'action': action, 'conn': conn, 'request_seq': seq, 'request_mono_ns': stamp,
                        'monster_seq': mob['seq'], 'monster': mob['template'], 'complete': False}
            elif cmd == 150:
                action = admit(OPERATION, row); f = action['fields']
                require(data == f"{role}:{f['auto']}:{f['item']}".encode('ascii'), 'C150 differs from exact admitted pack/GoodsID')
                pack = packs.get(f['auto'])
                require(pack and not pack['removed'] and pack['conn'] == conn and
                        all(pack[k] == f[v] for k, v in (('owner', 'drop-owner'), ('auto', 'auto'), ('x', 'drop-x'),
                            ('y', 'drop-y'), ('item', 'item'), ('created', 'drop-created'), ('count', 'count'),
                            ('stars', 'drop-stars'), ('forge', 'drop-forge'))), 'C150 lacks exact own prior live147')
                origin = pack.get('origin')
                require(origin and origin['complete'] and origin['action']['hit'] and
                        origin['action']['hit'][2] > 0 and origin['action']['hit'][3] == 0
                        and origin['action']['authority'][:4] == action['authority'][:4]
                        and origin['action']['authority'][4] <= action['authority'][4]
                        and origin['action']['journal_index'] < action['journal_index']
                        and origin['action']['intent'] not in used_kills,
                        'ground pack lacks unique same-lease confirmed ordinary kill window')
                key = (f['map'], f['item'], origin['monster'])
                require(key in permissions, 'raw killed monster/profile does not permit selected item/map')
                used_kills.add(origin['action']['intent'])
                require(sum(r['count'] for r in bag.values() if r['item'] == f['item'] and r['site'] == 0
                            and r['slot'] == -1) == f['item-count-before'], 'loot before count differs from initial+raw bag ledger')
                pickup = {'action': action, 'pack': pack, 'conn': conn, 'request_seq': seq, 'request_mono_ns': stamp,
                          'pack_seq': pack['seq'], 'kill_intent': origin['action']['intent'],
                          'kill_request_seq': origin['request_seq'], 'kill_hit_seq': origin['hit_seq'],
                          'monster_seq': origin['monster_seq'], 'monster': origin['monster'], 'profile': permissions[key]}
                fence(stamp)
            continue
        if pickup and cmd in (130, 131, 148, 150): fence(stamp)
        if cmd == 122:
            f = _mixed(data, set(range(1, 18)) - {2, 3, 14, 16}, {2, 3}, {14})
            require(f.get(1, 0) > 0 and f.get(11, 0) > 0 and 0 <= f.get(9, 0) <= f.get(10, 0), 'invalid raw monster122')
            actors[f[1]] = {'template': f[11], 'type': f.get(17, 0), 'hp': f.get(9, 0), 'seq': seq}
        elif cmd == 123:
            f = _ints(data, 8, unsigned_fields=(8,))
            if f.get(1, 0) == role and f.get(7, 0) == -1:
                require(pickup is None and cast is None and f.get(3, 0) > 0, 'map transfer interrupted loot/kill')
                current_map=f[3]; actors={}; packs={}
        elif cmd == 45009:
            f = _ints(data, 3)
            require(cast is not None and 'ack' not in cast, 'unmatched/duplicate raw cast ACK')
            cast['ack']=f.get(1, 0); cast['ack_seq']=seq
        elif cmd in (45014, 45022):
            hits = [data] if cmd == 45014 else []
            if cmd == 45022:
                for tag, value in _protobuf(data):
                    require(tag == 1 and isinstance(value, bytes), 'invalid repeated raw hit wrapper')
                    hits.append(value)
            for encoded in hits:
                f = _ints(encoded, 5)
                if f.get(1, 0) == role:
                    hit = tuple(f.get(k, 0) for k in (2, 3, 4, 5))
                    require(cast is not None and 'hit' not in cast and hit[0] == cast['action']['actor'], 'unmatched/duplicate own raw cast hit')
                    cast['hit']=hit; cast['hit_seq']=seq
                if f.get(2, 0) in actors: actors[f[2]]['hp']=f.get(5, 0)
        elif cmd == 147:
            pack = _pack(data)
            require(pack['auto'] not in packs, 'duplicate ground-pack announcement')
            # Walking to a drop reloads the role, and the server announces the live
            # pack again. Only the identical instance keeps its first-seen origin, so
            # a repeat is never attributed to a later cast either.
            identity = (current_map,) + tuple(sorted(pack.items()))
            pack.update(seq=seq, conn=conn, removed=False, origin=drops.setdefault(identity, cast), identity=identity)
            packs[pack['auto']]=pack
        elif cmd in (130, 131):
            old = None; changed = None; positive = 0
            if cmd == 130:
                changed = _addition(data); require(changed['role'] == role, 'foreign raw bag owner')
                old = bag.get(changed['db'])
                if changed['site'] != 0:
                    require(pickup is None, 'warehouse addition during ground pickup'); continue
                if old:
                    require(pickup is None and all(old.get(k) == changed[k] for k in ('item', 'count', 'binding', 'slot', 'site'))
                            and ('forge' not in old or changed['hint'] == 0), 'duplicate/conflicting raw bag addition')
                else: positive = changed['count'] if changed['hint'] > 0 else 0
                bag[changed['db']]=changed.copy()
            else:
                f = _ints(data, 8)
                if f.get(1, 0) < 0:
                    require(pickup is None, 'raw inventory refusal during pickup'); continue
                old = bag.get(f.get(3, 0)); require(old is not None, 'raw bag update has no known prior instance')
                changed = old.copy(); count=f.get(6, 0)
                if count > 0:
                    changed.update(slot=f.get(4, 0), site=f.get(5, 0), count=count, index=f.get(7, 0))
                else: changed['count']=0
                mode=f.get(2, 0)
                if mode == 1: changed['binding']=1
                if mode in (0, 3, 4, 5) and f.get(8, 0) > 0: positive=max(0,changed['count']-old['count'])
                if changed['count'] > 0 and changed['site'] == 0: bag[changed['db']]=changed.copy()
                else: bag.pop(changed['db'])
            if pickup:
                f=pickup['action']['fields']
                require('bag_seq' not in pickup and changed is not None and positive == 1
                        and all(changed.get(k) == f[v] for k, v in (('db', 'db'), ('item', 'item'),
                            ('count', 'db-count-after'), ('binding', 'binding'), ('slot', 'slot'),
                            ('forge', 'forge'), ('site', 'site'), ('index', 'bag-index'))),
                        'raw pickup bag delta differs from exact positive instance/count')
                if old:
                    require(cmd == 131 and old['count'] == f['db-count-before'] and
                            all(k in old and old[k] == changed[k] for k in ('db', 'item', 'binding', 'slot', 'forge', 'site', 'index')),
                            'raw pickup stack changed prior instance metadata')
                else: require(cmd == 130 and f['db-count-before'] == 0, 'raw pickup new-instance baseline differs')
                pickup['bag_seq']=seq; pickup['bag_mono_ns']=stamp
            elif changed and changed['db'] in protected:
                require(all(changed.get(k) == v for k, v in protected[changed['db']].items()),
                        'post-pickup instance mutation requires separate source review')
        elif cmd == 148:
            require(re.fullmatch(rb'[1-9][0-9]*:-?(?:0|[1-9][0-9]*)', data), 'malformed raw pack removal')
            auto, recipient=map(int,data.split(b':')); pack=packs.get(auto)
            if pack:
                pack['removed']=True
                drops[pack['identity']]=None
            if (pickup and auto == pickup['action']['fields']['auto'] and recipient == -1
                    and 'remove_seq' in pickup and 'cleanup_seq' not in pickup):
                # The server clears the pack from the map after the own-recipient removal.
                pickup['cleanup_seq']=seq
            elif pickup and auto == pickup['action']['fields']['auto']:
                require(recipient == role and 'remove_seq' not in pickup, 'expiry/foreign/duplicate removal cannot prove pickup')
                pickup['remove_seq']=seq; pickup['remove_mono_ns']=stamp
        elif cmd == 150:
            require(re.fullmatch(rb'[1-9][0-9]*:-?(?:0|[1-9][0-9]*)', data), 'malformed raw pickup echo')
            actor, item=map(int,data.split(b':'))
            if actor == role:
                require(pickup is not None and 'echo_seq' not in pickup and item == pickup['action']['fields']['item'],
                        'unjournaled/wrong/duplicate own pickup echo')
                pickup['echo_seq']=seq; pickup['echo_mono_ns']=stamp
    require(opened and active is None and next_action == len(actions), 'incomplete/unclosed raw loot journal coverage')
    require(len(proofs) == sum(a['operation'] == OPERATION for a in actions), 'missing ground-pickup wire proof')
    additions=Counter()
    for proof in proofs: additions[proof['item']]+=proof['quantity']
    return {'basis':'source normal-drop catalog + original journal + closed independent raw trace; no final DB input',
            'confirmed_pickups':len(proofs), 'additions':dict(sorted(additions.items())), 'pickups':proofs,
            'instances':[{'db':row['db'],'item':row['item'],'count_after':row['count'],
                          'binding':row['binding'],'slot':row['slot']} for _,row in sorted(protected.items())],
            'source':rules, 'game_sha':game_sha, 'wire_sha256':hashlib.sha256(capture.encode()).hexdigest(),
            'trace':{'records':last_seq,'connections':len(opened),'closed':True},
            'limitations':['Collector validates original framing/checksum; this saved payload ledger does not re-read the stripped frame bytes.',
                           'Natural-origin proof is restricted to a unique serial ordinary-cast interval; delayed or ambiguous announcements fail closed.',
                           'Other quest/shop/food bag changes outside pickup must independently match the full source mainline Oracle.']}


def validated_loot_ledger(bundle, before, chain, receipts, contexts=(), selections=(),
                          wire_capture=None, loot_options=None, game_sha=None):
    selected=[r for r in receipts if r[2] == OPERATION]
    if not selections:
        require(not selected and not any(r.get('operation') == OPERATION for r in contexts), 'loot receipts without explicit policy')
        return None
    from quest_loot_source import loot_rules
    rules=loot_rules(bundle,selections)
    tasks={int(t.get('ID')):t.attrib for t in ET.parse(Path(bundle)/
            'resources/Config/Config/KT_Task/SystemTasks.xml').iter('Task')}
    return _validate(before,chain,receipts,contexts,rules,tasks,wire_capture,loot_options,game_sha)
