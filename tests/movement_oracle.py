"""Independent saved-evidence validator for explicit B1 movement recovery.

Raw C107/C413, connection closure and the next C104/C105 headers are independently
checked. S104 is deliberately absent from the privacy-filtered capture. Its
position is therefore a source-qualified callback/journal assertion, never an
independently decoded raw position. No final GameDB snapshot is accepted here.
"""
import hashlib
import json
import math
from pathlib import Path
import re
import xml.etree.ElementTree as ET
import zlib

from recovery_oracle import _protobuf, _ints
from wire_money_audit import CLIENT_PAYLOAD_COMMANDS, SERVER_PAYLOAD_COMMANDS


OPERATION = 'b1.move'
HOST = ('task', 'task-db', 'progress', 'completed', 'purpose', 'started-ms', 'deadline-ms')
ROUTE = ('map', 'x', 'y', 'target-x', 'target-y', 'repath', 'position-check-ms', 'reload-timeout-ms')
AUTHORITY = ('bot-hex', 'world-hex', 'role', 'lease', 'generation')
AFTER = ('map', 'x', 'y', 'repath', 'old-generation') + AUTHORITY
OPTIONS = ('max_repaths', 'reload_timeout_ms', 'retry_delay_ms', 'arrival_tolerance', 'max_wait_ms', 'max_waypoints')
PURPOSES = {'move', 'hunt-move', 'hunt-return', 'ground-loot-approach'}
PULSES = {23, 112, 613, 831}
UINT64_MAX = (1 << 64) - 1
INT32_MAX = (1 << 31) - 1
MAX_INFLATED = 4 * 1024 * 1024
RECEIPT = re.compile(
    r'server move task=(0|[1-9][0-9]*);confirmed-ms=(0|[1-9][0-9]*);'
    r'reconciled-route-(arrival|cancel|nonarrival); disconnect\+fresh104 quiesced position; '
    r'C413 delivery/ACK UNKNOWN;(.*)', re.ASCII)
QA_PREFIX = 'main-qa-movement-cancel='
# The worker ends every log line with its time and the bot it belongs to.
LOG_STAMP = re.compile(r' at=\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}[+-]\d{4}(?: bot=[A-Za-z0-9_-]{1,64})?$', re.MULTILINE)
QA_LOG = re.compile(
    r'main-qa-movement-cancel=(ARMED|REQUESTED|RECONCILED) intent=(\S+) '
    r'task=(\d+) role=(\d+) map=(\d+) lease=(\d+) generation=(\d+) old-generation=(\d+) '
    r'now-ms=(\d+) delay-ms=(\d+) request-at-ms=(\d+) deadline-ms=(\d+)'
    r'(?: x=(\d+) y=(\d+))?', re.ASCII)
TERMINAL_LOG = re.compile(
    r'main-step=RECONCILED task=(\d+) kind=move result=(cancel|nonarrival) '
    r'generation=(\d+) intent=(\S+)', re.ASCII)


def require(value, message):
    if not value:
        raise RuntimeError(message)


def read_movement_intents(sql):
    """SELECT-only original ordered movement authority; never read final GameDB."""
    columns = ('bot_id', 'intent_id', 'operation', 'before_state', 'world', 'role_id',
               'lease_epoch', 'connection_generation')
    rows = sql.execute(
        'SELECT i.bot_id,i.intent_id,i.operation,i.before_state,a.world,a.role_id,'
        'a.lease_epoch,a.connection_generation FROM intents i '
        'LEFT JOIN gameplay_intent_authority a '
        'ON a.bot_id=i.bot_id AND a.intent_id=i.intent_id '
        'WHERE i.operation=? ORDER BY i.rowid', (OPERATION,)).fetchall()
    return [dict(zip(columns, row)) for row in rows]


def _uint(value, label, maximum=UINT64_MAX):
    require(isinstance(value, str) and re.fullmatch(r'0|[1-9][0-9]*', value, re.ASCII),
            'invalid movement integer: ' + label)
    result = int(value)
    require(result <= maximum, 'overflowing movement integer: ' + label)
    return result


def _fields(text, names):
    require(isinstance(text, str), 'missing movement journal fields')
    parts = [part.split('=', 1) for part in text.split(';')]
    require(all(len(part) == 2 for part in parts) and tuple(part[0] for part in parts) == names,
            'invalid movement journal fields/order')
    result = {}
    for key, value in parts:
        if key == 'purpose':
            require(value in PURPOSES, 'unreviewed movement purpose')
        elif key in ('bot-hex', 'world-hex'):
            require(re.fullmatch('(?:[0-9a-f]{2})+', value), 'invalid movement identity encoding')
            try:
                value = bytes.fromhex(value).decode('utf-8')
            except (UnicodeError, ValueError) as error:
                raise RuntimeError('invalid movement identity encoding') from error
            require(value and '\x00' not in value, 'invalid movement identity')
        else:
            value = _uint(value, key)
        result[key] = value
    return result


def _options(options, cancel):
    require(isinstance(options, dict) and set(options) == set(OPTIONS)
            and all(type(options[k]) is int for k in OPTIONS), 'missing exact movement policy limits')
    bounds = {'max_repaths': (1, 16), 'reload_timeout_ms': (1000, 60000),
              'retry_delay_ms': (1, 60000), 'arrival_tolerance': (1, INT32_MAX),
              'max_wait_ms': (2000, 120000), 'max_waypoints': (2, 128)}
    require(all(low <= options[key] <= high for key, (low, high) in bounds.items()),
            'out-of-range explicit movement policy')
    if cancel is not None:
        require(isinstance(cancel, dict) and set(cancel) == {'delay_ms', 'continue_after_reconcile'}
                and type(cancel['delay_ms']) is int and 1 <= cancel['delay_ms'] <= 60000
                and type(cancel['continue_after_reconcile']) is int
                and cancel['continue_after_reconcile'] in (0, 1), 'invalid explicit QA movement cancellation policy')


class _Sources:
    """Only source collision metadata is used; no route or state is learned from final DB."""
    def __init__(self, bundle):
        self.root = Path(bundle) / 'resources'
        self.files, self.grids = {}, {}
        task_file = 'Config/Config/KT_Task/SystemTasks.xml'
        map_file = 'Config/Config/KT_Map/MapConfig.xml'
        self.tasks = {}
        for row in self.xml(task_file).iter('Task'):
            key = int(row.get('ID', '0'))
            require(key > 0 and key not in self.tasks, 'invalid/duplicate source movement task')
            self.tasks[key] = row.attrib
        self.maps = {}
        for row in self.xml(map_file).iter('Map'):
            key, folder = int(row.get('ID', '0')), row.get('MapCode', '')
            require(key > 0 and key not in self.maps and folder and folder not in ('.', '..')
                    and '/' not in folder and '\\' not in folder, 'invalid/duplicate source movement map')
            self.maps[key] = folder

    def read(self, relative):
        data = (self.root / relative).read_bytes()
        require(len(data) <= 32 * 1024 * 1024, 'source movement resource exceeds bound')
        self.files[relative] = hashlib.sha256(data).hexdigest()
        return data

    def xml(self, relative):
        return ET.fromstring(self.read(relative))

    def grid(self, map_id):
        if map_id not in self.grids:
            require(map_id in self.maps, 'movement map absent from source index')
            folder = 'Config/MapConfig/' + self.maps[map_id]
            attrs = self.xml(folder + '/Obs.xml').attrib
            width, height = int(attrs['MapWidth']), int(attrs['MapHeight'])
            require(0 < width <= 81920 and 0 < height <= 81920, 'invalid movement source dimensions')
            cols = 1 << (((width + 19) // 20 - 1).bit_length())
            rows = 1 << (((height + 19) // 20 - 1).bit_length())
            data = self.read(folder + '/Obs.txt')
            require(len(data) == cols * rows, 'invalid source movement collision length')
            self.grids[map_id] = (width, height, cols, rows, data)
        return self.grids[map_id]

    def walkable(self, map_id, x, y):
        width, height, cols, rows, data = self.grid(map_id)
        return (0 <= x < width and 0 <= y < height and int(x // 20) < cols - 1
                and int(y // 20) < rows - 1 and data[int(x // 20) * rows + int(y // 20)] == 1)

    def route(self, map_id, nodes):
        require(all(self.walkable(map_id, *p) for p in nodes), 'raw movement route endpoint intersects source obstacle')
        distance = 0.0
        for (x, y), (a, b) in zip(nodes, nodes[1:]):
            length = math.hypot(a - x, b - y)
            require(length > 0, 'duplicate consecutive movement route node')
            distance += length
            # Check the emitted integer route against the source 20-unit mask.
            # This is verification of each segment, not a replacement planner.
            steps = max(1, math.ceil(length / 2))
            require(all(self.walkable(map_id, x + (a-x)*i/steps, y + (b-y)*i/steps)
                        for i in range(1, steps)), 'raw movement route crosses source obstacle')
        return distance

    def proof(self):
        manifest = ''.join(f'{digest}  {path}\n' for path, digest in sorted(self.files.items()))
        return {'sha256': hashlib.sha256(manifest.encode()).hexdigest(),
                'files': [{'path': path, 'sha256': digest} for path, digest in sorted(self.files.items())],
                'server_semantics_commit': 'c0f5a92badd433269465bfd04811f2927a934676',
                'core_semantics_commit': 'd45316c3fc4177e18854f2ec9beb76ffb9c84915'}


def _journal(before, chain, receipts, contexts, options, sources):
    require(isinstance(before, dict) and type(before.get('role')) is int and 0 < before['role'] <= INT32_MAX,
            'missing original movement role')
    require(chain and len(chain) == len(set(chain)) and all(type(t) is int and t in sources.tasks for t in chain),
            'invalid source movement mainline chain')
    require(all(isinstance(row, (tuple, list)) and len(row) == 5 for row in receipts), 'invalid movement receipt row')
    require(len({row[0] for row in receipts}) <= 1 and len({(row[0], row[1]) for row in receipts}) == len(receipts),
            'duplicate/foreign movement journal rows')
    authority = {}
    for row in contexts:
        require(isinstance(row, dict), 'invalid movement context')
        key = (row.get('bot_id'), row.get('intent_id'))
        require(all(isinstance(v, str) and v for v in key) and key not in authority
                and row.get('operation') == OPERATION and isinstance(row.get('world'), str) and row['world']
                and all(type(row.get(k)) is int and 0 < row[k] <= UINT64_MAX for k in
                        ('role_id', 'lease_epoch', 'connection_generation')), 'missing/duplicate movement authority')
        authority[key] = row
    actions, used, owner = [], set(), None
    for index, (bot, intent, operation, status, receipt) in enumerate(receipts):
        if operation != OPERATION:
            continue
        key = (bot, intent)
        require(key in authority, 'missing original movement authority')
        context = authority[key]; used.add(key)
        original = _fields(context.get('before_state'), HOST + ROUTE + AUTHORITY)
        match = RECEIPT.fullmatch(receipt or '')
        require(match is not None and status in ('confirmed', 'rejected'), 'unresolved or invalid movement terminal receipt')
        task, confirmed, verdict, suffix = match.groups()
        after = _fields(suffix, AFTER)
        task, confirmed = _uint(task, 'task'), _uint(confirmed, 'confirmed-ms')
        old = (bot, context['world'], context['role_id'], context['lease_epoch'], context['connection_generation'])
        new = tuple(after[k] for k in AUTHORITY)
        require(tuple(original[k] for k in AUTHORITY) == old and old[2] == before['role'],
                'movement before-state changed original full authority')
        require(new[:4] == old[:4] and new[4] > old[4] and after['old-generation'] == old[4],
                'movement fresh receipt lacks same-owner strictly-newer authority')
        require(owner is None or owner == old[:4], 'movement owner or lease changed during fresh run')
        owner = old[:4]
        require(task == original['task'] and task in chain and original['completed'] == 0,
                'movement task differs from unfinished source mainline goal')
        require(original['map'] == after['map'] and 0 < original['map'] <= INT32_MAX
                and original['repath'] == after['repath'] <= options['max_repaths'], 'movement map or bounded repath mismatch')
        require(all(0 <= original[k] <= INT32_MAX for k in ('x', 'y', 'target-x', 'target-y', 'progress'))
                and all(0 <= after[k] <= INT32_MAX for k in ('x', 'y')),
                'movement coordinates/progress out of range')
        require(original['task-db'] > 0 or original['progress'] == 0, 'inactive movement task has synthetic progress')
        if original['purpose'] in ('hunt-move', 'hunt-return'):
            require(sources.tasks[task].get('TargetType') in ('1', '2') and original['task-db'] > 0,
                    'movement hunt purpose lacks source active hunt')
        start, deadline, window = (original[k] for k in ('started-ms', 'deadline-ms', 'position-check-ms'))
        require(0 < start <= confirmed < deadline <= UINT64_MAX and 2000 <= window <= options['max_wait_ms']
                and original['reload-timeout-ms'] == options['reload_timeout_ms']
                and deadline - start == window + options['reload_timeout_ms'],
                'movement route/reload/confirmation deadline mismatch')
        distance2 = (after['x'] - original['target-x'])**2 + (after['y'] - original['target-y'])**2
        arrived = distance2 <= options['arrival_tolerance']**2
        require((verdict == 'arrival' and status == 'confirmed' and arrived) or
                (verdict in ('cancel', 'nonarrival') and status == 'rejected' and not arrived),
                'rejected movement is not a negative destination reconciliation')
        require(sources.walkable(original['map'], original['x'], original['y'])
                and sources.walkable(original['map'], original['target-x'], original['target-y'])
                and sources.walkable(after['map'], after['x'], after['y']),
                'movement original/fresh position contradicts source collision map')
        action = {'bot_id': bot, 'intent': intent, 'status': status, 'journal_index': index,
                  'journal_total': len(receipts),
                  'task': task, 'map': original['map'], 'verdict': verdict,
                  'original': original, 'after': after, 'authority': old, 'fresh_authority': new,
                  'confirmed_ms': confirmed}
        if actions:
            previous = actions[-1]
            require(old[4] >= previous['fresh_authority'][4] and start >= previous['confirmed_ms'],
                    'movement authority or admission preceded prior reconciliation')
            if previous['verdict'] == 'nonarrival':
                require(index == previous['journal_index'] + 1 and original['repath'] == previous['original']['repath'] + 1
                        and old == previous['fresh_authority']
                        and (original['x'], original['y']) == (previous['after']['x'], previous['after']['y'])
                        and all(original[k] == previous['original'][k] for k in
                                ('task', 'task-db', 'progress', 'completed', 'purpose', 'map', 'target-x', 'target-y', 'position-check-ms'))
                        and start >= previous['confirmed_ms'] + options['retry_delay_ms'],
                        'nonarrival did not produce a bounded distinct fresh-origin replan')
            else:
                require(original['repath'] == 0, 'repath has no prior negative route reconciliation')
        else:
            require(original['repath'] == 0, 'first movement cannot start as a replay/repath')
        actions.append(action)
    require(used == set(authority), 'orphan movement authority or missing terminal row')
    require(actions, 'movement NOT_EXERCISED: no admitted movement recovery')
    require(actions[-1]['verdict'] != 'nonarrival', 'unfinished bounded movement replan')
    return actions


def _inflate(data):
    if len(data) < 3 or data[0] != 0x78 or (data[0] * 256 + data[1]) % 31:
        return data
    try:
        decoder = zlib.decompressobj(); result = decoder.decompress(data, MAX_INFLATED + 1)
        require(len(result) <= MAX_INFLATED and decoder.eof and not decoder.unused_data and not decoder.unconsumed_tail,
                'invalid bounded movement compressed packet')
        return result
    except zlib.error as error:
        raise RuntimeError('invalid movement compressed packet') from error


def _move_packet(data, maximum):
    fields = {}
    for tag, value in _protobuf(data):
        require(1 <= tag <= 6 and tag not in fields and
                (isinstance(value, bytes) if tag == 6 else type(value) is int and 0 <= value <= INT32_MAX),
                'invalid/duplicate C107 field or type')
        fields[tag] = value
    path = fields.get(6)
    require(isinstance(path, bytes) and re.fullmatch(rb'(?:0|[1-9][0-9]*)_(?:0|[1-9][0-9]*)(?:\|(?:0|[1-9][0-9]*)_(?:0|[1-9][0-9]*))+', path),
            'invalid C107 route encoding')
    nodes = [tuple(map(int, point.split(b'_'))) for point in path.split(b'|')]
    require(2 <= len(nodes) <= maximum and all(0 <= v <= INT32_MAX for point in nodes for v in point),
            'C107 route exceeds explicit waypoint/coordinate budget')
    require(nodes[0] == (fields.get(2, 0), fields.get(3, 0)) and
            nodes[-1] == (fields.get(4, 0), fields.get(5, 0)), 'C107 path endpoints differ from exact origin/destination')
    return fields, nodes


def _json_object(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, 'duplicate raw movement JSON key')
        result[key] = value
    return result


def _capture(capture):
    require(isinstance(capture, str) and capture and capture.endswith('\n'), 'missing/truncated closed movement trace')
    rows, connections = [], {}
    active = None; last_seq = 0; last_stamp = -1
    for line in capture.splitlines():
        try:
            row = json.loads(line, object_pairs_hook=_json_object)
        except (ValueError, TypeError) as error:
            raise RuntimeError('malformed movement trace JSON') from error
        require(isinstance(row, dict), 'invalid movement trace row')
        seq, conn, kind, stamp = (row.get(k) for k in ('seq', 'conn', 'kind', 'mono_ns'))
        require(type(seq) is int and seq == last_seq + 1 and type(conn) is int and conn > 0
                and type(stamp) is int and 0 <= stamp <= UINT64_MAX and stamp >= last_stamp,
                'movement trace sequence/clock gap')
        last_seq, last_stamp = seq, stamp
        if kind == 'open':
            require(set(row) == {'seq', 'conn', 'kind', 'mono_ns'} and active is None and conn not in connections,
                    'overlapping/reused movement connection')
            active = conn; connections[conn] = {'open': row, 'rows': []}
        else:
            require(conn == active, 'movement trace event outside active connection')
            if kind == 'close':
                require(set(row) == {'seq', 'conn', 'kind', 'mono_ns'}, 'invalid movement close record')
                connections[conn]['close'] = row; active = None
            else:
                require(kind in ('C', 'S'), 'movement trace relay error/unrecognized event')
                cmd = row.get('cmd'); require(type(cmd) is int and 0 < cmd <= 65535, 'invalid movement wire command')
                allowed = cmd in (CLIENT_PAYLOAD_COMMANDS if kind == 'C' else SERVER_PAYLOAD_COMMANDS)
                require((kind == 'C' or allowed) and set(row) ==
                        ({'seq', 'conn', 'kind', 'mono_ns', 'cmd', 'hex'} if allowed else
                         {'seq', 'conn', 'kind', 'mono_ns', 'cmd'}), 'movement capture whitelist/privacy mismatch')
                if allowed:
                    require(isinstance(row['hex'], str) and re.fullmatch('(?:[0-9a-f]{2})*', row['hex'])
                            and len(row['hex']) <= 262142, 'invalid bounded movement raw payload')
                connections[conn]['rows'].append(row)
        rows.append(row)
    require(connections and active is None and all('close' in conn for conn in connections.values()),
            'unclosed movement trace')
    return rows, connections


def _wire(before, actions, capture, options, sources):
    rows, connections = _capture(capture)
    position = before.get('position', '').split(':')
    require(len(position) == 4 and all(re.fullmatch('[0-9]+', part) for part in position),
            'missing initial persisted movement map')
    current_map = int(position[0]); require(current_map > 0, 'invalid initial movement map')
    requests, stops, windows = [], [], []
    for conn, record in connections.items():
        loads = [row for row in record['rows'] if row['kind'] == 'C' and row['cmd'] == 104]
        syncs = [row for row in record['rows'] if row['kind'] == 'C' and row['cmd'] == 105]
        require(len(loads) <= 1 and len(syncs) <= 1, 'duplicate role-load/sync header on movement connection')
        if syncs:
            require(loads and loads[0]['seq'] < syncs[0]['seq'], 'C105 lacks preceding C104 header')
            windows.append({'conn': conn, 'load': loads[0], 'sync': syncs[0]})
    for row in rows:
        if row['kind'] == 'S' and row['cmd'] == 123:
            fields = _ints(_inflate(bytes.fromhex(row['hex'])), 8, unsigned_fields=(8,))
            if fields.get(1, 0) == before['role'] and fields.get(7, 0) == -1:
                require(fields.get(3, 0) > 0, 'invalid own accepted map transfer')
                current_map = fields[3]
        if row['kind'] == 'C' and row['cmd'] == 107:
            requests.append((row, current_map))
        if row['kind'] == 'C' and row['cmd'] == 413:
            stops.append(row)
    require(len(requests) == len(actions) == len(stops), 'raw C107/C413 count differs from original movement intents')
    conn_authority, authority_conn, used_stops, used_windows, proofs = {}, {}, set(), set(), []

    def bind(conn, authority):
        require(conn_authority.get(conn, authority) == authority and authority_conn.get(authority, conn) == conn,
                'movement raw connection contradicts full journal authority')
        conn_authority[conn], authority_conn[authority] = authority, conn

    for action, (request, map_id) in zip(actions, requests):
        old = action['original']; conn = request['conn']; record = connections[conn]
        bind(conn, action['authority'])
        initial = [window for window in windows if window['conn'] == conn and window['sync']['seq'] < request['seq']]
        require(len(initial) == 1 and old['started-ms'] >= initial[0]['sync']['mono_ns'] // 1000000,
                'movement admitted before original role-load/sync boundary')
        require(map_id == old['map'], 'raw movement admission map differs from journal/source history')
        fields, nodes = _move_packet(bytes.fromhex(request['hex']), options['max_waypoints'])
        require(tuple(fields.get(k, 0) for k in (1, 2, 3, 4, 5)) ==
                (before['role'], old['x'], old['y'], old['target-x'], old['target-y']),
                'raw C107 differs from original own-role/origin/destination')
        route_distance = sources.route(map_id, nodes)
        own_stops = [row for row in record['rows'] if row['kind'] == 'C' and row['cmd'] == 413]
        require(len(own_stops) == 1, 'missing/duplicate same-connection movement stop')
        stop = own_stops[0]; used_stops.add(stop['seq'])
        values = _ints(bytes.fromhex(stop['hex']), 6, long_fields=(4,))
        require(tuple(values.get(k, 0) for k in (1, 2, 3)) == (before['role'], old['x'], old['y'])
                and values.get(4, 0) > 0 and values.get(5, 0) == 0 and 0 <= values.get(6, 0) <= 7,
                'C413 differs from ordinary core stop with observed origin')
        require(request['seq'] < stop['seq'] < record['close']['seq'], 'stop/disconnect order differs from admitted route')
        start, deadline = old['started-ms'] * 1000000, old['deadline-ms'] * 1000000
        require(start <= request['mono_ns'] <= stop['mono_ns'] < record['close']['mono_ns'] < deadline,
                'raw movement send/stop/disconnect outside original deadline')
        for row in record['rows']:
            if row['seq'] <= request['seq']:
                continue
            if row['kind'] == 'C':
                require(row['seq'] == stop['seq'] or row['cmd'] in PULSES,
                        'new gameplay admission while original movement unresolved')
            elif row['cmd'] == 162:
                data = _inflate(bytes.fromhex(row['hex']))
                require(not data.startswith(str(before['role']).encode() + b':'),
                        'own forced teleport interrupted movement proof')
            elif row['cmd'] == 123:
                values = _ints(_inflate(bytes.fromhex(row['hex'])), 8, unsigned_fields=(8,))
                require(values.get(1, 0) != before['role'], 'own map reply interrupted movement proof')
        later = [window for window in windows if window['load']['seq'] > record['close']['seq']]
        require(later, 'movement lacks post-disconnect C104/C105 callback window')
        window = later[0]
        require(window['conn'] != conn and window['conn'] not in used_windows,
                'movement reused a prior fresh-role callback window')
        used_windows.add(window['conn']); bind(window['conn'], action['fresh_authority'])
        confirmed = action['confirmed_ms']
        require(window['load']['mono_ns'] // 1000000 <= confirmed <= window['sync']['mono_ns'] // 1000000
                and record['close']['mono_ns'] // 1000000 <= confirmed
                and confirmed < old['deadline-ms'], 'journal fresh104 callback outside raw C104/C105 window/deadline')
        require(confirmed * 1000000 < stop['mono_ns'] + options['reload_timeout_ms'] * 1000000,
                'fresh104 callback exceeded explicit reload timeout')
        if action['verdict'] != 'cancel':
            require(stop['mono_ns'] >= (old['started-ms'] + old['position-check-ms']) * 1000000,
                    'ordinary movement stopped before conservative route check window')
        proofs.append({'bot_id': action['bot_id'], 'intent': action['intent'], 'status': action['status'],
                       'task': action['task'], 'map': map_id, 'verdict': action['verdict'],
                       'purpose': old['purpose'], 'repath': old['repath'],
                       'origin': [old['x'], old['y']], 'destination': [old['target-x'], old['target-y']],
                       'journal_fresh_position': [action['after']['x'], action['after']['y']],
                       'authority': list(action['authority']), 'fresh_authority': list(action['fresh_authority']),
                       'started_ms': old['started-ms'], 'deadline_ms': old['deadline-ms'], 'confirmed_ms': confirmed,
                       'connection': conn, 'fresh_connection': window['conn'], 'move_seq': request['seq'],
                       'move_mono_ns': request['mono_ns'], 'stop_seq': stop['seq'], 'stop_mono_ns': stop['mono_ns'],
                       'close_seq': record['close']['seq'], 'close_mono_ns': record['close']['mono_ns'],
                       'fresh_load_request_seq': window['load']['seq'], 'fresh_sync_request_seq': window['sync']['seq'],
                       'fresh_load_request_mono_ns': window['load']['mono_ns'], 'fresh_sync_request_mono_ns': window['sync']['mono_ns'],
                       'route_nodes': [list(point) for point in nodes], 'route_distance': route_distance,
                       'stop_delivery_ack': 'UNKNOWN', 'fresh_position_basis': 'source-qualified S104 callback and durable journal; raw S104 is redacted'})
    require(len(used_stops) == len(stops), 'unmatched raw movement stop')
    return proofs, {'records': len(rows), 'connections': len(connections), 'closed': True}


def _logs(actions, proofs, worker_log, cancel):
    require(worker_log is None or isinstance(worker_log, str), 'invalid movement worker log')
    lines = [LOG_STAMP.sub('', line) for line in (worker_log or '').splitlines()]
    qa, terminal = [], []
    for line in lines:
        if QA_PREFIX in line:
            match = QA_LOG.fullmatch(line)
            require(match is not None, 'QA movement cancellation failed/malformed')
            values = match.groups()
            require(all(v is None or re.fullmatch(r'0|[1-9][0-9]*', v, re.ASCII) for v in values[2:]),
                    'noncanonical QA movement log integer')
            qa.append({'state': values[0], 'intent': values[1], **dict(zip(
                ('task', 'role', 'map', 'lease', 'generation', 'old-generation', 'now-ms', 'delay-ms',
                 'request-at-ms', 'deadline-ms', 'x', 'y'), (None if v is None else int(v) for v in values[2:])))})
        if line.startswith('main-step=RECONCILED') and 'kind=move' in line:
            match = TERMINAL_LOG.fullmatch(line)
            require(match is not None, 'malformed movement terminal reconciliation log')
            task, verdict, generation, intent = match.groups()
            terminal.append((intent, int(task), verdict, int(generation)))
    expected = [(a['intent'], a['task'], a['verdict'], a['fresh_authority'][4]) for a in actions if a['status'] == 'rejected']
    require(terminal == expected, 'movement terminal log differs from exact accepted negative intent')
    cancelled = [a for a in actions if a['verdict'] == 'cancel']
    if cancel is None:
        require(not qa and not cancelled, 'movement cancellation without explicit QA policy')
        return None
    require(len(cancelled) == 1 and [r['state'] for r in qa] == ['ARMED', 'REQUESTED', 'RECONCILED'],
            'QA movement cancel NOT_EXERCISED or duplicate/incomplete triplet')
    action = cancelled[0]; original = action['original']; armed, requested, reconciled = qa
    for entry in qa:
        require((entry['intent'], entry['task'], entry['role'], entry['map'], entry['lease'], entry['old-generation']) ==
                (action['intent'], action['task'], original['role'], original['map'], original['lease'], original['generation'])
                and entry['delay-ms'] == cancel['delay_ms']
                and entry['request-at-ms'] == original['started-ms'] + cancel['delay_ms']
                and entry['deadline-ms'] == original['deadline-ms'], 'QA movement log changed original action/policy')
    require(original['repath'] == 0 and cancel['delay_ms'] < original['position-check-ms']
            and armed['now-ms'] == original['started-ms']
            and requested['now-ms'] >= original['started-ms'] + cancel['delay_ms']
            and armed['now-ms'] < requested['now-ms'] < reconciled['now-ms'] == action['confirmed_ms']
            and armed['generation'] == requested['generation'] == action['authority'][4]
            and reconciled['generation'] == action['fresh_authority'][4]
            and armed['x'] is armed['y'] is requested['x'] is requested['y'] is None
            and (reconciled['x'], reconciled['y']) == (action['after']['x'], action['after']['y']),
            'QA movement timing/generation/fresh position mismatch')
    proof = next(p for p in proofs if p['intent'] == action['intent'])
    require(proof['stop_mono_ns'] >= requested['now-ms'] * 1000000,
            'raw C413 preceded the explicit QA cancellation request')
    index = actions.index(action); next_intent = None
    if cancel['continue_after_reconcile']:
        require(index + 1 < len(actions), 'QA continuation lacks distinct next movement')
        nxt = actions[index + 1]; following = nxt['original']
        require(nxt['journal_index'] == action['journal_index'] + 1 and nxt['intent'] != action['intent']
                and following['repath'] == 0 and nxt['authority'] == action['fresh_authority']
                and (following['x'], following['y']) == (action['after']['x'], action['after']['y'])
                and all(following[k] == original[k] for k in
                        ('task', 'task-db', 'progress', 'completed', 'purpose', 'map', 'target-x', 'target-y'))
                and following['started-ms'] >= action['confirmed_ms'],
                'QA continuation did not admit a distinct new journey from exact reconciled origin')
        next_intent = nxt['intent']
    else:
        require(action['journal_index'] == action['journal_total'] - 1
                and index + 1 == len(actions), 'normal cancelled journey resumed without explicit continuation')
    return {'original_intent': action['intent'], 'cancel_intent': action['intent'],
            'distinct_next_intent': next_intent, 'delay_ms': cancel['delay_ms'],
            'continue_after_reconcile': cancel['continue_after_reconcile'],
            'armed_ms': armed['now-ms'], 'requested_ms': requested['now-ms'],
            'reconciled_ms': reconciled['now-ms'], 'raw_move_seq': proof['move_seq'],
            'raw_stop_seq': proof['stop_seq'], 'fresh_connection': proof['fresh_connection'],
            'fresh_generation': action['fresh_authority'][4],
            'journal_fresh_position': proof['journal_fresh_position']}


def validated_movement_ledger(bundle, before, chain, receipts, contexts=(), wire_capture=None,
                              movement_options=None, movement_cancel=None, worker_log=None):
    selected = [row for row in receipts if len(row) == 5 and row[2] == OPERATION]
    if movement_options is None:
        require(movement_cancel is None and not any('reconciled-route-' in (row[4] or '') for row in selected)
                and not any('position-check-ms=' in str(row.get('before_state', '')) for row in contexts)
                and QA_PREFIX not in (worker_log or ''), 'movement recovery evidence without explicit policy')
        if wire_capture:
            # Other disabled-mode callers own their existing capture contract
            # (including historical money-only fixtures without mono_ns). Only
            # reject evidence that this optional recovery feature actually ran.
            require(isinstance(wire_capture, str), 'invalid disabled movement trace')
            for line in wire_capture.splitlines():
                require(len(line) <= 1024 * 1024, 'disabled movement trace row exceeds bound')
                try:
                    row = json.loads(line, object_pairs_hook=_json_object)
                except (ValueError, TypeError) as error:
                    raise RuntimeError('malformed disabled movement trace JSON') from error
                require(isinstance(row, dict), 'invalid disabled movement trace row')
                require(not (row.get('kind') == 'C' and row.get('cmd') in (413, '413')),
                        'movement stop without explicit recovery policy')
        return None
    _options(movement_options, movement_cancel)
    sources = _Sources(bundle)
    actions = _journal(before, chain, receipts, contexts, movement_options, sources)
    proofs, trace = _wire(before, actions, wire_capture, movement_options, sources)
    cancellation = _logs(actions, proofs, worker_log, movement_cancel)
    return {'basis': 'source collision data + original authority-bound journal + closed raw movement/stop/connection trace',
            'movements': len(actions), 'confirmed_arrivals': sum(a['verdict'] == 'arrival' for a in actions),
            'confirmed_cancellations': sum(a['verdict'] == 'cancel' for a in actions),
            'replans': sum(a['original']['repath'] > 0 for a in actions), 'actions': proofs,
            'cancellation': cancellation, 'wire_sha256': hashlib.sha256(wire_capture.encode()).hexdigest(),
            'trace': trace, 'source': sources.proof(), 'options': dict(movement_options),
            'limitations': [
                'Raw S104 and its payload are not retained. Fresh position is source-qualified callback/journal evidence, bracketed by C104/C105 headers, not an independently decoded raw position.',
                'C413 has no own-player ACK in the pinned server. Queue drain and raw send do not prove delivery; ordinary disconnect plus fresh role callback reconciles the current route postcondition.',
                'Lease and generation are journal authority fields, not wire fields; a per-run connection/authority bijection is enforced.',
                'Collector checks original framing/checksum; this saved payload ledger validates the closed retained trace, not stripped frame bytes.',
                'No final GameDB snapshot is used to derive expected movement success, cancellation, route or resource effects.']}
