#!/usr/bin/env python3
"""Exercise authenticated BotManager API and durable config without a GameServer."""
import http.client
import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
import time
import urllib.parse

manager = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix='ktmbot-admin-test-') as d:
    db = Path(d) / 'bots.db'
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
    token = secrets.token_hex(24)
    env = dict(os.environ, KTM_ADMIN_TOKEN=token)
    p = subprocess.Popen([str(manager), str(db), str(port)], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    def call(method, path, *, authorized=True, params=None):
        target = path
        if params:
            target += '?' + urllib.parse.urlencode(params)
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=1)
        try:
            conn.request(method, target, headers={'Authorization': 'Bearer '+token} if authorized else {})
            r = conn.getresponse()
            return r.status, json.loads(r.read())
        finally:
            conn.close()
    try:
        for _ in range(50):
            try:
                assert call('GET', '/health') == (200, {'status':'ok', 'db':'open'})
                break
            except (ConnectionError, OSError, TimeoutError):
                time.sleep(.03)
        else:
            raise AssertionError('manager not ready')
        assert call('GET', '/health', authorized=False)[0] == 401
        assert call('POST', '/bot', params={'id':'b1', 'world':'qa', 'group':'helpers',
                                            'account':'ktmqab1', 'profile':'eco'})[0] == 201
        assert call('POST', '/bot', params={'id':'b2', 'world':'qa', 'group':'helpers',
                                            'account':'ktmqab1', 'profile':'eco'})[0] == 400
        assert call('GET', '/bot', params={'id':'b1'})[1]['role'] == 0
        assert call('POST', '/config', params={'scope':'world', 'subject':'qa','key':'max_sessions','value':'3'})[0] == 200
        assert call('POST', '/config', params={'scope':'world', 'subject':'qa','key':'hard_deny','value':'pvp'})[0] == 200
        assert call('POST', '/config', params={'scope':'bot', 'subject':'b1','key':'pvp','value':'full'})[0] == 200
        effective = call('GET', '/effective', params={'id':'b1'})[1]['effective']
        assert effective['pvp']['value'] == 'disabled'
        assert effective['max_sessions']['origin'] == 'world:qa'
        assert call('POST', '/config', params={'scope':'world','subject':'qa','key':'max_sessions','value':'-1','dry_run':'1'})[0] == 400
        for step,expect in [('start','online'),('pause','paused'),('resume','online'),('drain','draining'),('stop','offline')]:
            assert call('POST', '/'+step, params={'id':'b1'})[1]['desired'] == expect
        assert call('GET', '/metrics')[1]['audited_actions'] >= 6
    finally:
        p.terminate()
        try:
            out,err = p.communicate(timeout=4)
        except subprocess.TimeoutExpired:
            p.kill();out,err=p.communicate()
        if p.returncode not in (0,-15):
            raise RuntimeError(f'Manager exit {p.returncode}: {err}')
print('manager-http-test=PASS auth=401 config-precedence=PASS bot-lifecycle=PASS audit=PASS')
