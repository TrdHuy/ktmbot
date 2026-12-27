"""Focused food-source, durable receipt and independent inventory tests."""
from copy import deepcopy
import json
from pathlib import Path
import sqlite3
import tempfile
import unittest
import xml.etree.ElementTree as ET

from food_oracle import OPERATION, read_food_intents, validated_food_ledger
from gamedb_oracle import compare_mainline, expected_mainline
from integration_b_local import check_food_receipts
from quest_food_source import food_rules

# SHA config server worker đã nạp (dòng gameplay=ON game_sha= của ca dat-137).
GAME_SHA = '187e5df94b6029542c6d3b88886ec54cb5cc055fcb1264abf8e46fba4fce9312'


class FoodTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.bundle = Path(self.tmp.name)
        self.config = self.bundle/'resources/Config/Config'
        for name in ('KT_Item/Other', 'KT_Skill', 'KT_Map', 'KT_Task', 'KT_Setting', 'KT_Monster', 'KT_Drop'):
            (self.config/name).mkdir(parents=True)
        self.medicine = self.config/'KT_Item/Other/medicine.xml'
        root = ET.Element('ArrayOfItemData')
        for item, buff, props in ((128, 100020, ('lifegrow_v', 'managrow_v')),
                                  (129, 100030, ('lifegrow_v',)), (122, 100023, ('lifepotion_v',))):
            entry = ET.SubElement(root, 'ItemData', ItemID=str(item), Genre='17', DetailType='3',
                                  BuffID=str(buff), ScriptID='-1', DeductOnUse='true', ReqLevel='0')
            for index, prop in enumerate(props, 1):
                ET.SubElement(entry, 'MedicineProp', MagicName=prop, Value='15', Time='32400', Index=str(index))
        ET.ElementTree(root).write(self.medicine)
        root = ET.Element('Skills')
        for id_ in (100020, 100030, 100023):
            ET.SubElement(root, 'Skill', ID=str(id_), Type='0', TargetType='self', Properties='empty',
                          IsDamageSkill='false', IsExpSkill='false', IsArua='false', IsUseRage='false',
                          StartSkillID='0', BulletSkillID='0', FinishSkillID='0', VanishSkillID='0', MaxSkillLevel='0')
        ET.ElementTree(root).write(self.config/'KT_Skill/SkillData.xml')
        root = ET.Element('PropertyDictionary')
        for id_, symbol in ((190, 'lifegrow_v'), (191, 'managrow_v')):
            ET.SubElement(root, 'Property', ID=str(id_), SymbolName=symbol, Name='magic_'+symbol, IsPercent='false')
        ET.ElementTree(root).write(self.config/'KT_Skill/PropertyDictionary.xml')
        (self.config/'KT_Map/MapConfig.xml').write_text('<Maps><Map ID="35" MapCode="hunt"/></Maps>')
        self.settings = self.bundle/'resources/Config/MapConfig/hunt/MapSetting.xml'
        self.settings.parent.mkdir(parents=True)
        self.settings.write_text('<Map><Item AllowUseItem="true" BanItems=""/></Map>')
        root = ET.Element('Tasks')
        for id_, prev, kind, reward in ((100, -1, 0, '128,4'), (101, 100, 1, '')):
            ET.SubElement(root, 'Task', ID=str(id_), PrevTask=str(prev), TaskClass='0',
                          TargetType=str(kind), TargetMapCode='35', TargetNPC='22', TargetNum='1',
                          Taskaward=reward, Experienceaward='0', Bac='0', BacKhoa='0', DongKhoa='0')
        ET.ElementTree(root).write(self.config/'KT_Task/SystemTasks.xml')
        (self.config/'KT_Setting/RoleLevelUpAttributes.xml').write_text(
            '<Levels><Attribute Level="1" ExpNeed="1000"/></Levels>')
        (self.config/'KT_Monster/Monsters.xml').write_text(
            '<Monsters><Monster ID="22" Level="1" Exp="50" DropID="0" MonsterType="0"/></Monsters>')
        for file in ('MapDropProfile.xml', 'DropBuild.xml', 'MonsterDropRate.xml'):
            (self.config/'KT_Drop'/file).write_text('<Root/>')
        self.before = {'role': 7, 'name': 'Pqa', 'level': 1, 'xp': 0, 'silver': 0, 'bound_silver': 0,
                       'main_task': 0, 'history': [], 'tasks': [], 'goods': [[1, 781, 1, 1, -1]]}
        self.rules = food_rules(self.bundle, [128], [35])
        self.row, self.context = self.receipt()

    def receipt(self, intent='food-1', before=4, generation=2):
        sha = GAME_SHA
        context = {'bot_id': 'bot', 'intent_id': intent,
                   'before_state': f'task=101;map=35;item=128;db=11;count-before={before};buff=100020;buff-level=1;food-source={sha}',
                   'world': 'qa', 'role_id': 7, 'lease_epoch': 1, 'connection_generation': generation}
        receipt = (f'server food task=101;map=35;xp=0;level=1;item=128;db=11;count-before={before};'
                   f'count-after={before-1};consumed=1;buff=100020;buff-level=1;buff-duration=1800000;own-buff=1;'
                   f'food-source={sha};bot-hex=626f74;world-hex=7161;role=7;lease=1;generation={generation}')
        return ('bot', intent, OPERATION, 'confirmed', receipt), context

    def ledger(self, rows=None, contexts=None, items=(128,), maps=(35,), game_sha=GAME_SHA):
        return validated_food_ledger(self.bundle, self.before, [100, 101],
                                     [self.row] if rows is None else rows,
                                     [self.context] if contexts is None else contexts, items, maps, game_sha)

    def expected(self, rows=None, contexts=None):
        return expected_mainline(self.bundle, self.before, [100, 101], {101: 1}, '',
                                 receipts=[self.row] if rows is None else rows,
                                 food_intents=[self.context] if contexts is None else contexts,
                                 food_items=[128], food_maps=[35], game_sha=GAME_SHA)

    def mutate_xml(self, file, callback):
        tree = ET.parse(file); callback(tree.getroot()); tree.write(file)

    def test_explicit_source_selection_and_complete_buff_set(self):
        self.assertEqual(self.rules['buffs'], [100020, 100030])
        self.assertEqual([x['item'] for x in self.rules['items']], [128])
        rule = self.rules['items'][0]
        self.assertEqual((rule['buff_level'], rule['life_growth'], rule['mana_growth'],
                          rule['duration_ms'], rule['consumed']), (1, 15, 15, 1800000, 1))
        self.assertEqual(self.rules['permissions'], [{'map': 35, 'item': 128}])
        selected = food_rules(self.bundle, [129], [35])
        self.assertEqual(selected['items'][0]['buff'], 100030)
        self.assertEqual(selected['items'][0]['mana_growth'], 0)
        for items, maps in (([], [35]), ([128, 128], [35]), ([122], [35]), ([999], [35]), ([128], []), ([128], [35, 35])):
            with self.subTest(items=items, maps=maps), self.assertRaises(RuntimeError):
                food_rules(self.bundle, items, maps)

    def test_source_changes_fail_closed(self):
        originals = {p: p.read_bytes() for p in (self.medicine, self.settings,
                     self.config/'KT_Skill/PropertyDictionary.xml', self.config/'KT_Skill/SkillData.xml')}
        cases = [(self.medicine, lambda r: r[0].set('DeductOnUse', 'false')),
                 (self.medicine, lambda r: r[0].set('ScriptID', '123')),
                 (self.medicine, lambda r: r[0][0].set('Time', '2147484')),
                 (self.medicine, lambda r: r[0][1].set('Time', '32401')),
                 (self.medicine, lambda r: r[0][1].set('MagicName', 'unknown')),
                 (self.medicine, lambda r: r.append(deepcopy(r[0]))),
                 (self.settings, lambda r: r[0].set('AllowUseItem', 'false')),
                 (self.settings, lambda r: r[0].set('BanItems', '128')),
                 (self.config/'KT_Skill/PropertyDictionary.xml', lambda r: r[0].set('ID', '999')),
                 (self.config/'KT_Skill/SkillData.xml', lambda r: r[0].set('IsDamageSkill', 'true'))]
        for file, mutate in cases:
            with self.subTest(file=file, mutation=mutate):
                self.mutate_xml(file, mutate)
                with self.assertRaises(RuntimeError): food_rules(self.bundle, [128], [35])
                file.write_bytes(originals[file])

    def test_receipts_bind_worker_game_sha(self):
        # food-source= là SHA config server worker đã nạp: lượt khác config (SHA khác) không đối chiếu được.
        with self.assertRaisesRegex(RuntimeError, 'intent/source'): self.ledger(game_sha='a' * 64)
        with self.assertRaisesRegex(RuntimeError, 'game_sha'): self.ledger(game_sha=None)
        # Định dạng cũ (server hunt-food, trước khi dời module) không còn được đọc.
        old = self.row[4].replace('server food ', 'server hunt-food ')
        with self.assertRaisesRegex(RuntimeError, 'format'): self.ledger([(*self.row[:4], old)])
        # Biên nhận đối chiếu túi sau khi server ghi lại túi không có bằng chứng buff.
        reconciled = ('server food reconciled=bag;why=inventory reload during pending food use;task=101;map=35;level=1;'
                      f'item=128;db=11;count-before=4;buff=100020;buff-level=1;food-source={GAME_SHA};count-after=3;consumed=1')
        with self.assertRaisesRegex(RuntimeError, 'own-buff'): self.ledger([(*self.row[:4], reconciled)])

    def test_durable_food_consumption_is_independent_of_final_db(self):
        self.assertEqual(self.ledger()['consumed'], {128: 1})
        expected = self.expected()
        self.assertEqual(expected['bag'], {128: 3, 781: 1})
        actual = deepcopy(self.before)
        actual.update(main_task=101, xp=50, history=[[100, 1, 0], [101, 1, 0]],
                      tasks=[[1, 100, 0, 0, 1], [2, 101, 1, 0, 1]], goods=[[1, 781, 1, 1, -1], [11, 128, 3, 1, -1]])
        compare_mainline(expected, actual)
        for count in (2, 4):
            actual['goods'][1][2] = count
            with self.assertRaisesRegex(RuntimeError, 'bag mismatch'): compare_mainline(expected, actual)
        second, context = self.receipt('food-2', 3, 3)
        self.assertEqual(self.expected([self.row, second], [self.context, context])['bag'][128], 2)
        impossible, context = self.receipt(before=5)
        with self.assertRaisesRegex(RuntimeError, 'available inventory'): self.expected([impossible], [context])

    def test_no_food_keeps_prior_expected_behavior_without_food_sources(self):
        self.medicine.unlink()
        expected = expected_mainline(self.bundle, self.before, [100, 101], {101: 1}, '')
        self.assertEqual(expected['bag'][128], 4)
        self.assertNotIn('food_consumption', expected)

    def test_duplicate_stale_foreign_or_incomplete_receipts_fail(self):
        bad_receipts = [('buff=100020;', 'buff=100030;'), ('buff-level=1;', 'buff-level=2;'),
                        ('own-buff=1;', 'own-buff=0;'), ('count-after=3;', 'count-after=2;'),
                        ('consumed=1;', 'consumed=2;'), ('buff-duration=1800000;', 'buff-duration=0;'),
                        ('buff-duration=1800000;', 'buff-duration=1800001;'),
                        ('generation=2', 'generation=1'), ('role=7;', 'role=8;'),
                        ('world-hex=7161;', 'world-hex=7162;'), ('bot-hex=626f74;', 'bot-hex=626f75;'),
                        ('db=11;', 'db=12;'), ('task=101;', 'task=100;'), ('map=35;', 'map=6;')]
        for old, new in bad_receipts:
            with self.subTest(field=old), self.assertRaises(RuntimeError):
                self.ledger([(*self.row[:4], self.row[4].replace(old, new))])
        for status in ('pending', 'indeterminate', 'rejected'):
            with self.subTest(status=status), self.assertRaises(RuntimeError):
                self.ledger([(*self.row[:3], status, self.row[4])])
        for rows, contexts in (([self.row, self.row], [self.context]),
                               ([self.row], [self.context, self.context]), ([self.row], []),
                               ([], [self.context])):
            with self.assertRaises(RuntimeError): self.ledger(rows, contexts)
        duplicate, context = self.receipt('another-intent')
        with self.assertRaisesRegex(RuntimeError, 'stale food bag'): self.ledger([self.row, duplicate], [self.context, context])
        stale, context = self.receipt('stale-intent', 3, 1)
        with self.assertRaisesRegex(RuntimeError, 'backwards'): self.ledger([self.row, stale], [self.context, context])
        changed = deepcopy(self.context); changed['before_state'] = changed['before_state'].replace('db=11;', 'db=12;')
        with self.assertRaises(RuntimeError): self.ledger(contexts=[changed])
        with self.assertRaisesRegex(RuntimeError, 'without explicit'): self.ledger(items=(), maps=())

    def test_full_creation_duration_required(self):
        self.assertEqual(self.ledger()['uses'][0]['buff_duration'], 1800000)
        for duration in (1, 900000, 1799999):
            receipt = self.row[4].replace('buff-duration=1800000;', f'buff-duration={duration};')
            with self.subTest(duration=duration), self.assertRaisesRegex(RuntimeError, 'source'):
                self.ledger([(*self.row[:4], receipt)])

    def test_authority_join_and_missing_authority_fail_closed(self):
        with sqlite3.connect(':memory:') as sql:
            sql.execute('CREATE TABLE intents(bot_id,intent_id,operation,before_state)')
            sql.execute('CREATE TABLE gameplay_intent_authority(bot_id,intent_id,world,role_id,lease_epoch,connection_generation)')
            sql.execute('INSERT INTO intents VALUES(?,?,?,?)', (*self.row[:3], self.context['before_state']))
            missing = read_food_intents(sql)
            with self.assertRaisesRegex(RuntimeError, 'authority'): self.ledger(contexts=missing)
            sql.execute('INSERT INTO gameplay_intent_authority VALUES(?,?,?,?,?,?)', ('bot', 'food-1', 'qa', 7, 1, 2))
            actual = read_food_intents(sql)
            self.assertEqual(actual, [self.context])
            self.assertEqual(self.ledger(contexts=actual)['confirmed_uses'], 1)

    def test_harness_requires_exercised_food_and_preserves_failure(self):
        with self.assertRaisesRegex(RuntimeError, 'did not exercise'):
            check_food_receipts(self.bundle, self.before, [100, 101], [], [], [128], [35], self.bundle, GAME_SHA)
        failure = json.loads((self.bundle/'food-oracle-fail.json').read_text())
        self.assertEqual(failure['result'], 'FAIL')
        self.assertFalse(failure['full_e2e_pass'])
        proof = check_food_receipts(self.bundle, self.before, [100, 101], [self.row], [self.context],
                                    [128], [35], self.bundle, GAME_SHA)
        self.assertEqual(proof['confirmed_uses'], 1)
        self.assertEqual(json.loads((self.bundle/'food-journal-check.json').read_text())['result'], 'JOURNAL_VALIDATED')
        self.medicine.unlink()
        with self.assertRaises(OSError):
            check_food_receipts(self.bundle, self.before, [100, 101], [self.row], [self.context],
                                [128], [35], self.bundle, GAME_SHA)
        self.assertEqual(json.loads((self.bundle/'food-oracle-fail.json').read_text())['result'], 'FAIL')


if __name__ == '__main__':
    unittest.main()
