#!/usr/bin/env python3
"""QA-only E2E for the architecture/protocol milestone A. Requires a running isolated GameServer.

No game state bypass or seeded level. The test creates real accounts/roles via SDK,
uses two independent workers, kills the first, and verifies durable takeover.
"""
import argparse
import http.client
import json
import os
from pathlib import Path
import secrets
import signal
import socket
import sqlite3
import subprocess
import tempfile
import time
import urllib.parse

parser=argparse.ArgumentParser()
parser.add_argument('--manager',type=Path,required=True)
parser.add_argument('--worker',type=Path,required=True)
parser.add_argument('--bots',type=int,default=5)
parser.add_argument('--timeout',type=int,default=65)
args=parser.parse_args()
assert 1<=args.bots<=16
password=os.environ.get('KTM_BOT_PASSWORD')
assert password,'Set KTM_BOT_PASSWORD to QA-only credential (not production)'

def available(port):
    with socket.socket() as s:
        s.settimeout(1)
        return s.connect_ex(('127.0.0.1',port))==0
assert available(int(os.environ.get('KTM_BOT_GS_PORT','23011'))),'QA GameServer not ready'
assert available(int(os.environ.get('KTM_BOT_SDK_PORT','23870'))),'QA SDK not ready'
with tempfile.TemporaryDirectory(prefix='ktmbot-A-e2e-') as d:
    root=Path(d)
    db=root/'bots.sqlite'; token=secrets.token_hex(24)
    with socket.socket() as s:
        s.bind(('127.0.0.1',0));port=s.getsockname()[1]
    base=f'http://127.0.0.1:{port}'
    procs=[]
    def spawn(name,args,env):
        log=(root/(name+'.log')).open('w')
        p=subprocess.Popen(args,stdout=log,stderr=subprocess.STDOUT,env=env,start_new_session=True)
        procs.append((name,p,log));return p
    def api(method,path,params=None):
        query='?'+urllib.parse.urlencode(params) if params else ''
        con=http.client.HTTPConnection('127.0.0.1',port,timeout=3)
        try:
            con.request(method,path+query,headers={'Authorization':'Bearer '+token})
            resp=con.getresponse();body=resp.read().decode('utf-8','replace')
            if resp.status>=400:raise RuntimeError(f'API {path}: {resp.status} {body[:150]}')
            return json.loads(body)
        finally:con.close()
    try:
        manager=spawn('manager',[str(args.manager.resolve()),str(db),str(port)],
                      dict(os.environ,KTM_ADMIN_TOKEN=token))
        for _ in range(80):
            try:
                api('GET','/health');break
            except Exception:time.sleep(.05)
        else:raise RuntimeError('manager start timeout')
        suffix=secrets.token_hex(2)
        for i in range(args.bots):
            user=f'ktqa{suffix}{i:02}'
            api('POST','/bot',{'id':user,'account':user,'world':'qa','group':'helpers','profile':'eco'})
            api('POST','/start',{'id':user})
        api('POST','/config',{'scope':'world','subject':'qa','key':'max_online','value':str(args.bots)})
        env=dict(os.environ,KTM_BOT_MAX_SESSIONS=str(args.bots),KTM_BOT_MAX_AUTH='2',
                 KTM_BOT_LEASE_TTL_MS='3000',KTM_BOT_RUN_SECONDS='0')
        first=spawn('worker-A',[str(args.worker.resolve()),str(db),'qa'],env)
        second=spawn('worker-B',[str(args.worker.resolve()),str(db),'qa'],env)
        def all_online():
            bots=api('GET','/bots');return len(bots)==args.bots and all(b['status']=='online' and b['role']>0 for b in bots)
        deadline=time.monotonic()+args.timeout
        while not all_online() and time.monotonic()<deadline:time.sleep(.15)
        assert all_online(),'not all bots logged in before timeout'
        old_roles={b['id']:b['role'] for b in api('GET','/bots')}
        con=sqlite3.connect(db)
        old_epochs={row[0]:row[1] for row in con.execute('select bot_id,epoch from leases')}
        owners=con.execute("select worker,count(*) from leases where expires>(strftime('%s','now')*1000) group by worker").fetchall()
        assert sum(n for _,n in owners)==args.bots,'lease ownership count mismatch'
        assert len({x['role'] for x in api('GET','/bots')})==args.bots,'duplicate role IDs'
        # Kill whichever worker owns bots; replacement must claim after TTL.
        owner=owners[0][0]
        victim=next(p for name,p,log in procs if name.startswith('worker-') and f'wk{p.pid}' in owner)
        victim.kill()
        print('fault=kill-worker owner='+owner,flush=True)
        while time.monotonic()<deadline:
            new_owners=con.execute('select worker,count(*) from leases where expires>? group by worker',(int(time.time()*1000),)).fetchall()
            if sum(n for _,n in new_owners)==args.bots and all(w!=owner for w,n in new_owners):
                if all_online():break
            time.sleep(.2)
        assert all_online(),'replacement worker did not restore all bots'
        roles={b['id']:b['role'] for b in api('GET','/bots')}
        assert roles==old_roles,'role IDs changed after crash takeover'
        epochs={row[0]:row[1] for row in con.execute('select bot_id,epoch from leases')}
        assert all(epochs[k]>old_epochs[k] for k in old_epochs),'epoch did not advance'
        print('integration-a=PASS bots='+str(args.bots)+' unique-roles='+str(len(set(roles.values())))+
              ' crash-takeover=PASS epochs=advanced manager-state=persistent',flush=True)
    finally:
        for name,p,log in procs:
            if p.poll() is None:
                try:os.killpg(p.pid,signal.SIGTERM)
                except ProcessLookupError:pass
        for name,p,log in procs:
            try:p.wait(timeout=3)
            except subprocess.TimeoutExpired:
                try:os.killpg(p.pid,signal.SIGKILL)
                except ProcessLookupError:pass
                p.wait(timeout=2)
            log.close()
        # On failures print bounded logs. Do not print credentials/SDK tokens.
        for name in ['worker-A','worker-B']:
            path=root/(name+'.log')
            if path.exists():
                lines=path.read_text(errors='replace').splitlines()
                print(name+' tail:\n'+'\n'.join(lines[-10:]))
