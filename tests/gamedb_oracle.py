"""Independent read-only GameDB test oracle for isolated local QA.

This module is used exclusively by the Python test harness. Worker/Manager
receive neither the credentials nor any observations from this oracle. Use a
fresh QA database and a dedicated loopback account with table-level SELECT.
The schema is the pinned GameDB `game-schema.sql`; fail closed on drift.
"""
from collections import Counter
from pathlib import Path
import hashlib
import json
import math
import os
import re
import stat
import subprocess
import time
import xml.etree.ElementTree as ET
from quest_shop_source import rules_for

TABLES = ('t_roles', 't_tasks', 't_taskslog', 't_goods')


def require(value, message):
    if not value:
        raise RuntimeError(message)


def sha(path):
    with Path(path).open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


class GameDBOracle:
    def __init__(self, bundle, config):
        self.bundle = Path(bundle).resolve()
        config = Path(config)
        st = config.stat()
        require(stat.S_ISREG(st.st_mode) and not st.st_mode & 0o077,
                'oracle config must be a private regular file (0600)')
        cfg = json.loads(config.read_text())
        require(cfg.get('host') == '127.0.0.1' and cfg.get('database') == 'ktgamedb',
                'oracle is restricted to loopback QA GameDB')
        require(cfg.get('user') == 'ktm_qa_oracle' and isinstance(cfg.get('port'), int)
                and 1 <= cfg['port'] <= 65535, 'dedicated QA oracle account required')
        pw = cfg.get('password')
        require(isinstance(pw, str) and len(pw) >= 16, 'invalid QA oracle password')
        self.command = ['bash', str(self.bundle/'mysql-tool.sh'), 'mysql', '--protocol=TCP',
                        '-h127.0.0.1', f"-P{cfg['port']}", '-uktm_qa_oracle',
                        '--batch', '--raw', '--skip-column-names', '--default-character-set=utf8mb4',
                        '--connect-timeout=3', 'ktgamedb']
        self.env = dict(os.environ, MYSQL_PWD=pw)
        # No general-purpose SQL API is exposed to the test scenarios. Verify
        # effective account and privileges before any gameplay query. Do not
        # probe write access by attempting a mutation, even in QA.
        current = self._query('SELECT CURRENT_USER(), DATABASE()')
        require(current == [['ktm_qa_oracle@127.0.0.1', 'ktgamedb']], 'wrong DB identity')
        grants = self._query('SHOW GRANTS FOR CURRENT_USER()')
        seen = set()
        for row in grants:
            require(len(row) == 1, 'unexpected grant format')
            grant = row[0]
            require('WITH GRANT OPTION' not in grant.upper(), 'oracle has delegation privilege')
            if re.fullmatch(r"GRANT USAGE ON \*\.\* TO `ktm_qa_oracle`@`127\.0\.0\.1`", grant, re.I):
                continue
            match = re.fullmatch(r"GRANT SELECT ON `ktgamedb`\.`(\w+)` TO `ktm_qa_oracle`@`127\.0\.0\.1`", grant, re.I)
            require(match and match[1] in TABLES, 'oracle grants exceed allowed SELECT tables')
            seen.add(match[1])
        require(seen == set(TABLES), 'missing oracle SELECT grants')

    def _query(self, sql):
        require(sql.startswith(('SELECT ', 'SHOW GRANTS ')) and ';' not in sql,
                'oracle accepts only single read statements')
        result = subprocess.run(self.command, input=sql+'\n', env=self.env,
                                capture_output=True, text=True, timeout=8)
        require(result.returncode == 0, 'read-only GameDB query failed')
        return [line.split('\t') for line in result.stdout.splitlines()]

    def snapshot(self, role, expected_name):
        require(type(role) is int and 0 < role <= 2147483647, 'invalid role ID')
        require(re.fullmatch(r'P[a-z0-9]+', expected_name), 'invalid QA role name')
        roles = self._query(f'SELECT rid,rname,level,experience,money1,money2,maintaskid,position,isdel '
                            f'FROM t_roles WHERE rid={role}')
        require(len(roles) == 1 and len(roles[0]) == 9, 'QA role missing or ambiguous')
        row = roles[0]
        require(int(row[0]) == role and row[1] == expected_name and row[8] == '0', 'QA role identity mismatch')
        history = self._query(f'SELECT taskid,count,COALESCE(taskclass,-1) FROM t_taskslog WHERE rid={role} ORDER BY taskid')
        active = self._query(f'SELECT Id,taskid,value1,value2,isdel FROM t_tasks WHERE rid={role} ORDER BY Id')
        goods = self._query(f'SELECT Id,goodsid,gcount,binding,isusing FROM t_goods WHERE rid={role} AND site=0 AND gcount>0 ORDER BY Id')
        return {'role':role,'name':row[1],'level':int(row[2]),'xp':int(row[3]),
                'silver':int(row[4]),'bound_silver':int(row[5]),'main_task':int(row[6]),'position':row[7],
                'history':[list(map(int,r)) for r in history],
                'tasks':[list(map(int,r)) for r in active], 'goods':[list(map(int,r)) for r in goods]}

    def stable_snapshot(self, role, name, *, timeout=20):
        # MyISAM tables do not provide an MVCC snapshot. Only take the final
        # sample after the worker has stopped; demand two identical reads.
        deadline=time.monotonic()+timeout
        previous=None
        while time.monotonic()<deadline:
            current=self.snapshot(role,name)
            if current==previous:
                return current
            previous=current
            time.sleep(.35)
        raise RuntimeError('GameDB snapshot did not stabilize')


def bag_counts(state):
    out=Counter()
    for db,item,count,binding,slot in state['goods']:
        require(db>0 and item>0 and count>0, 'invalid persisted bag item')
        out[item]+=count
    return out


def expected_mainline(bundle, before, chain):
    """Calculate expected persisted rewards independently of the C++ planner.

    Scope: deterministic mainline talk/quiz, reviewed item use, transfer and
    bound-silver purchase. Unsupported target/reward shapes cannot produce a DB PASS.
    """
    config=Path(bundle)/'resources/Config/Config'
    task_file=config/'KT_Task/SystemTasks.xml'
    levels_file=config/'KT_Setting/RoleLevelUpAttributes.xml'
    tasks={int(t.attrib['ID']):t.attrib for t in ET.parse(task_file).iter('Task')}
    thresholds={int(t.attrib['Level']):int(t.attrib['ExpNeed']) for t in ET.parse(levels_file).iter('Attribute')}
    require(chain and len(set(chain))==len(chain),'invalid expected quest chain')
    require(before['level']==1 and before['xp']==0 and not before['history'] and before['main_task']==0,
            'DB oracle requires an unseeded level-1 role')
    level,xp,silver,bound=before['level'],before['xp'],before['silver'],before['bound_silver']
    items=bag_counts(before)
    for i,taskid in enumerate(chain):
        t=tasks[taskid]
        require(int(t['TaskClass'])==0 and (i==0 or int(t['PrevTask'])==chain[i-1]),'unexpected mainline link')
        require(not t.get('OtherTaskaward') and not t.get('RandomTaskaward') and int(t.get('DongKhoa','0'))==0,
                'unsupported variable reward in oracle')
        kind=int(t['TargetType'])
        require(kind in (0,1,2,3,4,5,8),'unsupported target type in DB oracle')
        if kind in (1,2):
            # This oracle only supports quest monsters with zero natural EXP
            # and no normal drop table, whose quest goods are granted directly
            # then consumed at turn-in. Unknown farming rewards stay unsupported.
            catalog={int(m.attrib['ID']):m.attrib for m in ET.parse(config/'KT_Monster/Monsters.xml').iter('Monster')}
            monster=catalog.get(int(t['TargetNPC']))
            require(monster and monster.get('Exp')=='0' and monster.get('DropID')=='0' and monster.get('MonsterType')=='0',
                    'unsupported non-deterministic ordinary monster reward in oracle')
            if kind==2:
                item,count=int(t['PropsName']),int(t['TargetNum'])
                require(count>0 and items[item]==0,'quest drop objective requires no prior quest items')
                # Successful completion proves target count granted and consumed;
                # final bag must contain no surplus of that quest-only item.
        if kind==3:
            item,count=int(t['PropsName']),int(t['TargetNum'])
            needed=max(0,count-items[item])
            if needed:
                # Compute from actual source, not worker's quote or ACK.
                map_index=ET.parse(config/'KT_Map/MapConfig.xml').getroot()
                entry=[x for x in map_index if x.tag=='Map' and x.get('ID')=='6']
                require(len(entry)==1,'starter map metadata missing')
                folder=Path(bundle)/'resources/Config/MapConfig'/entry[0].attrib['MapCode']
                rules=rules_for(bundle,folder,6,[t]);require(len(rules)==1,'unsupported DB purchase expectation')
                cost=rules[0]['price']*needed;require(bound>=cost,'expected bound silver insufficient')
                bound-=cost;items[item]+=needed
        if kind in (4,5):
            item,count=int(t['PropsName']),int(t['TargetNum'])
            require(count>0 and items[item]>=count,'expected item unavailable before objective')
            items[item]-=count
        for entry in filter(None,t.get('Taskaward','').split('#')):
            v=entry.split(','); require(len(v)>=2,'invalid fixed reward')
            item,count=map(int,v[:2]);require(item>0 and count>0,'invalid reward values')
            items[item]+=count
        xp+=int(t['Experienceaward']);silver+=int(t['Bac']);bound+=int(t['BacKhoa'])
        while True:
            limit=thresholds.get(level,0);require(limit>0,'missing level threshold')
            if xp<limit:break
            xp-=limit;level+=1
    # Independent final-map/location assertion from the destination NPC source.
    positions=[]
    final=tasks[chain[-1]]
    maps_file=config/'KT_Map/MapConfig.xml'
    if int(final.get('DestNPC','-1'))>0:
        require(maps_file.is_file(),'missing destination NPC map config')
        for entry in ET.parse(maps_file).iter('Map'):
            map_id=int(entry.attrib['ID'])
            if int(final.get('DestMapCode','0'))>0 and map_id!=int(final['DestMapCode']):continue
            npc_file=Path(bundle)/'resources/Config/MapConfig'/entry.attrib['MapCode']/'npcs.xml'
            if not npc_file.is_file():continue
            for npc in ET.parse(npc_file).iter('NPC'):
                if int(npc.attrib['Code'])==int(final['DestNPC']):positions.append([map_id,int(npc.attrib['X']),int(npc.attrib['Y'])])
        require(positions,'final quest destination absent from verified map metadata')
    return {'role':before['role'],'name':before['name'],'level':level,'xp':xp,'silver':silver,
            'bound_silver':bound,'main_task':chain[-1],'chain':chain,'bag':dict(sorted((k,v) for k,v in items.items() if v)),
            'task_config_sha256':sha(task_file),'level_config_sha256':sha(levels_file),'destination_npcs':positions}


def compare_mainline(expected, actual):
    for key in ('role','name','level','xp','silver','bound_silver','main_task'):
        require(expected[key]==actual[key],f'GameDB {key} mismatch: expected={expected[key]} actual={actual[key]}')
    if expected.get('destination_npcs'):
        parts=actual.get('position','').split(':')
        require(len(parts)==4 and all(x.lstrip('-').isdigit() for x in parts),'invalid persisted position')
        m,_,x,y=map(int,parts)
        require(any(m==mid and math.hypot(x-nx,y-ny)<=240 for mid,nx,ny in expected['destination_npcs']),
                'persisted map/position not within QA arrival range of destination NPC')
    require(actual['history']==[[task,1,0] for task in sorted(expected['chain'])],
            'GameDB task history missing, duplicated, or unexpected completion')
    records=Counter(row[1] for row in actual['tasks'] if row[4]==1)
    require(all(records[t]==1 for t in expected['chain']) and not any(row[1] in expected['chain'] and row[4]==0 for row in actual['tasks']),
            'GameDB quest lifecycle mismatch')
    require(dict(bag_counts(actual))==expected['bag'],
            f'GameDB bag mismatch: expected={expected["bag"]} actual={dict(bag_counts(actual))}')


def verify_mainline(oracle, before, chain, evidence, timeout=25):
    expected=expected_mainline(oracle.bundle,before,chain)
    path=Path(evidence)/'gamedb-oracle.json'
    deadline=time.monotonic()+timeout; error='no sample'; actual=None; previous=None
    while time.monotonic()<deadline:
        actual=oracle.snapshot(before['role'],before['name'])
        try:
            compare_mainline(expected,actual)
            if actual==previous:
                path.write_text(json.dumps({'result':'PASS','before':before,'expected':expected,'actual':actual},indent=2)+'\n')
                print(f'gamedb-oracle=PASS role={actual["role"]} tasks={len(chain)} level={actual["level"]} xp={actual["xp"]} bound_silver={actual["bound_silver"]}',flush=True)
                return actual
        except RuntimeError as exc:
            error=str(exc)
        previous=actual;time.sleep(.5)
    path.write_text(json.dumps({'result':'FAIL','before':before,'expected':expected,'actual':actual,'error':error},indent=2)+'\n')
    raise RuntimeError(error)
