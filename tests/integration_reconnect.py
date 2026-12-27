#!/usr/bin/env python3
"""Isolated QA-only test (contract luôn ở trong game): bot chỉ vào lại game khi người vận hành tắt rồi bật.

Bật bot, chờ vào game; tắt qua Manager API (/stop) rồi bật lại (/start). Kiểm: đúng hai lần đăng nhập
(bot-session=login-start), lần đăng xuất có cause=operator_stop, cùng role, có nhịp tim ACK, và không có dòng
tự đăng nhập lại (async-bot-retry, gameplay-session-reload). Mất mạng thật thì bot ra ngoài game (disconnected) và
chờ người vận hành; ca đó kiểm ở module_worker_in_game_criteria và session_in_game_criteria.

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
import threading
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
                 KTM_BOT_MAX_AUTH='1',KTM_BOT_MIN_HEARTBEATS='1')
        worker=subprocess.Popen([str(a.worker.resolve()),str(db),'qa'],env=env,
                                stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,start_new_session=True)
        lines=[]
        reader=threading.Thread(target=lambda:lines.extend(worker.stdout),daemon=True);reader.start()
        def wait_for(pattern,count,seconds):
            end=time.time()+seconds
            while time.time()<end:
                if sum(1 for l in list(lines) if re.search(pattern,l))>=count:return True
                time.sleep(.2)
            return False
        assert wait_for(r'bot-session=login-ok bot='+username,1,a.duration/2),'bot did not enter the game'
        api('POST','/stop',{'id':username})
        assert wait_for(r'bot-stopped='+username,1,15),'operator stop not applied'
        api('POST','/start',{'id':username})
        assert wait_for(r'bot-session=login-ok bot='+username,2,a.duration/2),'bot did not re-enter after operator start'
        worker.wait(timeout=a.duration+35);reader.join(timeout=5)
        output=''.join(lines)
        # Never print SDK credentials or token; worker logs bot IDs/roles only.
        role_events=re.findall(r'bot-session=login-ok bot=\w+ role=(\d+)',output)
        logins=len(re.findall(r'bot-session=login-start bot='+username,output))
        stops=re.findall(r'bot-session=logout bot='+username+r' role=\d+ cause=(\w+)',output)
        relogin='async-bot-retry' in output or 'gameplay-session-reload' in output
        if worker.returncode!=0 or len(role_events)!=2 or len(set(role_events))!=1 or logins!=2 or relogin or \
                not stops or stops[0]!='operator_stop' or 'worker-summary=PASS' not in output:
            print('integration-reconnect=FAIL worker-exit='+str(worker.returncode)+' role-events='+str(role_events)+
                  ' logins='+str(logins)+' logouts='+str(stops))
            print('worker-log-tail:\n'+'\n'.join(output.splitlines()[-18:]))
            raise RuntimeError('operator restart/heartbeat failed')
        m=re.search(r'worker-summary=PASS.*heartbeats=(\d+)/(\d+)',output)
        assert m and int(m.group(2))>=1,'No heartbeat ACK'
        persisted=api('GET','/bot',{'id':username})
        assert persisted['role']==int(role_events[0]),'BotStore role changed'
        print('integration-reconnect=PASS role='+role_events[0]+' same-role=PASS heartbeat-ack='+m.group(2)+' logins=2 cause=operator_stop duration='+str(a.duration),flush=True)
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
