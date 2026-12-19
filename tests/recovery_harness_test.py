"""Recovery harness boundaries with source fixtures and real journal/wire parsing.

No backend, database connection, production source edits or mocked validator.
The shared fixture replaces only reviewed C# hash pins with explicitly synthetic
source files. Expected persisted values come from XML, receipts and raw packets;
the proposed final database state is supplied only to the comparator.
"""
from copy import deepcopy
from itertools import combinations
import json
from pathlib import Path
from types import SimpleNamespace
import unittest
import xml.etree.ElementTree as ET

import gamedb_oracle
import integration_b_local as harness
import recovery_oracle_test as recovery_fixture


class RecoveryHarnessTest(unittest.TestCase):
    def setUp(self):
        self.recovery = recovery_fixture.RecoveryOracleTest(
            'test_complete_cycle_uses_original_authority_raw_bytes_and_source_gate')
        self.recovery.setUp()
        self.addCleanup(self.recovery.doCleanups)
        self.bundle = self.recovery.bundle
        self.fixture = self.recovery.fixture
        self.options = dict(self.recovery.options,
                            server_source=str(self.recovery.options['server_source']))
        self.evidence = self.fixture.root / 'harness-evidence'
        self.evidence.mkdir()

    def arguments(self, **changes):
        values = dict(hunt_recovery_hp=100, recovery_max_revives=2,
                      recovery_sit_timeout_ms=180000,
                      recovery_server_source=self.fixture.source,
                      mainline_maps=(11, 22), scenario='mainline', require_hunt=True,
                      wire_money_audit=True, resume_oracle=None, server_events=None)
        values.update(changes)
        return SimpleNamespace(**values)

    def test_default_is_disabled_without_source_or_database_inputs(self):
        # Earlier callers have none of the newly added option attributes.
        self.assertIsNone(harness.recovery_qa_options(SimpleNamespace(), None))
        normal_rows = [row for row in self.recovery.receipts
                       if row[2] not in harness.RECOVERY_OPERATIONS]
        harness.check_recovery_opt_in(normal_rows, [], None)
        proof = harness.check_recovery_receipts(
            Path('/absent-recovery-source'), {}, [], normal_rows, [], None,
            None, self.evidence)
        self.assertIsNone(proof)
        self.assertEqual(list(self.evidence.iterdir()), [])

    def test_every_partial_recovery_option_set_is_rejected(self):
        names = ('hunt_recovery_hp', 'recovery_max_revives',
                 'recovery_sit_timeout_ms', 'recovery_server_source')
        for count in range(1, len(names)):
            for present in combinations(names, count):
                args = self.arguments(**{name: None for name in names if name not in present})
                with self.subTest(present=present), self.assertRaisesRegex(
                        RuntimeError, 'all four recovery QA options'):
                    harness.recovery_qa_options(args, object())

    def test_explicit_mode_requires_fresh_mainline_hunt_wire_and_oracle(self):
        options = harness.recovery_qa_options(self.arguments(), object())
        self.assertEqual(options, dict(self.options, map_ids=(11, 22)))
        with self.assertRaisesRegex(RuntimeError, 'requires fresh mainline'):
            harness.recovery_qa_options(self.arguments(), None)
        for changes in ({'scenario': 'party'}, {'scenario': 'portal'},
                        {'require_hunt': False}, {'wire_money_audit': False},
                        {'resume_oracle': Path('previous-oracle.json')},
                        {'server_events': Path('alternative-server-events')}):
            with self.subTest(changes=changes), self.assertRaisesRegex(
                    RuntimeError, 'requires fresh mainline'):
                harness.recovery_qa_options(self.arguments(**changes), object())

    def test_legacy_no_oracle_lane_rejects_unconfigured_recovery_evidence(self):
        # These are the actual authority-bound rows from a complete synthetic
        # cycle, not a fake operation or a patched success/failure return.
        for rows, contexts in ((self.recovery.receipts, self.recovery.contexts),
                               (self.recovery.receipts, []),
                               ([], self.recovery.contexts)):
            with self.subTest(rows=len(rows), contexts=len(contexts)), self.assertRaisesRegex(
                    RuntimeError, 'without explicit recovery QA policy'):
                harness.check_recovery_opt_in(rows, contexts, None)
        harness.check_recovery_opt_in(self.recovery.receipts, self.recovery.contexts,
                                     self.options)

    def test_unexercised_recovery_writes_failure_without_full_pass(self):
        capture = self.recovery.capture([
            {'kind': 'open', 'conn': 1}, {'kind': 'close', 'conn': 1}])
        with self.assertRaisesRegex(RuntimeError, 'did not exercise a complete'):
            harness.check_recovery_receipts(
                self.bundle, self.recovery.before, self.recovery.chain, [], [],
                self.options, capture, self.evidence)
        failure = json.loads((self.evidence / 'recovery-oracle-fail.json').read_text())
        self.assertEqual(failure['result'], 'FAIL')
        self.assertEqual(failure['coverage'], 'NOT_EXERCISED')
        self.assertIs(failure['full_e2e_pass'], False)
        self.assertFalse((self.evidence / 'recovery-journal-check.json').exists())
        self.assertFalse((self.evidence / 'gamedb-oracle.json').exists())

    def test_valid_recovery_component_does_not_claim_persisted_or_full_pass(self):
        proof = harness.check_recovery_receipts(
            self.bundle, self.recovery.before, self.recovery.chain,
            self.recovery.receipts, self.recovery.contexts, self.options,
            self.recovery.capture(), self.evidence)
        self.assertEqual(proof['completed_cycles'], 1)
        recorded = json.loads((self.evidence / 'recovery-journal-check.json').read_text())
        self.assertEqual(recorded['result'], 'WIRE_JOURNAL_VALIDATED')
        self.assertIs(recorded['full_e2e_pass'], False)
        self.assertFalse((self.evidence / 'gamedb-oracle.json').exists())

    def persisted_fixture(self):
        # Add the independently read task/monster/reward source required by
        # GameDB expectation to the wire fixture, without touching production.
        config = self.fixture.config
        task_path = config / 'KT_Task/SystemTasks.xml'
        tree = ET.parse(task_path)
        for index, task in enumerate(tree.getroot().iter('Task')):
            task.set('TaskClass', '0')
            task.set('PrevTask', '-1' if index == 0 else '100')
            task.set('PropsName', '')
            task.set('Taskaward', '' if index == 0 else '3141,1')
            task.set('Experienceaward', '0' if index == 0 else '125')
            task.set('Bac', '0' if index == 0 else '5')
            task.set('BacKhoa', '0' if index == 0 else '30')
            task.set('DongKhoa', '0')
            if index == 1:
                task.set('DestNPC', '9')
                task.set('DestMapCode', '22')
        tree.write(task_path)
        (config / 'KT_Setting/RoleLevelUpAttributes.xml').write_text(
            '<RoleLevelUpAttributes><Attribute Level="1" ExpNeed="1000"/>'
            '<Attribute Level="2" ExpNeed="2000"/></RoleLevelUpAttributes>')
        (config / 'KT_Monster').mkdir()
        (config / 'KT_Monster/Monsters.xml').write_text(
            '<Monsters><Monster ID="44" Level="1" Exp="0" MonsterType="0" DropID="0"/></Monsters>')
        (config / 'KT_Drop').mkdir()
        for name in ('MapDropProfile.xml', 'DropBuild.xml', 'MonsterDropRate.xml'):
            (config / 'KT_Drop' / name).write_text('<Config/>')
        (self.fixture.map_root / 'hunt/npcs.xml').write_text(
            '<NPCs><NPC Code="9" X="80" Y="60"/></NPCs>')
        # The quest wallet grant follows a distinct turn-in action, so it is
        # not falsely attributed to the preceding ordinary monster kill.
        close = self.recovery.events.pop()
        self.assertEqual(close['kind'], 'close')
        self.recovery.add('C', close['conn'], 50004)
        self.recovery.add('S', close['conn'], 138, b'7:5:30')
        self.recovery.events.append(close)
        before = {'role': 7, 'name': 'Pqa', 'level': 1, 'xp': 0,
                  'silver': 0, 'bound_silver': 0, 'main_task': 0,
                  'history': [], 'tasks': [], 'goods': [[1, 781, 2, 1, -1]]}
        actual = {'role': 7, 'name': 'Pqa', 'level': 1, 'xp': 175,
                  'silver': 5, 'bound_silver': 30, 'main_task': 101,
                  'position': '22:0:80:60', 'history': [[100, 1, 0], [101, 1, 0]],
                  'tasks': [[10, 100, 0, 0, 1], [11, 101, 1, 0, 1]],
                  'goods': [[1, 781, 2, 1, -1], [2, 3141, 1, 1, -1]]}
        return before, actual

    def test_free_recovery_cannot_absorb_changed_persisted_rewards_or_bag(self):
        before, actual = self.persisted_fixture()
        kills = gamedb_oracle.hunt_kill_counts(
            self.bundle, self.recovery.chain, self.recovery.receipts)
        expected = gamedb_oracle.expected_mainline(
            self.bundle, before, self.recovery.chain, kill_counts=kills,
            wire_capture=self.recovery.capture(), receipts=self.recovery.receipts,
            recovery_intents=self.recovery.contexts, recovery_options=self.options)
        self.assertEqual(expected['recovery']['expected_costs'],
                         {'xp': 0, 'silver': 0, 'bound_silver': 0, 'items': {}})
        self.assertEqual((expected['level'], expected['xp'], expected['silver'],
                          expected['bound_silver'], expected['bag']),
                         (1, 175, 5, 30, {781: 2, 3141: 1}))
        self.assertEqual(expected['monster_money']['bound_granted'], 0)
        gamedb_oracle.compare_mainline(expected, actual)
        for field in ('xp', 'silver', 'bound_silver'):
            changed = deepcopy(actual)
            changed[field] += 1
            with self.subTest(field=field), self.assertRaisesRegex(RuntimeError, 'GameDB .* mismatch'):
                gamedb_oracle.compare_mainline(expected, changed)
        changed = deepcopy(actual)
        changed['goods'][0][2] -= 1
        with self.assertRaisesRegex(RuntimeError, 'GameDB bag mismatch'):
            gamedb_oracle.compare_mainline(expected, changed)
        changed = deepcopy(actual)
        changed['position'] = '11:0:40:60'
        with self.assertRaisesRegex(RuntimeError, 'persisted map/position'):
            gamedb_oracle.compare_mainline(expected, changed)


if __name__ == '__main__':
    unittest.main()
