"""Independent policy boundaries: active source registry, spawn and drop paths."""
from pathlib import Path
import hashlib
import tempfile
import unittest
import xml.etree.ElementTree as ET

from quest_loot_source import ITEM_FILES, loot_rules, write_loot_policy


class LootSourceTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.bundle = Path(self.tmp.name)
        self.config = self.bundle / 'resources/Config/Config'
        for name in ITEM_FILES:
            path = self.config / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('<ArrayOfItemData/>')
        self.item = self.config / 'KT_Item/BasicItem/armor.xml'
        self.item.write_text('<ArrayOfItemData><ItemData ItemID="12" Genre="1" Stack="1"/></ArrayOfItemData>')
        self.other = self.config / 'KT_Item/Other/scriptitem.xml'
        self.other.write_text('<ArrayOfItemData><ItemData ItemID="13" Genre="18" Stack="100" ScriptID="9"/></ArrayOfItemData>')
        for folder in ('KT_Drop', 'KT_Monster', 'KT_Map'):
            (self.config / folder).mkdir()
        self.mapping = self.config / 'KT_Drop/MapDropProfile.xml'
        self.mapping.write_text('<Root><MapDropInfo MonsterID="22" DropProfile="normal"/>'
                                '<MapDropInfo MonsterID="22" DropProfile="ignored"/></Root>')
        self.profile = self.config / 'KT_Drop/DropBuild.xml'
        self.profile.write_text('<Root>'
            '<DropProfile DropProfileID="normal" ItemID="12" Rate="100" Money="0" BindMoney="0"/>'
            '<DropProfile DropProfileID="normal" ItemID="13" Rate="1" Money="0" BindMoney="0"/>'
            '<DropProfile DropProfileID="normal" ItemID="0" Rate="100" Money="0" BindMoney="30"/>'
            '<DropProfile DropProfileID="ignored" ItemID="999" Rate="100" Money="0" BindMoney="0"/>'
            '</Root>')
        self.overrides = self.config / 'KT_Drop/MonsterDropRate.xml'
        self.overrides.write_text('<Root/>')
        self.monsters = self.config / 'KT_Monster/Monsters.xml'
        self.monsters.write_text('<Root><Monster ID="22" MonsterType="0"/></Root>')
        self.maps = self.config / 'KT_Map/MapConfig.xml'
        self.maps.write_text('<Root><Map ID="35" MapCode="hunt"/></Root>')
        self.folder = self.bundle / 'resources/Config/MapConfig/hunt'
        self.folder.mkdir(parents=True)
        self.spawns = self.folder / 'Monsters.xml'
        self.spawns.write_text('<Root><Monster Code="22" Num="3"/></Root>')
        self.settings = self.folder / 'MapSetting.xml'
        self.settings.write_text('<Root><Base IsCopyScene="false"/></Root>')

    def rules(self, selection=None):
        return loot_rules(self.bundle, [(35, 22)] if selection is None else selection)

    def mutate(self, path, change):
        tree = ET.parse(path)
        change(tree.getroot())
        tree.write(path)

    def test_source_catalog_and_first_profile_are_exact(self):
        r = self.rules()
        self.assertEqual([(x['item'], x['equipment'], x['max_stack']) for x in r['items']],
                         [(12, True, 1), (13, False, 100)])
        self.assertEqual(r['profiles'][0]['max_items_per_kill'], 1)
        self.assertEqual({p['profile'] for p in r['permissions']}, {'normal'})
        self.assertEqual(len(r['sources']), 40)
        self.assertEqual({x['source_sha'] for x in r['items']}, {r['source_sha']})

    def test_unloaded_legacy_or_backup_registry_cannot_add_a_drop(self):
        backup = self.config / 'KT_Item/TotalItem/legacy.xml'
        backup.parent.mkdir()
        backup.write_text('<ArrayOfItemData><ItemData ItemID="999" Genre="1" Stack="1"/></ArrayOfItemData>')
        self.mutate(self.profile, lambda root: root[0].set('ItemID', '999'))
        with self.assertRaisesRegex(RuntimeError, 'absent from active'):
            self.rules()

    def test_duplicate_active_registry_id_fails(self):
        self.mutate(self.other, lambda root: root[0].set('ItemID', '12'))
        with self.assertRaisesRegex(RuntimeError, 'duplicate active'):
            self.rules()

    def test_non_normal_monster_and_override_fail(self):
        self.mutate(self.monsters, lambda root: root[0].set('MonsterType', '1'))
        with self.assertRaisesRegex(RuntimeError, 'normal source'):
            self.rules()
        self.mutate(self.monsters, lambda root: root[0].set('MonsterType', '0'))
        self.overrides.write_text('<Root><DropInfo MonsterID="22" Rate="10000"/></Root>')
        with self.assertRaisesRegex(RuntimeError, 'override'):
            self.rules()

    def test_no_natural_spawn_and_instance_map_fail(self):
        self.mutate(self.spawns, lambda root: root[0].set('Num', '0'))
        with self.assertRaisesRegex(RuntimeError, 'no natural spawn'):
            self.rules()
        self.mutate(self.spawns, lambda root: root[0].set('Num', '1'))
        self.mutate(self.settings, lambda root: root[0].set('IsCopyScene', 'true'))
        with self.assertRaisesRegex(RuntimeError, 'overworld'):
            self.rules()

    def test_map_path_escape_fails(self):
        self.mutate(self.maps, lambda root: root[0].set('MapCode', '../../outside'))
        with self.assertRaisesRegex(RuntimeError, 'escapes'):
            self.rules()

    def test_combined_item_currency_and_unreviewed_stack_fail(self):
        self.mutate(self.profile, lambda root: root[0].set('Money', '1'))
        with self.assertRaisesRegex(RuntimeError, 'combined'):
            self.rules()
        self.mutate(self.profile, lambda root: root[0].set('Money', '0'))
        self.mutate(self.item, lambda root: root[0].set('Stack', '2'))
        with self.assertRaisesRegex(RuntimeError, 'stackable equipment'):
            self.rules()

    def test_missing_profile_and_numeric_poison_fail(self):
        self.mutate(self.mapping, lambda root: root[0].set('DropProfile', 'missing'))
        with self.assertRaisesRegex(RuntimeError, 'empty'):
            self.rules()
        self.mutate(self.mapping, lambda root: root[0].set('DropProfile', 'normal'))
        for value in ('-1', '1.0', '2147483648', '１２'):
            with self.subTest(value=value):
                self.mutate(self.item, lambda root: root[0].set('Stack', value))
                with self.assertRaises(RuntimeError):
                    self.rules()

    def test_source_changes_rebind_hash_even_if_item_id_is_unchanged(self):
        first = self.rules()
        self.mutate(self.other, lambda root: root[0].set('Stack', '99'))
        second = self.rules()
        self.assertNotEqual(first['source_sha'], second['source_sha'])
        self.assertEqual(second['items'][1]['max_stack'], 99)

    def test_explicit_selection_and_policy_budgets_fail_closed(self):
        for selection in ([], [(35, 22), (35, 22)], [(35, True)], [(35, '22')], [(0, 22)]):
            with self.subTest(selection=selection), self.assertRaises(RuntimeError):
                self.rules(selection)
        r = self.rules()
        for kwargs in ({'radius': 0}, {'reply_ms': 999}, {'request_gap_ms': 699},
                       {'max_requests': 1025}, {'max_requests': True}):
            with self.subTest(kwargs=kwargs), self.assertRaises(RuntimeError):
                write_loot_policy(self.bundle, r, **kwargs)

    def test_policy_bytes_hash_and_map_permissions(self):
        r = self.rules()
        write_loot_policy(self.bundle, r)
        data = (self.bundle / 'ground-loot.txt').read_bytes()
        self.assertEqual((self.bundle / 'ground-loot.sha256').read_text().strip(),
                         hashlib.sha256(data).hexdigest())
        self.assertTrue(data.startswith(b'limit 1200 15000 750 128\nfilter 0 0 1 -1 1\n'))
        self.assertTrue(data.endswith(b'map 35 12\nmap 35 13\n'))
        self.assertEqual({int(line.split()[1]) for line in data.splitlines()
                          if line.startswith(b'item ')}, {12, 13})


if __name__ == '__main__':
    unittest.main()
