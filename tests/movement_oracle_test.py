"""Independent synthetic source/raw/journal fixtures; no services or final DB input."""
import copy
import hashlib
import json
from pathlib import Path
import sqlite3
import tempfile
import unittest

import movement_oracle as oracle


def varint(value):
    value &= (1 << 64) - 1
    out = bytearray()
    while value > 127:
        out.append((value & 127) | 128); value >>= 7
    out.append(value)
    return bytes(out)


def protobuf(fields):
    out = b''
    for key, value in fields.items():
        if isinstance(value, bytes):
            if value:
                out += varint((key << 3) | 2) + varint(len(value)) + value
        elif value:
            out += varint(key << 3) + varint(value)
    return out


def fields(values):
    return ';'.join(f'{key}={value}' for key, value in values.items())


class MovementOracleTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(); self.addCleanup(temp.cleanup)
        self.bundle = Path(temp.name)
        root = self.bundle / 'resources'
        source = {
            'Config/Config/KT_Task/SystemTasks.xml': '<Tasks><Task ID="100" TargetType="0"/><Task ID="117" TargetType="1"/></Tasks>',
            'Config/Config/KT_Map/MapConfig.xml': '<Maps><Map ID="6" MapCode="town"/><Map ID="35" MapCode="wild"/></Maps>',
            'Config/MapConfig/town/Obs.xml': '<Map MapWidth="640" MapHeight="640"/>',
            'Config/MapConfig/wild/Obs.xml': '<Map MapWidth="640" MapHeight="640"/>',
        }
        for relative, text in source.items():
            path = root / relative; path.parent.mkdir(parents=True, exist_ok=True); path.write_text(text)
        for folder in ('town', 'wild'):
            (root / 'Config/MapConfig' / folder / 'Obs.txt').write_bytes(bytes([1]) * (32*32))
        self.before = {'role': 17, 'position': '6:6:100:100'}
        self.chain = [100, 117]
        self.options = dict(zip(oracle.OPTIONS, (2, 5000, 250, 40, 120000, 128)))
        self.cancel = {'delay_ms': 100, 'continue_after_reconcile': 1}
        self.bot, self.world = 'bot;unit=one', 'world;qa=one'
        self.receipts, self.contexts, self.events = [], [], []
        self.terminal_logs, self.qa_logs = [], []
        self.action('move-a', 100, 5000, 'cancel', 150, 315, 3, 4)
        self.action('move-b', 400, 4000, 'arrival', 400, 4515, 4, 5, origin=150)
        self.login(1, 1, 50, 60)
        self.move(1, 101, 100, 400)
        self.stop(1, 201, 100)
        self.event('close', 1, 210)
        self.token(2, 220)
        self.login(3, 300, 310, 320)
        self.move(3, 401, 150, 400)
        self.stop(3, 4401, 150)
        self.event('close', 3, 4410)
        self.token(4, 4420)
        self.login(5, 4500, 4510, 4520)
        self.event('close', 5, 4600)
        self.qa_triplet('move-a', 100, 200, 315, 10100, 150, 3, 4)

    def action(self, intent, start, window, verdict, fresh_x, confirmed, generation, new_generation,
               origin=100, target=400, repath=0, task=100, task_db=0, progress=0, purpose='move'):
        deadline = start + window + self.options['reload_timeout_ms']
        authority = {'bot-hex': self.bot.encode().hex(), 'world-hex': self.world.encode().hex(),
                     'role': 17, 'lease': 2, 'generation': generation}
        host = dict(zip(oracle.HOST, (task, task_db, progress, 0, purpose, start, deadline)))
        route = dict(zip(oracle.ROUTE, (6, origin, 100, target, 100, repath, window, self.options['reload_timeout_ms'])))
        self.contexts.append({'bot_id': self.bot, 'intent_id': intent, 'operation': oracle.OPERATION,
                              'before_state': fields(host | route | authority), 'world': self.world,
                              'role_id': 17, 'lease_epoch': 2, 'connection_generation': generation})
        after = {'map': 6, 'x': fresh_x, 'y': 100, 'repath': repath, 'old-generation': generation}
        after |= authority | {'generation': new_generation}
        receipt = (f'server move task={task};confirmed-ms={confirmed};reconciled-route-{verdict}; '
                   'disconnect+fresh104 quiesced position; C413 delivery/ACK UNKNOWN;' + fields(after))
        self.receipts.append((self.bot, intent, oracle.OPERATION, 'confirmed' if verdict == 'arrival' else 'rejected', receipt))
        if verdict != 'arrival':
            self.terminal_logs.append(f'main-step=RECONCILED task={task} kind=move result={verdict} generation={new_generation} intent={intent}')

    def event(self, kind, conn, ms, cmd=None, data=b''):
        row = {'kind': kind, 'conn': conn, '_ms': ms}
        if cmd is not None:
            row['cmd'] = cmd
            if cmd in (oracle.CLIENT_PAYLOAD_COMMANDS if kind == 'C' else oracle.SERVER_PAYLOAD_COMMANDS):
                row['hex'] = data.hex()
        self.events.append(row)

    def login(self, conn, opened, loaded, synced):
        self.event('open', conn, opened)
        self.event('C', conn, loaded, 104)
        self.event('C', conn, synced, 105)
        self.event('C', conn, synced+1, 106)
        self.event('C', conn, synced+2, 124)

    def token(self, conn, start):
        self.event('open', conn, start); self.event('C', conn, start+1, 20); self.event('close', conn, start+2)

    def move(self, conn, ms, origin, target, nodes=None):
        path = nodes or f'{origin}_100|{target}_100'
        self.event('C', conn, ms, 107, protobuf({1: 17, 2: origin, 3: 100, 4: target, 5: 100, 6: path.encode()}))

    def stop(self, conn, ms, origin):
        self.event('C', conn, ms, 413, protobuf({1: 17, 2: origin, 3: 100, 4: 63900000000000, 6: 2}))

    def qa_triplet(self, intent, armed, requested, reconciled, deadline, x, generation, fresh):
        for state, now in (('ARMED', armed), ('REQUESTED', requested), ('RECONCILED', reconciled)):
            self.qa_logs.append(f'main-qa-movement-cancel={state} intent={intent} task=100 role=17 map=6 lease=2 '
                                f'generation={fresh if state == "RECONCILED" else generation} old-generation={generation} '
                                f'now-ms={now} delay-ms=100 request-at-ms={armed+100} deadline-ms={deadline}'
                                + (f' x={x} y=100' if state == 'RECONCILED' else ''))

    def capture(self):
        output = []
        for seq, original in enumerate(self.events, 1):
            row = original.copy(); ms = row.pop('_ms')
            output.append(json.dumps(row | {'seq': seq, 'mono_ns': ms * 1000000}, separators=(',', ':')))
        return '\n'.join(output) + '\n'

    def logs(self):
        return '\n'.join(self.terminal_logs + self.qa_logs) + '\n'

    def validate(self, **overrides):
        args = dict(contexts=self.contexts, wire_capture=self.capture(), movement_options=self.options,
                    movement_cancel=self.cancel, worker_log=self.logs())
        args.update(overrides)
        return oracle.validated_movement_ledger(self.bundle, self.before, self.chain, self.receipts, **args)

    def test_worker_log_stamps_do_not_change_the_verdict(self):
        stamped=''.join(line+' at=2026-12-20T18:34:05.123+0700 bot=ktd1-a_B\n' for line in self.logs().splitlines())
        self.assertEqual(self.validate(worker_log=stamped),self.validate())
        with self.assertRaises(RuntimeError):
            self.validate(worker_log=stamped.replace(' bot=ktd1-a_B',' bot=ktd1-a_B extra=1'))

    def event_index(self, command, occurrence=0, kind='C'):
        return [i for i, row in enumerate(self.events) if row['kind'] == kind and row.get('cmd') == command][occurrence]

    def context(self, key, value, index=0):
        row = dict(part.split('=', 1) for part in self.contexts[index]['before_state'].split(';'))
        row[key] = value; self.contexts[index]['before_state'] = fields(row)

    def after(self, key, value, index=0):
        row = list(self.receipts[index]); marker = 'C413 delivery/ACK UNKNOWN;'
        prefix, suffix = row[4].split(marker)
        result = dict(part.split('=', 1) for part in suffix.split(';')); result[key] = value
        row[4] = prefix + marker + fields(result); self.receipts[index] = tuple(row)

    def simple(self, verdict='arrival', fresh_x=400, *, continuation=False):
        self.receipts=[]; self.contexts=[]; self.events=[]; self.terminal_logs=[]; self.qa_logs=[]
        self.cancel=None
        self.action('move-a', 100, 5000, verdict, fresh_x, 5215, 3, 4)
        self.login(1, 1, 50, 60); self.move(1, 101, 100, 400); self.stop(1, 5101, 100)
        self.event('close', 1, 5110); self.token(2, 5120); self.login(3, 5200, 5210, 5220)
        if continuation:
            self.action('move-b', 5500, 5000, 'arrival', 400, 10615, 4, 5, origin=fresh_x, repath=1)
            self.move(3, 5501, fresh_x, 400); self.stop(3, 10501, fresh_x); self.event('close', 3, 10510)
            self.token(4, 10520); self.login(5, 10600, 10610, 10620); self.event('close', 5, 10700)
        else:
            self.event('close', 3, 5300)

    def test_cancel_raw_journal_source_and_distinct_continuation(self):
        proof=self.validate()
        self.assertEqual((proof['movements'],proof['confirmed_arrivals'],proof['confirmed_cancellations'],proof['replans']), (2,1,1,0))
        self.assertEqual(proof['cancellation']['original_intent'], 'move-a')
        self.assertEqual(proof['cancellation']['distinct_next_intent'], 'move-b')
        self.assertEqual([(r['bot_id'],r['intent'],r['status']) for r in proof['actions']],
                         [(self.bot,'move-a','rejected'),(self.bot,'move-b','confirmed')])
        self.assertEqual(proof['wire_sha256'],hashlib.sha256(self.capture().encode()).hexdigest())
        self.assertTrue(proof['trace']['closed']); self.assertEqual(proof['trace']['connections'],5)
        self.assertEqual(proof['actions'][0]['journal_fresh_position'],[150,100])
        self.assertEqual(proof['actions'][0]['stop_delivery_ack'],'UNKNOWN')
        self.assertIn('not an independently decoded raw position',proof['limitations'][0])
        self.assertEqual(len(proof['source']['files']),4)

    def test_normal_route_arrival_and_bounded_nonarrival_replan(self):
        self.simple(); self.assertEqual(self.validate()['confirmed_arrivals'],1)
        self.simple('nonarrival',200,continuation=True)
        proof=self.validate(); self.assertEqual(proof['replans'],1)
        self.assertEqual(proof['actions'][1]['origin'],[200,100]); self.assertEqual(proof['confirmed_cancellations'],0)

    def test_default_off_and_enabled_not_exercised(self):
        with self.assertRaisesRegex(RuntimeError,'without explicit policy'):
            self.validate(movement_options=None)
        self.receipts=[]; self.contexts=[]; self.qa_logs=[]; self.terminal_logs=[]
        self.assertIsNone(self.validate(movement_options=None,movement_cancel=None,wire_capture=None))
        with self.assertRaisesRegex(RuntimeError,'NOT_EXERCISED'):
            self.validate(movement_cancel=None)
        with self.assertRaisesRegex(RuntimeError,'stop without explicit'):
            self.validate(movement_options=None,movement_cancel=None)

    def test_legacy_moves_do_not_implicitly_enable_recovery(self):
        self.receipts=[(self.bot,'old',oracle.OPERATION,'confirmed','server move task=100;map=6;xp=0;level=1;x=400;y=100')]
        self.contexts=[{'operation':oracle.OPERATION,'before_state':'task=100;map=6;db=0;x=100;y=100'}]
        self.assertIsNone(self.validate(movement_options=None,movement_cancel=None,wire_capture=None,worker_log=''))

    def test_disabled_feature_preserves_legacy_money_capture_without_clock(self):
        self.receipts=[];self.contexts=[]
        rows=[{'seq':1,'conn':1,'kind':'open'},
              {'seq':2,'conn':1,'kind':'C','cmd':50004},
              {'seq':3,'conn':1,'kind':'S','cmd':138,'hex':b'17:0:1250'.hex()},
              {'seq':4,'conn':1,'kind':'close'}]
        capture=''.join(json.dumps(row)+'\n' for row in rows)
        self.assertIsNone(self.validate(movement_options=None,movement_cancel=None,worker_log='',wire_capture=capture))
        rows[1].update(cmd=413,hex=protobuf({1:17,2:100,3:100,4:63900000000000}).hex())
        with self.assertRaisesRegex(RuntimeError,'stop without explicit'):
            self.validate(movement_options=None,movement_cancel=None,worker_log='',
                          wire_capture=''.join(json.dumps(row)+'\n' for row in rows))

    def test_rejected_requires_nonarrival_not_blanket_terminal_success(self):
        for x in (360,400,440):
            with self.subTest(x=x):
                saved=copy.deepcopy(self.receipts);self.after('x',x)
                with self.assertRaisesRegex(RuntimeError,'negative destination'):self.validate()
                self.receipts=saved
        self.simple('nonarrival',200)
        with self.assertRaisesRegex(RuntimeError,'unfinished bounded'):self.validate()

    def test_status_receipt_and_unknown_ack_wording_are_exact(self):
        original=copy.deepcopy(self.receipts)
        for status in ('pending','indeterminate','confirmed'):
            row=list(original[0]);row[3]=status;self.receipts=[tuple(row),original[1]]
            with self.subTest(status=status),self.assertRaises(RuntimeError):self.validate()
        for text in ('C413 delivery/ACK CONFIRMED','server rejected C107/C413','C413 delivery/ACK UNKNOWN;extra=1'):
            row=list(original[0]);row[4]=row[4].replace('C413 delivery/ACK UNKNOWN',text);self.receipts=[tuple(row),original[1]]
            with self.subTest(text=text),self.assertRaises(RuntimeError):self.validate()

    def test_all_original_and_new_authority_fields_are_fenced(self):
        original=copy.deepcopy(self.receipts)
        for key,value in [('bot-hex',b'foreign'.hex()),('world-hex',b'elsewhere'.hex()),('role',18),('lease',3),('generation',3),('old-generation',2)]:
            self.receipts=copy.deepcopy(original);self.after(key,value)
            with self.subTest(key=key),self.assertRaises(RuntimeError):self.validate()
        self.receipts=original;original_context=copy.deepcopy(self.contexts)
        for key,value in [('bot_id','foreign'),('world','foreign'),('role_id',18),('lease_epoch',3),('connection_generation',4)]:
            self.contexts=copy.deepcopy(original_context);self.contexts[0][key]=value
            with self.subTest(context=key),self.assertRaises(RuntimeError):self.validate()

    def test_duplicate_orphan_missing_and_wrong_operation_authority(self):
        original=copy.deepcopy(self.contexts)
        for context in ([],original+[original[0]],original[:-1]):
            with self.subTest(count=len(context)),self.assertRaises(RuntimeError):self.validate(contexts=context)
        self.contexts[0]['operation']='b1.combat.cast'
        with self.assertRaises(RuntimeError):self.validate()

    def test_raw_missing_duplicate_and_other_role_stop(self):
        original=copy.deepcopy(self.events)
        for cmd in (107,413,104,105):
            self.events=copy.deepcopy(original);del self.events[self.event_index(cmd)]
            with self.subTest(missing=cmd),self.assertRaises(RuntimeError):self.validate()
        for cmd in (107,413):
            self.events=copy.deepcopy(original);i=self.event_index(cmd);self.events.insert(i+1,self.events[i].copy())
            with self.subTest(duplicate=cmd),self.assertRaises(RuntimeError):self.validate()
        self.events=original;self.events[self.event_index(413)]['hex']=protobuf({1:18,2:100,3:100,4:63900000000000,6:2}).hex()
        with self.assertRaisesRegex(RuntimeError,'C413 differs'):self.validate()

    def test_raw_move_endpoint_nodes_origin_and_protobuf_types(self):
        original=copy.deepcopy(self.events)
        fields0={1:17,2:100,3:100,4:400,5:100,6:b'100_100|400_100'}
        for key,value in [(1,18),(2,101),(4,401),(6,b'101_100|400_100'),(6,b'100_100|399_100'),(6,b'100_100|400_100|'),(2,b'100')]:
            self.events=copy.deepcopy(original);f=fields0|{key:value};self.events[self.event_index(107)]['hex']=protobuf(f).hex()
            with self.subTest(field=key,value=value),self.assertRaises(RuntimeError):self.validate()
        self.events=original;self.events[self.event_index(107)]['hex']+=protobuf({1:17}).hex()
        with self.assertRaisesRegex(RuntimeError,'duplicate C107'):self.validate()

    def test_complete_trace_order_closure_privacy_and_no_saved_summary_substitution(self):
        original=copy.deepcopy(self.events)
        self.events=original[:-1]
        with self.assertRaisesRegex(RuntimeError,'unclosed'):self.validate()
        self.events=original
        with self.assertRaisesRegex(RuntimeError,'truncated'):self.validate(wire_capture=self.capture().rstrip())
        parsed=[json.loads(line) for line in self.capture().splitlines()];parsed[2]['seq']+=1
        with self.assertRaises(RuntimeError):self.validate(wire_capture='\n'.join(map(json.dumps,parsed))+'\n')
        parsed=[json.loads(line) for line in self.capture().splitlines()];parsed[1]['hex']='deadbeef'
        with self.assertRaisesRegex(RuntimeError,'privacy'):self.validate(wire_capture='\n'.join(map(json.dumps,parsed))+'\n')
        self.events[1]['kind']='S'
        with self.assertRaisesRegex(RuntimeError,'privacy'):self.validate()
        self.events=copy.deepcopy(original);self.events.insert(1,{'kind':'open','conn':99,'_ms':2})
        with self.assertRaises(RuntimeError):self.validate()
        with self.assertRaises(RuntimeError):self.validate(wire_capture=json.dumps({'closed':True,'moves':2,'summary':'PASS'})+'\n')

    def test_side_effect_before_reconciliation_is_not_allowed(self):
        for cmd in (45009,160,150,123,50011,50008):
            original=copy.deepcopy(self.events)
            i=self.event_index(413);self.events.insert(i,{'kind':'C','conn':1,'_ms':150,'cmd':cmd,'hex':''})
            with self.subTest(command=cmd),self.assertRaisesRegex(RuntimeError,'new gameplay'):self.validate()
            self.events=original

    def test_raw_map_mismatch_and_forced_teleport_during_move(self):
        i=self.event_index(107);original=copy.deepcopy(self.events)
        self.events.insert(i,{'kind':'S','conn':1,'_ms':90,'cmd':123,'hex':protobuf({1:17,2:7,3:35,4:100,5:100,7:-1}).hex()})
        with self.assertRaisesRegex(RuntimeError,'admission map'):self.validate()
        self.events=original;i=self.event_index(413)
        self.events.insert(i,{'kind':'S','conn':1,'_ms':150,'cmd':162,'hex':b'17:35:100:100:2:0'.hex()})
        with self.assertRaisesRegex(RuntimeError,'forced teleport'):self.validate()

    def test_source_obstacle_invalid_map_and_nonwalkable_fresh_position(self):
        mask=self.bundle/'resources/Config/MapConfig/town/Obs.txt';clean=mask.read_bytes()
        for x in (5,10,20):
            data=bytearray(clean);data[x*32+5]=0;mask.write_bytes(data)
            with self.subTest(block=x),self.assertRaises(RuntimeError):self.validate()
        mask.write_bytes(clean)
        self.context('map',99);self.after('map',99)
        with self.assertRaises(RuntimeError):self.validate()

    def test_route_and_reload_budget_original_and_callback_deadlines(self):
        originals=copy.deepcopy(self.contexts)
        for key,value in [('started-ms',102),('deadline-ms',10101),('position-check-ms',5001),('reload-timeout-ms',4999)]:
            self.contexts=copy.deepcopy(originals);self.context(key,value)
            with self.subTest(key=key),self.assertRaises(RuntimeError):self.validate()
        self.contexts=originals
        saved=copy.deepcopy(self.receipts)
        for now in (309,321,10100):
            row=list(saved[0]);row[4]=row[4].replace('confirmed-ms=315;','confirmed-ms='+str(now)+';');self.receipts=[tuple(row),saved[1]]
            with self.subTest(confirmed=now),self.assertRaises(RuntimeError):self.validate()

    def test_ordinary_stop_cannot_claim_arrival_after_early_timer(self):
        self.simple();self.events[self.event_index(413)]['_ms']=5000
        with self.assertRaisesRegex(RuntimeError,'before conservative'):self.validate()

    def test_qa_triplet_exactly_once_and_correct_original_identity(self):
        original=self.qa_logs.copy()
        for logs in (original[:-1],original+[original[-1]],list(reversed(original)),[]
                     ,['main-qa-movement-cancel=FAIL reason=no-proof']):
            self.qa_logs=logs
            with self.subTest(logs=len(logs)),self.assertRaises(RuntimeError):self.validate()
        for old,new in [('intent=move-a','intent=other'),('delay-ms=100','delay-ms=99'),
                        ('request-at-ms=200','request-at-ms=201'),('x=150','x=151'),
                        ('generation=4','generation=3')]:
            self.qa_logs=[line.replace(old,new) for line in original]
            with self.subTest(field=old),self.assertRaises(RuntimeError):self.validate()

    def test_negative_terminal_log_is_exact_and_not_server_rejected(self):
        original=self.terminal_logs.copy()
        for rows in ([],original+original,[original[0].replace('intent=move-a','intent=other')],
                     [original[0].replace('result=cancel','result=nonarrival')],
                     [original[0].replace('RECONCILED','REJECTED')]):
            self.terminal_logs=rows
            with self.subTest(rows=rows),self.assertRaises(RuntimeError):self.validate()

    def test_continue_permission_distinct_new_intent_current_origin_and_goal(self):
        original=copy.deepcopy(self.contexts)
        for key,value in [('x',151),('target-x',401),('task',117),('task-db',99),('repath',1),('progress',1)]:
            self.contexts=copy.deepcopy(original);self.context(key,value,1)
            with self.subTest(field=key),self.assertRaises(RuntimeError):self.validate()
        self.contexts=original
        with self.assertRaises(RuntimeError):self.validate(movement_cancel={'delay_ms':100,'continue_after_reconcile':0})
        self.receipts.append(self.receipts[0]);self.contexts.append(self.contexts[0])
        with self.assertRaises(RuntimeError):self.validate()

    def test_full_connection_authority_bijection(self):
        self.contexts[1]['connection_generation']=5;self.context('generation',5,1)
        self.after('old-generation',5,1);self.after('generation',6,1)
        with self.assertRaisesRegex(RuntimeError,'connection contradicts'):self.validate()

    def test_replan_budget_backoff_and_original_context_cannot_reset(self):
        self.simple('nonarrival',200,continuation=True)
        original=copy.deepcopy(self.contexts)
        for key,value in [('repath',0),('repath',3),('x',201),('target-x',401),('position-check-ms',4000),('started-ms',5300)]:
            self.contexts=copy.deepcopy(original);self.context(key,value,1)
            with self.subTest(field=key),self.assertRaises(RuntimeError):self.validate()

    def test_invalid_optional_policies_have_no_implicit_defaults(self):
        for key,value in [('max_repaths',0),('max_repaths',17),('reload_timeout_ms',999),('retry_delay_ms',0),
                          ('arrival_tolerance',0),('max_wait_ms',120001),('max_waypoints',129)]:
            options=self.options|{key:value}
            with self.subTest(key=key),self.assertRaises(RuntimeError):self.validate(movement_options=options)
        options=self.options.copy();options.pop('arrival_tolerance')
        with self.assertRaises(RuntimeError):self.validate(movement_options=options)
        for cancel in ({'delay_ms':0,'continue_after_reconcile':1},{'delay_ms':100},
                       {'delay_ms':100,'continue_after_reconcile':True}):
            with self.subTest(cancel=cancel),self.assertRaises(RuntimeError):self.validate(movement_cancel=cancel)

    def test_read_original_intents_is_select_only_and_preserves_order(self):
        sql=sqlite3.connect(':memory:');self.addCleanup(sql.close)
        sql.executescript('CREATE TABLE intents(bot_id TEXT,intent_id TEXT,operation TEXT,before_state TEXT);'
                          'CREATE TABLE gameplay_intent_authority(bot_id TEXT,intent_id TEXT,world TEXT,role_id INTEGER,lease_epoch INTEGER,connection_generation INTEGER);')
        for context in self.contexts:
            sql.execute('INSERT INTO intents VALUES(?,?,?,?)',tuple(context[k] for k in ('bot_id','intent_id','operation','before_state')))
            sql.execute('INSERT INTO gameplay_intent_authority VALUES(?,?,?,?,?,?)',tuple(context[k] for k in
                        ('bot_id','intent_id','world','role_id','lease_epoch','connection_generation')))
        changes=sql.total_changes;queries=[];sql.set_trace_callback(queries.append)
        self.assertEqual(oracle.read_movement_intents(sql),self.contexts)
        self.assertEqual(sql.total_changes,changes);self.assertEqual(len(queries),1)
        self.assertTrue(queries[0].startswith('SELECT '));self.assertNotIn(';',queries[0])


if __name__=='__main__':
    unittest.main()
