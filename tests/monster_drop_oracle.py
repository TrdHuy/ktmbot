"""QA-only random monster-money evidence, independent of persisted GameDB.

Reviewed GameServer 5f6d937: ItemDropManager.GetDropItem/GetMaxCount/
GetDropMonsterDie, ItemDropDef.MapDropInfo.TotalFile; ClientManager.
AddUserBoundMoney; EventLogManager.AddMoneyEvent; ServerEvents.WriteEvent;
MoneyType, OpTypes, OpTags and LogRecordType enums. Normal solo kills only.
The server picks at most one drop row per normal kill. An RNG result cannot
be predicted from XML, so verify server reward events against the allowed
config rows and confirmed kill counts, never derive a grant from DB delta.
"""
from collections import Counter
from pathlib import Path
import hashlib
import re
import time
import xml.etree.ElementTree as ET


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def money_rules(config, tasks, kills):
    files = [config/'KT_Drop'/name for name in
             ('MapDropProfile.xml', 'DropBuild.xml', 'MonsterDropRate.xml')]
    require(all(p.is_file() for p in files), 'missing ordinary monster drop config')
    mapping, profiles, overrides = (ET.parse(p).getroot() for p in files)
    rules = {}
    for task, count in kills.items():
        monster = int(tasks[task]['TargetNPC'])
        require(monster not in rules, 'ambiguous monster across quest hunts; needs per-task event attribution')
        require(not any(int(row['MonsterID']) == monster for row in
                        (x.attrib for x in overrides.iter('DropInfo'))),
                'special monster drop override requires review')
        # GetDropItem uses FirstOrDefault, not sum of duplicate map rows.
        entry = next((x for x in mapping.iter('MapDropInfo') if int(x.attrib['MonsterID']) == monster), None)
        profile = entry.attrib['DropProfile'] if entry is not None else None
        rows = [x.attrib for x in profiles.iter('DropProfile') if x.get('DropProfileID') == profile]
        require(entry is None or bool(rows), 'missing referenced drop profile')
        allowed = set()
        for row in rows:
            amount = int(row['BindMoney']); silver = int(row['Money']); rate = int(row['Rate'])
            require(amount >= 0 and silver == 0 and rate >= 0,
                    'unsupported ordinary silver/negative drop profile')
            if amount > 0 and rate > 0:
                require(int(row['ItemID']) == 0, 'combined money/item drop requires review')
                allowed.add(amount)
        # A single deterministic amount conditional on the random selection;
        # reject ambiguous amount distributions until explicitly supported.
        require(len(allowed) <= 1, 'variable monster money amount requires review')
        rules[monster] = {'task': task, 'kills': count, 'profile': profile,
                          'bound_per_grant': next(iter(allowed), 0)}
    return rules, {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in files}


def validated_money_ledger(config, tasks, kills, before, deterministic_silver,
                           deterministic_bound, event_text):
    rules, config_hashes = money_rules(config, tasks, kills)
    require(isinstance(event_text, str), 'hunt requires independent GameServer MoneyEvent ledger')
    initial = {0: before['bound_silver'], 1: before['silver']}
    balance = initial.copy(); ordinary = Counter(); counts = Counter(); seen = set(); identity = None
    for line in event_text.splitlines():
        fields = line.split('\t')
        require(len(fields) == 12, 'malformed MoneyEvent evidence')
        timestamp, record, server, zone, account, role, currency, op, tag, amount, after, reason = fields
        require(record == '1' and role == str(before['role']) and account and timestamp,
                'foreign or malformed role MoneyEvent')
        key = (server, account, role)
        require(identity is None or identity == key, 'mixed server/account MoneyEvent evidence')
        identity = key
        require(line not in seen, 'duplicate MoneyEvent row')
        seen.add(line)
        require(currency in ('0', '1') and op == '1' and re.fullmatch(r'\d+', tag) and
                re.fullmatch(r'-?\d+', amount) and re.fullmatch(r'\d+', after),
                'unsupported currency/op in isolated hunt')
        currency, amount, after = map(int, (currency, amount, after))
        require(amount != 0 and balance[currency] + amount == after,
                'MoneyEvent ledger discontinuity (missing/duplicate/out-of-order event)')
        balance[currency] = after  # Integrity check only; never expected DB state.
        if reason.startswith('MONSTERDROP'):
            match = re.fullmatch(r'MONSTERDROP \| (\d+)', reason)
            require(match is not None, 'unknown monster-drop event source')
            monster = int(match[1]); rule = rules.get(monster)
            require(rule and currency == 0 and tag == '0' and amount > 0 and
                    amount == rule['bound_per_grant'], 'monster reward violates reviewed source/config')
            counts[monster] += 1
            require(counts[monster] <= rule['kills'], 'more money grants than confirmed normal kills')
        else:
            ordinary[currency] += amount
    require(ordinary[0] == deterministic_bound-initial[0] and ordinary[1] == deterministic_silver-initial[1],
            'non-monster MoneyEvent delta disagrees with deterministic quest/shop expectation')
    granted = sum(rules[m]['bound_per_grant'] * n for m, n in counts.items())
    require(balance[0] == deterministic_bound + granted and balance[1] == deterministic_silver,
            'MoneyEvent ledger does not reconcile independently calculated rewards')
    return {'rules': rules, 'grant_counts': dict(counts), 'bound_granted': granted,
            'config_sha256': config_hashes, 'events_sha256': hashlib.sha256(event_text.encode()).hexdigest()}


def read_role_money_events(events_root, role):
    """Read only this QA role's wallet events in server file append order."""
    require(type(role) is int and role > 0, 'invalid evidence role')
    root = Path(events_root)
    require(root.is_dir(), 'GameServer Events directory unavailable')
    lines = []
    for path in sorted(root.glob('Year_*/Month_*/*/MoneyEvent.log')):
        require(path.is_file() and not path.is_symlink(), 'invalid MoneyEvent file')
        for line in path.read_text(encoding='utf-8-sig').splitlines():
            fields = line.split('\t')
            if len(fields) >= 6 and fields[5] == str(role):
                lines.append(line)
    return ''.join(line+'\n' for line in lines)


def _cast_target(data):
    """The reviewed c2_g_use_skill fields 1..5 are protobuf varints."""
    pos=0; fields={}
    def varint():
        nonlocal pos
        out=0
        for shift in range(0,70,7):
            require(pos<len(data),'truncated cast field')
            b=data[pos];pos+=1;out|=(b&127)<<shift
            if b<128:return out
        raise RuntimeError('oversized cast field')
    while pos<len(data):
        tag=varint(); field=tag>>3
        require(tag&7==0 and 1<=field<=5 and field not in fields,'unexpected cast wire schema')
        fields[field]=varint()
    require(fields.get(1,0)>0 and fields.get(3,0)>0,'missing cast skill/target')
    return fields[3]


def validated_wire_ledger(config,tasks,kills,before,deterministic_silver,deterministic_bound,
                          capture,receipts):
    """Correlate raw server wallet packets with serial cast journal and config.

    Only fresh one-role, cost-free, single-target mainline hunts are supported.
    The proxy sees all outbound command boundaries, so a quest/shop reward
    after a later action cannot be attributed to a prior kill. Any unexplained
    wallet delta or ambiguous cast association fails, even if DB would match.
    """
    import json
    require(isinstance(capture,str) and capture,'missing independent QA wire capture')
    rules,config_hashes=money_rules(config,tasks,kills) if kills else ({},{})
    cast_rows=[]
    for bot,intent,operation,status,receipt in receipts:
        if operation!='b1.combat.cast':continue
        if status=='confirmed':
            m=re.fullmatch(r'server hunt-cast task=(\d+);map=(\d+);xp=(\d+);level=(\d+);monster=(\d+);actor=(\d+);hp-before=(\d+);hp-after=(\d+);damage=(\d+);hit-kind=(\d+);skill=(\d+)',receipt)
            require(m is not None,'invalid wire-correlated cast receipt')
            task,_,_,_,monster,actor,_,hp,_,_,_=map(int,m.groups())
            cast_rows.append((intent,actor,monster if hp==0 else None))
        else:
            m=re.fullmatch(r'server hunt-rejected task=(\d+);map=(\d+);actor=(\d+);ack=(?:(?!19)\d+|19;target-dead=1)',receipt)
            require(status=='rejected' and m is not None,'unresolved wire-correlated cast')
            cast_rows.append((intent,int(m[3]),None))
    initial={0:before['bound_silver'],1:before['silver']}; balance=initial.copy()
    ordinary=Counter();counts=Counter();grants=[];seen_grants=set();opened=set();active=None
    last_cast=None; cast_index=0; last_seq=0
    for line in capture.splitlines():
        row=json.loads(line); seq=row.get('seq');conn=row.get('conn');kind=row.get('kind')
        require(type(seq) is int and seq==last_seq+1 and type(conn) is int and conn>0,
                'wire capture sequence gap or invalid connection')
        last_seq=seq
        if kind=='open':
            require(conn not in opened and active is None,'concurrent/duplicate QA role connection')
            opened.add(conn);active=conn;last_cast=None;continue
        require(conn==active,'wire event outside active role connection')
        if kind=='close':active=None;last_cast=None;continue
        require(kind in ('C','S'),'wire relay error or unrecognized event')
        cmd=row.get('cmd')
        require(type(cmd) is int and 0<cmd<=65535,'invalid captured command')
        if kind=='C':
            if cmd==45009:
                require(cast_index<len(cast_rows),'unjournaled wire cast')
                candidate=cast_rows[cast_index];cast_index+=1
                require(_cast_target(bytes.fromhex(row['hex']))==candidate[1], 'wire cast target disagrees with journal')
                last_cast=candidate
            elif cmd not in (23,112,613,831): # source-reviewed ordinary pulse commands
                last_cast=None
        elif cmd==138:
            value=bytes.fromhex(row['hex']).decode('ascii')
            m=re.fullmatch(r'(\d+):(\d+):(\d+)',value)
            require(m is not None and int(m[1])==before['role'],'foreign/malformed server wallet packet')
            silver,bound=int(m[2]),int(m[3]);d0=bound-balance[0];d1=silver-balance[1]
            balance={0:bound,1:silver}
            if not d0 and not d1:continue # unchanged wallet notification
            if last_cast is not None:
                intent,actor,monster=last_cast; rule=rules.get(monster)
                require(rule and d1==0 and d0>0 and d0==rule['bound_per_grant'] and intent not in seen_grants,
                        'wallet delta lacks unique matching confirmed kill/config grant')
                seen_grants.add(intent);counts[monster]+=1
                require(counts[monster]<=rule['kills'],'wire money grants exceed kill count')
                grants.append({'seq':seq,'conn':conn,'intent':intent,'actor':actor,'monster':monster})
            else:
                ordinary[0]+=d0;ordinary[1]+=d1
    require(opened and active is None and cast_index==len(cast_rows),'missing QA connection close or cast wire evidence')
    require(ordinary[0]==deterministic_bound-initial[0] and ordinary[1]==deterministic_silver-initial[1],
            'non-monster wire wallet delta disagrees with source quest/shop expectation')
    granted=sum(rules[m]['bound_per_grant']*n for m,n in counts.items())
    require(balance[0]==deterministic_bound+granted and balance[1]==deterministic_silver,
            'wire ledger fails independent expected-state reconciliation')
    return {'rules':rules,'grant_counts':dict(counts),'bound_granted':granted,'grants':grants,
            'config_sha256':config_hashes,'wire_sha256':hashlib.sha256(capture.encode()).hexdigest()}
