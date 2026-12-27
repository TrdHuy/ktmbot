"""Independent recovery proof tests with synthetic source and real wire schemas.

No live server, game writes or final GameDB values are used as proof inputs.
"""
import copy
import hashlib
import json
import sqlite3
import unittest
import xml.etree.ElementTree as ET

import recovery_oracle as oracle
import recovery_source_test
from wire_money_audit import CLIENT_PAYLOAD_COMMANDS, SERVER_PAYLOAD_COMMANDS

# SHA config server worker đã nạp (dòng gameplay=ON game_sha=); recovery-source= của biên nhận là SHA này.
GAME_SHA = '187e5df94b6029542c6d3b88886ec54cb5cc055fcb1264abf8e46fba4fce9312'


def varint(value):
    value &= (1 << 64) - 1
    data = bytearray()
    while value > 127:
        data.append((value & 127) | 128)
        value >>= 7
    data.append(value)
    return bytes(data)


def protobuf(fields):
    # Protobuf defaults may be omitted, as in actual ProtoBuf-net responses.
    return b''.join(varint(key << 3) + varint(value) for key, value in fields.items() if value)


def text_fields(fields):
    return ';'.join(f'{key}={value}' for key, value in fields.items())


class RecoveryOracleTest(unittest.TestCase):
    def setUp(self):
        fixture = recovery_source_test.RecoverySourceTest('test_source_destinations_limits_and_exact_policy_hash')
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        self.fixture = fixture
        self.bundle = fixture.bundle
        self.options = {'server_source': fixture.source, 'map_ids': [11, 22], 'hp_percent': 100,
                        'max_revives': 2, 'sit_timeout_ms': 180000}
        self.rules = fixture.rules()
        tasks = fixture.config / 'KT_Task'
        tasks.mkdir()
        (tasks / 'SystemTasks.xml').write_text(
            '<Tasks><Task ID="100" TargetType="0"/>'
            '<Task ID="101" TargetType="1" TargetNum="1" TargetNPC="44" TargetMapCode="22"/></Tasks>')
        (fixture.map_root / 'town/teleports.xml').write_text(
            '<Teleports><Teleport Code="5" To="22" ToX="80" ToY="60" X="100" Y="100" Radius="100"/></Teleports>')
        self.before = {'role': 7}
        self.chain = [100, 101]
        self.bot = 'bot;with=delimiters'
        self.world = 'world;local=one'
        self.host = dict(zip(oracle.HOST, (1, 0, 0, 0, 101, 0, '1' * 64, '2' * 64)))
        self.receipts, self.contexts = [], []
        self.admission(oracle.REVIVE, 'revive', 2, {
            'method': 1, 'from-map': 22, 'from-x': 100, 'from-y': 100,
            'to-map': 11, 'to-x': 40, 'to-y': 60, 'level-limit': 49,
            'pk-mode': 0, 'level-before': 1, 'hp-before': 0, 'max-hp-before': 100,
            'recovery-source': GAME_SHA}, {
            'hp-revived': 20, 'hp-after': 20, 'max-hp-after': 100,
            'own-revive': 1, 'forced-notice': 1, 'forced-request': 1, 'map-transfer': 1, 'region-entered': 1})
        self.admission(oracle.SIT, 'sit', 3, {
            'action': 8, 'town-map': 11, 'x': 40, 'y': 60,
            'start-hp-percent': 100, 'target-hp-percent': 100,
            'pk-mode': 0, 'level-before': 1, 'hp-before': 20, 'max-hp-before': 100,
            'recovery-source': GAME_SHA}, {
            'hp-after': 100, 'max-hp-after': 100, 'own-sit': 1, 'own-health': 1})
        self.receipts += [
            (self.bot, 'gate', 'b1.move.portal', 'confirmed',
             'server portal purpose=task=101;map=22;xp=0;level=1;from=11;gate=5;x=80;y=60;same-socket=1'),
            (self.bot, 'cast', 'b1.combat.cast', 'confirmed',
             'server hunt-cast task=101;map=22;xp=50;level=1;monster=44;actor=8;hp-before=6;hp-after=0;damage=6;hit-kind=4;skill=1')]
        self.events = []
        self.add('open', 1)
        self.add('S', 1, 183, b'7')
        self.add('S', 1, 166, protobuf({1: 7, 2: 0, 5: 100}))
        self.add('C', 1, 50011, protobuf({1: 1}))
        self.add('S', 1, 119, protobuf({1: 7, 2: 40, 3: 60, 4: 2, 5: 1, 6: 20, 7: 50, 8: 100}))
        self.add('S', 1, 162, b'7:11:40:60:2:0')
        self.add('S', 1, 45019, protobuf({1: 7, 2: 180}))  # DoRelive speed reset is not region entry.
        self.add('C', 1, 123, protobuf({1: 7, 2: -1, 3: 11, 4: 40, 5: 60}))
        self.add('S', 1, 123, protobuf({1: 7, 2: -1, 3: 11, 4: 40, 5: 60, 6: 2, 7: -1}))
        self.add('C', 1, 106)
        self.add('C', 1, 124)
        self.add('S', 1, 45019, protobuf({1: 7, 2: 180}))
        self.add('close', 1)
        self.add('open', 2)
        self.add('C', 2, 50008, protobuf({1: 2, 2: 40, 3: 60, 4: 8, 5: 10000}))
        self.add('S', 2, 50007, protobuf({1: 7, 2: 2, 3: 40, 4: 60, 5: 8}))
        self.add('S', 2, 166, protobuf({1: 7, 2: 100, 5: 100}))
        self.add('C', 2, 107, protobuf({1: 7, 2: 80, 3: 60}))
        self.add('C', 2, 123, protobuf({1: 7, 2: 5, 3: 22, 4: 80, 5: 60, 8: 1}))
        self.add('S', 2, 123, protobuf({1: 7, 2: 5, 3: 22, 4: 80, 5: 60, 6: 2, 7: -1}))
        self.add('C', 2, 106)
        self.add('C', 2, 124)
        self.add('S', 2, 45019, protobuf({1: 7, 2: 180}))
        self.add('close', 2)
        self.add('open', 3)
        self.add('C', 3, 45009, protobuf({1: 1, 2: 2, 3: 8, 4: 80, 5: 60}))
        self.add('S', 3, 45009, protobuf({1: 19, 2: 80, 3: 60}))
        self.add('S', 3, 45014, protobuf({1: 7, 2: 8, 3: 4, 4: 6, 5: 0}))
        self.add('close', 3)

    def admission(self, operation, intent, generation, fields, after):
        original = text_fields(self.host | fields)
        authority = {'bot-hex': self.bot.encode().hex(), 'world-hex': self.world.encode().hex(),
                     'role': 7, 'lease': 1, 'generation': generation}
        self.receipts.append((self.bot, intent, operation, 'confirmed',
                              'server ' + text_fields(self.host | fields | after | authority)))
        self.contexts.append({'bot_id': self.bot, 'intent_id': intent, 'operation': operation,
                              'before_state': original, 'world': self.world, 'role_id': 7,
                              'lease_epoch': 1, 'connection_generation': generation})

    def add(self, kind, conn, command=None, payload=b''):
        row = {'kind': kind, 'conn': conn}
        if command is not None:
            row['cmd'] = command
            if command in (CLIENT_PAYLOAD_COMMANDS if kind == 'C' else SERVER_PAYLOAD_COMMANDS):
                row['hex'] = payload.hex()
        self.events.append(row)

    def find(self, command, kind='S', occurrence=0):
        return [i for i, row in enumerate(self.events) if row['kind'] == kind and row.get('cmd') == command][occurrence]

    def capture(self, events=None):
        out, jump = [], 0
        for seq, original in enumerate(self.events if events is None else events, 1):
            row = dict(original)
            jump += row.pop('_jump', 0)
            out.append(json.dumps(row | {'seq': seq, 'mono_ns': seq * 1000000 + jump}, sort_keys=True))
        return '\n'.join(out) + '\n'

    def validate(self, **kwargs):
        args = {'contexts': self.contexts, 'recovery_options': self.options, 'wire_capture': self.capture(),
                'game_sha': GAME_SHA}
        args.update(kwargs)
        return oracle.validated_recovery_ledger(self.bundle, self.before, self.chain, self.receipts, **args)

    def replace_receipt(self, index, key, value, *, original=False):
        row = list(self.receipts[index])
        prefix, text = 'server ', row[4][7:]
        fields = dict(part.split('=', 1) for part in text.split(';'))
        fields[key] = value
        row[4] = prefix + text_fields(fields)
        self.receipts[index] = tuple(row)
        if original:
            fields = dict(part.split('=', 1) for part in self.contexts[index]['before_state'].split(';'))
            fields[key] = value
            self.contexts[index]['before_state'] = text_fields(fields)

    def source_wildcard(self):
        """Synthetic geometry, source-shaped task117/monster2201/map35/town6.

        The real source uses TargetMapCode=-4 and multiple normal spawn rows;
        this fixture does not copy an actor or a character state from a run.
        """
        self.fixture.index.write_text('<Maps><Map ID="6" MapCode="town" MapType="village" MapLevel="0"/>'
                                      '<Map ID="35" MapCode="hunt" MapType="fight" MapLevel="0"/></Maps>')
        self.fixture.villages.write_text('<NewbieVillage><Village ID="6" PosX="40" PosY="60"/></NewbieVillage>')
        self.options['map_ids'] = [6, 35]
        self.chain = [116, 117]
        (self.fixture.config / 'KT_Task/SystemTasks.xml').write_text(
            '<Tasks><Task ID="116" TargetType="0"/>'
            '<Task ID="117" TargetType="2" TargetNum="8" TargetNPC="2201" TargetMapCode="-4" MinLevel="5"/></Tasks>')
        (self.fixture.map_root / 'town/teleports.xml').write_text(
            '<Teleports><Teleport Code="5" To="35" ToX="80" ToY="60" X="100" Y="100" Radius="100"/></Teleports>')
        (self.fixture.config / 'KT_Monster').mkdir()
        (self.fixture.config / 'KT_Monster/Monsters.xml').write_text(
            '<Monsters><Monster ID="2201" MonsterType="0" Level="5" DropID="0"/></Monsters>')
        skills = self.fixture.config / 'KT_Skill'
        skills.mkdir()
        properties = {'Type': '5', 'FactionID': '0', 'SubID': '0', 'WeaponLimit': '11', 'TargetType': 'enemy',
                      'IsBasicWeaponSkill': 'true', 'IsMelee': 'true', 'IsPhysical': 'true', 'IsDamageSkill': 'true',
                      'IsArua': 'false', 'IsSkillNoTarget': 'false', 'IsUseRage': 'false', 'StartSkillID': '0',
                      'BulletSkillID': '0', 'FinishSkillID': '0', 'VanishSkillID': '0', 'MaxSkillLevel': '1',
                      'SkillCostType': '1', 'BulletCount': '1', 'IgnoreDistance': 'false',
                      'ID': '1', 'Properties': 'basic', 'AttackRadius': '100', 'RequireLevel': '1'}
        root = ET.Element('Skills'); ET.SubElement(root, 'Skill', properties)
        ET.ElementTree(root).write(skills / 'SkillData.xml')
        (skills / 'SkillPropertiesLua.xml').write_text(
            '<Skills><Skill Name="basic"><Symbol Name="physicsenhance_p">'
            '<SkillLevelValue Value="0"/></Symbol></Skill></Skills>')
        for name, allowed in (('town', 'false'), ('hunt', 'true')):
            folder = self.fixture.map_root / name
            tree = ET.parse(folder / 'MapSetting.xml')
            ET.SubElement(tree.getroot(), 'Skill', AllowUseSkill=allowed, AllowUseOffensiveSkill=allowed, BanSkills='')
            tree.write(folder / 'MapSetting.xml')
            (folder / 'Monsters.xml').write_text('<Map/>' if name == 'town' else
                '<Map><Monster ID="1" Code="2201" X="80" Y="60" Num="20"/>'
                '<Monster ID="2" Code="2201" X="100" Y="60" Num="20"/></Map>')
        (self.fixture.map_root / 'hunt/Obs.xml').write_text('<Obs MapWidth="200" MapHeight="200"/>')
        (self.fixture.map_root / 'hunt/Obs.txt').write_bytes(bytes([1]) * 256)
        self.rules = self.fixture.rules(maps=(6, 35))
        for index in (0, 1):
            for key, value in (('task', 117), ('level', 5), ('level-before', 5), ('xp', 1500),
                               ('bound', 1348), ('progress', 2), ('recovery-source', GAME_SHA)):
                self.replace_receipt(index, key, value, original=True)
        for key, value in (('from-map', 35), ('to-map', 6)):
            self.replace_receipt(0, key, value, original=True)
        self.replace_receipt(1, 'town-map', 6, original=True)
        self.receipts[2] = (self.bot, 'gate', 'b1.move.portal', 'confirmed',
            'server portal purpose=task=117 monster=2201 return-hunt=1;map=35;xp=1500;level=5;from=6;gate=5;x=80;y=60;same-socket=1')
        self.receipts[3] = (self.bot, 'cast', 'b1.combat.cast', 'confirmed',
            'server hunt-cast task=117;map=35;xp=1650;level=5;monster=2201;actor=8;hp-before=6;hp-after=0;damage=6;hit-kind=4;skill=1')
        self.events[self.find(162)]['hex'] = b'7:6:40:60:2:0'.hex()
        for kind, occurrence, payload in (
                ('C', 0, {1: 7, 2: -1, 3: 6, 4: 40, 5: 60}),
                ('S', 0, {1: 7, 2: -1, 3: 6, 4: 40, 5: 60, 6: 2, 7: -1}),
                ('C', 1, {1: 7, 2: 5, 3: 35, 4: 80, 5: 60, 8: 1}),
                ('S', 1, {1: 7, 2: 5, 3: 35, 4: 80, 5: 60, 6: 2, 7: -1})):
            self.events[self.find(123, kind, occurrence)]['hex'] = protobuf(payload).hex()

    def refresh_wildcard_source(self):
        self.rules = self.fixture.rules(maps=(6, 35))
        for index in (0, 1):
            self.replace_receipt(index, 'recovery-source', GAME_SHA, original=True)

    def test_receipts_bind_worker_game_sha_and_current_portal_format(self):
        for sha in (None, 'a' * 64, 'x'):
            with self.subTest(sha=sha), self.assertRaises(RuntimeError):
                self.validate(game_sha=sha)
        old = list(self.receipts[2])
        old[4] = 'server portal task=101;map=22;xp=0;level=1;from=11;gate=5;x=80;y=60;same-socket=1'
        self.receipts[2] = tuple(old)
        with self.assertRaisesRegex(RuntimeError, 'invalid portal'):
            self.validate()

    def test_complete_cycle_uses_original_authority_raw_bytes_and_source_gate(self):
        result = self.validate()
        self.assertEqual((result['confirmed_revives'], result['confirmed_sits'], result['completed_cycles']), (1, 1, 1))
        self.assertEqual(result['expected_costs'], {'xp': 0, 'silver': 0, 'bound_silver': 0, 'items': {}})
        self.assertEqual(result['cycles'][0]['return_portal_intents'], ['gate'])
        self.assertEqual(result['wire']['wire_sha256'], hashlib.sha256(self.capture().encode()).hexdigest())
        self.assertEqual(result['actions'][0]['fields']['bot-hex'], self.bot)
        self.assertEqual(result['actions'][1]['fields']['generation'], 3)
        self.assertEqual(result['wire']['connections'], 3)
        self.assertEqual(len(result['return_gate_sources']), 2)
        self.assertNotIn('actual', result)

    def test_health_before_posture_and_duplicate_posture_are_valid(self):
        posture, health = self.find(50007), self.find(166, occurrence=1)
        self.events[posture], self.events[health] = self.events[health], self.events[posture]
        duplicate = dict(self.events[health], _jump=180000000000)
        self.events.insert(health + 1, duplicate)
        result = self.validate()
        proof = result['wire']['actions']['sit']
        self.assertLess(proof['health_seq'], proof['posture_seq'])
        self.assertLess(proof['complete_mono_ns'] - proof['request_mono_ns'], 10000000)

    def settled_entry(self, milliseconds=1000):
        self.options['sit_entry_settle_ms'] = milliseconds
        at = self.find(50008, 'C')
        entry = []
        for command in (106, 124):
            self.add('C', 2, command)
            entry.append(self.events.pop())
        self.events[at:at] = entry
        # capture() already separates adjacent records by exactly 1ms.
        self.events[at + 2]['_jump'] = (milliseconds - 1) * 1000000

    def test_entry_settle_is_bound_to_raw_fresh_connection_timing(self):
        self.settled_entry()
        result = self.validate()
        proof = result['wire']['actions']['sit']
        self.assertEqual(proof['entry_settle_ms'], 1000)
        self.assertEqual(proof['entry_elapsed_ns'], 1000000000)
        self.assertLess(proof['entry_play_seq'], proof['entry_ready_seq'])
        self.assertLess(proof['entry_ready_seq'], proof['request_seq'])
        self.assertEqual(proof['conn'], 2)
        self.assertIn('heuristic', ' '.join(result['limitations']))

    def test_entry_settle_rejects_early_or_missing_fresh_ready(self):
        self.options['sit_entry_settle_ms'] = 1000
        # Connection1's genuine ready marker cannot authorize connection2.
        with self.assertRaisesRegex(RuntimeError, 'entry settle'):
            self.validate()
        self.settled_entry()
        original = copy.deepcopy(self.events)
        self.events[self.find(50008, 'C')]['_jump'] -= 1
        with self.assertRaisesRegex(RuntimeError, 'entry settle'):
            self.validate()
        self.events = copy.deepcopy(original)
        self.events = [r for r in self.events if not (r['conn'] == 2 and r.get('cmd') == 106
                                                     and r['kind'] == 'C')]
        with self.assertRaisesRegex(RuntimeError, 'entry settle'):
            self.validate()

    def test_entry_settle_keeps_real_tag5_posture_mandatory(self):
        self.settled_entry()
        original = copy.deepcopy(self.events)
        del self.events[self.find(50007)]
        with self.assertRaisesRegex(RuntimeError, 'missing own raw sit/HP'):
            self.validate()
        self.events = original
        self.events[self.find(50007)]['hex'] = protobuf({1: 7, 2: 2, 3: 40, 4: 8}).hex()
        with self.assertRaisesRegex(RuntimeError, 'sitting posture'):
            self.validate()

    def test_entry_settle_zero_preserves_legacy_ledger(self):
        legacy = self.validate()
        self.options['sit_entry_settle_ms'] = 0
        self.assertEqual(self.validate(), legacy)

    def test_same_map_revive_has_no_forced_handshake_and_keeps_same_authority(self):
        self.replace_receipt(0, 'from-map', 11, original=True)
        for field in ('forced-notice', 'forced-request', 'map-transfer', 'region-entered'):
            self.replace_receipt(0, field, 0)
        self.replace_receipt(1, 'generation', 2)
        self.contexts[1]['connection_generation'] = 2
        removed = {self.find(162), self.find(123, 'C'), self.find(123), self.find(106, 'C'),
                   self.find(124, 'C'), self.find(45019, occurrence=1)}
        self.events = [r for i, r in enumerate(self.events) if i not in removed
                       and not (r['conn'] == 1 and r['kind'] == 'close')
                       and not (r['conn'] == 2 and r['kind'] == 'open')]
        for row in self.events:
            if row['conn'] == 2:
                row['conn'] = 1
        result = self.validate()
        revive, sit = (result['wire']['actions'][key] for key in ('revive', 'sit'))
        self.assertEqual(revive['conn'], sit['conn'])
        self.assertEqual(revive['complete_seq'], revive['revive_seq'])
        self.assertNotIn('forced_seq', revive)
        self.assertNotIn('speed_seq', revive)

    def test_disabled_mode_has_no_source_dependency_and_rejects_unconfigured_use(self):
        self.assertIsNone(oracle.validated_recovery_ledger('/does/not/exist', {}, [], []))
        with self.assertRaisesRegex(RuntimeError, 'without explicit recovery policy'):
            self.validate(recovery_options=None)

    def test_missing_duplicate_stale_and_foreign_authority_fail_closed(self):
        original = copy.deepcopy(self.contexts)
        for change in ('missing', 'duplicate', 'world', 'role_id', 'lease_epoch', 'connection_generation', 'operation'):
            self.contexts = copy.deepcopy(original)
            if change == 'missing':
                self.contexts.pop()
            elif change == 'duplicate':
                self.contexts.append(dict(self.contexts[0]))
            else:
                self.contexts[0][change] = 'other' if change in ('world', 'operation') else 99
            with self.subTest(change=change), self.assertRaises(RuntimeError):
                self.validate()
        self.contexts = original
        self.receipts.append(self.receipts[0])
        with self.assertRaisesRegex(RuntimeError, 'duplicate journal'):
            self.validate()

    def test_raw_connection_and_original_authority_must_correspond(self):
        self.replace_receipt(1, 'generation', 2)
        self.contexts[1]['connection_generation'] = 2
        with self.assertRaisesRegex(RuntimeError, 'connection contradicts'):
            self.validate()
        self.replace_receipt(1, 'generation', 3)
        self.contexts[1]['connection_generation'] = 3
        self.events = [r for r in self.events if not (r['conn'] == 1 and r['kind'] == 'close')
                       and not (r['conn'] == 2 and r['kind'] == 'open')]
        for row in self.events:
            if row['conn'] == 2:
                row['conn'] = 1
        with self.assertRaisesRegex(RuntimeError, 'connection contradicts'):
            self.validate()

    def test_context_cost_source_scope_and_threshold_cannot_be_rewritten(self):
        receipts, contexts = copy.deepcopy(self.receipts), copy.deepcopy(self.contexts)
        cases = ((0, 'xp', 1, False), (0, 'bag-sha', 'a' * 64, False),
                 (0, 'pk-mode', 1, True), (0, 'level-before', 50, True),
                 (0, 'recovery-source', 'f' * 64, True), (0, 'hp-revived', 21, False),
                 (0, 'forced-notice', 0, False), (0, 'forced-request', 0, False),
                 (0, 'region-entered', 0, False), (0, 'to-map', 22, True),
                 (1, 'own-health', 0, False), (1, 'hp-after', 99, False),
                 (1, 'target-hp-percent', 90, True))
        for index, key, value, original in cases:
            self.receipts, self.contexts = copy.deepcopy(receipts), copy.deepcopy(contexts)
            self.replace_receipt(index, key, value, original=original)
            with self.subTest(field=key), self.assertRaises(RuntimeError):
                self.validate()

    def test_death_and_each_positive_raw_receipt_are_mandatory(self):
        original = copy.deepcopy(self.events)
        for kind, command, occurrence in (('S', 119, 0), ('S', 162, 0), ('C', 123, 0),
                                          ('S', 123, 0), ('C', 106, 0),
                                          ('C', 124, 0), ('S', 45019, 1), ('S', 50007, 0),
                                          ('S', 166, 1), ('S', 45009, 0), ('S', 45014, 0)):
            self.events = copy.deepcopy(original)
            self.events.pop(self.find(command, kind, occurrence))
            with self.subTest(command=command, kind=kind), self.assertRaises(RuntimeError):
                self.validate()
        self.events = [r for r in original if r.get('cmd') not in (183, 166) or r['conn'] != 1]
        with self.assertRaisesRegex(RuntimeError, 'prior own death'):
            self.validate()

    def test_foreign_conflicting_and_failed_raw_receipts_fail_closed(self):
        original = copy.deepcopy(self.events)
        cases = ((119, 0, {1: 99, 2: 40, 3: 60, 6: 20}),
                 (119, 0, {1: 7, 2: 41, 3: 60, 6: 20}),
                 (123, 0, {1: 7, 2: -1, 3: 11, 4: 40, 5: 60, 7: 0}),
                 (123, 1, {1: 7, 2: 6, 3: 22, 4: 80, 5: 60, 7: -1}),
                 (50007, 0, {1: 7, 2: 2, 3: 40, 4: 60, 5: 0}),
                 (166, 1, {1: 99, 2: 100, 5: 100}),
                 (45009, 0, {1: 18}), (45014, 0, {1: 7, 2: 9, 3: 4, 4: 6}))
        for command, occurrence, payload in cases:
            self.events = copy.deepcopy(original)
            self.events[self.find(command, occurrence=occurrence)]['hex'] = protobuf(payload).hex()
            with self.subTest(command=command, occurrence=occurrence), self.assertRaises(RuntimeError):
                self.validate()

    def test_dead_at_close_remains_dead_across_a_reconnect(self):
        self.events.insert(-1, {'kind': 'S', 'conn': 3, 'cmd': 183, 'hex': b'7'.hex()})
        self.add('open', 4)
        self.add('close', 4)
        with self.assertRaisesRegex(RuntimeError, 'remains dead'):
            self.validate()

    def test_forced_notification_and_reply_are_bound_once_to_reviewed_destination(self):
        original = copy.deepcopy(self.events)
        for payload in (b'7:22:40:60:2:0', b'7:11:40:60:2:1', b'7:11:40:60:8:0', b'7:11:40:60:3:0',
                        b'7:11:40:60:2:0:extra', b'99:11:40:60:2:0'):
            self.events = copy.deepcopy(original)
            self.events[self.find(162)]['hex'] = payload.hex()
            with self.subTest(notification=payload), self.assertRaises(RuntimeError):
                self.validate()
        self.events = copy.deepcopy(original)
        self.events.insert(self.find(162) + 1, dict(self.events[self.find(162)]))
        with self.assertRaisesRegex(RuntimeError, 'forced-map notification'):
            self.validate()
        for values in ({1: 7, 2: 5, 3: 11, 4: 40, 5: 60},
                       {1: 7, 2: -1, 3: 22, 4: 40, 5: 60},
                       {1: 7, 2: -1, 3: 11, 4: 40, 5: 60, 8: 1}):
            self.events = copy.deepcopy(original)
            self.events[self.find(123, 'C')]['hex'] = protobuf(values).hex()
            with self.subTest(reply=values), self.assertRaisesRegex(RuntimeError, 'forced-map reply'):
                self.validate()

    def test_deadline_raw_order_truncation_and_privacy_are_enforced(self):
        original = copy.deepcopy(self.events)
        self.events[self.find(166, occurrence=1)]['_jump'] = 180000000000
        with self.assertRaisesRegex(RuntimeError, 'timeout'):
            self.validate()
        self.events = copy.deepcopy(original)
        map_at, revive_at = self.find(123), self.find(119)
        self.events[map_at], self.events[revive_at] = self.events[revive_at], self.events[map_at]
        with self.assertRaisesRegex(RuntimeError, 'map transfer'):
            self.validate()
        self.events = copy.deepcopy(original)
        self.events.pop()
        with self.assertRaisesRegex(RuntimeError, 'incomplete'):
            self.validate()
        self.events = copy.deepcopy(original)
        self.events.insert(1, {'kind': 'C', 'conn': 1, 'cmd': 100, 'hex': '00'})
        with self.assertRaisesRegex(RuntimeError, 'privacy'):
            self.validate()
        self.events = copy.deepcopy(original)
        self.events[self.find(119)]['hex'] += '80'
        with self.assertRaisesRegex(RuntimeError, 'truncated'):
            self.validate()
        rows = [json.loads(line) for line in self.capture(original).splitlines()]
        rows[3]['mono_ns'] = 0
        with self.assertRaisesRegex(RuntimeError, 'clock'):
            self.validate(wire_capture='\n'.join(json.dumps(r) for r in rows))

    def test_source_return_gate_resumed_hit_and_real_exercise_are_required(self):
        gate = self.fixture.map_root / 'town/teleports.xml'
        original = gate.read_text()
        gate.write_text(original.replace('ToX="80"', 'ToX="81"'))
        with self.assertRaisesRegex(RuntimeError, 'source/level'):
            self.validate()
        gate.write_text(original)
        self.receipts[-1] = self.receipts[-1][:3] + ('rejected', 'server hunt-rejected task=101;map=22;actor=8;ack=18')
        self.events[self.find(45009)]['hex'] = protobuf({1: 18}).hex()
        self.events.pop(self.find(45014))
        with self.assertRaisesRegex(RuntimeError, 'did not exercise'):
            self.validate()

    def test_one_cast_may_also_hit_a_neighbour_in_the_same_batch(self):
        def batch(*hits):
            out = b''
            for hit in hits:
                body = protobuf(hit)
                out += varint((1 << 3) | 2) + varint(len(body)) + body
            return out
        index = self.find(45014)
        own = {1: 7, 2: 8, 3: 4, 4: 6, 5: 0}
        self.events[index]['cmd'] = 45022
        self.events[index]['hex'] = batch(own, {**own, 2: 9, 5: 3}).hex()
        self.validate()
        self.events[index]['hex'] = batch(own, {1: 7, 2: 9, 3: 1}).hex()   # quái bên cạnh né
        self.validate()
        self.events[index]['hex'] = batch(own, {**own, 4: 7}).hex()        # mục tiêu bị ghi hai kết quả khác nhau
        with self.assertRaisesRegex(RuntimeError, 'raw own hit differs'):
            self.validate()
        self.events[index]['hex'] = batch({**own, 2: 9}).hex()
        with self.assertRaisesRegex(RuntimeError, 'did not exercise|hit'):
            self.validate()

    def test_original_authority_query_preserves_missing_join_as_a_failure(self):
        with sqlite3.connect(':memory:') as sql:
            sql.executescript('CREATE TABLE intents(bot_id TEXT,intent_id TEXT,operation TEXT,before_state TEXT);'
                              'CREATE TABLE gameplay_intent_authority(bot_id TEXT,intent_id TEXT,world TEXT,'
                              'role_id INTEGER,lease_epoch INTEGER,connection_generation INTEGER);')
            for context in self.contexts:
                sql.execute('INSERT INTO intents VALUES(?,?,?,?)',
                            tuple(context[k] for k in ('bot_id', 'intent_id', 'operation', 'before_state')))
                sql.execute('INSERT INTO gameplay_intent_authority VALUES(?,?,?,?,?,?)',
                            tuple(context[k] for k in ('bot_id', 'intent_id', 'world', 'role_id',
                                                       'lease_epoch', 'connection_generation')))
            self.assertEqual(oracle.read_recovery_intents(sql), self.contexts)
            sql.execute('DELETE FROM gameplay_intent_authority WHERE intent_id=?', ('sit',))
            with self.assertRaisesRegex(RuntimeError, 'authority'):
                self.validate(contexts=oracle.read_recovery_intents(sql))

    def test_source_wildcard_task117_returns_to_reviewed_map35(self):
        self.source_wildcard()
        result = self.validate()
        cycle = result['cycles'][0]
        self.assertEqual((cycle['task'], cycle['hunt_map'], cycle['source_hunt_maps']), (117, 35, [35]))
        self.assertEqual(cycle['return_portal_intents'], ['gate'])
        sources = result['return_gate_sources']
        self.assertEqual(sources['Config/MapConfig/hunt/Monsters.xml'],
                         hashlib.sha256((self.fixture.map_root / 'hunt/Monsters.xml').read_bytes()).hexdigest())
        self.assertIn('Config/Config/KT_Monster/Monsters.xml', sources)
        self.assertIn('Config/MapConfig/hunt/Obs.txt', sources)

    def test_wildcard_cannot_choose_a_wrong_or_unreviewed_journal_map(self):
        self.source_wildcard()
        original_rows, original_events = copy.deepcopy(self.receipts), copy.deepcopy(self.events)
        for destination in (6, 99):
            self.receipts, self.events = copy.deepcopy(original_rows), copy.deepcopy(original_events)
            for index in (2, 3):
                row = list(self.receipts[index]); row[4] = row[4].replace(';map=35;', f';map={destination};')
                self.receipts[index] = tuple(row)
            for kind, payload in (('C', {1: 7, 2: 5, 3: destination, 4: 80, 5: 60, 8: 1}),
                                  ('S', {1: 7, 2: 5, 3: destination, 4: 80, 5: 60, 6: 2, 7: -1})):
                self.events[self.find(123, kind, 1)]['hex'] = protobuf(payload).hex()
            with self.subTest(destination=destination), self.assertRaisesRegex(RuntimeError, 'source hunt destination'):
                self.validate()
        self.receipts, self.events = original_rows, original_events
        task_file = self.fixture.config / 'KT_Task/SystemTasks.xml'
        task_file.write_text(task_file.read_text().replace('TargetMapCode="-4"', 'TargetMapCode="6"'))
        with self.assertRaisesRegex(RuntimeError, 'source hunt destination'):
            self.validate()
        task_file.write_text(task_file.read_text().replace('TargetMapCode="6"', 'TargetMapCode="-2"'))
        with self.assertRaisesRegex(RuntimeError, 'unreviewed wildcard'):
            self.validate()

    def test_wildcard_requires_unambiguous_normal_catalog_and_live_source_spawns(self):
        self.source_wildcard()
        catalog = self.fixture.config / 'KT_Monster/Monsters.xml'
        original = catalog.read_text()
        for content in ('<Monsters/>', original.replace('MonsterType="0"', 'MonsterType="1"'),
                        original.replace('</Monsters>', '<Monster ID="2201" MonsterType="0" Level="5"/></Monsters>')):
            catalog.write_text(content)
            with self.subTest(catalog=content), self.assertRaisesRegex(RuntimeError, 'monster catalog'):
                self.validate()
        catalog.write_text(original)
        spawn = self.fixture.map_root / 'hunt/Monsters.xml'
        original = spawn.read_text()
        for content in ('<Map/>', original.replace('Code="2201"', 'Code="2202"'), original.replace('Num="20"', 'Num="0"')):
            spawn.write_text(content)
            with self.subTest(spawns=content), self.assertRaisesRegex(RuntimeError, 'source hunt destination'):
                self.validate()
        spawn.write_text(original)

    def test_wildcard_source_permissions_level_and_walkable_grid_are_required(self):
        self.source_wildcard()
        mask = self.fixture.map_root / 'hunt/Obs.txt'
        original = mask.read_bytes()
        mask.write_bytes(bytes(len(original)))
        with self.assertRaisesRegex(RuntimeError, 'source hunt destination'):
            self.validate()
        mask.write_bytes(original[:-1])
        with self.assertRaisesRegex(RuntimeError, 'hunt collision mask'):
            self.validate()
        mask.write_bytes(original)
        settings = self.fixture.map_root / 'hunt/MapSetting.xml'
        original = settings.read_text()
        settings.write_text(original.replace('AllowUseOffensiveSkill="true"', 'AllowUseOffensiveSkill="false"'))
        self.refresh_wildcard_source()
        with self.assertRaisesRegex(RuntimeError, 'source hunt destination'):
            self.validate()
        settings.write_text(original)
        tree = ET.parse(self.fixture.index)
        next(m for m in tree.iter('Map') if m.get('ID') == '35').set('MapLevel', '6')
        tree.write(self.fixture.index)
        self.refresh_wildcard_source()
        with self.assertRaisesRegex(RuntimeError, 'source hunt destination'):
            self.validate()
        tree.getroot().append(copy.deepcopy(next(m for m in tree.iter('Map') if m.get('ID') == '35')))
        tree.write(self.fixture.index)
        with self.assertRaisesRegex(RuntimeError, 'duplicate recovery source map ID'):
            self.validate()


if __name__ == '__main__':
    unittest.main()
