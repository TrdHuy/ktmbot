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
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
import xml.etree.ElementTree as ET

import gamedb_oracle
import integration_b_local as harness
import recovery_oracle_test as recovery_fixture
from recovery_oracle_test import GAME_SHA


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
                self.options, capture, self.evidence, GAME_SHA)
        failure = json.loads((self.evidence / 'recovery-oracle-fail.json').read_text())
        self.assertEqual(failure['result'], 'FAIL')
        self.assertEqual(failure['coverage'], 'NOT_EXERCISED')
        self.assertIs(failure['full_e2e_pass'], False)
        self.assertFalse((self.evidence / 'recovery-journal-check.json').exists())
        self.assertFalse((self.evidence / 'gamedb-oracle.json').exists())

    def test_optional_recovery_without_death_is_recorded_as_not_exercised(self):
        capture = self.recovery.capture([
            {'kind': 'open', 'conn': 1}, {'kind': 'close', 'conn': 1}])
        proof = harness.check_recovery_receipts(
            self.bundle, self.recovery.before, self.recovery.chain, [], [],
            dict(self.options, optional=True), capture, self.evidence, GAME_SHA)
        self.assertEqual((proof['completed_cycles'], proof['coverage']), (0, 'NOT_EXERCISED'))
        recorded = json.loads((self.evidence / 'recovery-journal-check.json').read_text())
        self.assertEqual(recorded['result'], 'NOT_EXERCISED')
        self.assertIs(recorded['full_e2e_pass'], False)

    def test_optional_recovery_still_rejects_an_incomplete_cycle(self):
        rows = [r for r in self.recovery.receipts if r[2] == harness.REVIVE]
        keep = {(r[0], r[1]) for r in rows}
        contexts = [c for c in self.recovery.contexts if (c['bot_id'], c['intent_id']) in keep]
        self.assertTrue(rows)
        with self.assertRaises(RuntimeError):
            harness.check_recovery_receipts(
                self.bundle, self.recovery.before, self.recovery.chain, rows, contexts,
                dict(self.options, optional=True), self.recovery.capture(), self.evidence, GAME_SHA)

    def test_valid_recovery_component_does_not_claim_persisted_or_full_pass(self):
        proof = harness.check_recovery_receipts(
            self.bundle, self.recovery.before, self.recovery.chain,
            self.recovery.receipts, self.recovery.contexts, self.options,
            self.recovery.capture(), self.evidence, GAME_SHA)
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
            recovery_intents=self.recovery.contexts, recovery_options=self.options, game_sha=GAME_SHA)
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


class RecoveryExposureHarnessTest(unittest.TestCase):
    def setUp(self):
        self.temporary = TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.knowledge = self.root / 'knowledge'
        self.knowledge.mkdir()
        self.arm = ('main-qa-recovery-exposure=ARMED task=117 role=7 map=35 lease=epoch1 '
                    'generation=20 intent=main-cast-1 monotonic_ms=1000 deadline_ms=301000 '
                    'timeout_ms=300000 actor=77 damage=10 target_hp=190')
        self.death = ('main-qa-recovery-exposure=DEATH task=117 role=7 map=35 lease=epoch1 '
                      'generation=20 intent=main-cast-1 monotonic_ms=121000 deadline_ms=301000 '
                      'command=166 hp=0')

    def test_opt_in_requires_explicit_recovery_and_bounded_timeout(self):
        self.assertIsNone(harness.recovery_exposure_qa_options(SimpleNamespace(), None))
        for timeout in (1000, 300000, 1800000):
            args = SimpleNamespace(qa_recovery_exposure_ms=timeout)
            self.assertEqual(harness.recovery_exposure_qa_options(args, {'enabled': True}), timeout)
            with self.assertRaisesRegex(RuntimeError, 'requires the complete fresh recovery'):
                harness.recovery_exposure_qa_options(args, None)
        for timeout in (True, 999, 1800001, 0, -1, '1800000'):
            with self.subTest(timeout=timeout), self.assertRaisesRegex(RuntimeError, '1000..1800000'):
                harness.recovery_exposure_qa_options(
                    SimpleNamespace(qa_recovery_exposure_ms=timeout), {'enabled': True})

    def test_default_writes_nothing_and_explicit_mode_is_recorded(self):
        harness.prepare_recovery_exposure(self.knowledge, None, self.root)
        self.assertEqual(list(self.knowledge.iterdir()), [])
        self.assertFalse((self.root / 'qa-recovery-exposure.json').exists())
        harness.prepare_recovery_exposure(self.knowledge, 300000, self.root)
        self.assertEqual((self.knowledge / 'qa-recovery-exposure.txt').read_text(), '300000\n')
        metadata = json.loads((self.root / 'qa-recovery-exposure.json').read_text())
        self.assertEqual(metadata['mode'], 'configured-one-use-client-admission-hold')
        self.assertEqual(metadata['timeout_ms'], 300000)
        self.assertIs(metadata['full_e2e_pass'], False)

    def test_lifecycle_proof_is_only_a_qa_component(self):
        proof = harness.check_recovery_exposure(self.arm + '\n' + self.death, 300000, self.root)
        self.assertEqual(proof['armed']['intent'], proof['death']['intent'])
        saved = json.loads((self.root / 'qa-recovery-exposure-check.json').read_text())
        self.assertEqual(saved['result'], 'QA_LIFECYCLE_VALIDATED')
        self.assertIs(saved['full_e2e_pass'], False)
        self.assertFalse((self.root / 'gamedb-oracle.json').exists())

    def test_missing_duplicate_timeout_and_foreign_death_are_rejected(self):
        cases = {
            'missing_arm': self.death,
            'missing_death': self.arm,
            'duplicate_arm': self.arm + '\n' + self.arm + '\n' + self.death,
            'timeout_log': self.arm + '\nmain-qa-recovery-exposure=FAIL reason=no-death',
            'foreign_role': self.arm + '\n' + self.death.replace('role=7', 'role=8'),
            'changed_map': self.arm + '\n' + self.death.replace('map=35', 'map=6'),
            'changed_lease': self.arm + '\n' + self.death.replace('lease=epoch1', 'lease=epoch2'),
            'changed_generation': self.arm + '\n' + self.death.replace('generation=20', 'generation=21'),
            'changed_intent': self.arm + '\n' + self.death.replace('intent=main-cast-1', 'intent=other'),
            'at_deadline': self.arm + '\n' + self.death.replace('monotonic_ms=121000', 'monotonic_ms=301000'),
            'before_arm': self.arm + '\n' + self.death.replace('monotonic_ms=121000', 'monotonic_ms=999'),
            'alive': self.arm + '\n' + self.death.replace('hp=0', 'hp=1'),
            'unsupported_death': self.arm + '\n' + self.death.replace('command=166', 'command=45022'),
            'zero_damage': self.arm.replace('damage=10', 'damage=0') + '\n' + self.death,
            'lethal_cast': self.arm.replace('target_hp=190', 'target_hp=0') + '\n' + self.death,
            'wrong_timeout': self.arm.replace('timeout_ms=300000', 'timeout_ms=2000') + '\n' + self.death,
            'duplicate_key': self.arm + ' actor=88\n' + self.death,
        }
        for name, log in cases.items():
            with self.subTest(name=name), self.assertRaises((RuntimeError, ValueError, KeyError)):
                harness.check_recovery_exposure(log, 300000, self.root)
            saved = json.loads((self.root / 'qa-recovery-exposure-check.json').read_text())
            self.assertEqual(saved['result'], 'FAIL')
            self.assertIs(saved['full_e2e_pass'], False)

    def test_unconfigured_run_cannot_contain_qa_hold_markers(self):
        self.assertIsNone(harness.check_recovery_exposure('main-hunt=HIT', None, self.root))
        with self.assertRaisesRegex(RuntimeError, 'without explicit opt-in'):
            harness.check_recovery_exposure(self.arm + '\n' + self.death, None, self.root)


if __name__ == '__main__':
    unittest.main()
