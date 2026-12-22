"""Explicit QA loss gates and real source/raw/journal movement proof correlation."""
from copy import deepcopy
import hashlib
import json
from types import SimpleNamespace
import unittest

from integration_b_local import movement_qa_options, movement_fault_qa_options, check_movement_fault
import movement_oracle_test as fixture
from wire_money_audit_test import client_frame


class MovementFaultOptionsTest(unittest.TestCase):
    def args(self, **changes):
        values = dict(qa_drop_first_move=True,scenario='mainline',count=2,mainline_maps=(6,),
            wire_money_audit=True,resume_oracle=None,server_events=None,require_hunt=False,
            require_portal=False,allocate=False,ground_loot=False,require_ground_loot=False,
            combat_potion=[],hunt_food=[],hunt_recovery_hp=None,qa_recovery_exposure_ms=None,
            movement_recovery_max_repaths=2,movement_recovery_reload_timeout_ms=15000,
            movement_recovery_retry_delay_ms=250,qa_movement_cancel_delay_ms=None,
            qa_movement_cancel_continue=None)
        return SimpleNamespace(**(values | changes))

    def test_default_off_and_complete_explicit_case(self):
        self.assertFalse(movement_fault_qa_options(SimpleNamespace(),None,None,None))
        args=self.args();options,cancel=movement_qa_options(args,object())
        self.assertTrue(movement_fault_qa_options(args,object(),options,cancel))

    def test_rejects_missing_authority_policy_and_mixed_or_nonfresh_cases(self):
        args=self.args();options,cancel=movement_qa_options(args,object())
        for changes in ({'qa_drop_first_move':1},{'scenario':'party'},{'count':1},{'count':20},
                        {'mainline_maps':(6,35)},{'wire_money_audit':False},{'resume_oracle':'prior'},
                        {'server_events':'alternate'},{'require_hunt':True},{'require_portal':True},
                        {'allocate':True},{'ground_loot':True},{'require_ground_loot':True},
                        {'combat_potion':[100]},{'hunt_food':[128]},{'hunt_recovery_hp':100},
                        {'qa_recovery_exposure_ms':1000}):
            with self.subTest(changes=changes),self.assertRaises(RuntimeError):
                movement_fault_qa_options(self.args(**changes),object(),options,cancel)
        for oracle,policy,cancellation in ((None,options,None),(object(),None,None),
                                            (object(),options,{'delay_ms':100,'continue_after_reconcile':1})):
            with self.subTest(policy=policy,cancel=cancellation),self.assertRaises(RuntimeError):
                movement_fault_qa_options(args,oracle,policy,cancellation)


class MovementFaultProofTest(unittest.TestCase):
    def setUp(self):
        self.f=fixture.MovementOracleTest('test_normal_route_arrival_and_bounded_nonarrival_replan')
        self.f.setUp();self.addCleanup(self.f.doCleanups)
        self.f.simple('nonarrival',100,continuation=True)
        self.evidence=self.f.bundle/'fault-evidence';self.evidence.mkdir()
        self.capture=self.f.capture();self.proof=self.f.validate()
        self.artifact=self.evidence/'qa-movement-fault.json'
        self.fault=self.fault_for_request(0);self.write_fault()

    def fault_for_request(self,index):
        lines=self.capture.splitlines();rows=[json.loads(line) for line in lines]
        move=[row for row in rows if row.get('kind')=='C' and row.get('cmd')==107][index]
        payload=bytes.fromhex(move['hex'])
        return {'schema':1,'action':'DROP_FORWARD','cmd':107,
            'capture_boundary':'client_to_relay_receive','forwarded':False,
            'seq':move['seq'],'conn':move['conn'],'mono_ns':move['mono_ns'],
            'capture_record_sha256':hashlib.sha256((lines[move['seq']-1]+'\n').encode()).hexdigest(),
            'payload_sha256':hashlib.sha256(payload).hexdigest(),
            'wire_frame_sha256':hashlib.sha256(client_frame(107,payload)).hexdigest()}

    def write_fault(self,value=None):
        self.artifact.write_text(json.dumps(self.fault if value is None else value,indent=2)+'\n')

    def validate(self,**changes):
        args=dict(capture=self.capture,movement_proof=self.proof,enabled=True,evidence=self.evidence)
        return check_movement_fault(**(args | changes))

    def test_real_movement_oracle_nonarrival_replan_joins_exact_drop(self):
        proof=self.validate()
        self.assertEqual(proof['dropped_client_moves'],1)
        self.assertEqual(proof['original_intent'],'move-a');self.assertEqual(proof['replan_intent'],'move-b')
        self.assertEqual(proof['next_action']['origin'],proof['original_action']['journal_fresh_position'])
        self.assertEqual(proof['next_action']['authority'],proof['original_action']['fresh_authority'])
        self.assertEqual(proof['original_action']['status'],'rejected')
        self.assertEqual(proof['next_action']['status'],'confirmed')
        self.assertEqual(proof['original_action']['stop_delivery_ack'],'UNKNOWN')
        self.assertEqual(proof['wire_sha256'],hashlib.sha256(self.capture.encode()).hexdigest())
        saved=json.loads((self.evidence/'movement-fault-oracle.json').read_text())
        self.assertEqual(saved['result'],'PASS');self.assertEqual(saved['proof'],proof)
        self.assertFalse(saved['full_e2e_pass'])
        self.assertTrue(any('not proof of upstream delivery' in value for value in proof['limits']))

    def test_default_off_ignores_legacy_capture_but_rejects_unexpected_fault(self):
        with self.assertRaisesRegex(RuntimeError,'without explicit'):self.validate(enabled=False)
        self.artifact.unlink()
        self.assertIsNone(self.validate(capture='legacy-money-only',movement_proof=None,enabled=False))

    def test_missing_and_multiple_fault_events_fail_coverage(self):
        self.artifact.unlink()
        with self.assertRaisesRegex(RuntimeError,'NOT_EXERCISED'):self.validate()
        saved=json.loads((self.evidence/'movement-fault-oracle-fail.json').read_text())
        self.assertEqual(saved['coverage'],'NOT_EXERCISED')
        self.assertFalse((self.evidence/'movement-fault-oracle.json').exists())
        for text in (json.dumps([self.fault,self.fault]),json.dumps(self.fault)+'\n'+json.dumps(self.fault),
                     json.dumps(self.fault)[:-1]+',"seq":999}'):
            with self.subTest(text=text[:24]):
                self.artifact.write_text(text)
                with self.assertRaises((RuntimeError,ValueError)):self.validate()

    def test_wrong_or_second_request_cannot_claim_first_loss(self):
        for key,value in (('seq',999),('conn',99),('mono_ns',1),('cmd',413),('schema',True),
                          ('action','FORWARD'),('forwarded',True),('capture_boundary','server_receive'),
                          ('payload_sha256','0'*64),('capture_record_sha256','0'*64),
                          ('wire_frame_sha256','bad'),('mono_ns',True)):
            with self.subTest(key=key,value=value):
                self.write_fault(self.fault | {key:value})
                with self.assertRaises(RuntimeError):self.validate()
        self.write_fault(self.fault_for_request(1))
        with self.assertRaisesRegex(RuntimeError,'first client C107'):self.validate()

    def test_closed_capture_and_exact_original_hash_required(self):
        for changes in ({'capture':self.capture[:-1]}, {'capture':self.capture+'\n'},
                        {'movement_proof':None},
                        {'movement_proof':self.proof | {'wire_sha256':'0'*64}},
                        {'movement_proof':self.proof | {'trace':{'closed':False}}}):
            with self.subTest(changes=list(changes)),self.assertRaises(RuntimeError):self.validate(**changes)

    def test_wrong_terminal_authority_origin_deadline_or_replay_rejected(self):
        cases=[(0,'verdict','arrival'),(0,'status','indeterminate'),(0,'repath',1),
               (0,'connection',77),(0,'deadline_ms',200),(0,'stop_delivery_ack','CONFIRMED'),
               (1,'intent','move-a'),(1,'bot_id','foreign'),(1,'authority',self.proof['actions'][0]['authority']),
               (1,'connection',77),(1,'origin',[999,999]),(1,'destination',[500,100]),
               (1,'task',117),(1,'map',35),(1,'repath',0),(1,'started_ms',5215),
               (1,'move_seq',self.proof['actions'][0]['move_seq'])]
        for index,key,value in cases:
            changed=deepcopy(self.proof);changed['actions'][index][key]=value
            with self.subTest(index=index,key=key),self.assertRaises(RuntimeError):
                self.validate(movement_proof=changed)
        for key,value in (('confirmed_cancellations',1),('cancellation',{}),('replans',0)):
            with self.subTest(key=key),self.assertRaises(RuntimeError):
                self.validate(movement_proof=self.proof | {key:value})


if __name__=='__main__':
    unittest.main()
