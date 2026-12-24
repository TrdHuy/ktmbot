"""Independent ordinary-recovery journal, wire and no-cost QA proof.

GameDB's final state is never an input here. Before/after digests are runtime
projections, not independent database snapshots. Raw packets prove the own
death/revival, map handshake, posture and observed HP threshold. Subsequent
gate/cast proof is checked against source and the ordered journal.
"""
import hashlib
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET

from quest_recovery_source import recovery_rules
from quest_hunt_source import hunt_rules
from wire_money_audit import CLIENT_PAYLOAD_COMMANDS, SERVER_PAYLOAD_COMMANDS


REVIVE = 'b1.revive.town'
SIT = 'b1.recover.sit'
OPERATIONS = (REVIVE, SIT)
HOST = ('level', 'xp', 'silver', 'bound', 'task', 'progress', 'quest-state-sha', 'bag-sha')
VITALS = ('pk-mode', 'level-before', 'hp-before', 'max-hp-before', 'recovery-source')
TOWN_BEFORE = ('method', 'from-map', 'from-x', 'from-y', 'to-map', 'to-x', 'to-y', 'level-limit') + VITALS
SIT_BEFORE = ('action', 'town-map', 'x', 'y', 'start-hp-percent', 'target-hp-percent') + VITALS
TOWN_AFTER = ('hp-revived', 'hp-after', 'max-hp-after', 'own-revive', 'forced-notice', 'forced-request',
              'map-transfer', 'region-entered')
SIT_AFTER = ('hp-after', 'max-hp-after', 'own-sit', 'own-health')
AUTHORITY = ('bot-hex', 'world-hex', 'role', 'lease', 'generation')
SHA_FIELDS = {'quest-state-sha', 'bag-sha', 'recovery-source'}
# combat/hunter.cpp: đòn đánh ghi kỹ năng đã dùng (`;skill=<id>`), nhóm thứ 11.
_CAST = re.compile(r'server hunt-cast task=(\d+);map=(\d+);xp=(\d+);level=(\d+);monster=(\d+);'
                   r'actor=(\d+);hp-before=(\d+);hp-after=(\d+);damage=(\d+);hit-kind=(\d+);skill=(\d+)')
_REJECT = re.compile(r'server hunt-rejected task=(\d+);map=(\d+);actor=(\d+);'
                     r'ack=(19(?=;)|(?!19)\d+)(?:(?<=19);target-dead=1)?')
# movement/mover.cpp: biên nhận cổng ghi mục đích đi (purpose=task=<id>[ ...]) rồi trạng thái server; same-socket=1 là
# server đặt bot lên map đích ngay trên socket đó (lane hồi phục chỉ nhận cổng có gói đổi map trong vết wire).
_PORTAL = re.compile(r'server portal purpose=task=(\d+)(?: [^;]*)?;map=(\d+);xp=(\d+);level=(\d+);from=(\d+);'
                     r'gate=(\d+);x=(\d+);y=(\d+);same-socket=1')
_GAME_SHA = re.compile(r'[0-9a-f]{64}')


def require(value, message):
    if not value:
        raise RuntimeError(message)


def read_recovery_intents(sql):
    columns = ('bot_id', 'intent_id', 'operation', 'before_state', 'world', 'role_id',
               'lease_epoch', 'connection_generation')
    rows = sql.execute(
        'SELECT i.bot_id,i.intent_id,i.operation,i.before_state,a.world,a.role_id,'
        'a.lease_epoch,a.connection_generation FROM intents i '
        'LEFT JOIN gameplay_intent_authority a '
        'ON a.bot_id=i.bot_id AND a.intent_id=i.intent_id '
        'WHERE i.operation IN (?,?) ORDER BY i.rowid', OPERATIONS).fetchall()
    return [dict(zip(columns, row)) for row in rows]


def _fields(text, names, label, prefix=''):
    require(isinstance(text, str) and text.startswith(prefix), 'invalid recovery ' + label)
    parts = [part.split('=', 1) for part in text[len(prefix):].split(';')]
    require(all(len(p) == 2 for p in parts) and tuple(p[0] for p in parts) == names,
            'invalid recovery ' + label + ' fields/order')
    result = {}
    for key, value in parts:
        if key in SHA_FIELDS:
            require(re.fullmatch('[0-9a-f]{64}', value), 'invalid recovery source/state digest')
        elif key in ('bot-hex', 'world-hex'):
            require(re.fullmatch('(?:[0-9a-f]{2})+', value), 'invalid recovery authority encoding')
            try:
                value = bytes.fromhex(value).decode('utf-8')
            except (ValueError, UnicodeError) as exc:
                raise RuntimeError('invalid recovery authority encoding') from exc
        else:
            require(re.fullmatch(r'\d+', value, flags=re.ASCII), 'invalid recovery numeric field')
            value = int(value)
            require(value <= 9223372036854775807, 'out-of-range recovery numeric field')
        result[key] = value
    return result


def _journal(before, chain, receipts, contexts, rules, tasks, game_sha):
    require(len({r[0] for r in receipts}) <= 1, 'multiple bot identities in recovery ledger')
    require(len({(r[0], r[1]) for r in receipts}) == len(receipts), 'duplicate journal intent')
    authorities = {}
    for row in contexts:
        key = (row.get('bot_id'), row.get('intent_id'))
        require(all(isinstance(x, str) and x for x in key) and key not in authorities,
                'duplicate/invalid recovery intent authority')
        require(row.get('operation') in OPERATIONS and isinstance(row.get('world'), str) and row['world']
                and all(type(row.get(k)) is int and 0 < row[k] <= 9223372036854775807
                        for k in ('role_id', 'lease_epoch', 'connection_generation')),
                'missing/invalid recovery intent authority')
        authorities[key] = row
    towns = {r['from_map']: r for r in rules['towns']}
    sits = {r['map']: r for r in rules['sitting']}
    actions, seen, seen_receipts = [], set(), set()
    last_authority = None
    world = None
    for index, (bot, intent, operation, status, receipt) in enumerate(receipts):
        if operation not in OPERATIONS:
            continue
        key = (bot, intent)
        require(key in authorities and key not in seen, 'missing/duplicate recovery authority join')
        context = authorities[key]
        require(context['operation'] == operation and status == 'confirmed', 'unresolved/mismatched recovery operation')
        require(receipt not in seen_receipts, 'duplicated recovery receipt')
        seen.add(key)
        seen_receipts.add(receipt)
        fields = TOWN_BEFORE if operation == REVIVE else SIT_BEFORE
        extra = TOWN_AFTER if operation == REVIVE else SIT_AFTER
        original = _fields(context.get('before_state'), HOST + fields, 'before-state')
        result = _fields(receipt, HOST + fields + extra + AUTHORITY, 'receipt', 'server ')
        require(all(result[k] == v for k, v in original.items()), 'recovery changed original context/before-state')
        require(result['bot-hex'] == bot and result['world-hex'] == context['world']
                and result['role'] == context['role_id'] == before['role']
                and result['lease'] == context['lease_epoch']
                and result['generation'] == context['connection_generation'],
                'stale/foreign recovery receipt authority')
        require(world is None or world == context['world'], 'recovery world changed')
        world = context['world']
        authority = (result['lease'], result['generation'])
        require(last_authority is None or authority >= last_authority, 'recovery authority moved backwards')
        last_authority = authority
        task = tasks.get(result['task'], {})
        require(result['task'] in chain and task.get('TargetType') in ('1', '2')
                and 0 <= result['progress'] <= int(task.get('TargetNum', '-1')),
                'recovery is not scoped to a source hunt task/progress')
        require(result['recovery-source'] == game_sha and result['pk-mode'] == rules['pk_mode']
                and 1 <= result['level'] == result['level-before'] <= rules['max_level']
                and 0 < result['max-hp-before'] == result['max-hp-after'] <= 2147483647
                and 0 < result['hp-after'] <= result['max-hp-after'],
                'recovery contradicts reviewed source level/PK/vitals')
        if operation == REVIVE:
            rule = towns.get(result['from-map'])
            require(rule and result['method'] == rules['revive_method'] == 1
                    and result['hp-before'] == 0 and result['own-revive'] == 1
                    and all(result[k] == rule[v] for k, v in
                            (('to-map', 'to_map'), ('to-x', 'x'), ('to-y', 'y'), ('level-limit', 'max_level')))
                    and result['hp-revived'] == result['max-hp-before'] * rules['revive_hp_percent'] // 100
                    and result['hp-revived'] > 0,
                    'revival receipt contradicts free town source rule')
            transferred = int(result['from-map'] != result['to-map'])
            require(result['forced-notice'] == result['forced-request'] == result['map-transfer']
                    == result['region-entered'] == transferred,
                    'revival map/region confirmation incomplete')
        else:
            rule = sits.get(result['town-map'])
            require(rule and result['action'] == 8 and result['own-sit'] == result['own-health'] == 1
                    and result['start-hp-percent'] == rule['start_hp_percent']
                    and result['target-hp-percent'] == rule['target_hp_percent']
                    and 0 < result['hp-before'] * 100 <= result['max-hp-before'] * result['start-hp-percent']
                    and result['hp-before'] * 100 < result['max-hp-before'] * result['target-hp-percent']
                    and result['hp-after'] * 100 >= result['max-hp-after'] * result['target-hp-percent'],
                    'sitting receipt lacks source-qualified posture/HP threshold')
        actions.append({'bot': bot, 'intent': intent, 'operation': operation, 'journal_index': index,
                        'fields': result})
    require(seen == set(authorities), 'orphan recovery intent authority')
    require(sum(a['operation'] == REVIVE for a in actions) <= rules['max_revives'],
            'recovery exceeds explicitly configured revival budget')
    return actions


def _protobuf(data):
    offset = 0

    def varint():
        nonlocal offset
        value = 0
        for shift in range(0, 70, 7):
            require(offset < len(data), 'truncated recovery protobuf varint')
            byte = data[offset]
            offset += 1
            require(shift < 63 or byte <= 1, 'overflowing recovery protobuf varint')
            value |= (byte & 127) << shift
            if not byte & 128:
                return value
        raise RuntimeError('unterminated recovery protobuf varint')

    fields = []
    while offset < len(data):
        tag = varint()
        field, wire = tag >> 3, tag & 7
        require(field > 0 and wire in (0, 2), 'unexpected recovery protobuf field type')
        value = varint()
        if wire == 2:
            require(value <= len(data) - offset, 'truncated recovery protobuf bytes')
            value, offset = data[offset:offset + value], offset + value
        fields.append((field, value))
    return fields


def _ints(data, maximum, *, long_fields=(), unsigned_fields=()):
    result = {}
    for tag, value in _protobuf(data):
        require(1 <= tag <= maximum and tag not in result and type(value) is int,
                'unexpected/duplicate recovery numeric field')
        if value >= 1 << 63:
            value -= 1 << 64
        low, high = (0, 4294967295) if tag in unsigned_fields else (
            (0, 9223372036854775807) if tag in long_fields else (-2147483648, 2147483647))
        require(low <= value <= high, 'out-of-range recovery wire value')
        result[tag] = value
    return result


def _journal_actions(receipts):
    casts, portals = [], []
    for index, (bot, intent, operation, status, receipt) in enumerate(receipts):
        if operation == 'b1.combat.cast':
            hit = _CAST.fullmatch(receipt or '') if status == 'confirmed' else None
            denial = _REJECT.fullmatch(receipt or '') if status == 'rejected' else None
            require(hit or denial, 'unresolved/invalid cast during recovery run')
            values = list(map(int, (hit or denial).groups()))
            casts.append({'intent': intent, 'journal_index': index, 'task': values[0], 'map': values[1],
                          'actor': values[5] if hit else values[2], 'ack': 19 if hit else values[3],
                          'monster': values[4] if hit else None,
                          'hit': [values[5], values[9], values[8], values[7]] if hit else None})
        elif operation == 'b1.move.portal':
            match = _PORTAL.fullmatch(receipt or '')
            require(status == 'confirmed' and match, 'unresolved/invalid portal during recovery run')
            task, dest, xp, level, origin, gate, x, y = map(int, match.groups())
            portals.append({'intent': intent, 'journal_index': index, 'task': task, 'map': dest,
                            'from': origin, 'gate': gate, 'x': x, 'y': y, 'level': level})
    return casts, portals


def _wire(capture, actions, casts, portals, role, rules):
    require(isinstance(capture, str) and capture, 'missing independent recovery wire capture')
    pending = cast = portal = None
    active = None
    opened, death_used = set(), set()
    last_seq, last_time, ai, ci, pi = 0, -1, 0, 0, 0
    death, alive, last_known_alive = None, None, None
    entry_play, entry_ready = None, None
    settle_ms = rules.get('sit_entry_settle_ms', 0)
    connection_authority, authority_connection = {}, {}
    proofs, cast_proofs, portal_proofs = {}, {}, {}

    def finish():
        nonlocal pending
        if pending is None:
            return
        action, proof = pending
        f = action['fields']
        if action['operation'] == REVIVE:
            require('revive_seq' in proof, 'missing own raw revival receipt')
            if f['map-transfer']:
                require(all(k in proof for k in ('forced_seq', 'forced_request_seq', 'map_seq',
                                                 'play_seq', 'ready_seq', 'speed_seq')),
                        'missing raw revival region handshake')
                complete = proof['speed_seq']
            else:
                complete = proof['revive_seq']
        else:
            require('posture_seq' in proof and 'health_seq' in proof, 'missing own raw sit/HP receipt')
            complete = max(proof['posture_seq'], proof['health_seq'])
            proof['complete_mono_ns'] = max(proof['posture_mono_ns'], proof['health_mono_ns'])
            require(proof['complete_mono_ns'] - proof['request_mono_ns'] < rules['sit_timeout_ms'] * 1000000,
                    'raw sitting receipt exceeded configured timeout')
        proof['complete_seq'] = complete
        proofs[action['intent']] = proof
        pending = None

    for line in capture.splitlines():
        row = json.loads(line)
        seq, conn, kind, stamp = (row.get(k) for k in ('seq', 'conn', 'kind', 'mono_ns'))
        require(type(seq) is int and seq == last_seq + 1 and type(conn) is int and conn > 0
                and type(stamp) is int and stamp >= 0 and stamp >= last_time,
                'recovery wire sequence/clock/connection invalid')
        last_seq, last_time = seq, stamp
        if kind == 'open':
            require(active is None and conn not in opened, 'overlapping recovery role connections')
            opened.add(conn)
            active, death, alive, cast, portal = conn, None, None, None, None
            entry_play, entry_ready = None, None
            continue
        require(conn == active, 'recovery wire event outside active connection')
        if kind == 'close':
            finish()
            require(portal is None, 'normal portal response missing at close')
            active, cast = None, None
            continue
        require(kind in ('C', 'S'), 'recovery wire relay error/unrecognized event')
        cmd = row.get('cmd')
        require(type(cmd) is int and 0 < cmd <= 65535, 'invalid recovery captured command')
        allowed = cmd in (CLIENT_PAYLOAD_COMMANDS if kind == 'C' else SERVER_PAYLOAD_COMMANDS)
        require((kind == 'C' or allowed) and (('hex' in row) == allowed), 'recovery wire whitelist/privacy mismatch')
        data = b''
        if allowed:
            payload = row['hex']
            require(isinstance(payload, str) and re.fullmatch('(?:[0-9a-f]{2})*', payload)
                    and len(payload) <= 262142, 'invalid bounded recovery wire payload')
            data = bytes.fromhex(payload)
        if kind == 'C':
            if cmd == 104:
                entry_play, entry_ready = None, None
            elif cmd == 106:
                entry_play, entry_ready = seq, None
            elif cmd == 124:
                if settle_ms:
                    require(not data and entry_play is not None,
                            'sit entry settle lacks fresh ordered PLAY/ready markers')
                entry_ready = {'seq': seq, 'mono_ns': stamp, 'play_seq': entry_play} if entry_play else None
                entry_play = None
            handshake = pending is not None and pending[0]['operation'] == REVIVE and cmd in (123, 106, 124)
            if cmd not in (23, 112, 613, 831) and not handshake:
                finish()
                cast = None
            if cmd in (50011, 50008):
                require(ai < len(actions), 'unjournaled recovery request')
                action = actions[ai]
                ai += 1
                f = action['fields']
                expected = REVIVE if cmd == 50011 else SIT
                require(action['operation'] == expected, 'raw recovery request order differs from journal')
                authority = tuple(f[key] for key in AUTHORITY)
                require(connection_authority.get(conn, authority) == authority
                        and authority_connection.get(authority, conn) == conn,
                        'recovery connection contradicts original session authority')
                connection_authority[conn], authority_connection[authority] = authority, conn
                proof = {'request_seq': seq, 'request_mono_ns': stamp, 'conn': conn}
                if cmd == 50011:
                    values = _ints(data, 1)
                    require(values == {1: 1} and death is not None and not alive and death not in death_used,
                            'town revival lacks unique prior own death/method1 request')
                    proof['death_seq'] = death
                    death_used.add(death)
                else:
                    values = _ints(data, 5, long_fields=(5,))
                    require(values.get(4, 0) == 8 and values.get(2, 0) == f['x']
                            and values.get(3, 0) == f['y'] and 0 <= values.get(1, 0) <= 7,
                            'raw sitting request differs from admitted position/action')
                    proof['direction'] = values.get(1, 0)
                    if settle_ms:
                        require(entry_ready is not None and stamp - entry_ready['mono_ns'] >= settle_ms * 1000000,
                                'raw sit entry settle interval is missing or below configured policy')
                        proof.update(entry_play_seq=entry_ready['play_seq'], entry_ready_seq=entry_ready['seq'],
                                     entry_ready_mono_ns=entry_ready['mono_ns'], entry_settle_ms=settle_ms,
                                     entry_elapsed_ns=stamp - entry_ready['mono_ns'])
                pending = (action, proof)
            elif handshake:
                f, proof = pending[0]['fields'], pending[1]
                if cmd == 123:
                    values = _ints(data, 8, unsigned_fields=(8,))
                    require(f['map-transfer'] == 1 and 'forced_seq' in proof and 'forced_request_seq' not in proof
                            and tuple(values.get(k, 0) for k in (1, 2, 3, 4, 5, 6, 7, 8))
                            == (role, -1, f['to-map'], f['to-x'], f['to-y'], 0, 0, 0),
                            'raw forced-map reply differs from reviewed revival')
                    proof['forced_request_seq'] = seq
                elif cmd == 106:
                    require('map_seq' in proof and 'play_seq' not in proof, 'invalid revival PLAY ordering')
                    proof['play_seq'] = seq
                else:
                    require(not data and 'play_seq' in proof and 'ready_seq' not in proof,
                            'invalid revival map-ready ordering')
                    proof['ready_seq'] = seq
            elif cmd == 45009:
                require(ci < len(casts), 'unjournaled cast in recovery trace')
                cast = casts[ci]
                ci += 1
                require(_ints(data, 5).get(3, 0) == cast['actor'], 'raw cast target differs from recovery journal')
                cast_proofs[cast['intent']] = {'request_seq': seq, 'conn': conn, 'acks': [], 'hits': []}
            elif cmd == 123:
                require(portal is None and pi < len(portals), 'unjournaled/repeated normal portal request')
                expected = portals[pi]
                values = _ints(data, 8, unsigned_fields=(8,))
                require(tuple(values.get(k, 0) for k in (1, 2, 3, 4, 5))
                        == (role, expected['gate'], expected['map'], expected['x'], expected['y'])
                        and expected['gate'] > 0 and values.get(6, 0) == values.get(7, 0) == 0,
                        'raw normal portal request differs from journal')
                portal = (expected, {'request_seq': seq, 'conn': conn, 'attempt': values.get(8, 0)})
                pi += 1
            continue

        if cmd == 183:
            require(re.fullmatch(rb'[1-9][0-9]*', data), 'invalid raw death actor')
            if int(data) == role:
                death, alive, last_known_alive = seq, False, False
        elif cmd == 166:
            values = _ints(data, 7)
            if values.get(1, 0) == role:
                hp, maximum = values.get(2, 0), values.get(5, 0)
                require(0 <= hp <= maximum and maximum > 0, 'invalid own raw HP update')
                alive = last_known_alive = hp > 0
                if not alive:
                    death = seq
                if pending and pending[0]['operation'] == SIT:
                    f, proof = pending[0]['fields'], pending[1]
                    require(hp > 0, 'own death interrupted sitting')
                    if hp == f['hp-after'] and maximum == f['max-hp-after']:
                        proof.setdefault('health_seq', seq)
                        proof.setdefault('health_mono_ns', stamp)
        elif cmd == 119:
            values = _ints(data, 8)
            if values.get(1, 0) == role:
                require(pending and pending[0]['operation'] == REVIVE, 'unjournaled own revival')
                f, proof = pending[0]['fields'], pending[1]
                require('revive_seq' not in proof and values.get(2, 0) == f['to-x']
                        and values.get(3, 0) == f['to-y'] and values.get(6, 0) == f['hp-revived']
                        and 0 <= values.get(4, 0) <= 7,
                        'conflicting/duplicate raw own revival')
                proof['revive_seq'] = seq
                proof['revive_direction'] = values.get(4, 0)
                alive = last_known_alive = True
        elif cmd == 162:
            match = re.fullmatch(rb'([1-9][0-9]*):([1-9][0-9]*):([0-9]+):([0-9]+):([0-7]):0', data)
            require(match is not None, 'invalid raw forced-map notification')
            values = tuple(map(int, match.groups()))
            require(all(value <= 2147483647 for value in values), 'out-of-range forced-map notification')
            if values[0] == role:
                require(pending and pending[0]['operation'] == REVIVE,
                        'own forced-map notification lacks admitted revival')
                f, proof = pending[0]['fields'], pending[1]
                require(f['map-transfer'] == 1 and 'revive_seq' in proof and 'forced_seq' not in proof
                        and values[1:4] == (f['to-map'], f['to-x'], f['to-y'])
                        and values[4] == proof['revive_direction'],
                        'raw forced-map notification differs from reviewed revival')
                proof['forced_seq'] = seq
        elif cmd == 123:
            values = _ints(data, 8, unsigned_fields=(8,))
            if values.get(1, 0) == role:
                require(values.get(7, 0) == -1, 'own raw map change failed')
                if pending and pending[0]['operation'] == REVIVE:
                    f, proof = pending[0]['fields'], pending[1]
                    require(f['map-transfer'] == 1 and 'forced_request_seq' in proof and 'map_seq' not in proof
                            and values.get(2, 0) == -1
                            and (values.get(3, 0), values.get(4, 0), values.get(5, 0))
                            == (f['to-map'], f['to-x'], f['to-y']), 'conflicting raw revival map transfer')
                    proof['map_seq'] = seq
                else:
                    require(portal is not None, 'own map transfer lacks a normal gate request')
                    expected, proof = portal
                    require((values.get(2, 0), values.get(3, 0), values.get(4, 0), values.get(5, 0))
                            == (expected['gate'], expected['map'], expected['x'], expected['y']),
                            'raw portal response differs from journal')
                    proof['response_seq'] = seq
                    portal_proofs[expected['intent']] = proof
                    portal = None
        elif cmd == 45019 and pending and pending[0]['operation'] == REVIVE:
            values = _ints(data, 2)
            if values.get(1, 0) == role:
                # DoRelive also emits SyncMoveSpeed before the map handshake,
                # including same-map revivals. Only a fresh post-ready speed
                # update proves the cross-map region entered.
                if pending[0]['fields']['map-transfer'] == 1 and 'ready_seq' in pending[1] and values.get(2, 0) > 0:
                    pending[1].setdefault('speed_seq', seq)
        elif cmd == 50007 and pending and pending[0]['operation'] == SIT:
            values = _ints(data, 5)
            if values.get(1, 0) == role:
                f, proof = pending[0]['fields'], pending[1]
                require((values.get(2, 0), values.get(3, 0), values.get(4, 0), values.get(5, 0))
                        == (proof['direction'], f['x'], f['y'], 8), 'conflicting own raw sitting posture')
                proof.setdefault('posture_seq', seq)
                proof.setdefault('posture_mono_ns', stamp)
        elif cmd == 45009:
            require(cast is not None, 'raw cast ACK without admitted cast')
            ack = _ints(data, 3).get(1, 0)
            require(ack == cast['ack'], 'raw cast ACK differs from journal')
            cast_proofs[cast['intent']]['acks'].append(seq)
        elif cmd in (45014, 45022):
            messages = [data]
            if cmd == 45022:
                fields = _protobuf(data)
                require(all(k == 1 and isinstance(v, bytes) for k, v in fields), 'unexpected raw hit batch')
                messages = [v for _, v in fields]
            for message in messages:
                hit = _ints(message, 5)
                if hit.get(1, 0) == role:
                    require(cast is not None and cast['hit'] is not None, 'raw own hit without admitted cast')
                    fields = [hit.get(k, 0) for k in (2, 3, 4, 5)]
                    if fields == cast['hit']:
                        cast_proofs[cast['intent']]['hits'].append(seq)
                    else:
                        # Một đòn có thể trúng thêm quái đứng cạnh mục tiêu (cùng gói 45022).
                        # Con bị trúng thêm có kết quả riêng (trúng, né, sát thương, máu còn lại), bot không ghi
                        # vào nhật ký. Chỉ chấp nhận khi khác mục tiêu của đòn; mục tiêu vẫn phải có đúng một hit khớp.
                        require(fields[0] != cast['hit'][0],
                                'raw own hit differs from admitted cast/journal')
                        cast_proofs[cast['intent']].setdefault('splash', []).append(seq)
    require(opened and active is None and ai == len(actions) and ci == len(casts) and pi == len(portals)
            and len(portal_proofs) == len(portals), 'incomplete recovery trace/actions/connection close')
    for entry in casts:
        proof = cast_proofs[entry['intent']]
        require(len(proof['acks']) == 1 and len(proof['hits']) == int(entry['hit'] is not None),
                'missing/duplicate cast ACK or own hit in recovery trace')
    require(last_known_alive is not False, 'own role remains dead at end of recovery trace')
    return {'wire_sha256': hashlib.sha256(capture.encode()).hexdigest(), 'actions': proofs,
            'casts': cast_proofs, 'portals': portal_proofs, 'connections': len(opened), 'records': last_seq}


def _wildcard_hunt_maps(bundle, rules, task, level, catalog, sources):
    """Derive eligible destinations without using a receipt's claimed map.

    Match the reviewed hunt preparation and runtime loader: normal catalog
    monster, permitted basic skill, explicit loaded map, level gate, and at
    least one source spawn retained by the actual collision mask.
    """
    require(int(task.get('TargetMapCode', '0')) in (-4, -1, 0), 'unreviewed wildcard source hunt destination')
    resources = (Path(bundle) / 'resources').resolve()
    config, map_root = resources / 'Config/Config', resources / 'Config/MapConfig'

    def read(path):
        data = path.read_bytes()
        sources[path.relative_to(resources).as_posix()] = hashlib.sha256(data).hexdigest()
        return data

    read(config / 'KT_Task/SystemTasks.xml')
    monster = int(task['TargetNPC'])
    matches = [m for m in ET.fromstring(read(config / 'KT_Monster/Monsters.xml')).iter('Monster')
               if int(m.attrib['ID']) == monster]
    require(monster > 0 and len(matches) == 1 and matches[0].get('MonsterType') == '0',
            'missing/ambiguous or unsupported wildcard monster catalog')
    for name in ('SkillData.xml', 'SkillPropertiesLua.xml'):
        read(config / 'KT_Skill' / name)
    eligible = set()
    for map_id in rules['maps']:
        entry = catalog[map_id]
        if level < int(entry.attrib['MapLevel']):
            continue
        folder = (map_root / entry.attrib['MapCode']).resolve()
        require(folder.is_relative_to(map_root.resolve()), 'hunt source map path escapes')
        read(folder / 'MapSetting.xml'); read(folder / 'Monsters.xml')
        candidates = [row for row in hunt_rules(bundle, folder, map_id, [task])
                      if row['map'] == map_id and row['monster'] == monster and row['skill'] > 0
                      and 0 <= row['min_level'] <= level]
        if not candidates:
            continue
        size = ET.fromstring(read(folder / 'Obs.xml'))
        width, height = (int(size.attrib[key]) for key in ('MapWidth', 'MapHeight'))
        require(0 < width <= 81920 and 0 < height <= 81920, 'unsupported hunt collision mask extent')
        cols = 1 << (((width + 19) // 20 - 1).bit_length())
        rows = 1 << (((height + 19) // 20 - 1).bit_length())
        require((folder / 'Obs.txt').stat().st_size == cols * rows, 'invalid hunt collision mask length')
        mask = read(folder / 'Obs.txt')
        for spawn in candidates:
            x, y = spawn['x'], spawn['y']
            if (0 <= x < width and 0 <= y < height and x // 20 < cols - 1 and y // 20 < rows - 1
                    and mask[(x // 20) * rows + y // 20] == 1):
                eligible.add(map_id)
                break
    return eligible


def _cycles(bundle, rules, tasks, actions, casts, portals, wire):
    resources = (Path(bundle) / 'resources').resolve()
    maps_file = resources / 'Config/Config/KT_Map/MapConfig.xml'
    catalog = {int(x.attrib['ID']): x for x in ET.parse(maps_file).iter('Map')}
    sources = {maps_file.relative_to(resources).as_posix(): hashlib.sha256(maps_file.read_bytes()).hexdigest()}
    cycles = []
    for i, revive in enumerate(actions):
        if revive['operation'] != REVIVE:
            continue
        start = revive['fields']
        following = []
        for action in actions[i + 1:]:
            if action['operation'] == REVIVE:
                break
            following.append(action)
        sit = next((a for a in following if a['operation'] == SIT and a['fields']['task'] == start['task']
                    and a['fields']['town-map'] == start['to-map']), None)
        if sit is None:
            continue
        until = next((a['journal_index'] for a in actions[i + 1:] if a['operation'] == REVIVE), float('inf'))
        resumed = next((c for c in casts if sit['journal_index'] < c['journal_index'] < until
                        and c['task'] == start['task'] and c['hit'] is not None), None)
        if resumed is None:
            continue
        target_map = int(tasks[start['task']].get('TargetMapCode', '0'))
        source_hunt_maps = None
        if target_map <= 0:
            source_hunt_maps = _wildcard_hunt_maps(bundle, rules, tasks[start['task']], start['level'], catalog, sources)
            require(resumed['map'] in source_hunt_maps
                    and resumed['monster'] == int(tasks[start['task']]['TargetNPC']),
                    'recovery return differs from reviewed wildcard source hunt destination')
            # This is the observed choice among independently qualified maps;
            # the source gate path and raw requests must still prove the trip.
            target_map = resumed['map']
        else:
            require(resumed['map'] == target_map, 'recovery return differs from positive source hunt destination')
        current = start['to-map']
        path = []
        for hop in portals:
            if not sit['journal_index'] < hop['journal_index'] < resumed['journal_index']:
                continue
            require(hop['task'] == start['task'] and hop['from'] == current and hop['map'] in rules['maps'],
                    'recovery return gate path changed task or origin')
            folder = (resources / 'Config/MapConfig' / catalog[current].attrib['MapCode']).resolve()
            require(folder.is_relative_to((resources / 'Config/MapConfig').resolve()), 'return gate source path escapes')
            source = folder / 'teleports.xml'
            gates = [g for g in ET.parse(source).iter('Teleport')
                     if int(g.get('Code', '-1')) == hop['gate']]
            require(len(gates) == 1 and (int(gates[0].get('To')), int(gates[0].get('ToX')), int(gates[0].get('ToY')))
                    == (hop['map'], hop['x'], hop['y']) and hop['level'] >= int(catalog[hop['map']].attrib['MapLevel']),
                    'recovery return gate differs from source/level permission')
            sources[source.relative_to(resources).as_posix()] = hashlib.sha256(source.read_bytes()).hexdigest()
            path.append(hop['intent'])
            current = hop['map']
        require(current == target_map and (start['to-map'] == target_map or path),
                'recovery did not return through source gates before resuming hunt')
        raw_revive, raw_sit, raw_cast = (wire['actions'][revive['intent']], wire['actions'][sit['intent']],
                                        wire['casts'][resumed['intent']])
        require(raw_revive['complete_seq'] < raw_sit['request_seq'] < raw_sit['complete_seq'] < raw_cast['request_seq'],
                'recovery raw cycle order disagrees with journal')
        last = raw_sit['complete_seq']
        for intent in path:
            hop = wire['portals'][intent]
            require(last < hop['request_seq'] < hop['response_seq'] < raw_cast['request_seq'],
                    'recovery raw return gate order disagrees with journal')
            last = hop['response_seq']
        cycles.append({'revive_intent': revive['intent'], 'sit_intent': sit['intent'], 'task': start['task'],
                       'return_portal_intents': path, 'resumed_cast_intent': resumed['intent'],
                       'hunt_map': target_map, 'raw_death_seq': raw_revive['death_seq'],
                       'raw_resumed_cast_seq': raw_cast['request_seq'], 'raw_resumed_hit_seq': raw_cast['hits'][0],
                       **({'source_hunt_maps': sorted(source_hunt_maps)} if source_hunt_maps is not None else {})})
    return cycles, sources


def validated_recovery_ledger(bundle, before, chain, receipts, contexts=(), recovery_options=None, wire_capture=None,
                              game_sha=None):
    selected = [r for r in receipts if r[2] in OPERATIONS]
    if recovery_options is None:
        require(not selected and not contexts, 'recovery receipts without explicit recovery policy')
        return None
    # optional: a long run may never die; any death it does have must still form a full cycle.
    optional = recovery_options.get('optional') is True
    rules = recovery_rules(bundle, **{k: v for k, v in recovery_options.items() if k != 'optional'})
    tasks = {int(x.attrib['ID']): x.attrib for x in ET.parse(Path(bundle) /
             'resources/Config/Config/KT_Task/SystemTasks.xml').iter('Task')}
    # recovery-source= là SHA config server worker đã nạp (dòng gameplay=ON game_sha= của log worker).
    require(isinstance(game_sha, str) and _GAME_SHA.fullmatch(game_sha),
            'recovery oracle needs the worker game_sha (gameplay=ON game_sha=)')
    actions = _journal(before, chain, receipts, contexts, rules, tasks, game_sha)
    casts, portals = _journal_actions(receipts)
    wire = _wire(wire_capture, actions, casts, portals, before['role'], rules)
    cycles, gate_sources = _cycles(bundle, rules, tasks, actions, casts, portals, wire)
    require(cycles or (optional and not actions),
            'explicit recovery QA did not exercise a complete death/revive/sit/return/hit cycle')
    return {'coverage': 'PASS' if cycles else 'NOT_EXERCISED', 'basis': 'reviewed source + original authority-bound journal + independent raw packets; final DB is comparison only',
            'confirmed_revives': sum(a['operation'] == REVIVE for a in actions),
            'confirmed_sits': sum(a['operation'] == SIT for a in actions), 'completed_cycles': len(cycles),
            'expected_costs': {'xp': 0, 'silver': 0, 'bound_silver': 0, 'items': {}},
            'actions': actions, 'cycles': cycles, 'wire': wire, 'return_gate_sources': gate_sources, 'source': rules,
            'game_sha': game_sha,
            'limitations': ['Runtime before/after hashes are state projections, not independent GameDB snapshots.',
                            'Lease/generation are verified against original journal authority; they are not raw protocol fields.',
                            'Observed HP threshold plus sit receipt does not attribute every HP gain exclusively to sitting.',
                            *(['Configured entry settle is a scheduling heuristic, not observed cache readiness; '
                               'actual own S50007 posture and own S166 health remain mandatory.']
                              if rules.get('sit_entry_settle_ms', 0) else []),
                            'Closed relay records do not prove bidirectional TCP drain.']}
