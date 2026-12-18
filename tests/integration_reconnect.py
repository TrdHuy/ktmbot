#!/usr/bin/env python3
"""Isolated QA-only test: force-drop a live bot and check same role/heartbeat.

Use against an existing QA GameServer; never point at production. Does not
change source or databases outside its temporary BotStore.
"""
import argparse
import http.client
import json
import os
from pathlib import Path
import re
import secrets
import signal
import socket
import subprocess
import tempfile
import time
import urllib.parse

p=argparse.ArgumentParser()
p.add_argument('--manager',type=Path,required=True)
p.add_argument('--worker',type=Path,required=True)
p.add_argument('--duration',type=int,default=54)
a=p.parse_args()
assert 35<=a.duration<=180
assert os.environ.get('KTM_BOT_PASSWORD'),'QA-only secret required'
with tempfile.TemporaryDirectory(prefix='ktmbot-reconnect-e2e-') as tmp:
    root=Path(tmp);db=root/'bots.sqlite';token=secrets.token_hex(24)
    with socket.socket() as sock:
        sock.bind(('127.0.0.1',0));port=sock.getsockname()[1]
    def api(method,path,params=None):
        con=http.client.HTTPConnection('127.0.0.1',port,timeout=3)
        try:
            query='?'+urllib.parse.urlencode(params) if params else ''
            con.request(method,path+query,headers={'Authorization':'Bearer '+token})
            res=con.getresponse();data=res.read()
            if res.status>=400:raise RuntimeError('Manager API error '+str(res.status))
            return json.loads(data)
        finally:con.close()
    manager=subprocess.Popen([str(a.manager.resolve()),str(db),str(port)],env=dict(os.environ,KTM_ADMIN_TOKEN=token),stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,start_new_session=True)
    worker=None
    try:
        for attempt in range(60):
            try:api('GET','/health');break
            except (ConnectionError,OSError,TimeoutError):time.sleep(.05)
        else:raise RuntimeError('manager did not start')
        username='ktqare'+secrets.token_hex(3)
        api('POST','/bot',{'id':username,'account':username,'world':'qa','group':'helpers','profile':'eco'})
        api('POST','/start',{'id':username})
        env=dict(os.environ,KTM_BOT_RUN_SECONDS=str(a.duration),KTM_BOT_MAX_SESSIONS='1',
                 KTM_BOT_MAX_AUTH='1',KTM_BOT_TEST_DISCONNECT_AFTER_SECONDS='8',
                 KTM_BOT_MIN_HEARTBEATS='1')
        worker=subprocess.Popen([str(a.worker.resolve()),str(db),'qa'],env=env,
                                stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,start_new_session=True)
        output,_=worker.communicate(timeout=a.duration+35)
        # Never print SDK credentials or token; worker logs bot IDs/roles only.
        role_events=re.findall(r'async-bot-online=PASS bot=\w+ role=(\d+) level=1 map=6',output)
        if worker.returncode!=0 or len(role_events)<2 or len(set(role_events))!=1 or 'worker-summary=PASS' not in output:
            print('integration-reconnect=FAIL worker-exit='+str(worker.returncode)+' role-events='+str(role_events))
            print('worker-log-tail:\n'+'\n'.join(output.splitlines()[-18:]))
            raise RuntimeError('reconnect/heartbeat failed')
        m=re.search(r'worker-summary=PASS.*heartbeats=(\d+)/(\d+).*recoveries=(\d+)',output)
        assert m and int(m.group(2))>=1 and int(m.group(3))>=1,'No heartbeat ACK after restart'
        persisted=api('GET','/bot',{'id':username})
        assert persisted['role']==int(role_events[0]),'BotStore role changed'
        print('integration-reconnect=PASS role='+role_events[0]+' same-role=PASS heartbeat-ack='+m.group(2)+' reconnects='+m.group(3)+' duration='+str(a.duration),flush=True)
    finally:
        if worker is not None and worker.poll() is None:
            try:os.killpg(worker.pid,signal.SIGTERM)
            except ProcessLookupError:pass
            try:worker.wait(timeout=3)
            except subprocess.TimeoutExpired:
                os.killpg(worker.pid,signal.SIGKILL)
                worker.wait(timeout=2)
        try:os.killpg(manager.pid,signal.SIGTERM)
        except ProcessLookupError:pass
        try:manager.wait(timeout=3)
        except subprocess.TimeoutExpired:
            os.killpg(manager.pid,signal.SIGKILL)
            manager.wait(timeout=2)
