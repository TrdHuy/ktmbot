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
from monster_drop_oracle import validated_money_ledger, validated_wire_ledger
from food_oracle import validated_food_ledger
from recovery_oracle import validated_recovery_ledger, _protobuf, _ints
from loot_oracle import validated_loot_ledger
from potion_oracle import validated_potion_ledger
from supply_oracle import validated_supply_ledger
from movement_oracle import validated_movement_ledger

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


# GameServer 5f6d937: MonsterDeadHelper.cs blob b21cc4681e1e963603ef1a16c65fbdc5c7ee57c0
# ExpInit/ProcessMonsterDeadByClient/_CalcPlayerExpByLevel. Solo normal,
# unbuffed kills only. Exp=0 means fallback, not zero gain. First key
# strictly greater than monster level is intentional (server LINQ order).
DEFAULT_MONSTER_EXP = ((1,50),(9,50),(10,100),(19,100),(20,150),(29,150),
    (30,200),(39,200),(40,300),(49,300),(50,400),(59,400),(60,500),(69,500),
    (70,650),(79,650),(80,800),(89,800),(90,850),(99,850),(100,900),(109,900),
    (110,950),(119,950),(120,1000),(129,1000),(130,1100),(139,1100),(140,1250),(150,1250))


def solo_monster_exp(base_exp, player_level, monster_level):
    require(all(type(x) is int for x in (base_exp,player_level,monster_level)) and
            0<=base_exp<=100000000 and 1<=player_level<=150 and 1<=monster_level<=150,
            'invalid solo monster XP inputs')
    base=base_exp or next((value for key,value in DEFAULT_MONSTER_EXP if key>monster_level),0)
    diff=player_level-monster_level
    if player_level>=100: value=base if monster_level>=90 else 1
    elif diff < -13: value=1
    elif diff < -5: value=base*(14+diff)//10
    elif diff <=5: value=base
    elif diff <=20: value=base*(30-diff)//25
    else: value=base*2//5
    return max(1,value)


def hunt_kill_counts(bundle, chain, receipts):
    """Derive counts from distinct server-confirmed journal hits, never DB XP.

    Scope: solo quest hunt using one outstanding direct cast. Neighbours killed by
    the same cast (splash) are counted separately by splash_kill_counts from raw hits.
    This is independent expected reward calculation, not an independent
    packet capture; mismatched final DB XP fails instead of being normalized.
    """
    tasks={int(t.attrib['ID']):t.attrib for t in ET.parse(Path(bundle)/
           'resources/Config/Config/KT_Task/SystemTasks.xml').iter('Task')}
    counts=Counter(); seen=set()
    for bot,intent,operation,status,receipt in receipts:
        if operation!='b1.combat.cast': continue
        require((bot,intent) not in seen,'duplicate combat journal receipt')
        seen.add((bot,intent))
        if status=='rejected':
            denial=re.fullmatch(r'server hunt-rejected task=(\d+);map=(\d+);actor=(\d+);ack=(?:0|1|2|3|4|5|6|7|10|11|12|13|14|15|16|17|18|19;target-dead=1)',receipt or '')
            require(denial is not None,'unreviewed combat rejection receipt')
            task,map_id,actor=map(int,denial.groups())
            require(task in chain and tasks.get(task,{}).get('TargetType') in ('1','2') and map_id>0 and actor>0,
                    'unrelated combat rejection receipt')
            continue
        require(status=='confirmed','unresolved combat journal receipt')
        match=re.fullmatch(r'server hunt-cast task=(\d+);map=(\d+);xp=(\d+);level=(\d+);monster=(\d+);actor=(\d+);hp-before=(\d+);hp-after=(\d+);damage=(\d+);hit-kind=(\d+);skill=(\d+)',receipt or '')
        require(match is not None,'invalid combat hit receipt')
        task,map_id,_,_,monster,actor,hp0,hp1,damage,kind,_skill=map(int,match.groups())
        t=tasks.get(task,{})
        require(task in chain and t.get('TargetType') in ('1','2') and int(t.get('TargetNPC','0'))==monster and
                map_id>0 and actor>0 and hp0>0,'unrelated combat receipt')
        require((kind in (4,5) and damage>0) or (kind in (1,2,3) and damage==0 and hp1>0),
                'invalid combat outcome')
        if hp1==0: counts[task]+=1
    return dict(counts)


def splash_kill_counts(wire_capture, receipts, role):
    """Quái chết vì đòn lan của bot (trúng thêm con đứng cạnh mục tiêu), theo gói thô.

    Gói cast thứ i của client (45009, trường 3 là mục tiêu) ứng với dòng b1.combat.cast thứ i
    trong nhật ký. Hit của mình làm một con KHÁC mục tiêu về 0 máu là chết do đòn lan: server
    cộng XP và tiến độ cho con đó nhưng bot không ghi nhật ký vì không nhắm nó. Chỉ chấp nhận
    con cùng loại quái với mục tiêu nhiệm vụ đang làm; loại khác thì fail.
    """
    casts=[]; monster_of={}
    for _bot,_intent,operation,_status,receipt in receipts:
        if operation!='b1.combat.cast': continue
        task=re.search(r'task=(\d+)',receipt or '')
        casts.append(int(task.group(1)) if task else 0)
        m=re.search(r'monster=(\d+);actor=(\d+)',receipt or '')
        if m: monster_of[int(m.group(2))]=int(m.group(1))
    counts=Counter(); ci=0; target=None; task=None
    for line in (wire_capture or '').splitlines():
        row=json.loads(line)
        if row.get('cmd')==45009 and row.get('kind')=='C':
            require(ci<len(casts),'unjournaled cast in wire capture')
            target=_ints(bytes.fromhex(row['hex']),5).get(3,0); task=casts[ci]; ci+=1
            continue
        if row.get('kind')!='S' or row.get('cmd') not in (45014,45022): continue
        data=bytes.fromhex(row['hex'])
        messages=[data] if row['cmd']==45014 else [v for _,v in _protobuf(data)]
        for message in messages:
            hit=_ints(message,5)
            actor=hit.get(2,0)
            if hit.get(1,0)!=role or actor==target or hit.get(3,0) not in (4,5) or hit.get(5,0)!=0: continue
            require(task and actor in monster_of and target in monster_of and monster_of[actor]==monster_of[target],
                    'splash kill of a monster type the quest did not target')
            counts[task]+=1
    return dict(counts)


def seeded_prefix(tasks, before, chain):
    """Quests a checkpointed QA role had finished before this run ([] for a fresh role).

    A checkpoint is only a starting point: everything after it is still derived
    from source, journal and wire. It is never evidence of a level-1 journey.
    """
    if not before.get('seeded'):
        require(before['level']==1 and before['xp']==0 and not before['history'] and before['main_task']==0,
                'DB oracle requires an unseeded level-1 role')
        return []
    prefix=[];previous=int(tasks[chain[0]]['PrevTask'])
    while previous>0:
        prefix.insert(0,previous);previous=int(tasks[previous]['PrevTask'])
    require(prefix and before['history']==[[t,1,0] for t in sorted(prefix)] and before['main_task']==prefix[-1],
            'checkpoint history is not exactly the chain before the first quest')
    active=[row[1:4] for row in before['tasks'] if row[4]==0]
    require(active in ([],[[chain[0],0,0]]), 'checkpoint must hold no quest progress')
    return prefix


def expected_mainline(bundle, before, chain, kill_counts=None, money_events=None, wire_capture=None, receipts=(),
                      food_intents=(), food_items=(), food_maps=(), recovery_intents=(), recovery_options=None,
                      loot_intents=(), loot_selections=(), loot_options=None,
                      potion_intents=(), potion_options=None, movement_intents=(), movement_options=None,
                      movement_cancel=None, worker_log=None, food_shop=False, game_sha=None):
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
    prefix=seeded_prefix(tasks,before,chain)
    level,xp,silver,bound=before['level'],before['xp'],before['silver'],before['bound_silver']
    items=bag_counts(before)
    food = validated_food_ledger(bundle, before, chain, receipts, food_intents, food_items, food_maps, game_sha)
    supply = validated_supply_ledger(bundle, chain, receipts, food_items, food_shop)
    recovery = validated_recovery_ledger(bundle, before, chain, receipts, recovery_intents, recovery_options, wire_capture,
                                         game_sha)
    loot = validated_loot_ledger(bundle, before, chain, receipts, loot_intents,
                                 loot_selections, wire_capture, loot_options, game_sha)
    potion = validated_potion_ledger(bundle, before, chain, receipts, potion_intents,
                                    potion_options, wire_capture, game_sha)
    movement = validated_movement_ledger(bundle, before, chain, receipts, movement_intents,
        wire_capture=wire_capture, movement_options=movement_options,
        movement_cancel=movement_cancel, worker_log=worker_log)
    # Only the source-qualified free, low-level, Peace-mode path is supported.
    # It has no reward, cost or penalty to learn from the final database delta.
    if recovery is not None:
        require(recovery['expected_costs'] == {'xp': 0, 'silver': 0, 'bound_silver': 0, 'items': {}},
                'unreviewed recovery cost or penalty')
    kill_counts={} if kill_counts is None else {int(k):v for k,v in kill_counts.items()}
    if kill_counts and wire_capture:
        for task,extra in splash_kill_counts(wire_capture,receipts,before['role']).items():
            kill_counts[task]=kill_counts.get(task,0)+extra
    require(all(k in chain and type(v) is int and 0<v<=1024 for k,v in kill_counts.items()),'invalid kill counts')
    def gain(amount):
        nonlocal level,xp
        xp+=amount
        while True:
            limit=thresholds.get(level,0);require(limit>0,'missing level threshold')
            if xp<limit:break
            xp-=limit;level+=1
    had_hunt = False
    for i,taskid in enumerate(chain):
        t=tasks[taskid]
        require(int(t['TaskClass'])==0 and (i==0 or int(t['PrevTask'])==chain[i-1]),'unexpected mainline link')
        require(not t.get('OtherTaskaward') and not t.get('RandomTaskaward') and int(t.get('DongKhoa','0'))==0,
                'unsupported variable reward in oracle')
        kind=int(t['TargetType'])
        require(kind in (0,1,2,3,4,5,8),'unsupported target type in DB oracle')
        # Apply only independently source-validated normal-food receipts at
        # their hunt objective, before later rewards/purchases. Never infer
        # how much food was used from the final persisted bag difference.
        # Restock purchases at this quest: exact source price in the reviewed currency.
        for buy in (() if supply is None else supply['purchases']):
            if buy['task'] != taskid: continue
            if buy['currency'] == 0: bound -= buy['cost']
            else: silver -= buy['cost']
            items[buy['item']] += buy['quantity']
        for use in (() if food is None else food['uses']):
            if use['task'] != taskid: continue
            item = use['item']
            require(items[item] >= use['count_before'] >= use['consumed'],
                    'food receipt exceeds source-derived available inventory')
            items[item] -= use['consumed']
        for use in (() if potion is None else potion['uses']):
            if use['task'] != taskid: continue
            item = use['item']
            require(items[item] >= use['count_before'] >= use['consumed'],
                    'potion receipt exceeds source-derived inventory before the hunt')
            items[item] -= use['consumed']
        if kind in (1,2):
            had_hunt = True
            # Only reviewed normal solo monsters. DropID=0 does NOT mean no
            # ordinary drops; the independent MoneyEvent ledger checks those.
            catalog={int(m.attrib['ID']):m.attrib for m in ET.parse(config/'KT_Monster/Monsters.xml').iter('Monster')}
            monster=catalog.get(int(t['TargetNPC']))
            require(monster and monster.get('DropID')=='0' and monster.get('MonsterType')=='0',
                    'unsupported ordinary monster reward in oracle')
            count=int(t['TargetNum']);kills=kill_counts.get(taskid,0)
            require(count>0 and kills>=count and (kind==2 or kills==count), 'missing/invalid confirmed kill evidence')
            if kind==2:
                item=int(t['PropsName'])
                require(items[item]==0,'quest drop objective requires no prior quest items')
                # Server grants one item only on successful random roll and
                # caps progress; turn-in consumes those items, not every kill.
            for _ in range(kills):gain(solo_monster_exp(int(monster['Exp']),level,int(monster['Level'])))
        else:
            require(taskid not in kill_counts,'kill evidence for non-hunt quest')
        if kind==3:
            item,count=int(t['PropsName']),int(t['TargetNum'])
            needed=max(0,count-items[item])
            if needed:
                require(not had_hunt, 'purchase after random hunt requires temporal wallet review')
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
        gain(int(t['Experienceaward']));silver+=int(t['Bac']);bound+=int(t['BacKhoa'])
    drop_evidence = None
    if wire_capture is not None:
        require(money_events is None, "select one independent money evidence source")
        drop_evidence = validated_wire_ledger(config, tasks, kill_counts, before, silver, bound, wire_capture, receipts)
    elif kill_counts:
        drop_evidence = validated_money_ledger(config, tasks, kill_counts, before, silver, bound, money_events)
    if drop_evidence is not None:
        bound += drop_evidence['bound_granted']
    if loot is not None:
        # Only independently joined source/kill/pack/bag/removal/echo evidence
        # contributes to expected bag quantities. Final DB is never an input.
        for item, count in loot['additions'].items():
            require(type(item) is int and item > 0 and type(count) is int and count > 0,
                    'invalid independent ground-loot addition')
            items[item] += count
        require('instances' in loot, 'missing independent final loot-instance proof')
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
            'task_config_sha256':sha(task_file),'level_config_sha256':sha(levels_file),'destination_npcs':positions,
            **({'checkpoint_prefix':prefix} if prefix else {}),
            **({'kill_counts':kill_counts} if kill_counts else {}),
            **({'food_consumption':food} if food is not None else {}),
            **({'food_purchases':supply} if supply is not None else {}),
            **({'recovery':recovery} if recovery is not None else {}),
            **({'ground_loot':loot} if loot is not None else {}),
            **({'potion_consumption':potion} if potion is not None else {}),
            **({'movement_recovery':movement} if movement is not None else {}),
            **({'monster_money':drop_evidence} if drop_evidence is not None else {})}


def compare_mainline(expected, actual):
    for key in ('role','name','level','xp','silver','bound_silver','main_task'):
        require(expected[key]==actual[key],f'GameDB {key} mismatch: expected={expected[key]} actual={actual[key]}')
    if expected.get('destination_npcs'):
        parts=actual.get('position','').split(':')
        require(len(parts)==4 and all(x.lstrip('-').isdigit() for x in parts),'invalid persisted position')
        m,_,x,y=map(int,parts)
        require(any(m==mid and math.hypot(x-nx,y-ny)<=240 for mid,nx,ny in expected['destination_npcs']),
                'persisted map/position not within QA arrival range of destination NPC')
    require(actual['history']==[[task,1,0] for task in sorted(expected.get('checkpoint_prefix',[])+expected['chain'])],
            'GameDB task history missing, duplicated, or unexpected completion')
    records=Counter(row[1] for row in actual['tasks'] if row[4]==1)
    require(all(records[t]==1 for t in expected['chain']) and not any(row[1] in expected['chain'] and row[4]==0 for row in actual['tasks']),
            'GameDB quest lifecycle mismatch')
    require(dict(bag_counts(actual))==expected['bag'],
            f'GameDB bag mismatch: expected={expected["bag"]} actual={dict(bag_counts(actual))}')
    if 'ground_loot' in expected:
        actual_instances = {row[0]: row[1:] for row in actual['goods']}
        require(len(actual_instances) == len(actual['goods']), 'duplicate persisted bag instance')
        for item in expected['ground_loot']['instances']:
            wanted = [item['item'], item['count_after'], item['binding'], item['slot']]
            require(actual_instances.get(item['db']) == wanted,
                    'persisted ground-loot instance/count/binding/slot mismatch')


def verify_mainline(oracle, before, chain, evidence, timeout=25, kill_counts=None, money_events=None, wire_capture=None, receipts=(),
                    food_intents=(), food_items=(), food_maps=(), recovery_intents=(), recovery_options=None,
                    loot_intents=(), loot_selections=(), loot_options=None,
                    potion_intents=(), potion_options=None, movement_intents=(), movement_options=None,
                    movement_cancel=None, worker_log=None, food_shop=False, game_sha=None):
    expected=expected_mainline(oracle.bundle,before,chain,kill_counts,money_events,wire_capture,receipts,
                               food_intents,food_items,food_maps,recovery_intents,recovery_options,
                               loot_intents,loot_selections,loot_options,potion_intents,potion_options,
                               movement_intents,movement_options,movement_cancel,worker_log,food_shop,game_sha)
    path=Path(evidence)/'gamedb-oracle.json'
    deadline=time.monotonic()+timeout; error='no sample'; actual=None; previous=None
    while time.monotonic()<deadline:
        actual=oracle.snapshot(before['role'],before['name'])
        try:
            compare_mainline(expected,actual)
            if actual==previous:
                path.write_text(json.dumps({'result':'PASS','start':'checkpoint' if before.get('seeded') else 'fresh','before':before,'expected':expected,'actual':actual},indent=2)+'\n')
                print(f'gamedb-oracle=PASS role={actual["role"]} tasks={len(chain)} level={actual["level"]} xp={actual["xp"]} bound_silver={actual["bound_silver"]}',flush=True)
                return actual
        except RuntimeError as exc:
            error=str(exc)
        previous=actual;time.sleep(.5)
    path.write_text(json.dumps({'result':'FAIL','before':before,'expected':expected,'actual':actual,'error':error},indent=2)+'\n')
    raise RuntimeError(error)
