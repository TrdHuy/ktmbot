"""Synthetic source-policy tests; no server, role or database fixture is used."""
from pathlib import Path
import hashlib
import tempfile
import unittest
import xml.etree.ElementTree as ET

import quest_potion_source as source


class PotionSourceTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.bundle = self.root/'bundle'
        self.config = self.bundle/'resources/Config/Config'
        self.server = self.root/'server'
        self.medicine = self.config/'KT_Item/Other/medicine.xml'
        self.skills = self.config/'KT_Skill/SkillData.xml'
        self.map_setting = self.bundle/'resources/Config/MapConfig/ordinary/MapSetting.xml'
        self.write(self.medicine, '''<Items>
<ItemData ItemID="100" Genre="17" ScriptID="-1" DeductOnUse="true" BuffID="100021" ReqLevel="0">
 <MedicineProp MagicName="lifepotion_v" Value="100" Time="90"/></ItemData>
<ItemData ItemID="111" Genre="17" ScriptID="-1" DeductOnUse="true" BuffID="100022" ReqLevel="0">
 <MedicineProp MagicName="manapotion_v" Value="100" Time="90"/></ItemData>
<ItemData ItemID="128" Genre="17" ScriptID="-1" DeductOnUse="true" BuffID="100020" ReqLevel="0">
 <MedicineProp MagicName="lifegrow_v" Value="15" Time="32400"/>
 <MedicineProp MagicName="managrow_v" Value="15" Time="32400"/></ItemData>
</Items>''')
        flags = ('Type="0" TargetType="self" Properties="empty" StateEffectID="0" '
                 'IsDamageSkill="false" IsExpSkill="false" IsArua="false" IsUseRage="false" '
                 'StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" '
                 'MaxSkillLevel="0" IsStateNoClearOnDead="false"')
        self.write(self.skills, f'<Skills><Skill ID="100021" {flags}/><Skill ID="100022" {flags}/></Skills>')
        self.write(self.config/'KT_Skill/PropertyDictionary.xml', '''<Properties>
<Property ID="139" Name="magic_lifepotion_v" SymbolName="lifepotion_v" IsPercent="false"/>
<Property ID="140" Name="magic_manapotion_v" SymbolName="manapotion_v" IsPercent="false"/>
</Properties>''')
        self.write(self.config/'KT_Map/MapConfig.xml', '<Maps><Map ID="35" MapCode="ordinary"/></Maps>')
        self.write(self.map_setting, '<Map><Item AllowUseItem="true" BanItems=""/></Map>')
        self.write(self.config/'KT_Task/SystemTasks.xml', '<Tasks>'
                   '<Task ID="118" Taskaward="100,5,1"/><Task ID="168" Taskaward="100,3,1#111,3,1"/></Tasks>')
        for name in (
            'KTGlobal.cs', 'Core/Item/ItemManager.cs', 'Core/Buff/BuffTree_Buff.cs', 'Core/Buff/BuffTree.cs',
            'Logic/Core/KTAttributesModifier.cs', 'Core/GameObject/GameObject_Events.cs',
            'Network/KT_TCPHandler_NPCAndItem.cs', 'Network/KT_TCPHandler_RoleFightProperties.cs',
            'Network/Data/Sprite/SpriteLifeChangeData.cs',
        ):
            self.write(self.server/'GameServer/KiemThe'/name,
                       'public const long ItemClickDelay = 500;' if name == 'KTGlobal.cs' else '// synthetic source hash fixture\n')

    @staticmethod
    def write(path, text):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)

    def rules(self, items=(100,), **kwargs):
        config = dict(hp_percent=60, mp_percent=0, max_uses=4, reply_ms=3000)
        config.update(kwargs)
        return source.potion_rules(self.bundle, self.server, list(items), [35], **config)

    def mutate_item(self, change):
        tree = ET.parse(self.medicine)
        change(tree.getroot()[0])
        tree.write(self.medicine)

    def test_source_shape_and_natural_awards(self):
        rules = self.rules()
        self.assertEqual(rules['ids'], [100, 0])
        self.assertEqual(rules['excluded_buffs'], [100020, 100021, 100022])
        self.assertEqual(rules['items'][0]['duration_ms'], 5000)
        self.assertEqual(rules['items'][0]['item_click_ms'], 500)
        self.assertFalse(rules['items'][0]['live_buff_receipt'])
        self.assertIn({'task': 118, 'item': 100, 'count': 5, 'binding': 1}, rules['natural_task_rewards'])
        self.assertIn('no causal item ID', rules['proof_scope'])

    def test_MP_requires_explicit_enable(self):
        with self.assertRaises(RuntimeError):
            self.rules((100, 111))
        rules = self.rules((100, 111), mp_percent=40)
        self.assertEqual(rules['ids'], [100, 111])
        self.assertIn({'task': 168, 'item': 111, 'count': 3, 'binding': 1}, rules['natural_task_rewards'])

    def test_food_is_not_potion(self):
        with self.assertRaisesRegex(RuntimeError, 'single-resource'):
            self.rules((128,))

    def test_scripted_item_refused(self):
        self.mutate_item(lambda row: row.set('ScriptID', '10'))
        with self.assertRaisesRegex(RuntimeError, 'ordinary medicine'):
            self.rules()

    def test_combined_or_unknown_effect_refused(self):
        self.mutate_item(lambda row: ET.SubElement(row, 'MedicineProp', MagicName='manapotion_v', Value='10', Time='90'))
        with self.assertRaisesRegex(RuntimeError, 'single-resource'):
            self.rules()

    def test_nonhidden_buff_contract_refused(self):
        tree = ET.parse(self.skills)
        tree.getroot()[0].set('StateEffectID', '45')
        tree.write(self.skills)
        with self.assertRaisesRegex(RuntimeError, 'hidden potion'):
            self.rules()

    def test_duration_overflow_refused(self):
        self.mutate_item(lambda row: row[0].set('Time', '2147484'))
        with self.assertRaisesRegex(RuntimeError, 'duration ticks'):
            self.rules()

    def test_map_permission_is_required(self):
        self.write(self.map_setting, '<Map><Item AllowUseItem="false" BanItems=""/></Map>')
        with self.assertRaisesRegex(RuntimeError, 'no reviewed map'):
            self.rules()

    def test_duplicate_or_incomplete_source_refused(self):
        tree = ET.parse(self.medicine)
        tree.getroot().append(ET.fromstring(ET.tostring(tree.getroot()[0])))
        tree.write(self.medicine)
        with self.assertRaisesRegex(RuntimeError, 'duplicate'):
            self.rules()

    def test_explicit_budgets_and_thresholds(self):
        for change in ({'hp_percent': 0}, {'hp_percent': 100}, {'mp_percent': 10},
                       {'max_uses': 0}, {'max_uses': True}, {'reply_ms': -1}):
            with self.subTest(change=change), self.assertRaises(RuntimeError):
                self.rules(**change)

    def test_click_floor_derived_and_source_hash_changes(self):
        before = self.rules()
        path = self.server/'GameServer/KiemThe/KTGlobal.cs'
        path.write_text('public const long ItemClickDelay = 750;')
        after = self.rules()
        self.assertEqual(after['items'][0]['item_click_ms'], 750)
        self.assertNotEqual(before['source_sha'], after['source_sha'])

    def test_written_policy_preserves_disabled_channel_and_hash(self):
        rules = self.rules()
        source.write_potion_policy(self.root, rules)
        data = (self.root/'combat-potions.txt').read_bytes()
        self.assertTrue(data.startswith(b'config 100 60 0 0 4 3000\n'))
        self.assertEqual((self.root/'combat-potions.sha256').read_text().strip(), hashlib.sha256(data).hexdigest())
        self.assertTrue((self.root/'combat-potions-source.json').exists())


if __name__ == '__main__':
    unittest.main()
