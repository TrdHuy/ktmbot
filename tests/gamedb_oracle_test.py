"""Fixture-only tests of the independent GameDB expected-state comparator."""
from copy import deepcopy
from pathlib import Path
import tempfile
import json
import struct
import zlib
import unittest
import xml.etree.ElementTree as ET
from gamedb_oracle import expected_mainline, compare_mainline, GameDBOracle, solo_monster_exp, hunt_kill_counts
from monster_drop_oracle import read_role_money_events
import quest_objective_source
from quest_objective_source import craft_rules, craft_table, faction_rule, faction_table
from wire_money_audit import FrameAudit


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

    def test_checkpoint_start_is_explicit_and_exact(self):
        before={**self.before,'seeded':True,'xp':500,'bound_silver':100,'main_task':100,'history':[[100,1,0]],
                'tasks':[[10,100,1,0,1],[11,101,0,0,0]],'goods':[[1,781,1,1,-1],[2,296,1,1,-1]]}
        expect=expected_mainline(self.bundle,before,[101,102])
        self.assertEqual(expect['checkpoint_prefix'],[100])
        compare_mainline(expect,self.actual)
        lost=deepcopy(self.actual);lost['history'].pop(0)
        with self.assertRaises(RuntimeError):compare_mainline(expect,lost)
        for change in (dict(seeded=False),dict(history=[]),dict(history=[[100,2,0]]),dict(main_task=101),
                       dict(tasks=[[11,101,1,0,0]]),dict(tasks=[[11,102,0,0,0]])):
            with self.subTest(change=change),self.assertRaises(RuntimeError):
                expected_mainline(self.bundle,{**before,**change},[101,102])
        with self.assertRaises(RuntimeError):expected_mainline(self.bundle,{**self.before,'seeded':True},[100,101])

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
        drops=config/'KT_Drop'; drops.mkdir()
        (drops/'MapDropProfile.xml').write_text('<ArrayOfMapDropInfo><MapDropInfo MonsterID="2201" DropProfile="p"/><MapDropInfo MonsterID="2201" DropProfile="ignored"/></ArrayOfMapDropInfo>')
        (drops/'DropBuild.xml').write_text('<ArrayOfDropProfile><DropProfile DropProfileID="p" BindMoney="30" Money="0" ItemID="0" Rate="50"/><DropProfile DropProfileID="p" BindMoney="0" Money="0" ItemID="123" Rate="50"/></ArrayOfDropProfile>')
        (drops/'MonsterDropRate.xml').write_text('<MonsterDropRate/>')
        event=lambda amount,after,reason,role=7: f'2026-12-19 00:00:00\t1\t1\t1\tqa-account\t{role}\t0\t1\t0\t{amount}\t{after}\t{reason}\n'
        baseline=event(100,100,'task')+event(1000,1100,'task')+event(150,1250,'task')
        grant=event(30,1280,'MONSTERDROP | 2201')
        ledger=baseline+grant
        with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,chain,counts)
        expected=expected_mainline(self.bundle,self.before,chain,counts,ledger)
        self.assertEqual(expected['bound_silver'],1280)
        self.assertEqual(expected['monster_money']['bound_granted'],30)
        self.assertEqual(expected['monster_money']['rules'][2201]['bound_per_grant'],30)
        zero=expected_mainline(self.bundle,self.before,chain,counts,baseline)
        self.assertEqual(zero['bound_silver'],1250)
        for wrong in (baseline+grant+grant, baseline+event(31,1281,'MONSTERDROP | 2201'),
                      baseline+event(30,1280,'MONSTERDROP | 9999'),baseline+event(30,1280,'MONSTERDROP | 2201',8),
                      baseline+event(30,1281,'MONSTERDROP | 2201'), grant,
                      ledger+event(30,1310,'MONSTERDROP | 2201')+event(30,1340,'MONSTERDROP | 2201')+event(30,1370,'MONSTERDROP | 2201')):
            with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,chain,counts,wrong)
        # Independent expected values cannot absorb a mutated persisted wallet.
        actual=deepcopy(self.actual); actual.update(main_task=103,xp=950,bound_silver=1280)
        actual['history'].append([103,1,0]); actual['tasks'].append([13,103,2,0,1])
        compare_mainline(expected,actual)
        actual['bound_silver']+=30
        with self.assertRaises(RuntimeError):compare_mainline(expected,actual)
        # Real server reader isolates role, does not read an unrelated grant.
        d=self.bundle/'Events/Year_2026/Month_12/19'; d.mkdir(parents=True)
        (d/'MoneyEvent.log').write_text(ledger+event(30,30,'MONSTERDROP | 2201',8))
        self.assertEqual(read_role_money_events(self.bundle/'Events',7),ledger)
        # Independent QA wire capture: three kills and one nonlethal hit;
        # exactly one configured grant occurs before the next action.
        events=[]
        def emit(kind,**kwargs):events.append({'seq':len(events)+1,'conn':1,'kind':kind,**kwargs})
        emit('open');emit('C',cmd=50004);emit('S',cmd=138,hex=b'7:0:1250'.hex())
        for actor in (101,102,102,103):
            emit('C',cmd=45009,hex=bytes([8,1,24,actor]).hex())
            if actor==101:emit('S',cmd=138,hex=b'7:0:1280'.hex())
        emit('close')
        capture=lambda rows: ''.join(json.dumps(e)+'\n' for e in rows)
        wire=expected_mainline(self.bundle,self.before,chain,counts,wire_capture=capture(events),receipts=rows)
        self.assertEqual(wire['bound_silver'],1280)
        self.assertEqual(wire['monster_money']['grants'][0]['intent'],'1')
        with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,chain,counts,wire_capture=capture(events[:-1]),receipts=rows)
        for mutate in (lambda e:e[4].update(hex=b'7:0:1281'.hex()),
                       lambda e:e[3].update(hex=bytes([8,1,24,111]).hex()),
                       lambda e:e[4].update(hex=b'8:0:1280'.hex()),
                       lambda e:e[4].update(seq=99)):
            bad=deepcopy(events);mutate(bad)
            with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,chain,counts,wire_capture=capture(bad),receipts=rows)

        self.assertEqual(expected['xp'],950) # 700 + 3*50 + 100, not final DB value
        self.assertEqual(expected['kill_counts'],counts)
        with self.assertRaises(RuntimeError):hunt_kill_counts(self.bundle,chain,rows+[rows[-1]])
        with self.assertRaises(RuntimeError):hunt_kill_counts(self.bundle,chain,[r(5,103,0,0,1)])
        with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,chain,{103:1})

    def test_wire_frame_fragmentation_and_no_secrets(self):
        def client(cmd,payload):
            tail=struct.pack('<I',123)+payload
            frame=struct.pack('<IH',len(tail)+3,cmd)+bytes([(zlib.crc32(tail)%255)^(cmd%255)])+tail
            return bytes(b^0x8c for b in frame)
        a=FrameAudit(True);data=client(100,b'secret-auth')+client(45009,b'\x08\x01\x18\x05')
        self.assertEqual(list(a.feed(data[:3])),[])
        self.assertEqual(list(a.feed(data[3:])),[(100,None),(45009,'08011805')])
        b=FrameAudit(False);payload=b'7:0:30';frame=struct.pack('<IH',len(payload)+2,138)+payload
        self.assertEqual(list(b.feed(frame[:6])),[])
        self.assertEqual(list(b.feed(frame[6:])),[(138,payload.hex())])
        broken=bytearray(client(45009,b'\x08\x01'));broken[-1]^=1
        with self.assertRaises(RuntimeError):list(FrameAudit(True).feed(broken))

    def add_tasks(self,*rows):
        p=self.bundle/'resources/Config/Config/KT_Task/SystemTasks.xml';root=ET.parse(p).getroot()
        for row in rows:
            ET.SubElement(root,'Task',{'TaskClass':'0','TargetNum':'1','Taskaward':'','Experienceaward':'10','Bac':'0','BacKhoa':'0','DongKhoa':'0',**row})
        ET.ElementTree(root).write(p)

    LIFE='''<LifeSkill><TotalSkill ID="1" Gene="1" Belong="1"/><TotalSkill ID="6" Gene="0" Belong="6"/>
<TotalRecipe ID="1286" Belong="1" SkillLevel="1" Cost="0" MakeTime="27"><ListProduceOut Rate="100" ItemTemplateID="2385"/><ListStuffRequest Number="1" ItemTemplateID="3141"/></TotalRecipe>
<TotalRecipe ID="1291" Belong="6" SkillLevel="1" Cost="0" MakeTime="54"><ListProduceOut Rate="100" ItemTemplateID="3787"/><ListStuffRequest Number="1" ItemTemplateID="2385"/></TotalRecipe></LifeSkill>'''

    def test_craft_spends_material_and_keeps_product(self):
        self.add_tasks({'ID':'103','PrevTask':'102','TargetType':'10','PropsName':'2385'},
                       {'ID':'104','PrevTask':'103','TargetType':'10','PropsName':'3787'})
        path=self.bundle/'resources/Config/Config/KT_Item/LifeSkill.xml';path.parent.mkdir()
        path.write_text(self.LIFE)
        self.assertEqual(expected_mainline(self.bundle,self.before,[100,101,102,103])['bag'],{781:1,2385:1})
        self.assertEqual(expected_mainline(self.bundle,self.before,[100,101,102,103,104])['bag'],{781:1,3787:1})
        rules=craft_rules(self.bundle,[{'TargetType':'10','PropsName':'2385'},{'TargetType':'0','PropsName':'3787'}])
        self.assertEqual(craft_table(rules),f'2385 1286 1 1 1 0 3141 1 1500 {rules[2385]["sha"]}\n')
        # A copy already in the bag satisfies the server without crafting.
        have={**self.before,'goods':self.before['goods']+[[2,2385,1,1,-1]]}
        self.assertEqual(expected_mainline(self.bundle,have,[100,101,102,103])['bag'],{781:1,2385:1,3141:1})
        for change in (('Rate="100" ItemTemplateID="2385"','Rate="50" ItemTemplateID="2385"'),('Cost="0" MakeTime="27"','Cost="5" MakeTime="27"'),
                       ('ItemTemplateID="3141"','ItemTemplateID="9999"'),('ItemTemplateID="3787"','ItemTemplateID="2385"')):
            with self.subTest(change=change),self.assertRaises(RuntimeError):
                path.write_text(self.LIFE.replace(*change))
                expected_mainline(self.bundle,self.before,[100,101,102,103])

    def faction_fixture(self):
        root=self.bundle/'resources';config=root/'Config/Config';lua=root/'LuaScripts'
        for d in ('KT_Map','KT_Faction'):(config/d).mkdir()
        lua.mkdir()
        (config/'KT_Map/MapConfig.xml').write_text('<Maps><Map ID="6" MapCode="home"/><Map ID="22" MapCode="tv"/></Maps>')
        (config/'KT_Faction/Faction.xml').write_text('<Factions><Faction ID="2" Gender="-1"/></Factions>')
        (lua/'ScriptIndex.xml').write_text('<Scripts>'+''.join(f'<Script ID="{i}" Dir="{n}.lua"/>' for i,n in ((63,'envoy'),(152,'master'),(64,'porter')))+'</Scripts>')
        (lua/'ScriptGlobal.lua').write_text('''Global_NameMapItemPhaiID={
\t[22] = {
\t\tID = 22, Name = "TV", PosX = 1, PosY = 1 ,FactionID  =2 ,secret1 = 3
\t},
}
Global_NameMapPhaiID={
\t[22] = {
\t\tID = 22, Name = "TV", PosX = 4114, PosY = 3372
\t},
}
Global_NameMapThonID={
\t[6] = {
\t\tID = 6, Name = "Thach Co ", PosX =5880, PosY = 861
\t},
}
''')
        (lua/'envoy.lua').write_text('dialog:AddSelection(22, "Go TV")\ndialog:AddSelection(2, "Leave")\nGlobal_NameMapPhaiID[selectionID]')
        (lua/'master.lua').write_text('master');(lua/'porter.lua').write_text('porter')
        for code,npcs in (('home',((3501,63),(6786,0))),('tv',((3506,152),(2532,64)))):
            (root/'Config/MapConfig'/code).mkdir(parents=True)
            (root/'Config/MapConfig'/code/'npcs.xml').write_text('<M>'+''.join(f'<NPC Code="{c}" ScriptID="{s}"/>' for c,s in npcs)+'</M>')
        cs=self.bundle/'gs/GameServer/KiemThe/Core/Item/ItemManager.cs';cs.parent.mkdir(parents=True)
        cs.write_text('''public static void AddFactionItem(KPlayer client, int FactionJoin) { switch (FactionJoin) {
case 1: { ItemManager.CreateItem(pool.X, client, 10031, 1, 0); ItemManager.CreateItem(pool.X, client, 10041, 1, 0); break; }
case 2: { ItemManager.CreateItem(pool.X, client, 10061, 1, 0); ItemManager.CreateItem(pool.X, client, 10051, 1, 0); break; } } }''')
        old=quest_objective_source.REVIEWED_MASTER,quest_objective_source.REVIEWED_PORTER
        def restore():quest_objective_source.REVIEWED_MASTER,quest_objective_source.REVIEWED_PORTER=old
        self.addCleanup(restore)
        quest_objective_source.REVIEWED_MASTER=quest_objective_source.digest(lua/'master.lua')
        quest_objective_source.REVIEWED_PORTER=quest_objective_source.digest(lua/'porter.lua')
        return {'server_source':self.bundle/'gs','faction':2,'home':6}

    def test_faction_route_and_gifts_come_from_source(self):
        options=self.faction_fixture()
        rule=faction_rule(self.bundle,**options)
        self.assertEqual(faction_table(rule),'2 -1 5 6 3501 -22 "Go TV" 22 4114 3372 3506 -1 "Sư Phụ, xin nhận của đệ tử một lạy" '
            f'2532 -102 "Tân Thủ Thôn" -6 "Thach Co " 6 5880 861 {rule["sha"]} 336 3 10061 1 10051 1\n')
        self.add_tasks({'ID':'103','PrevTask':'102','TargetType':'9','Taskaward':'128,5,1','Bac':'500'})
        chain=[100,101,102,103]
        expected=expected_mainline(self.bundle,self.before,chain,faction_options=options)
        self.assertEqual(expected['bag'],{781:1,3141:1,336:3,10061:1,10051:1,128:5})
        self.assertEqual(expected['silver'],500)
        with self.assertRaises(RuntimeError):expected_mainline(self.bundle,self.before,chain)
        with self.assertRaises(RuntimeError):faction_rule(self.bundle,**{**options,'faction':3})
        (self.bundle/'resources/LuaScripts/master.lua').write_text('changed')
        with self.assertRaises(RuntimeError):faction_rule(self.bundle,**options)

    def test_destination_group_limits_expected_maps(self):
        self.add_tasks({'ID':'103','PrevTask':'102','TargetType':'0','DestNPC':'3584','DestMapCode':'-6'})
        config=self.bundle/'resources/Config/Config'
        (config/'KT_Map').mkdir();(config/'KT_AutoPath').mkdir()
        (config/'KT_AutoPath/AutoPath.xml').write_text('<AutoPath><MapGroup><Group ID="-4" MapList="35"/><Group ID="-6" MapList="43"/></MapGroup></AutoPath>')
        (config/'KT_Map/MapConfig.xml').write_text('<Maps><Map ID="35" MapCode="a"/><Map ID="43" MapCode="b"/></Maps>')
        for code in 'ab':
            folder=self.bundle/'resources/Config/MapConfig'/code;folder.mkdir(parents=True)
            (folder/'npcs.xml').write_text('<M><NPC Code="3584" X="4720" Y="2431"/></M>')
        self.assertEqual(expected_mainline(self.bundle,self.before,[100,101,102,103])['destination_npcs'],[[43,4720,2431]])

    def test_reject_sql_write_before_process_spawn(self):
        # Construct without connecting: mutation must be rejected before mysql.
        o=GameDBOracle.__new__(GameDBOracle)
        for sql in ('UPDATE t_roles SET level=99','DELETE FROM t_goods','SELECT 1; DELETE FROM t_goods'):
            with self.assertRaises(RuntimeError):o._query(sql)

if __name__=='__main__':unittest.main()
