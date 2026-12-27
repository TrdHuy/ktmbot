"""Independent source-shaped potion Oracle fixtures; no backend or final DB."""
from copy import deepcopy
import json
import sqlite3
import unittest
import zlib

import potion_oracle as oracle
import quest_potion_source as policy_source
import quest_potion_source_test as source_fixture

# SHA config server worker đã nạp (dòng gameplay=ON game_sha=); potion-source= của biên nhận là SHA này.
GAME_SHA='187e5df94b6029542c6d3b88886ec54cb5cc055fcb1264abf8e46fba4fce9312'


def varint(value):
    value &= (1 << 64)-1
    result = bytearray()
    while value >= 128:
        result.append((value & 127) | 128); value >>= 7
    result.append(value)
    return bytes(result)


def numeric(fields):
    return b''.join(varint(tag << 3)+varint(value) for tag, value in fields if value != 0)


def text_fields(fields, names):
    return ';'.join(f'{name}={fields[name]}' for name in names)


class PotionOracleTest(unittest.TestCase):
    def setUp(self):
        self.fixture = source_fixture.PotionSourceTest('test_source_shape_and_natural_awards')
        self.fixture.setUp(); self.addCleanup(self.fixture.doCleanups)
        self.bundle = self.fixture.bundle
        self.fixture.write(self.fixture.config/'KT_Task/SystemTasks.xml', '''<Tasks>
<Task ID="100" TaskClass="0" PrevTask="-1" NextTask="101" TargetType="0" TargetMapCode="35" Taskaward="100,5,1"/>
<Task ID="101" TaskClass="0" PrevTask="100" NextTask="-1" TargetType="1" TargetNPC="44" TargetMapCode="35" TargetNum="1" Taskaward=""/>
</Tasks>''')
        self.options = dict(server_source=str(self.fixture.server), allowed_items=[100], map_ids=[35],
                            hp_percent=60, mp_percent=0, max_uses=4, reply_ms=3000, isolated_no_food_sit=True)
        self.rules = self.source_rules()
        self.before = dict(role=7, name='Ptest', level=1, xp=0, main_task=0, history=[],
                           position='35:10:10:0', goods=[], silver=0, bound_silver=0, tasks=[])
        self.chain = [100, 101]
        self.original = dict(task=101, **{'started-ms':100, 'deadline-ms':3100, 'reply-ms':3000,
            'item':100, 'db':5001, 'count-before':5, 'slot':-1, 'forge':0, 'site':0, 'binding':1, 'index':3,
            'resource':0, 'map':35, 'level':1, 'hp-before':40, 'mp-before':25, 'max-hp':200, 'max-mp':100,
            'threshold':60, 'buff':100021, 'duration':5000, 'source-per-tick':100, 'potion-source':GAME_SHA})
        self.result = {key:self.original[key] for key in ('task',)+oracle.BEFORE}
        self.result.update({'confirmed-ms':120, 'count-after':4, 'consumed':1, 'own-vital-rise':1,
                            'hp-after':140, 'mp-after':25, 'causal-item-id':0,
                            'proof':'consumption-and-own-vital-rise', 'bot-hex':'bot'.encode().hex(),
                            'world-hex':'qa'.encode().hex(), 'role':7, 'lease':2, 'generation':3})
        self.receipts = []
        self.contexts = []
        self.sync()
        self.events = [
            ('open',None,None,1,1),
            ('S',130,numeric([(1,7),(2,5001),(3,100),(4,0),(5,5),(6,1),(7,0),(8,1),(11,3),(13,-1)]),10,1),
            ('S',166,self.health(40),95,1),
            ('C',160,numeric([(1,7),(2,5001)]),100.5,1),
            ('S',131,self.bag(4),110.5,1),
            ('S',166,self.health(140),111.9,1),
            ('close',None,None,121,1),
        ]

    def source_rules(self):
        options = self.options
        return policy_source.potion_rules(self.bundle, options['server_source'], options['allowed_items'], options['map_ids'],
            hp_percent=options['hp_percent'], mp_percent=options['mp_percent'], max_uses=options['max_uses'], reply_ms=options['reply_ms'])

    def sync(self):
        receipt = 'server potion '+text_fields(self.result, ('task','confirmed-ms')+oracle.BEFORE+oracle.AFTER+oracle.AUTHORITY)
        self.receipts = [('bot','potion-1',oracle.OPERATION,'confirmed',receipt)]
        self.contexts = [dict(bot_id='bot',intent_id='potion-1',operation=oracle.OPERATION,
                             before_state=text_fields(self.original, oracle.HOST+oracle.BEFORE),
                             world='qa',role_id=7,lease_epoch=2,connection_generation=3)]

    @staticmethod
    def health(hp, mp=25, role=7, max_hp=200, max_mp=100):
        return numeric([(1,role),(2,hp),(3,mp),(4,50),(5,max_hp),(6,max_mp),(7,100)])

    @staticmethod
    def bag(count, db=5001, slot=-1, site=0, index=3, mode=3):
        return numeric([(1,0),(2,mode),(3,db),(4,slot),(5,site),(6,count),(7,index),(8,0)])

    def capture(self, events=None):
        rows=[]
        for seq,(kind,cmd,payload,ms,conn) in enumerate(self.events if events is None else events,1):
            row=dict(seq=seq,conn=conn,kind=kind,mono_ns=int(ms*1000000))
            if cmd is not None: row['cmd']=cmd
            if payload is not None: row['hex']=payload.hex()
            rows.append(json.dumps(row,separators=(',',':')))
        return '\n'.join(rows)+'\n'

    def validate(self, **overrides):
        arguments=dict(bundle=self.bundle,before=self.before,chain=self.chain,receipts=self.receipts,
                       contexts=self.contexts,potion_options=self.options,wire_capture=self.capture(),game_sha=GAME_SHA)
        arguments.update(overrides)
        return oracle.validated_potion_ledger(**arguments)

    def fed(self, rise_events, proof='consumption-and-tick-above-food'):
        """Food buff 100020 active before the potion; food 128 (+15/tick) is all a level-1 role can eat."""
        from unittest import mock
        patcher = mock.patch.object(oracle, 'food_rules', lambda bundle, items, maps: {'items': [
            {'item': 128, 'buff': 100020, 'min_level': 0, 'life_growth': 15},
            {'item': 129, 'buff': 100020, 'min_level': 30, 'life_growth': 30}]})
        patcher.start(); self.addCleanup(patcher.stop)
        self.options.update(isolated_no_food_sit=False, food_items=[128, 129])
        self.result['proof'] = proof
        self.result['food-margin'] = 15
        names = ('task','confirmed-ms')+oracle.BEFORE+oracle.AFTER+('food-margin',)+oracle.AUTHORITY
        receipt = 'server potion '+text_fields(self.result, names)
        self.receipts = [('bot','potion-1',oracle.OPERATION,'confirmed',receipt)]
        buff = numeric([(1,7),(2,100020),(4,1000),(5,1800000),(6,1),(7,1)])
        self.events = [self.events[0], self.events[1], ('S',45015,buff,50,1), self.events[2], self.events[3],
                       *rise_events, ('close',None,None,121,1)]

    def test_food_buff_potion_proven_by_tick_above_food(self):
        self.fed([('S',131,self.bag(4),110.5,1),('S',166,self.health(55),111.0,1),('S',166,self.health(140),111.9,1)])
        self.assertEqual(self.validate()['confirmed_uses'],1)

    def test_food_ticks_alone_never_prove_the_potion(self):
        self.result['hp-after']=70
        self.fed([('S',131,self.bag(4),110.5,1),('S',166,self.health(55),111.0,1),('S',166,self.health(70),111.9,1)])
        with self.assertRaises(RuntimeError): self.validate()

    def test_login_may_renumber_the_bag_cell_but_the_receipt_must_match(self):
        self.original['index']=self.result['index']=8;self.sync()
        bag=next(i for i,e in enumerate(self.events) if e[1]==131)
        with self.assertRaises(RuntimeError): self.validate()
        self.events[bag]=('S',131,self.bag(4,index=8),110.5,1)
        self.assertEqual(self.validate()['confirmed_uses'],1)

    def test_empty_own_vitals_only_outside_a_potion(self):
        empty=('S',166,numeric([(1,7)]),90,1)
        self.events.insert(2,empty)
        self.assertEqual(self.validate()['confirmed_uses'],1)
        self.events.pop(2);self.events.insert(-2,('S',166,numeric([(1,7)]),111,1))
        with self.assertRaises(RuntimeError): self.validate()

    def test_food_buff_potion_proven_by_full_hp(self):
        full='consumption-and-full-under-food'
        for before,after,proof,ok in ((40,200,full,True),(40,190,full,False),
                                      (190,200,'consumption-and-tick-above-food',False),(190,200,full,True)):
            with self.subTest(before=before,after=after,proof=proof):
                self.setUp()
                self.original['threshold']=self.result['threshold']=self.options['hp_percent']=99
                self.original['hp-before']=self.result['hp-before']=before;self.result['hp-after']=after
                self.events[2]=('S',166,self.health(before),95,1);self.sync()
                self.fed([('S',131,self.bag(4),110.5,1),('S',166,self.health(after),111.9,1)],proof)
                if ok: self.assertEqual(self.validate()['confirmed_uses'],1)
                else:
                    with self.assertRaises(RuntimeError): self.validate()

    def test_food_margin_must_match_raw_buff_and_source(self):
        self.fed([('S',131,self.bag(4),110.5,1),('S',166,self.health(140),111.9,1)])
        for margin in (14, 30):
            self.result['food-margin']=margin
            names=('task','confirmed-ms')+oracle.BEFORE+oracle.AFTER+('food-margin',)+oracle.AUTHORITY
            self.receipts=[('bot','potion-1',oracle.OPERATION,'confirmed','server potion '+text_fields(self.result,names))]
            with self.subTest(margin=margin), self.assertRaises(RuntimeError): self.validate()

    def test_food_proof_without_raw_food_buff_rejected(self):
        self.fed([('S',131,self.bag(4),110.5,1),('S',166,self.health(140),111.9,1)])
        self.events=[e for e in self.events if e[1]!=45015]
        with self.assertRaises(RuntimeError): self.validate()

    def test_food_reapplied_during_pending_potion_rejected(self):
        buff = numeric([(1,7),(2,100020),(4,2000),(5,1800000),(6,1),(7,1)])
        self.fed([('S',45015,buff,105,1),('S',131,self.bag(4),110.5,1),('S',166,self.health(140),111.9,1)])
        with self.assertRaises(RuntimeError): self.validate()

    def test_food_proof_needs_food_options(self):
        self.fed([('S',131,self.bag(4),110.5,1),('S',166,self.health(140),111.9,1)])
        self.options.pop('food_items'); 
        with self.assertRaises(RuntimeError): self.validate()

    def test_complete_source_journal_and_raw_proof(self):
        result=self.validate()
        self.assertEqual(result['confirmed_uses'],1)
        self.assertEqual(result['consumed'],{100:1})
        self.assertEqual(result['uses'][0]['count_before'],5)
        self.assertEqual(result['uses'][0]['count_after'],4)
        self.assertEqual(result['uses'][0]['authority'],('bot','qa',7,2,3))
        self.assertIn('no causal item ID',result['proof_scope'])
        self.assertIn('Raw104',result['limitations'][0])

    def test_own_incoming_hit_updates_hp_baseline_from_prior_complete_vitals(self):
        original = deepcopy(self.events)
        hit = numeric([(1, 901), (2, 7), (3, 1), (4, 10), (5, 40)])
        batch = varint(10) + varint(len(hit)) + hit
        for command, data in ((45014, hit), (45022, batch), (45022, zlib.compress(batch))):
            self.events = deepcopy(original)
            self.events[2] = ('S', 166, self.health(50), 95, 1)
            self.events.insert(3, ('S', command, data, 99, 1))
            with self.subTest(command=command, compressed=data != batch and command == 45022):
                proof = self.validate()
                self.assertEqual(proof['uses'][0]['hp_before'], 40)
                self.assertEqual(proof['uses'][0]['mp_before'], 25)

    def test_foreign_self_source_and_zero_kind_hits_do_not_change_own_baseline(self):
        original = deepcopy(self.events)
        for attacker, target, kind in ((901, 8, 1), (7, 7, 1), (901, 7, 0)):
            self.events = deepcopy(original)
            self.events.insert(3, ('S', 45014, numeric([(1, attacker), (2, target),
                (3, kind), (4, 10), (5, 20)]), 99, 1))
            with self.subTest(attacker=attacker, target=target, kind=kind):
                self.assertEqual(self.validate()['confirmed_uses'], 1)

    def test_hit_cannot_supply_missing_maxima_or_mana_baseline(self):
        self.events[2] = ('S', 45014, numeric([(1, 901), (2, 7), (3, 1), (4, 10), (5, 40)]), 95, 1)
        with self.assertRaises(RuntimeError):
            self.validate()

    def test_hit_cannot_replace_the_required_post_use_166_receipt(self):
        self.events[5] = ('S', 45014, numeric([(1, 901), (2, 7), (3, 1), (4, 0), (5, 140)]), 111.9, 1)
        with self.assertRaises(RuntimeError):
            self.validate()

    def test_malformed_incoming_hit_batch_or_duplicate_field_fails_closed(self):
        original = deepcopy(self.events)
        for command, data in ((45022, numeric([(1, 7)])),
                              (45014, numeric([(1, 901), (2, 7), (2, 7), (3, 1), (5, 40)]))):
            self.events = deepcopy(original)
            self.events.insert(3, ('S', command, data, 99, 1))
            with self.subTest(command=command), self.assertRaises(RuntimeError):
                self.validate()

    def test_both_arrival_orders(self):
        self.events[4]=('S',166,self.health(140),110.5,1)
        self.events[5]=('S',131,self.bag(4),111.9,1)
        self.assertEqual(self.validate()['confirmed_uses'],1)

    def second_use(self, *, connection=1, generation=3):
        original=deepcopy(self.original)
        original.update({'started-ms':5620,'deadline-ms':8620,'count-before':4})
        result=deepcopy(self.result)
        result.update({'confirmed-ms':5640,'count-before':4,'count-after':3,'generation':generation})
        context=deepcopy(self.contexts[0]);context.update(intent_id='potion-2',connection_generation=generation,
            before_state=text_fields(original,oracle.HOST+oracle.BEFORE))
        self.contexts.append(context)
        self.receipts.append(('bot','potion-2',oracle.OPERATION,'confirmed','server potion '+
            text_fields(result,('task','confirmed-ms')+oracle.BEFORE+oracle.AFTER+oracle.AUTHORITY)))
        self.events.pop()
        if connection!=1:
            self.events.extend([('close',None,None,121,1),('open',None,None,5500,connection)])
        self.events.extend([('S',166,self.health(40),5600,connection),
                            ('C',160,numeric([(1,7),(2,5001)]),5620.5,connection),
                            ('S',131,self.bag(3),5630,connection),
                            ('S',166,self.health(140),5631,connection),
                            ('close',None,None,5641,connection)])

    def test_multiple_use_count_gap_and_budget(self):
        self.second_use()
        result=self.validate()
        self.assertEqual(result['consumed'],{100:2})
        self.assertEqual(result['confirmed_uses'],2)
        options=deepcopy(self.options);options['max_uses']=1
        with self.assertRaisesRegex(RuntimeError,'budget exceeded'):
            self.validate(potion_options=options)

    def test_connection_authority_bijection(self):
        self.second_use(connection=2,generation=3)
        with self.assertRaisesRegex(RuntimeError,'connection contradicts'):
            self.validate()
        self.contexts[1]['connection_generation']=4
        self.receipts[1]=self.receipts[1][:4]+(self.receipts[1][4].replace('generation=3','generation=4'),)
        self.assertEqual(self.validate()['confirmed_uses'],2)

    def test_MP_resource_is_independently_decoded_unit_only(self):
        path=self.fixture.config/'KT_Task/SystemTasks.xml'
        path.write_text(path.read_text().replace('100,5,1','111,5,1'))
        self.options.update(allowed_items=[111],hp_percent=0,mp_percent=50)
        self.rules=self.source_rules()
        changes={'item':111,'db':5002,'resource':1,'buff':100022,'threshold':50,
                 'hp-before':200,'mp-before':10,'potion-source':GAME_SHA}
        self.original.update(changes);self.result.update(changes)
        self.result.update({'hp-after':200,'mp-after':75});self.sync()
        self.events[1]=('S',130,numeric([(1,7),(2,5002),(3,111),(5,5),(6,1),(8,1),(11,3),(13,-1)]),10,1)
        self.events[2]=('S',166,self.health(200,10),95,1)
        self.events[3]=('C',160,numeric([(1,7),(2,5002)]),100.5,1)
        self.events[4]=('S',131,self.bag(4,db=5002),110.5,1)
        self.events[5]=('S',166,self.health(200,75),111.9,1)
        self.assertEqual(self.validate()['consumed'],{111:1})
        self.events[5]=('S',166,self.health(200,10),111.9,1)
        with self.assertRaises(RuntimeError):self.validate()

    def test_compressed_own_vitals(self):
        self.events[5]=('S',166,zlib.compress(self.health(140)),111.9,1)
        self.assertEqual(self.validate()['confirmed_uses'],1)

    def test_no_explicit_policy_or_partial_options(self):
        with self.assertRaises(RuntimeError): self.validate(potion_options=None)
        for key in oracle.OPTIONS:
            options=deepcopy(self.options);options.pop(key)
            with self.subTest(key=key),self.assertRaises(RuntimeError):self.validate(potion_options=options)
        self.assertIsNone(oracle.validated_potion_ledger(self.bundle,self.before,self.chain,[],potion_options=None))

    def test_not_exercised_is_not_budget_failure(self):
        with self.assertRaisesRegex(RuntimeError,'NOT_EXERCISED'):
            self.validate(receipts=[],contexts=[])

    def test_missing_receipt_or_raw_request(self):
        for index in (3,4,5):
            events=self.events[:index]+self.events[index+1:]
            with self.subTest(index=index),self.assertRaises(RuntimeError):self.validate(wire_capture=self.capture(events))

    def test_consumption_alone_and_wrong_resource_are_not_recovery(self):
        for hp,mp in ((40,25),(40,75)):
            self.events[5]=('S',166,self.health(hp,mp),111.9,1)
            with self.subTest(hp=hp,mp=mp),self.assertRaises(RuntimeError):self.validate()

    def test_wrong_own_actor_or_instance(self):
        original=deepcopy(self.events)
        for replacement in (('S',166,self.health(140,role=8),111.9,1),('S',131,self.bag(4,db=5002),111.9,1)):
            self.events=deepcopy(original);self.events[5]=replacement
            with self.subTest(command=replacement[1]),self.assertRaises(RuntimeError):self.validate()

    def test_duplicate_consumption_is_ambiguous(self):
        self.events.insert(5,('S',131,self.bag(4),111,1))
        with self.assertRaises(RuntimeError):self.validate()

    def test_wrong_count_slot_site_index(self):
        for data in (self.bag(3),self.bag(4,slot=0),self.bag(4,site=1),self.bag(4,index=4)):
            self.events[4]=('S',131,data,110.5,1)
            with self.subTest(data=data.hex()),self.assertRaises(RuntimeError):self.validate()

    def test_altered_or_missing_full_authority(self):
        original=deepcopy(self.contexts)
        for field,value in (('bot_id','other'),('world','other'),('role_id',8),('lease_epoch',3),('connection_generation',4),('role_id',True)):
            self.contexts=deepcopy(original);self.contexts[0][field]=value
            with self.subTest(field=field),self.assertRaises(RuntimeError):self.validate()
        self.contexts=deepcopy(original);self.contexts[0]['world']=None
        with self.assertRaises(RuntimeError):self.validate()

    def test_context_orphan_and_duplicate(self):
        with self.assertRaises(RuntimeError):self.validate(contexts=[])
        with self.assertRaises(RuntimeError):self.validate(contexts=self.contexts+self.contexts)
        with self.assertRaises(RuntimeError):self.validate(receipts=self.receipts+self.receipts)

    def test_unresolved_cannot_pass(self):
        for status in ('pending','indeterminate','rejected'):
            rows=[tuple(list(self.receipts[0][:3])+[status,self.receipts[0][4]])]
            with self.subTest(status=status),self.assertRaises(RuntimeError):self.validate(receipts=rows)

    def test_exact_after_and_pre_receipt_host_times(self):
        for value in (3100,3101,110):
            self.result['confirmed-ms']=value;self.sync()
            with self.subTest(value=value),self.assertRaises(RuntimeError):self.validate()

    def test_millisecond_floor_consistency(self):
        self.result['confirmed-ms']=111;self.sync()
        self.assertEqual(self.validate()['confirmed_uses'],1)

    def test_late_raw_receipt(self):
        self.result['confirmed-ms']=3099;self.sync()
        self.events[5]=('S',166,self.health(140),3100,1)
        self.events[6]=('close',None,None,3101,1)
        with self.assertRaises(RuntimeError):self.validate()

    def test_original_clock_and_old_receipt_format(self):
        self.original['started-ms']=101;self.sync()
        with self.assertRaises(RuntimeError):self.validate()
        self.original['started-ms']=100;self.sync()
        self.receipts[0]=self.receipts[0][:4]+(self.receipts[0][4].replace(';confirmed-ms=120',''),)
        with self.assertRaises(RuntimeError):self.validate()

    def test_open_truncated_or_gapped_trace(self):
        data=self.capture()
        cases=[data[:-1],self.capture(self.events[:-1]),data.replace('"seq":4,','"seq":5,')]
        for capture in cases:
            with self.subTest(capture=capture[-50:]),self.assertRaises(RuntimeError):self.validate(wire_capture=capture)

    def test_connection_change_during_pending(self):
        events=self.events[:4]+[('close',None,None,105,1),('open',None,None,106,2)]
        events += [(kind,cmd,payload,ms,2) for kind,cmd,payload,ms,_ in self.events[4:]]
        with self.assertRaises(RuntimeError):self.validate(wire_capture=self.capture(events))

    def test_known_food_buff_blocks_attempt(self):
        buff=numeric([(1,7),(2,100020),(4,1),(5,1800000),(6,1),(7,1)])
        self.events.insert(3,('S',45015,buff,99,1))
        with self.assertRaisesRegex(RuntimeError,'competing'):self.validate()

    def test_own_sit_or_new_recovery_buff_during_attempt(self):
        original=deepcopy(self.events)
        options=[('S',50007,numeric([(1,7),(2,0),(3,10),(4,10),(5,8)]),109,1),
                 ('S',45015,numeric([(1,7),(2,100020),(4,1),(5,1800000),(6,1),(7,1)]),109,1)]
        for event in options:
            self.events=deepcopy(original);self.events.insert(4,event)
            with self.subTest(command=event[1]),self.assertRaises(RuntimeError):self.validate()

    def test_unreviewed_recovery_item_request_is_refused(self):
        self.events.insert(2,('S',130,numeric([(1,7),(2,6001),(3,128),(5,1),(6,1),(8,1),(11,4),(13,-1)]),20,1))
        self.events.insert(3,('C',160,numeric([(1,7),(2,6001)]),30,1))
        with self.assertRaisesRegex(RuntimeError,'competing recovery item'):self.validate()

    def test_map_maxima_death_changes_refused(self):
        original=deepcopy(self.events)
        changes=[('S',166,self.health(140,max_hp=201),111.9,1),('S',166,self.health(0),111.9,1),
                 ('S',123,numeric([(1,7),(3,6),(7,-1)]),111.9,1)]
        for event in changes:
            self.events=deepcopy(original);self.events[5]=event
            with self.subTest(command=event[1]),self.assertRaises(RuntimeError):self.validate()

    def test_receipts_bind_worker_game_sha(self):
        self.assertTrue(self.validate()['confirmed_uses']>0)
        for sha in (None,'a'*64,'x'):
            with self.subTest(sha=sha),self.assertRaises(RuntimeError):self.validate(game_sha=sha)

    def test_no_exact_heal_or_changed_source_claim(self):
        for key,value in (('proof','exact-potion-heal'),('causal-item-id',1),('potion-source','a'*64)):
            original=deepcopy(self.result);self.result[key]=value;self.sync()
            with self.subTest(key=key),self.assertRaises(RuntimeError):self.validate()
            self.result=original;self.sync()

    def test_source_reward_must_precede_consumption(self):
        self.original['task']=100;self.result['task']=100;self.sync()
        with self.assertRaises(RuntimeError):self.validate()
        self.original['task']=101;self.result['task']=101;self.sync()
        self.original['count-before']=6;self.result.update({'count-before':6,'count-after':5});self.sync()
        with self.assertRaisesRegex(RuntimeError,'source-derived acquisition'):self.validate()

    def test_initial_seeded_potion_refused(self):
        self.before['goods']=[[999,100,1,1,-1]]
        with self.assertRaisesRegex(RuntimeError,'before natural source reward'):self.validate()

    def test_read_contexts_is_select_only_and_preserves_null_authority(self):
        sql=sqlite3.connect(':memory:');self.addCleanup(sql.close)
        sql.executescript('CREATE TABLE intents(bot_id TEXT,intent_id TEXT,operation TEXT,before_state TEXT);'
                          'CREATE TABLE gameplay_intent_authority(bot_id TEXT,intent_id TEXT,world TEXT,'
                          'role_id INTEGER,lease_epoch INTEGER,connection_generation INTEGER);')
        row=self.contexts[0]
        sql.execute('INSERT INTO intents VALUES(?,?,?,?)',(row['bot_id'],row['intent_id'],row['operation'],row['before_state']))
        statements=[];sql.set_trace_callback(statements.append)
        result=oracle.read_potion_intents(sql)
        self.assertEqual(len(result),1);self.assertIsNone(result[0]['world'])
        self.assertEqual(result[0]['before_state'],row['before_state'])
        self.assertTrue(statements and all(x.lstrip().startswith('SELECT ') for x in statements))
        with self.assertRaises(RuntimeError):self.validate(contexts=result)


if __name__ == '__main__':
    unittest.main()
