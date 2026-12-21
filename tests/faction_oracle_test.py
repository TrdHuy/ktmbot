"""Kiểm thử fixture của faction_oracle: không DB, không server."""
from copy import deepcopy
from pathlib import Path
import tempfile
import unittest
import xml.etree.ElementTree as ET

import faction_oracle as oracle

REAL_BUNDLE = Path(__file__).resolve().parents[2]/'ktmbot-qa/bundle'


class FactionOracleTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.bundle = Path(self.tmp.name)
        config = self.bundle/'resources/Config/Config'
        for d in ('KT_Faction', 'KT_Skill', 'KT_Setting'):
            (config/d).mkdir(parents=True)
        (config/'KT_Faction/Faction.xml').write_text('''<Factions>
<Faction ID="0" Name="n" Elemental="0" Gender="-1"></Faction>
<Faction ID="1" Name="a" Elemental="1" Gender="0">
 <Sub ID="1" IsPhysical="1"><Skill ID="21"/><Skill ID="22"/></Sub>
 <Sub ID="2" IsPhysical="1"><Skill ID="29"/><Skill ID="22"/></Sub></Faction>
<Faction ID="5" Name="b" Elemental="3" Gender="1"><Sub ID="1" IsPhysical="0"><Skill ID="90"/></Sub></Faction></Factions>''')
        (config/'KT_Skill/SkillData.xml').write_text('''<SkillData>
<Skill ID="21" RequireLevel="10" MaxSkillLevel="20" IsCanAddPoint="true"/>
<Skill ID="22" RequireLevel="12" MaxSkillLevel="3" IsCanAddPoint="true"/>
<Skill ID="29" RequireLevel="10" MaxSkillLevel="5" IsCanAddPoint="true"/>
<Skill ID="90" RequireLevel="10" MaxSkillLevel="5" IsCanAddPoint="true"/>
<Skill ID="5"  RequireLevel="1" MaxSkillLevel="1" IsCanAddPoint="false"/></SkillData>''')
        root = ET.Element('RoleLevelUpAttributes')
        for level in range(1, 31):
            ET.SubElement(root, 'Attribute', Level=str(level), SkillRemainPoint='0' if level == 1 else '1')
        ET.ElementTree(root).write(config/'KT_Setting/RoleLevelUpAttributes.xml')
        self.catalog = oracle.faction_catalog(self.bundle)
        self.rules = oracle.skill_rules(self.bundle)
        self.before = {'role': 7, 'level': 12, 'faction': 0, 'route': 0, 'skills': {5: 1}}

    def joined(self):
        return oracle.expected_join(self.catalog, self.before, 1, sex=0)

    def test_parse_snapshot(self):
        snap = oracle.parse_snapshot([['7', '12', '1', '0']], [['21', '0'], ['22', '2']], 7)
        self.assertEqual(snap, {'role': 7, 'level': 12, 'faction': 1, 'route': 0, 'skills': {21: 0, 22: 2}})
        for role, skills in (([['7', '12', '1']], []), ([['8', '12', '1', '0']], []),
                             ([['7', '12', '1', '0']], [['21', '0'], ['21', '1']]),
                             ([['7', '12', '1', '0']], [['21', '-1']]), ([], [])):
            with self.assertRaises(RuntimeError):
                oracle.parse_snapshot(role, skills, 7)

    def test_join_expected_state(self):
        after = self.joined()
        self.assertEqual(after['skills'], {5: 1, 21: 0, 22: 0, 29: 0})
        self.assertEqual((after['faction'], after['route']), (1, 0))
        oracle.verify_join(self.before, deepcopy(after), self.catalog, 1, sex=0)
        # kỹ năng không có trong SkillData bị server bỏ qua
        known = set(self.rules) - {29}
        short = oracle.expected_join(self.catalog, self.before, 1, 0, known)
        self.assertNotIn(29, short['skills'])

    def test_join_rejections(self):
        with self.assertRaises(RuntimeError):
            oracle.expected_join(self.catalog, self.before, 5, sex=0)      # giới tính sai
        with self.assertRaises(RuntimeError):
            oracle.expected_join(self.catalog, self.before, 5)             # chưa biết giới tính
        with self.assertRaises(RuntimeError):
            oracle.expected_join(self.catalog, self.before, 9, sex=0)      # phái không có trong cấu hình
        member = dict(self.before, faction=1)
        with self.assertRaises(RuntimeError):
            oracle.expected_join(self.catalog, member, 1, sex=0)           # đã có phái
        self.assertEqual(oracle.expected_join(self.catalog, self.before, 5, sex=1)['faction'], 5)

    def test_join_detects_corruption(self):
        good = self.joined()
        for change in (lambda a: a.update(faction=2), lambda a: a.update(route=1),
                       lambda a: a['skills'].pop(21), lambda a: a['skills'].update({21: 1}),
                       lambda a: a['skills'].update({999: 0}), lambda a: a.update(level=13)):
            bad = deepcopy(good); change(bad)
            with self.assertRaises(RuntimeError):
                oracle.verify_join(self.before, bad, self.catalog, 1, sex=0)

    def test_points_formula(self):
        self.assertEqual(oracle.base_skill_points(self.bundle, 12), 11)
        snap = {'level': 12, 'skills': {21: 2, 22: 1, 5: 1}}
        self.assertEqual(oracle.spent_points(snap['skills'], self.rules), 3)   # 5 không cộng điểm được
        self.assertEqual(oracle.remaining_points(self.bundle, snap, self.rules), 8)
        self.assertEqual(oracle.remaining_points(self.bundle, snap, self.rules, bonus=2), 10)

    def test_allocation_expected_and_verified(self):
        joined = self.joined()
        add = {21: 2, 22: 1}
        after = deepcopy(joined); after['route'] = 1; after['skills'].update({21: 2, 22: 1})
        self.assertEqual(oracle.verify_allocation(self.bundle, joined, after, 1, add), 11-3)
        exp = oracle.expected_allocation(self.bundle, self.catalog, self.rules, joined, 1, add)
        self.assertEqual((exp['route'], exp['points_left']), (1, 8))
        # cộng tiếp trên nhánh đã chọn
        second = deepcopy(after); second['skills'][21] = 3
        self.assertEqual(oracle.verify_allocation(self.bundle, after, second, 1, {21: 1}), 7)

    def test_allocation_rules_match_server(self):
        joined = self.joined()
        cases = [
            (2, {21: 1}),            # kỹ năng 21 không thuộc nhánh 2
            (1, {29: 1}),            # 29 không thuộc nhánh 1
            (1, {21: 4}),            # trần cấp: min(20, 12-10+1)=3
            (1, {22: 2}),            # trần cấp: min(3, 12-12+1)=1
            (1, {5: 1}),             # không có trong nhánh
            (9, {21: 1}),            # nhánh không có
            (1, {}),                 # rỗng
            (1, {21: 0}),            # không dương
        ]
        for branch, add in cases:
            with self.assertRaises(RuntimeError, msg=(branch, add)):
                oracle.expected_allocation(self.bundle, self.catalog, self.rules, joined, branch, add)
        low = dict(joined, level=10, skills=dict(joined['skills']))
        # cấp 10: 9 điểm; kỹ năng 21 tối đa min(20, 1)=1 -> không thể vượt tổng điểm bằng một kỹ năng
        with self.assertRaises(RuntimeError):
            oracle.expected_allocation(self.bundle, self.catalog, self.rules, low, 1, {21: 2})
        # không phái thì không cộng điểm; đã chọn nhánh khác thì không phải cộng điểm
        with self.assertRaises(RuntimeError):
            oracle.expected_allocation(self.bundle, self.catalog, self.rules, self.before, 1, {21: 1})
        other = dict(joined, route=2)
        with self.assertRaises(RuntimeError):
            oracle.expected_allocation(self.bundle, self.catalog, self.rules, other, 1, {21: 1})

    def test_overspend_is_reported(self):
        joined = dict(self.joined(), level=11)   # 10 điểm
        joined['skills'].update({21: 1})
        spent = oracle.expected_allocation(self.bundle, self.catalog, self.rules, joined, 1, {21: 1})
        self.assertEqual(spent['points_left'], 8)
        # kỹ năng 22 cần cấp 12 nên không thể cộng ở cấp 11
        with self.assertRaises(RuntimeError):
            oracle.expected_allocation(self.bundle, self.catalog, self.rules, joined, 1, {22: 1})
        # DB đã chứa tổng cấp vượt tổng điểm (12 > 11): server sẽ tẩy build, oracle phải báo lỗi
        over = dict(self.joined(), route=1)
        over['skills'].update({21: 3, 29: 9})
        self.assertEqual(oracle.remaining_points(self.bundle, over, self.rules), -1)
        with self.assertRaises(RuntimeError):
            oracle.expected_allocation(self.bundle, self.catalog, self.rules, over, 1, {22: 1})

    def test_allocation_detects_corruption(self):
        joined = self.joined()
        after = deepcopy(joined); after['route'] = 1; after['skills'].update({21: 2, 22: 1})
        for change in (lambda a: a.update(route=2), lambda a: a.update(route=0),
                       lambda a: a['skills'].update({21: 3}), lambda a: a['skills'].update({22: 0}),
                       lambda a: a['skills'].update({29: 1}), lambda a: a.update(faction=5)):
            bad = deepcopy(after); change(bad)
            with self.assertRaises(RuntimeError):
                oracle.verify_allocation(self.bundle, joined, bad, 1, {21: 2, 22: 1})
        with self.assertRaises(RuntimeError):
            oracle.compare(dict(after), dict(after, role=8))
        # lên cấp trong lúc chạy chỉ được chấp nhận khi harness cho phép rõ ràng
        leveled = dict(after, level=13)
        with self.assertRaises(RuntimeError):
            oracle.compare(after, leveled)
        oracle.compare(after, leveled, allow_level_up=True)

    @unittest.skipUnless((REAL_BUNDLE/'resources/Config/Config/KT_Faction/Faction.xml').exists(), 'bundle QA không có')
    def test_real_bundle_rules(self):
        catalog, rules = oracle.faction_catalog(REAL_BUNDLE), oracle.skill_rules(REAL_BUNDLE)
        self.assertEqual(len(catalog), 13)
        self.assertEqual(catalog[1]['gender'], 0)
        self.assertEqual(catalog[5]['gender'], 1)
        self.assertEqual(oracle.base_skill_points(REAL_BUNDLE, 10), 9)
        before = {'role': 1, 'level': 12, 'faction': 0, 'route': 0, 'skills': {}}
        after = oracle.expected_join(catalog, before, 1, sex=0, known_skills=set(rules))
        self.assertTrue(all(v == 0 for v in after['skills'].values()) and 21 in after['skills'])
        exp = oracle.expected_allocation(REAL_BUNDLE, catalog, rules, after, 1, {21: 2})
        self.assertEqual((exp['route'], exp['points_left']), (1, oracle.base_skill_points(REAL_BUNDLE, 12)-2))


if __name__ == '__main__':
    unittest.main()
