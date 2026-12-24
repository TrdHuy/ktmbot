"""B1 QA option fences and independent raw-potion to persisted-bag plumbing."""
from copy import deepcopy
import json
from pathlib import Path
from types import SimpleNamespace
import unittest

import potion_oracle_test as fixture
import recovery_oracle
from gamedb_oracle import expected_mainline, compare_mainline
from integration_b_local import (potion_qa_options, movement_qa_options,
    recovery_qa_options, check_potion_receipts, terminal_receipt)


class B1HarnessTest(unittest.TestCase):
    def args(self, **changes):
        values = dict(scenario='mainline', require_hunt=True, wire_money_audit=True,
            resume_oracle=None, server_events=None, mainline_maps=(6,35), hunt_food=[],
            combat_potion=[100], potion_hp_percent=99, potion_mp_percent=0,
            potion_max_uses=5, potion_reply_ms=15000, potion_server_source=Path('/source'),
            movement_recovery_max_repaths=2, movement_recovery_reload_timeout_ms=15000,
            movement_recovery_retry_delay_ms=250, qa_movement_cancel_delay_ms=100,
            qa_movement_cancel_continue=1)
        return SimpleNamespace(**(values | changes))

    def test_target_killed_by_someone_else_is_a_reviewed_rejection(self):
        prefix='server hunt-rejected task=117;map=35;actor=901;'
        for tail,valid in (('ack=19;target-dead=1',True),('ack=7',True),('ack=19',False),
                           ('ack=7;target-dead=1',False),('ack=19;target-dead=0',False)):
            with self.subTest(tail=tail):
                self.assertEqual(bool(terminal_receipt('b1.combat.cast','rejected',prefix+tail)),valid)
                self.assertEqual(recovery_oracle._REJECT.fullmatch(prefix+tail) is not None,valid)
        self.assertFalse(terminal_receipt('b1.combat.cast','indeterminate',prefix+'ack=19;target-dead=1'))

    def test_potion_opt_in_and_isolated_proof_requirements(self):
        self.assertEqual(potion_qa_options(self.args(), object())['allowed_items'], [100])
        self.assertIsNone(potion_qa_options(SimpleNamespace(), None))
        for changes in ({'combat_potion':[]}, {'combat_potion':[100,100]},
                        {'potion_hp_percent':100}, {'potion_reply_ms':0},
                        {'potion_max_uses':129}, {'wire_money_audit':False},
                        {'resume_oracle':'old'}, {'server_events':'alternative'}):
            with self.subTest(changes=changes), self.assertRaises(RuntimeError):
                potion_qa_options(self.args(**changes), object())
        with self.assertRaises(RuntimeError):
            potion_qa_options(self.args(), None)
        # Food, revival and potions now run together: the potion proof becomes food-aware.
        self.assertTrue(potion_qa_options(self.args(), object())['isolated_no_food_sit'])
        self.assertNotIn('food_items', potion_qa_options(self.args(), object()))
        fed = potion_qa_options(self.args(hunt_food=[128]), object())
        self.assertEqual((fed['isolated_no_food_sit'], fed['food_items']), (False, [128]))
        self.assertFalse(potion_qa_options(self.args(hunt_recovery_hp=50), object())['isolated_no_food_sit'])

    def test_movement_requires_explicit_complete_bounded_policy(self):
        options, cancel = movement_qa_options(self.args(), object())
        self.assertEqual(options['arrival_tolerance'],40)
        self.assertEqual(cancel,{'delay_ms':100,'continue_after_reconcile':1})
        self.assertEqual(movement_qa_options(SimpleNamespace(), None),(None,None))
        for changes in ({'movement_recovery_max_repaths':None},
                        {'movement_recovery_reload_timeout_ms':999},
                        {'qa_movement_cancel_continue':None},
                        {'qa_movement_cancel_delay_ms':0},
                        {'qa_movement_cancel_continue':True},
                        {'resume_oracle':'prior'}, {'wire_money_audit':False}):
            with self.subTest(changes=changes), self.assertRaises(RuntimeError):
                movement_qa_options(self.args(**changes), object())

    def test_rejected_move_needs_independently_validated_exact_intent(self):
        receipt='server move task=100;reconciled-route-cancel;C413 delivery/ACK UNKNOWN'
        self.assertFalse(terminal_receipt('b1.move','rejected',receipt))
        self.assertTrue(terminal_receipt('b1.move','rejected',receipt,validated_movement=True))
        self.assertFalse(terminal_receipt('b1.move','indeterminate',receipt,validated_movement=True))
        self.assertFalse(terminal_receipt('b1.potion.use','rejected',receipt,validated_movement=True))

    def test_entry_settle_is_explicit_bounded_and_requires_recovery(self):
        args=self.args(recovery_entry_settle_ms=1000)
        with self.assertRaises(RuntimeError): recovery_qa_options(args,object())
        base=dict(hunt_recovery_hp=100,recovery_max_revives=2,
                  recovery_sit_timeout_ms=180000,recovery_server_source=Path('/source'))
        self.assertEqual(recovery_qa_options(self.args(**base,recovery_entry_settle_ms=1000),object())['sit_entry_settle_ms'],1000)
        for value in (0,10001,True):
            with self.subTest(value=value),self.assertRaises(RuntimeError):
                recovery_qa_options(self.args(**base,recovery_entry_settle_ms=value),object())


class PotionPersistenceTest(unittest.TestCase):
    def setUp(self):
        self.f=fixture.PotionOracleTest('test_complete_source_journal_and_raw_proof')
        self.f.setUp();self.addCleanup(self.f.doCleanups)
        f=self.f;config=f.fixture.config
        f.fixture.write(config/'KT_Task/SystemTasks.xml','''<Tasks>
<Task ID="100" TaskClass="0" PrevTask="-1" NextTask="101" TargetType="0" TargetMapCode="35" Taskaward="100,5,1" Experienceaward="0" Bac="0" BacKhoa="0" DestNPC="-1"/>
<Task ID="101" TaskClass="0" PrevTask="100" NextTask="-1" TargetType="1" TargetNPC="44" TargetMapCode="35" TargetNum="1" Taskaward="" Experienceaward="0" Bac="0" BacKhoa="0" DestNPC="-1"/>
</Tasks>''')
        for rel,text in {
            'KT_Monster/Monsters.xml':'<Monsters><Monster ID="44" MonsterType="0" DropID="0" Level="1" Exp="50"/></Monsters>',
            'KT_Setting/RoleLevelUpAttributes.xml':'<Levels><Attribute Level="1" ExpNeed="1000"/></Levels>',
            'KT_Drop/MapDropProfile.xml':'<Root/>','KT_Drop/DropBuild.xml':'<Root/>',
            'KT_Drop/MonsterDropRate.xml':'<Root/>'}.items():
            f.fixture.write(config/rel,text)
        f.rules=f.source_rules()
        f.original['potion-source']=f.result['potion-source']=fixture.GAME_SHA;f.sync()
        self.add_cast()
        self.evidence=f.bundle/'evidence';self.evidence.mkdir()

    def add_cast(self):
        f=self.f
        f.receipts.append(('bot','cast-1','b1.combat.cast','confirmed',
            'server hunt-cast task=101;map=35;xp=50;level=1;monster=44;actor=901;hp-before=10;hp-after=0;damage=10;hit-kind=4;skill=1'))
        f.events[-1:-1]=[
            ('C',45009,fixture.numeric([(1,1),(2,2),(3,901),(4,10),(5,10)]),120.5,1),
            ('S',45009,fixture.numeric([(1,19)]),120.6,1),
            ('S',45014,fixture.numeric([(1,7),(2,901),(3,4),(4,10),(5,0)]),120.7,1)]

    def expected(self):
        f=self.f
        return expected_mainline(f.bundle,f.before,f.chain,{101:1},wire_capture=f.capture(),
            receipts=f.receipts,potion_intents=f.contexts,potion_options=f.options,game_sha=fixture.GAME_SHA)

    def test_real_potion_ledger_changes_expected_bag_before_db_comparison(self):
        f=self.f;wanted=self.expected()
        self.assertEqual(wanted['bag'],{100:4})
        self.assertEqual(wanted['potion_consumption']['confirmed_uses'],1)
        actual=dict(role=7,name='Ptest',level=1,xp=50,silver=0,bound_silver=0,main_task=101,
            history=[[100,1,0],[101,1,0]],tasks=[[10,100,1,0,1],[11,101,1,0,1]],
            goods=[[5001,100,4,1,-1]])
        compare_mainline(wanted,actual)
        for count in (3,5):
            wrong=deepcopy(actual);wrong['goods'][0][2]=count
            with self.subTest(count=count),self.assertRaises(RuntimeError):compare_mainline(wanted,wrong)

    def test_original_component_report_equals_saved_expected_proof(self):
        f=self.f
        proof=check_potion_receipts(f.bundle,f.before,f.chain,f.receipts,f.contexts,
                                   f.options,f.capture(),self.evidence,fixture.GAME_SHA)
        saved=json.loads((self.evidence/'potion-oracle.json').read_text())
        self.assertEqual(saved['result'],'PASS');self.assertFalse(saved['full_e2e_pass'])
        self.assertEqual(proof,self.expected()['potion_consumption'])

    def test_not_exercised_does_not_become_a_db_pass(self):
        f=self.f
        with self.assertRaisesRegex(RuntimeError,'NOT_EXERCISED'):
            check_potion_receipts(f.bundle,f.before,f.chain,[],[],f.options,f.capture(),self.evidence,fixture.GAME_SHA)
        saved=json.loads((self.evidence/'potion-oracle-fail.json').read_text())
        self.assertEqual(saved['coverage'],'NOT_EXERCISED')
        self.assertFalse((self.evidence/'potion-oracle.json').exists())

    def test_unknown_potion_intent_cannot_bypass_disabled_policy(self):
        f=self.f
        with self.assertRaisesRegex(RuntimeError,'without explicit policy'):
            expected_mainline(f.bundle,f.before,f.chain,{101:1},wire_capture=f.capture(),receipts=f.receipts)


if __name__=='__main__':unittest.main()
