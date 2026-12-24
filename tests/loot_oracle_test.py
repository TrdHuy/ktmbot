"""Synthetic raw/source/journal fixtures; no server, database credentials or final DB inference."""
import copy
import json
from pathlib import Path
import sqlite3
import tempfile
import unittest
import zlib

import loot_oracle as oracle
from quest_loot_source import ITEM_FILES, loot_rules

# SHA config server worker đã nạp (dòng gameplay=ON game_sha=); mọi loot-source= bằng nó.
GAME_SHA = '187e5df94b6029542c6d3b88886ec54cb5cc055fcb1264abf8e46fba4fce9312'


def varint(value):
    value &= (1 << 64) - 1
    out=bytearray()
    while value > 127:
        out.append((value & 127) | 128);value >>= 7
    out.append(value);return bytes(out)


def protobuf(fields):
    result=b''
    for tag,value in fields.items():
        if isinstance(value,bytes):
            if value: result+=varint((tag<<3)|2)+varint(len(value))+value
        elif value: result+=varint(tag<<3)+varint(value)
    return result


def fields(row):
    return ';'.join(f'{key}={value}' for key,value in row.items())


class LootOracleTest(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.bundle=Path(self.temp.name);config=self.bundle/'resources/Config/Config'
        for rel in ITEM_FILES:
            p=config/rel;p.parent.mkdir(parents=True,exist_ok=True)
            p.write_text('<Items><ItemData ItemID="501" Genre="5" Stack="10"/></Items>'
                         if rel.endswith('/scriptitem.xml') else '<Items/>')
        texts={
            'KT_Drop/MapDropProfile.xml':'<Root><MapDropInfo MonsterID="2201" DropProfile="normal"/></Root>',
            'KT_Drop/DropBuild.xml':'<Root><DropProfile DropProfileID="normal" ItemID="0" Rate="50000" Money="0" BindMoney="30"/><DropProfile DropProfileID="normal" ItemID="501" Rate="1000" Money="0" BindMoney="0"/></Root>',
            'KT_Drop/MonsterDropRate.xml':'<MonsterDropRate/>',
            'KT_Monster/Monsters.xml':'<Monsters><Monster ID="2201" MonsterType="0"/></Monsters>',
            'KT_Map/MapConfig.xml':'<Maps><Map ID="35" MapCode="wild"/></Maps>',
            'KT_Task/SystemTasks.xml':'<Tasks><Task ID="117" TargetType="2" TargetNPC="2201" TargetMapCode="-4"/></Tasks>'}
        for rel,text in texts.items():
            p=config/rel;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(text)
        folder=self.bundle/'resources/Config/MapConfig/wild';folder.mkdir(parents=True)
        (folder/'Monsters.xml').write_text('<Monsters><Monster Code="2201" Num="20"/></Monsters>')
        (folder/'MapSetting.xml').write_text('<Map><Base IsCopyScene="false"/></Map>')
        self.rules=loot_rules(self.bundle,[(35,2201)])
        self.before={'role':17,'position':'35:35:100:100','goods':[]}
        self.chain=[117];self.options={'reply_ms':3000,'request_gap_ms':700,'max_requests':8}
        self.bot='bot;loot=unit';self.world='world;qa=one'
        self.receipts=[];self.contexts=[];self.events=[]
        self.action_pair('a',301,9001,6,0,0,1)
        self.event('open')
        self.wire_pair(301,9001,False)
        self.event('close')

    def action_pair(self,suffix,auto,actor,started,total,db_before,db_after,generation=3):
        authority={'bot_id':self.bot,'world':self.world,'role_id':17,'lease_epoch':2,'connection_generation':generation}
        self.receipts.append((self.bot,'cast-'+suffix,oracle.CAST,'confirmed',
            f'server hunt-cast task=117;map=35;xp=50;level=5;monster=2201;actor={actor};hp-before=10;hp-after=0;damage=10;hit-kind=4;skill=1'))
        self.contexts.append(authority|{'intent_id':'cast-'+suffix,'operation':oracle.CAST,
            'before_state':f'task=117;map=35;monster=2201;actor={actor};hp=10;skill=1'})
        b=dict(zip(oracle.BEFORE,(35,auto,501,1,17,110,100,90000+auto,0,0,total,GAME_SHA)))
        after=dict(zip(oracle.AFTER,(total+1,6001,db_before,db_after,0,4,-1,0,0,1,1,1)))
        a={'bot-hex':self.bot.encode().hex(),'world-hex':self.world.encode().hex(),'role':17,'lease':2,'generation':generation}
        self.receipts.append((self.bot,'loot-'+suffix,oracle.OPERATION,'confirmed',
            'server loot '+fields({'confirmed-ms':started+4}|b|after|a)))
        host={'task':117,'started-ms':started,'deadline-ms':started+3000,'reply-ms':3000}
        self.contexts.append(authority|{'intent_id':'loot-'+suffix,'operation':oracle.OPERATION,'before_state':fields(host|b)})

    def event(self,kind,cmd=None,data=b'',conn=1,ms=None,compressed=False):
        row={'kind':kind,'conn':conn}
        if cmd is not None:
            row['cmd']=cmd
            if cmd in (oracle.CLIENT if kind=='C' else oracle.SERVER):row['hex']=(zlib.compress(data) if compressed else data).hex()
        if ms is not None:row['_ms']=ms
        self.events.append(row)

    def wire_pair(self,auto,actor,stack,base=0,conn=1):
        self.event('S',122,protobuf({1:actor,2:b'normal monster',5:5,6:110,7:100,9:10,10:134,11:2201}),conn,base+2,True)
        self.event('C',45009,protobuf({1:1,2:2,3:actor,4:110,5:100}),conn,base+3)
        self.event('S',45009,protobuf({1:19}),conn,base+4)
        # Source DoDeath creates drop before its caller appends the killing hit.
        self.event('S',147,protobuf({1:17,2:auto,3:110,4:100,5:501,6:90000+auto,7:-1,9:1}),conn,base+5,True)
        self.event('S',45014,protobuf({1:17,2:actor,3:4,4:10,5:0}),conn,base+6)
        self.event('C',150,f'17:{auto}:501'.encode(),conn,base+7)
        if stack:self.event('S',131,protobuf({2:3,3:6001,4:-1,6:2,7:4,8:1}),conn,base+8)
        else:self.event('S',130,protobuf({1:17,2:6001,3:501,5:1,8:1,9:b'1900-01-01 12$00$00',10:100,11:4,13:-1}),conn,base+8,True)
        self.event('S',148,f'{auto}:17'.encode(),conn,base+9)
        self.event('S',150,b'17:501',conn,base+10)

    def capture(self):
        result=[];last=0
        for seq,original in enumerate(self.events,1):
            row=dict(original);ms=row.pop('_ms',max(seq,last+1));last=ms
            result.append(json.dumps(row|{'seq':seq,'mono_ns':ms*1000000},sort_keys=True))
        return '\n'.join(result)+'\n'

    def validate(self,**kwargs):
        args={'contexts':self.contexts,'selections':[(35,2201)],'wire_capture':self.capture(),'loot_options':self.options,
              'game_sha':GAME_SHA}
        args.update(kwargs)
        return oracle.validated_loot_ledger(self.bundle,self.before,self.chain,self.receipts,**args)

    def index(self,cmd,kind='S',occurrence=0):
        return [i for i,r in enumerate(self.events) if r['kind']==kind and r.get('cmd')==cmd][occurrence]

    def payload(self,cmd,data,kind='S',occurrence=0):
        self.events[self.index(cmd,kind,occurrence)]['hex']=data.hex()

    def change_receipt(self,key,value,index=1,original=False):
        row=list(self.receipts[index]);prefix='server loot '
        values=dict(p.split('=',1) for p in row[4][len(prefix):].split(';'));values[key]=value
        row[4]=prefix+fields(values);self.receipts[index]=tuple(row)
        if original:
            values=dict(p.split('=',1) for p in self.contexts[index]['before_state'].split(';'));values[key]=value
            self.contexts[index]['before_state']=fields(values)

    def test_real_source_rules_compressed_packet_and_original_intent(self):
        result=self.validate()
        self.assertEqual(result['additions'],{501:1})
        self.assertEqual(result['instances'],[{'db':6001,'item':501,'count_after':1,'binding':0,'slot':-1}])
        self.assertEqual(result['confirmed_pickups'],1);self.assertTrue(result['trace']['closed'])
        proof=result['pickups'][0]
        self.assertLess(proof['pack_seq'],proof['kill_hit_seq'])
        self.assertEqual(proof['monster'],2201)

    def test_pack_after_hit_is_also_source_compatible(self):
        a,b=self.index(147),self.index(45014)
        self.events[a],self.events[b]=self.events[b],self.events[a]
        self.events[a]['_ms']=5;self.events[b]['_ms']=6
        self.assertEqual(self.validate()['additions'],{501:1})

    def test_repeated_hits_wrapper(self):
        hit=protobuf({1:17,2:9001,3:4,4:10});row=self.events[self.index(45014)]
        row['cmd']=45022;row['hex']=(varint(10)+varint(len(hit))+hit).hex()
        self.assertEqual(self.validate()['confirmed_pickups'],1)

    def test_second_pickup_stacks_and_final_instance_aggregates(self):
        self.events.pop();self.action_pair('b',302,9002,706,1,1,2)
        self.wire_pair(302,9002,True,base=700);self.event('close',ms=711)
        result=self.validate();self.assertEqual(result['additions'],{501:2})
        self.assertEqual(result['instances'][0]['count_after'],2)

    def test_post_pickup_consumption_is_not_silently_allowed(self):
        self.events.pop();self.event('C',160,protobuf({1:17,2:6001}),ms=11)
        self.event('S',131,protobuf({2:3,3:6001,4:-1,6:0,7:4}),ms=12);self.event('close',ms=13)
        with self.assertRaisesRegex(RuntimeError,'post-pickup'):self.validate()

    def test_missing_each_receipt_and_open_or_partial_trace(self):
        original=copy.deepcopy(self.events)
        for cmd,kind in [(147,'S'),(130,'S'),(148,'S'),(150,'S'),(150,'C'),(122,'S')]:
            with self.subTest(command=cmd,kind=kind):
                self.events=copy.deepcopy(original);del self.events[self.index(cmd,kind)]
                with self.assertRaises(RuntimeError):self.validate()
        self.events=copy.deepcopy(original[:-1])
        with self.assertRaises(RuntimeError):self.validate()
        self.events=original
        with self.assertRaises(RuntimeError):self.validate(wire_capture=self.capture().rstrip())

    def test_expiry_foreign_owner_other_recipient_and_wrong_item(self):
        original=copy.deepcopy(self.events)
        cases=[(148,b'301:-1'),(148,b'301:99'),(150,b'17:502'),
               (147,protobuf({1:99,2:301,3:110,4:100,5:501,6:90301,9:1})),
               (147,protobuf({1:17,2:301,3:110,4:100,5:502,6:90301,9:1}))]
        for cmd,data in cases:
            self.events=copy.deepcopy(original);self.payload(cmd,data)
            with self.subTest(command=cmd),self.assertRaises(RuntimeError):self.validate()

    def test_actual122_identity_and_own_kill_required(self):
        original=copy.deepcopy(self.events)
        for cmd,data in [(122,protobuf({1:9001,9:10,10:134,11:2202})),
                         (122,protobuf({1:9001,9:10,10:134,11:2201,17:3})),
                         (45014,protobuf({1:99,2:9001,3:4,4:10})),
                         (45014,protobuf({1:17,2:9001,3:4,4:10,5:1}))]:
            self.events=copy.deepcopy(original);self.payload(cmd,data)
            with self.subTest(command=cmd),self.assertRaises(RuntimeError):self.validate()

    def test_one_map_cleanup_may_follow_own_removal(self):
        original=copy.deepcopy(self.events);i=self.index(150)
        def cleanup(*bodies):
            self.events=copy.deepcopy(original)
            for body in reversed(bodies):
                row=copy.deepcopy(self.events[self.index(148)]);row['hex']=body.hex();row['_ms']=self.events[i]['_ms']
                self.events.insert(i+1,row)
        cleanup(b'301:-1');self.validate()
        for bodies in ((b'301:-1',b'301:-1'),(b'301:99',),(b'301:17',)):
            cleanup(*bodies)
            with self.subTest(bodies=bodies),self.assertRaises(RuntimeError):self.validate()

    def reconnect_before_pickup(self,created=None,generation=4,removed=False):
        # kill on connection 1, reload, same live pack announced again on connection 2
        cut=next(i for i,e in enumerate(self.events) if e.get('cmd')==150)
        tail=self.events[cut:-1];self.events=self.events[:cut]
        pack=next(e for e in self.events if e.get('cmd')==147)
        if removed:self.event('S',148,b'301:-1')
        self.event('close');self.event('open',conn=2)
        again=dict(pack,conn=2)
        if created:again['hex']=protobuf({1:17,2:301,3:110,4:100,5:501,6:created,7:-1,9:1}).hex()
        for e in [again]+tail:
            e['conn']=2;e['_ms']=(tail[0]['_ms'] if e is again else e['_ms'])+20;self.events.append(e)
        self.event('close',conn=2)
        for key,value in {'started-ms':20,'deadline-ms':3020}.items():
            host=dict(p.split('=',1) for p in self.contexts[1]['before_state'].split(';'));host[key]=value
            self.contexts[1]['before_state']=fields(host)
        self.change_receipt('confirmed-ms',30)
        a=self.contexts[1];a['connection_generation']=generation
        r=self.receipts[1];self.receipts[1]=r[:4]+(r[4].replace('generation=3',f'generation={generation}'),)

    def test_same_live_pack_survives_role_reload(self):
        self.reconnect_before_pickup()
        self.assertEqual(self.validate()['confirmed_pickups'],1)

    def test_reload_requires_identical_live_pack(self):
        self.reconnect_before_pickup(created=90302)
        self.receipts[1]=self.receipts[1][:4]+(self.receipts[1][4].replace('drop-created=90301','drop-created=90302'),)
        self.contexts[1]['before_state']=self.contexts[1]['before_state'].replace('drop-created=90301','drop-created=90302')
        with self.assertRaisesRegex(RuntimeError,'same-lease confirmed ordinary kill'):self.validate()

    def test_removed_pack_does_not_survive_role_reload(self):
        self.reconnect_before_pickup(removed=True)
        with self.assertRaisesRegex(RuntimeError,'same-lease confirmed ordinary kill'):self.validate()

    def test_cast_health_must_match_hit_receipt(self):
        self.contexts[0]['before_state']=self.contexts[0]['before_state'].replace('hp=10','hp=9')
        with self.assertRaisesRegex(RuntimeError,'changed original intent'):self.validate()

    def test_unrelated_action_splits_natural_drop_window(self):
        i=self.index(147);self.events.insert(i,{'kind':'C','conn':1,'cmd':107,'hex':protobuf({1:17,2:110,3:100}).hex(),'_ms':4})
        with self.assertRaises(RuntimeError):self.validate()

    def test_duplicate_packets_and_journal(self):
        original=copy.deepcopy(self.events)
        for cmd in (147,130,148,150,45014,45009):
            self.events=copy.deepcopy(original);i=self.index(cmd);self.events.insert(i+1,copy.deepcopy(self.events[i]))
            with self.subTest(command=cmd),self.assertRaises(RuntimeError):self.validate()
        self.events=original;self.receipts.append(self.receipts[-1])
        with self.assertRaises(RuntimeError):self.validate()

    def test_source_triple_order_is_enforced(self):
        a,b=self.index(148),self.index(150);self.events[a],self.events[b]=self.events[b],self.events[a]
        self.events[a]['_ms']=9;self.events[b]['_ms']=10
        with self.assertRaisesRegex(RuntimeError,'receipt order'):self.validate()

    def test_raw_count_instance_and_bag_metadata_mismatch(self):
        original=copy.deepcopy(self.events)
        for field,value in [(2,6002),(3,502),(4,1),(5,2),(6,1),(7,1),(8,0),(11,5),(13,0)]:
            f={1:17,2:6001,3:501,5:1,8:1,11:4,13:-1};f[field]=value
            self.events=copy.deepcopy(original)
            # Using defaults to -1 in AddGoodsData; an explicitly equipped
            # slot0 must be encoded, unlike an omitted protobuf numeric zero.
            data=protobuf(f)+(varint(13<<3)+varint(0) if field==13 and value==0 else b'')
            self.payload(130,data)
            with self.subTest(field=field),self.assertRaises(RuntimeError):self.validate()

    def test_changed_source_original_baseline_or_authority_rejected(self):
        original=copy.deepcopy(self.receipts)
        for key,value in [('loot-source','b'*64),('item-count-before',5),('db-count-before',1),
                          ('generation',4),('role',99),('world-hex',b'elsewhere'.hex()),('bot-hex',b'other'.hex())]:
            self.receipts=copy.deepcopy(original);self.change_receipt(key,value)
            with self.subTest(field=key),self.assertRaises(RuntimeError):self.validate()

    def test_raw_and_original_deadlines(self):
        original=copy.deepcopy(self.events)
        self.events[self.index(150,'S')]['_ms']=3006;self.events[-1]['_ms']=3007
        with self.assertRaisesRegex(RuntimeError,'deadline'):self.validate()
        self.events=original
        b=dict(p.split('=',1) for p in self.contexts[1]['before_state'].split(';'));b['started-ms']=8;b['deadline-ms']=3008
        self.contexts[1]['before_state']=fields(b)
        with self.assertRaisesRegex(RuntimeError,'deadline'):self.validate()

    def test_host_confirmation_time_is_required_for_strict_proof(self):
        row=list(self.receipts[1]);row[4]=row[4].replace('confirmed-ms=10;','')
        self.receipts[1]=tuple(row)
        with self.assertRaisesRegex(RuntimeError,'fields'):self.validate()

    def test_late_host_or_pre_receipt_confirmation_is_rejected(self):
        original=copy.deepcopy(self.receipts)
        for confirmed in (5,9,3006,3010):
            self.receipts=copy.deepcopy(original);self.change_receipt('confirmed-ms',confirmed)
            with self.subTest(confirmed=confirmed),self.assertRaisesRegex(RuntimeError,'confirmation'):
                self.validate()

    def test_connection_generation_bijection(self):
        self.contexts[1]['connection_generation']=4;self.change_receipt('generation',4)
        with self.assertRaisesRegex(RuntimeError,'connection'):self.validate()

    def test_trace_sequence_clock_error_and_privacy(self):
        raw=[json.loads(x) for x in self.capture().splitlines()]
        for change in ('gap','clock','error','private'):
            rows=copy.deepcopy(raw)
            if change=='gap':rows[4]['seq']+=1
            if change=='clock':rows[4]['mono_ns']=0
            if change=='error':rows[4]={'seq':5,'conn':1,'kind':'error','mono_ns':5000000}
            if change=='private':rows[4]={'seq':5,'conn':1,'kind':'C','mono_ns':5000000,'cmd':100,'hex':'00'}
            with self.subTest(change=change),self.assertRaises(RuntimeError):self.validate(wire_capture=''.join(json.dumps(x)+'\n' for x in rows))

    def test_truncated_concatenated_bomb_and_duplicate_numeric_payload(self):
        original=copy.deepcopy(self.events);raw=bytes.fromhex(self.events[self.index(147)]['hex'])
        cases=[raw[:-1],raw+raw,zlib.compress(b'x'*(oracle.MAX_INFLATED+1)),
               protobuf({1:17,2:301,3:110,4:100,5:501,6:90301,9:1})+protobuf({9:2})]
        for data in cases:
            self.events=copy.deepcopy(original);self.payload(147,data)
            with self.assertRaises(RuntimeError):self.validate()

    def test_no_policy_is_legacy_even_with_cast_contexts(self):
        receipts=self.receipts[:1];contexts=self.contexts[:1]
        self.assertIsNone(oracle.validated_loot_ledger(self.bundle,self.before,self.chain,receipts,contexts))
        with self.assertRaises(RuntimeError):self.validate(selections=[])

    def test_enabled_without_actual_pickup_is_not_exercised(self):
        receipts,contexts=copy.deepcopy(self.receipts),copy.deepcopy(self.contexts)
        self.receipts=self.receipts[:1];self.contexts=self.contexts[:1]
        with self.assertRaisesRegex(RuntimeError,'ground loot NOT_EXERCISED: no pickup'):self.validate()
        self.receipts,self.contexts=receipts,contexts
        self.action_pair('b',302,9002,706,1,1,2);self.options['max_requests']=1
        with self.assertRaisesRegex(RuntimeError,'^ground loot configured budget exceeded$'):self.validate()

    def test_current_worker_format(self):
        # Looter của bộ não nhặt ngoài nhiệm vụ (task=0, như ca nt-cfg) trên map săn đã chọn.
        self.contexts[1]['before_state']=self.contexts[1]['before_state'].replace('task=117;','task=0;',1)
        self.assertEqual(self.validate()['confirmed_pickups'],1)
        self.assertEqual(self.validate()['game_sha'],GAME_SHA)
        with self.assertRaisesRegex(RuntimeError,'game_sha'):self.validate(game_sha=None)
        with self.assertRaisesRegex(RuntimeError,'single normal pack'):self.validate(game_sha='a'*64)
        original=copy.deepcopy(self.receipts)
        # Định dạng cũ: tiền tố server ground-loot, ý định đánh có progress= và không có skill=.
        self.receipts[1]=(*self.receipts[1][:4],self.receipts[1][4].replace('server loot ','server ground-loot ',1))
        with self.assertRaisesRegex(RuntimeError,'journal text'):self.validate()
        self.receipts=copy.deepcopy(original)
        self.contexts[0]['before_state']='task=117;map=35;monster=2201;actor=9001;progress=0;hp=10'
        with self.assertRaisesRegex(RuntimeError,'fields/order'):self.validate()

    def test_pickup_outside_selected_hunt_maps(self):
        self.change_receipt('map',36,original=True)
        with self.assertRaises(RuntimeError):self.validate()

    def test_readonly_context_export_retains_order_and_authority(self):
        db=sqlite3.connect(':memory:');self.addCleanup(db.close)
        db.executescript('CREATE TABLE intents(bot_id,intent_id,operation,before_state);'
                         'CREATE TABLE gameplay_intent_authority(bot_id,intent_id,world,role_id,lease_epoch,connection_generation);')
        for c in self.contexts:
            db.execute('INSERT INTO intents VALUES(?,?,?,?)',tuple(c[k] for k in ('bot_id','intent_id','operation','before_state')))
            db.execute('INSERT INTO gameplay_intent_authority VALUES(?,?,?,?,?,?)',tuple(c[k] for k in ('bot_id','intent_id','world','role_id','lease_epoch','connection_generation')))
        reads=[];db.set_trace_callback(reads.append)
        self.assertEqual(oracle.read_loot_intents(db),self.contexts)
        self.assertEqual(len(reads),1);self.assertTrue(reads[0].startswith('SELECT '))


if __name__=='__main__':unittest.main(verbosity=2)
