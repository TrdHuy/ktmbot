"""End-to-end QA plumbing: real source/raw ledger to expected/persisted checks."""
from copy import deepcopy
from pathlib import Path
from types import SimpleNamespace
import json
import unittest

import loot_oracle_test as fixtures
from quest_loot_source import loot_rules
from gamedb_oracle import compare_mainline, expected_mainline
from integration_b_local import check_loot_receipts, loot_qa_options


class LootHarnessTest(unittest.TestCase):
    def setUp(self):
        self.f = fixtures.LootOracleTest('test_real_source_rules_compressed_packet_and_original_intent')
        self.f.setUp()
        self.addCleanup(self.f.doCleanups)
        config = self.f.bundle / 'resources/Config/Config'
        (config/'KT_Task/SystemTasks.xml').write_text(
            '<Tasks><Task ID="117" TaskClass="0" PrevTask="-1" TargetType="2" '
            'TargetNPC="2201" TargetMapCode="-4" TargetNum="1" PropsName="2915" '
            'Taskaward="" Experienceaward="0" Bac="0" BacKhoa="0" DongKhoa="0" DestNPC="-1"/></Tasks>')
        (config/'KT_Monster/Monsters.xml').write_text(
            '<Monsters><Monster ID="2201" MonsterType="0" DropID="0" Exp="50" Level="1"/></Monsters>')
        (config/'KT_Setting').mkdir()
        (config/'KT_Setting/RoleLevelUpAttributes.xml').write_text(
            '<Levels><Attribute Level="1" ExpNeed="1000"/></Levels>')
        old_sha = self.f.rules['source_sha']
        self.f.rules = loot_rules(self.f.bundle, [(35, 2201)])
        new_sha = self.f.rules['source_sha']
        self.f.receipts = [tuple(x.replace(old_sha, new_sha).replace('level=5;', 'level=1;')
                                if isinstance(x, str) else x for x in row) for row in self.f.receipts]
        for row in self.f.contexts:
            row['before_state'] = row['before_state'].replace(old_sha, new_sha)
        self.f.before.update({'name': 'Pqa', 'level': 1, 'xp': 0, 'silver': 0,
                              'bound_silver': 0, 'main_task': 0, 'history': [], 'tasks': []})
        self.evidence = self.f.bundle / 'evidence'
        self.evidence.mkdir()

    def check(self, required=True):
        f = self.f
        return check_loot_receipts(f.bundle, f.before, f.chain, f.receipts, f.contexts,
                                  [(35, 2201)], f.options, f.capture(), self.evidence, required)

    def expected(self):
        f = self.f
        return expected_mainline(f.bundle, f.before, f.chain, {117: 1},
            wire_capture=f.capture(), receipts=f.receipts, loot_intents=f.contexts,
            loot_selections=[(35, 2201)], loot_options=f.options)

    def test_explicit_cli_gate_does_not_enable_from_missing_options(self):
        args = SimpleNamespace(ground_loot=True, require_ground_loot=True,
            scenario='mainline', require_hunt=True, wire_money_audit=True,
            resume_oracle=None, server_events=None)
        self.assertEqual(loot_qa_options(args, object())['max_requests'], 128)
        for key, value in [('ground_loot', False), ('scenario', 'party'),
                           ('require_hunt', False), ('wire_money_audit', False),
                           ('resume_oracle', 'prior'), ('server_events', 'alternate')]:
            with self.subTest(key=key), self.assertRaises(RuntimeError):
                loot_qa_options(SimpleNamespace(**(vars(args)|{key:value})), object())
        with self.assertRaises(RuntimeError):
            loot_qa_options(args, None)
        self.assertIsNone(loot_qa_options(SimpleNamespace(), None))

    def test_independent_raw_ledger_generates_a_reviewable_report(self):
        proof = self.check()
        self.assertEqual(proof['confirmed_pickups'], 1)
        saved = json.loads((self.evidence/'ground-loot-oracle.json').read_text())
        self.assertEqual(saved['result'], 'PASS')
        self.assertFalse(saved['full_e2e_pass'])

    def test_rng_absence_is_not_feature_pass(self):
        self.f.receipts = self.f.receipts[:1]
        self.f.contexts = self.f.contexts[:1]
        self.f.events = [r for r in self.f.events if r.get('cmd') not in (150, 130, 131, 148)]
        # An enabled feature test requires positive proof even when an
        # additional required flag is absent; zero drops cannot become PASS.
        with self.assertRaisesRegex(RuntimeError, 'NOT_EXERCISED'):
            self.check(required=False)
        with self.assertRaisesRegex(RuntimeError, 'NOT_EXERCISED'):
            self.check(required=True)
        self.assertEqual(json.loads((self.evidence/'ground-loot-oracle-fail.json').read_text())['result'], 'FAIL')
        self.assertEqual(json.loads((self.evidence/'ground-loot-oracle-fail.json').read_text())['coverage'], 'NOT_EXERCISED')
        self.assertFalse((self.evidence/'ground-loot-oracle.json').exists())

    def test_expected_bag_and_exact_instance_are_source_raw_derived(self):
        expected = self.expected()
        self.assertEqual(expected['bag'], {501: 1})
        self.assertEqual((expected['level'], expected['xp']), (1, 50))
        actual = {'role': 17, 'name': 'Pqa', 'level': 1, 'xp': 50,
                  'silver': 0, 'bound_silver': 0, 'main_task': 117,
                  'history': [[117, 1, 0]], 'tasks': [[99, 117, 1, 0, 1]],
                  'goods': [[6001, 501, 1, 0, -1]]}
        compare_mainline(expected, actual)
        for column, value in ((0, 6002), (1, 502), (2, 2), (3, 1), (4, 0)):
            bad = deepcopy(actual)
            bad['goods'][0][column] = value
            with self.subTest(column=column), self.assertRaises(RuntimeError):
                compare_mainline(expected, bad)

    def test_closed_raw_and_host_deadline_fail_before_database_comparison(self):
        self.f.change_receipt('confirmed-ms', 3006)
        with self.assertRaises(RuntimeError):
            self.expected()
        with self.assertRaises(RuntimeError):
            self.check()
        self.assertTrue((self.evidence/'ground-loot-oracle-fail.json').exists())

    def test_ground_receipts_cannot_silently_pass_without_opt_in(self):
        f = self.f
        with self.assertRaisesRegex(RuntimeError, 'without explicit policy'):
            expected_mainline(f.bundle, f.before, f.chain, {117: 1},
                              wire_capture=f.capture(), receipts=f.receipts)


if __name__ == '__main__':
    unittest.main()
