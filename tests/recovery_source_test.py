"""Recovery source qualification with small, explicitly synthetic fixtures.

The fixture source hashes replace the pinned review only inside these tests.
Actual pinned server/resources are checked separately by the QA preparation.
"""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

import quest_recovery_source as recovery


class RecoverySourceTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.bundle = self.root / 'bundle'
        self.source = self.root / 'server'
        self.config = self.bundle / 'resources/Config/Config'
        self.map_root = self.bundle / 'resources/Config/MapConfig'
        self.pins = {}
        for name in recovery.REVIEWED_SERVER_SHA256:
            p = self.source / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text('// Explicit synthetic reviewed-source fixture.\n')
        prefix = 'GameServer/KiemThe/'
        snippets = {
            prefix + 'Core/GameObject/GameObject_FightProperties.cs': 'if (this.m_Level < 50) { return; }',
            prefix + 'KTGlobal.cs': 'public const int DefaultReliveHPPercent = 20;',
            prefix + 'Entities/Enumeration.cs': 'Peace = 0,',
            'GameServer/Program.cs': 'if (GameManager.ServerLineID > 9000) {}',
            prefix + 'GameEvents/SongJin/Battel_SongJin_Manager.cs':
                'public static bool IsInBattle(KPlayer client) { if (client.MapCode == 901 || client.MapCode == 902) {} }',
            prefix + 'GameEvents/FactionBattle/FactionBattleManager.cs':
                'public static bool IsInFactionBattle(KPlayer player) { if (player.MapCode >= 910 && player.MapCode <= 912) {} }',
        }
        for name, text in snippets.items():
            (self.source / name).write_text(text)
        for name in recovery.REVIEWED_SERVER_SHA256:
            self.pins[name] = hashlib.sha256((self.source / name).read_bytes()).hexdigest()
        self.addCleanup(patch.stopall)
        patch.object(recovery, 'REVIEWED_SERVER_SHA256', self.pins).start()
        self.app = self.bundle / 'gameserver/EngineConfig/AppConfig.xml'
        self.app.parent.mkdir(parents=True)
        self.app.write_text('<Config><Server LineID="1"/><Secret Password="fake-never-export"/></Config>')

        for index, (relative, (selectors, attribute)) in enumerate(recovery.COPY_CONFIGS.items()):
            root = ET.Element('Config')
            for selector in selectors:
                node = root
                for tag in selector.split('/'):
                    child = node.find(tag)
                    if child is None:
                        child = ET.SubElement(node, tag)
                    node = child
                node.set(attribute, str(100 + index))
            p = self.config / relative
            p.parent.mkdir(parents=True, exist_ok=True)
            ET.ElementTree(root).write(p)
        root = ET.Element('BaiHuTang')
        for stage in ('Prepare', 'Round1', 'Round2', 'Round3'):
            ET.SubElement(ET.SubElement(root, stage), 'Activity', MapIDs='201;202')
        ET.ElementTree(root).write(self.config / 'KT_GameEvents/BaiHuTang.xml')
        (self.config / 'KT_GameEvents/EmperorTomb.xml').write_text(
            '<EmperorTomb><Event><Stage MapID="203"/></Event></EmperorTomb>')
        (self.config / 'KT_Map').mkdir()
        self.index = self.config / 'KT_Map/MapConfig.xml'
        self.index.write_text('<Maps><Map ID="11" MapCode="town" MapType="village" MapLevel="0"/>'
                              '<Map ID="22" MapCode="hunt" MapType="fight" MapLevel="0"/></Maps>')
        (self.config / 'KT_Setting').mkdir()
        self.villages = self.config / 'KT_Setting/NewbieVillages.xml'
        self.villages.write_text('<NewbieVillage><Village ID="11" PosX="40" PosY="60"/></NewbieVillage>')
        for name in ('town', 'hunt'):
            folder = self.map_root / name
            folder.mkdir(parents=True)
            (folder / 'MapSetting.xml').write_text(
                '<MapSetting><Base IsCopyScene="false" FreePK="false" AllowPK="false" SitHealHP="10"/></MapSetting>')
        (self.map_root / 'town/Obs.xml').write_text('<Obs MapWidth="200" MapHeight="200"/>')
        (self.map_root / 'town/Obs.txt').write_bytes(bytes([1]) * 256)

    def rules(self, maps=(11, 22), **kwargs):
        options = {'hp_percent': 100, 'max_revives': 2, 'sit_timeout_ms': 180000}
        options.update(kwargs)
        return recovery.recovery_rules(self.bundle, self.source, maps, **options)

    def change(self, path, selector, attribute, value):
        tree = ET.parse(path)
        entry = tree.getroot().find(selector)
        self.assertIsNotNone(entry)
        entry.set(attribute, value)
        tree.write(path)

    def test_source_destinations_limits_and_exact_policy_hash(self):
        rules = self.rules(maps=(22, 11))
        self.assertEqual(rules['maps'], [11, 22])
        self.assertEqual(rules['max_level'], 49)
        self.assertEqual(rules['revive_hp_percent'], 20)
        self.assertEqual(rules['pk_mode'], 0)
        self.assertEqual([(r['from_map'], r['to_map'], r['x'], r['y']) for r in rules['towns']],
                         [(11, 11, 40, 60), (22, 11, 40, 60)])
        self.assertEqual([(r['map'], r['start_hp_percent'], r['target_hp_percent']) for r in rules['sitting']],
                         [(11, 100, 100)])
        recovery.write_recovery_policy(self.root, rules)
        data = (self.root / 'hunt-recovery.txt').read_bytes()
        self.assertTrue(data.startswith(b'limit 2 180000\ntown 11 11 40 60 49 '))
        self.assertIn(b'sit 11 100 100 ', data)
        self.assertNotIn(b'sit 22 ', data)
        self.assertEqual((self.root / 'hunt-recovery.sha256').read_text().strip(), hashlib.sha256(data).hexdigest())
        self.assertNotIn('fake-never-export', json.dumps(rules))
        self.assertEqual(rules['excluded_maps'], [100, 101, 102, 103, 104, 105, 201, 202, 203, 901, 902, 910, 911, 912])

    def test_explicit_policy_values_and_maps_are_bounded(self):
        for key, values in {'hp_percent': (None, True, 0, 101), 'max_revives': (None, True, 0, 17),
                            'sit_timeout_ms': (None, True, 999, 300001),
                            'sit_entry_settle_ms': (None, True, -1, 10001)}.items():
            for value in values:
                with self.subTest(key=key, value=value), self.assertRaises(RuntimeError):
                    self.rules(**{key: value})
        for maps in ((), (11, 11), (0, 11), (True, 11), (11, 999), (22,), tuple(range(1, 18))):
            with self.subTest(maps=maps), self.assertRaises(RuntimeError):
                self.rules(maps=maps)

    def test_optional_settle_preserves_legacy_bytes_and_source_identity(self):
        legacy = self.rules()
        recovery.write_recovery_policy(self.root, legacy)
        original = (self.root / 'hunt-recovery.txt').read_bytes()
        zero = self.rules(sit_entry_settle_ms=0)
        self.assertEqual(zero, legacy)
        recovery.write_recovery_policy(self.root, zero)
        self.assertEqual((self.root / 'hunt-recovery.txt').read_bytes(), original)
        for delay in (1, 1000, 10000):
            with self.subTest(delay=delay):
                rules = self.rules(sit_entry_settle_ms=delay)
                self.assertEqual(rules['source_sha'], legacy['source_sha'])
                self.assertEqual(rules['sources'], legacy['sources'])
                recovery.write_recovery_policy(self.root, rules)
                data = (self.root / 'hunt-recovery.txt').read_bytes()
                self.assertEqual(data, original.replace(b'limit 2 180000\n',
                    f'limit 2 180000\nsettle {delay}\n'.encode(), 1))
                self.assertEqual((self.root / 'hunt-recovery.sha256').read_text().strip(),
                                 hashlib.sha256(data).hexdigest())

    def test_unreviewed_source_and_unknown_or_kuafu_line_fail_closed(self):
        source = self.source / 'GameServer/KiemThe/Network/KT_TCPHandler_Revive.cs'
        original = source.read_bytes()
        source.write_bytes(original + b'// changed\n')
        with self.assertRaisesRegex(RuntimeError, 'unreviewed recovery server source'):
            self.rules()
        source.write_bytes(original)
        original = self.app.read_bytes()
        for text in ('<Config/>', '<Config><Server/></Config>', '<Config><Server LineID="9001"/></Config>',
                     '<Config><Server LineID="1"/><Server LineID="1"/></Config>'):
            self.app.write_text(text)
            with self.subTest(config=text), self.assertRaises(RuntimeError):
                self.rules()
        self.app.write_bytes(original)
        self.app.unlink()
        with self.assertRaises(OSError):
            self.rules()

    def test_copy_factories_excluded_even_on_ordinary_map_flags(self):
        for relative, (selectors, attribute) in recovery.COPY_CONFIGS.items():
            path = self.config / relative
            original = path.read_bytes()
            for selector in selectors:
                self.change(path, selector, attribute, '22')
                with self.subTest(factory=relative, selector=selector), self.assertRaisesRegex(RuntimeError, 'copy/event'):
                    self.rules()
                path.write_bytes(original)

    def test_revive_override_maps_and_predicates_are_source_derived(self):
        path = self.config / 'KT_GameEvents/BaiHuTang.xml'
        original = path.read_bytes()
        for stage in ('Prepare', 'Round1', 'Round2', 'Round3'):
            self.change(path, stage + '/Activity', 'MapIDs', '11;22')
            with self.subTest(stage=stage), self.assertRaisesRegex(RuntimeError, 'copy/event'):
                self.rules()
            path.write_bytes(original)
        path = self.config / 'KT_GameEvents/EmperorTomb.xml'
        self.change(path, 'Event/Stage', 'MapID', '22')
        with self.assertRaisesRegex(RuntimeError, 'copy/event'):
            self.rules()
        path.write_text('<EmperorTomb><Event><Stage MapID="203"/></Event></EmperorTomb>')
        relative = 'GameServer/KiemThe/GameEvents/SongJin/Battel_SongJin_Manager.cs'
        path = self.source / relative
        path.write_text(path.read_text().replace('901', '22'))
        # This changes only the synthetic reviewed fixture, not production pins.
        self.pins[relative] = hashlib.sha256(path.read_bytes()).hexdigest()
        with self.assertRaisesRegex(RuntimeError, 'copy/event'):
            self.rules()

    def test_unknown_copy_pk_or_town_metadata_fail_closed(self):
        path = self.map_root / 'hunt/MapSetting.xml'
        original = path.read_bytes()
        for key, value in (('IsCopyScene', 'true'), ('IsCopyScene', ''), ('FreePK', 'true'), ('AllowPK', 'true')):
            self.change(path, 'Base', key, value)
            with self.subTest(key=key), self.assertRaisesRegex(RuntimeError, 'copy/PK'):
                self.rules()
            path.write_bytes(original)
        path = self.villages
        original = path.read_bytes()
        for text in ('<NewbieVillage/>',
                     '<NewbieVillage><Village ID="11" PosX="40" PosY="60"/><Village ID="11" PosX="40" PosY="60"/></NewbieVillage>',
                     '<NewbieVillage><Village ID="99" PosX="40" PosY="60"/></NewbieVillage>'):
            path.write_text(text)
            with self.subTest(villages=text), self.assertRaises(RuntimeError):
                self.rules()
        path.write_bytes(original)
        self.change(self.index, 'Map', 'MapCode', '../../outside')
        with self.assertRaisesRegex(RuntimeError, 'escapes'):
            self.rules()

    def test_revive_point_requires_real_walkable_source_mask_and_sitting_regen(self):
        mask = self.map_root / 'town/Obs.txt'
        original = mask.read_bytes()
        for value in (b'', bytes([0]) * len(original), original[:-1]):
            mask.write_bytes(value)
            with self.subTest(length=len(value)), self.assertRaisesRegex(RuntimeError, 'walkable'):
                self.rules()
        mask.write_bytes(original)
        self.change(self.villages, 'Village', 'PosX', '201')
        with self.assertRaisesRegex(RuntimeError, 'walkable'):
            self.rules()
        self.change(self.villages, 'Village', 'PosX', '40')
        self.change(self.map_root / 'town/MapSetting.xml', 'Base', 'SitHealHP', '0')
        with self.assertRaisesRegex(RuntimeError, 'sitting HP'):
            self.rules()

    def test_source_manifest_binds_exact_inputs_but_threshold_is_explicit_policy(self):
        before = self.rules()
        changed_threshold = self.rules(hp_percent=80)
        self.assertEqual(before['source_sha'], changed_threshold['source_sha'])
        self.assertEqual(changed_threshold['sitting'][0]['target_hp_percent'], 80)
        self.app.write_bytes(self.app.read_bytes() + b'\n')
        after = self.rules()
        self.assertNotEqual(before['source_sha'], after['source_sha'])
        for row in after['towns'] + after['sitting']:
            self.assertEqual(row['source_sha'], after['source_sha'])


if __name__ == '__main__':
    unittest.main()
