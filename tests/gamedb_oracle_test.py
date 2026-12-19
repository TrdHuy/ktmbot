"""Fixture-only tests of the independent GameDB expected-state comparator."""
from copy import deepcopy
from pathlib import Path
import tempfile
import unittest
import xml.etree.ElementTree as ET
from gamedb_oracle import expected_mainline, compare_mainline, GameDBOracle, solo_monster_exp, hunt_kill_counts


class OracleTest(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.bundle=Path(self.tmp.name)
        config=self.bundle/'resources/Config/Config'
        (config/'KT_Task').mkdir(parents=True)
        (config/'KT_Setting').mkdir()
        root=ET.Element('Tasks')
        for id,kind,prev,props,num,reward,experience,bound in [
            (100,0,-1,'',0,'296,1',500,100),
            (101,4,100,'296',1,'2596,1',500,1000),
            (102,5,101,'2596',1,'3141,1',700,150)]:
            ET.SubElement(root,'Task',ID=str(id),TaskClass='0',PrevTask=str(prev),TargetType=str(kind),
                          PropsName=props,TargetNum=str(num),Taskaward=reward,Experienceaward=str(experience),
                          Bac='0',BacKhoa=str(bound),DongKhoa='0')
        ET.ElementTree(root).write(config/'KT_Task/SystemTasks.xml')
        root=ET.Element('RoleLevelUpAttributes')
        for level,need in [(1,1000),(2,2000)]:
            ET.SubElement(root,'Attribute',Level=str(level),ExpNeed=str(need))
        ET.ElementTree(root).write(config/'KT_Setting/RoleLevelUpAttributes.xml')
        self.before={'role':7,'name':'Pqa','level':1,'xp':0,'silver':0,'bound_silver':0,'main_task':0,
                     'history':[],'tasks':[[10,100,0,0,0]],'goods':[[1,781,1,1,-1]]}
        self.expect=expected_mainline(self.bundle,self.before,[100,101,102])
        self.actual={'role':7,'name':'Pqa','level':2,'xp':700,'silver':0,'bound_silver':1250,'main_task':102,
                     'history':[[100,1,0],[101,1,0],[102,1,0]],'tasks':[[10,100,1,0,1],[11,101,1,0,1],[12,102,1,0,1]],
                     'goods':[[1,781,1,1,-1],[4,3141,1,1,-1]]}

    def test_expected_rewards(self):
        self.assertEqual(self.expect['bag'],{781:1,3141:1})
        compare_mainline(self.expect,self.actual)

    def test_reject_corruption(self):
        for change in (
            lambda a: a.update(xp=701),
            lambda a: a.update(bound_silver=1249),
            lambda a: a.update(role=8),
            lambda a: a.update(main_task=101),
            lambda a: a['history'][0].__setitem__(1,2),
            lambda a: a['tasks'][0].__setitem__(4,0),
            lambda a: a['goods'].append([9,296,1,1,-1]),
        ):
            with self.subTest(change=change):
                state=deepcopy(self.actual);change(state)
                with self.assertRaises(RuntimeError):compare_mainline(self.expect,state)

    def test_destination_assertion(self):
        exp=deepcopy(self.expect);exp['destination_npcs']=[[35,780,2613]]
        state=deepcopy(self.actual);state['position']='35:1:780:2613'
        compare_mainline(exp,state)
        for position in ('6:1:780:2613','35:1:2000:2613','invalid'):
            state['position']=position
            with self.assertRaises(RuntimeError):compare_mainline(exp,state)

    def test_reject_seeded_baseline(self):
        self.before['xp']=1
        with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,[100])

    def test_solo_monster_exp_source_formula(self):
        for base,player,monster,want in [(0,5,5,50),(0,9,9,100),(100,5,20,1),
            (100,5,15,40),(100,15,5,80),(100,40,5,40),(100,100,5,1),(100,100,95,100)]:
            self.assertEqual(solo_monster_exp(base,player,monster),want)

    def test_hunt_expected_from_receipts_not_db_xp(self):
        config=self.bundle/'resources/Config/Config'
        p=config/'KT_Task/SystemTasks.xml'; root=ET.parse(p).getroot()
        ET.SubElement(root,'Task',ID='103',TaskClass='0',PrevTask='102',TargetType='2',TargetNPC='2201',
            PropsName='2915',TargetNum='2',Taskaward='',Experienceaward='100',Bac='0',BacKhoa='0',DongKhoa='0')
        ET.ElementTree(root).write(p)
        (config/'KT_Monster').mkdir(); monsters=ET.Element('Monsters')
        ET.SubElement(monsters,'Monster',ID='2201',Level='5',Exp='0',MonsterType='0',DropID='0')
        ET.ElementTree(monsters).write(config/'KT_Monster/Monsters.xml')
        chain=[100,101,102,103]
        with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,chain)
        r=lambda i,actor,hp,amount,kind: ('bot',str(i),'b1.combat.cast','confirmed',
            f'server hunt-cast task=103;map=35;xp=700;level=2;monster=2201;actor={actor};hp-before=20;hp-after={hp};damage={amount};hit-kind={kind}')
        rows=[r(1,101,0,20,4),r(2,102,5,15,4),r(3,102,0,5,4),r(4,103,0,20,4)]
        counts=hunt_kill_counts(self.bundle,chain,rows)
        self.assertEqual(counts,{103:3})
        expected=expected_mainline(self.bundle,self.before,chain,counts)
        self.assertEqual(expected['xp'],950) # 700 + 3*50 + 100, not final DB value
        self.assertEqual(expected['kill_counts'],counts)
        with self.assertRaises(RuntimeError):hunt_kill_counts(self.bundle,chain,rows+[rows[-1]])
        with self.assertRaises(RuntimeError):hunt_kill_counts(self.bundle,chain,[r(5,103,0,0,1)])
        with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,chain,{103:1})

    def test_reject_sql_write_before_process_spawn(self):
        # Construct without connecting: mutation must be rejected before mysql.
        o=GameDBOracle.__new__(GameDBOracle)
        for sql in ('UPDATE t_roles SET level=99','DELETE FROM t_goods','SELECT 1; DELETE FROM t_goods'):
            with self.assertRaises(RuntimeError):o._query(sql)

if __name__=='__main__':unittest.main()
