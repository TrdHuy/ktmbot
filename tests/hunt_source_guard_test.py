"""Keep unsupported cost/weapon metadata out of the ordinary basic-attack policy.

Source excerpts: EXT f02a9bdfd179aa60ba27cba7ba116ba9319dd134,
Config/Config/KT_Skill/SkillData.xml SHA256
685b348e2bf4cc0180d0197955d4781ec624a2460e2392723fc40c7cd76676e6 and
SkillPropertiesLua.xml SHA256
454d0278735778ef3a2b889622c2ef7c2e21841b337ec69af78ea34a706c2c60.
Only the skill/curve excerpts below come from source. Map/spawn/task wrappers
are isolated fixtures, never game configuration or a character mutation.
"""
import copy
from pathlib import Path
import tempfile
import unittest
import xml.etree.ElementTree as ET

from quest_hunt_source import hunt_rules


BASIC = '''<Skill ID="1" Name="Đánh thường-Quyền" ShortDesc="Chủ động tấn công ngoại công" FullDesc="Chiêu nhập môn tấn công tay." StartPoint="2" Form="1" Type="5" SkillStyle="meleephysicalattack" AppendDamageP="0" ShootCount="-1" FactionID="0" SubID="0" IconBundleDir="Icon/SkillIcon.unity3d" IconAtlasName="SkillIcon" Icon="387-1" CastEffectID="0" MaleCastSound="" FemaleCastSound="" StateEffectID="0" IsStateNoClearOnDead="false" IsArua="false" AttackRadius="140" IgnoreDistance="false" IsBullet="1" BulletID="1" BulletCount="1" CastActionID="9" IsMelee="true" IsPhysical="true" IsDamageSkill="true" IsUseAR="true" TargetType="enemy" WaitTime="0" StartSkillID="0" BulletSkillID="0" FinishSkillID="0" VanishSkillID="0" RequireLevel="0" MaxSkillLevel="1" WeaponLimit="11" HorseLimit="false" IsUseRage="false" IsBasicWeaponSkill="true" IsCanUseEverywhere="false" IsExpSkill="false" ElementalSeries="0" Param1="0" Param2="0" Param3="0" Param4="0" Param5="0" Properties="normalattack" BulletRoundTime="0" IsCanAddPoint="false" IsNeedCompleteQuestID="-1" FixedAttackActionCount="-1" IsSkillNoTarget="false" SkillCostType="1" IsSkillNoAddAttackSpeedCooldown="false" AlwaysHit="false" />'''
BASIC_CURVE = '''<Skill Name="normalattack"><Symbol Name="physicsenhance_p"><Value ID="1">
<SkillLevelValue Level="1" Value="0"/><SkillLevelValue Level="2" Value="0"/>
</Value></Symbol></Skill>'''
# Exact cost symbol from source fumodaofa (skill21). In particular level1=2
# is also the admitted/denied MP threshold in b1_combat_guards.cpp.
MP_COST = '''<Symbol Name="skill_cost_v"><Value ID="1">
<SkillLevelValue Level="1" Value="2"/><SkillLevelValue Level="20" Value="20"/>
<SkillLevelValue Level="21" Value="20"/></Value></Symbol>'''


class HuntSourceGuardTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(prefix='ktmbot-hunt-source-guard-')
        self.addCleanup(temporary.cleanup)
        self.bundle = Path(temporary.name)
        self.config = self.bundle / 'resources/Config/Config'
        self.folder = self.bundle / 'selected-map'
        for path in (self.config / 'KT_Skill', self.config / 'KT_Monster', self.folder):
            path.mkdir(parents=True, exist_ok=True)
        self.skills = ET.Element('Skills')
        self.basic = ET.fromstring(BASIC)
        self.skills.append(self.basic)
        self.props = ET.Element('Skills')
        self.curve = ET.fromstring(BASIC_CURVE)
        self.props.append(self.curve)
        self.write('KT_Monster/Monsters.xml', '<Monsters><Monster ID="2201" MonsterType="0"/></Monsters>')
        (self.folder / 'Monsters.xml').write_text(
            '<Monsters><Monster Code="2201" Num="2" X="240" Y="100"/></Monsters>', encoding='utf-8')
        (self.folder / 'MapSetting.xml').write_text(
            '<MapSetting><Skill AllowUseSkill="true" AllowUseOffensiveSkill="true" BanSkills=""/></MapSetting>',
            encoding='utf-8')
        self.map_id = 35
        self.tasks = [{'ID': '117', 'TargetType': '1', 'TargetNPC': '2201',
                       'TargetNum': '8', 'TargetMapCode': '35'}]

    def write(self, relative, value):
        (self.config / relative).write_text(value, encoding='utf-8')

    def rules(self):
        self.write('KT_Skill/SkillData.xml', ET.tostring(self.skills, encoding='unicode'))
        self.write('KT_Skill/SkillPropertiesLua.xml', ET.tostring(self.props, encoding='unicode'))
        return hunt_rules(self.bundle, self.folder, self.map_id, self.tasks)

    def test_reviewed_source_basic_attack_is_qualified(self):
        rows = self.rules()
        self.assertEqual(len(rows), 1)
        self.assertEqual({k: rows[0][k] for k in ('map', 'skill', 'monster', 'range', 'min_level', 'x', 'y')},
                         {'map': 35, 'skill': 1, 'monster': 2201, 'range': 140,
                          'min_level': 0, 'x': 240, 'y': 100})

    def test_negative_map_code_is_its_autopath_group_only(self):
        (self.config / 'KT_AutoPath').mkdir()
        self.write('KT_AutoPath/AutoPath.xml', '<AutoPath><MapGroup><Group ID="-4" MapList="30;35"/>'
                   '<Group ID="-6" MapList="38;43"/></MapGroup><Other><Group ID="-9" MapList="35"/></Other></AutoPath>')
        for code, map_id, want in (('-4', 35, 1), ('-4', 43, 0), ('-6', 43, 1), ('-6', 35, 0), ('-9', 35, 0),
                                   ('0', 43, 1), ('43', 35, 0)):
            with self.subTest(code=code, map=map_id):
                self.tasks[0]['TargetMapCode'], self.map_id = code, map_id
                self.assertEqual(len(self.rules()), want)

    def test_broken_group_table_fails_closed(self):
        (self.config / 'KT_AutoPath').mkdir()
        self.tasks[0]['TargetMapCode'] = '-4'
        for groups in ('', '<Group ID="4" MapList="35"/>', '<Group ID="-4" MapList="35;35"/>',
                       '<Group ID="-4" MapList="35"/><Group ID="-4" MapList="36"/>'):
            with self.subTest(groups=groups):
                self.write('KT_AutoPath/AutoPath.xml', f'<AutoPath><MapGroup>{groups}</MapGroup></AutoPath>')
                with self.assertRaises(RuntimeError):
                    self.rules()

    def test_nonzero_mp_cost_added_to_basic_curve_is_rejected(self):
        self.assertEqual(len(self.rules()), 1)
        self.curve.append(ET.fromstring(MP_COST))
        self.assertEqual(self.rules(), [])

    def test_cost_symbol_cannot_replace_basic_curve(self):
        self.curve.clear()
        self.curve.set('Name', 'normalattack')
        self.curve.append(ET.fromstring(MP_COST))
        self.assertEqual(self.rules(), [])

    def test_wrong_weapon_cannot_become_unarmed_policy(self):
        self.assertEqual(len(self.rules()), 1)
        self.basic.set('WeaponLimit', '13')
        self.assertEqual(self.rules(), [])

    def test_unknown_weapon_does_not_default_to_unarmed(self):
        del self.basic.attrib['WeaponLimit']
        self.assertEqual(self.rules(), [])

    def test_other_resource_cost_type_is_rejected(self):
        for value in ('0', '2', '-1'):
            with self.subTest(cost_type=value):
                self.basic.set('SkillCostType', value)
                self.assertEqual(self.rules(), [])

    def test_nonzero_basic_enhancement_is_not_silently_normalized(self):
        self.curve.find('.//SkillLevelValue').set('Value', '1')
        self.assertEqual(self.rules(), [])

    def test_positive_later_level_does_not_hide_behind_zero_level_one(self):
        self.curve.findall('.//SkillLevelValue')[1].set('Value', '2')
        self.assertEqual(self.rules(), [])

    def test_ambiguous_basic_candidates_fail_closed(self):
        second = copy.deepcopy(self.basic)
        second.set('ID', '2')
        self.skills.append(second)
        self.assertEqual(self.rules(), [])

    def test_an_unqualified_weapon_skill_does_not_hide_the_basic(self):
        other = copy.deepcopy(self.basic)
        other.set('ID', '2')
        other.set('WeaponLimit', '13')
        self.skills.insert(0, other)
        self.assertEqual([r['skill'] for r in self.rules()], [1])

    def test_missing_curve_fails_closed(self):
        self.basic.set('Properties', 'absent')
        self.assertEqual(self.rules(), [])

    def test_unreviewed_range_bounds_fail_closed(self):
        for value in ('20', '1001'):
            with self.subTest(radius=value):
                self.basic.set('AttackRadius', value)
                self.assertEqual(self.rules(), [])

    def test_map_offensive_rule_can_withhold_the_capability(self):
        (self.folder / 'MapSetting.xml').write_text(
            '<MapSetting><Skill AllowUseSkill="true" AllowUseOffensiveSkill="false" BanSkills=""/></MapSetting>',
            encoding='utf-8')
        self.assertEqual(self.rules(), [])


if __name__ == '__main__':
    unittest.main(verbosity=2)
