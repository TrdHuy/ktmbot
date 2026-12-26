#!/usr/bin/env python3
"""Exercise authenticated BotManager API, durable config and behavior JSON API (/behavior*) without a GameServer.

Chạy: manager_http_test.py <ktmbot-manager> <thư mục config của repo>.
"""
import http.client
import json
import os
from pathlib import Path
import secrets
import shutil
import sqlite3
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse

manager = Path(sys.argv[1]).resolve()
config = Path(sys.argv[2]).resolve()
with tempfile.TemporaryDirectory(prefix='ktmbot-admin-test-') as d:
    db = Path(d) / 'bots.db'
    behavior_dir = Path(str(db) + '.behavior')
    behavior_dir.mkdir()
    for name in ('behavior.schema.json', 'behavior.default.json', 'behavior.migrate.json'):
        shutil.copy(config / name, behavior_dir / name)
    schema_file = json.loads((config / 'behavior.schema.json').read_text(encoding='utf-8'))
    default_file = json.loads((config / 'behavior.default.json').read_text(encoding='utf-8'))
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
    token = secrets.token_hex(24)
    env = dict(os.environ, KTM_ADMIN_TOKEN=token)
    p = subprocess.Popen([str(manager), str(db), str(port)], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    def call(method, path, *, authorized=True, params=None, body=None):
        target = path
        if params:
            target += '?' + urllib.parse.urlencode(params)
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=2)
        try:
            headers = {'Authorization': 'Bearer '+token} if authorized else {}
            data = None
            if body is not None:
                data = (body if isinstance(body, str) else json.dumps(body)).encode()
                headers['Content-Type'] = 'application/json'
            conn.request(method, target, body=data, headers=headers)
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
        assert call('POST', '/config', params={'scope':'bot', 'subject':'b1','key':'trace','value':'enabled'})[0] == 200
        assert call('POST', '/config-reset', params={'scope':'bot', 'subject':'b1','key':'trace'})[0] == 200
        effective = call('GET', '/effective', params={'id':'b1'})[1]['effective']
        assert effective['pvp']['value'] == 'disabled'
        assert effective['max_sessions']['origin'] == 'world:qa'
        assert call('POST', '/config', params={'scope':'world','subject':'qa','key':'max_sessions','value':'-1','dry_run':'1'})[0] == 400
        for step,expect in [('start','online'),('pause','paused'),('resume','online'),('drain','draining'),('stop','offline')]:
            assert call('POST', '/'+step, params={'id':'b1'})[1]['desired'] == expect
        assert call('GET', '/metrics')[1]['audited_actions'] >= 6

        # ----- Config hành vi (config/README.md, mục "API manager") -----
        status, body = call('GET', '/behavior/schema')
        assert status == 200 and body['json'] == schema_file and len(body['sha']) == 64
        status, body = call('GET', '/behavior/default')
        assert status == 200 and body['json'] == default_file
        # /config, /config-reset từ chối mọi khóa của schema (lấy từ schema, không có danh sách trong test).
        for key in schema_file['properties']:
            status, body = call('POST', '/config', params={'scope':'bot','subject':'b1','key':key,'value':'1'})
            assert status == 422 and body['problems'][0]['reason'] == 'khóa hành vi sửa qua /behavior', (key, body)
            assert call('POST', '/config-reset', params={'scope':'bot','subject':'b1','key':key})[0] == 422
        bool_key = next(k for k, v in schema_file['properties'].items() if v['type'] == 'boolean')
        int_key, int_spec = next((k, v) for k, v in schema_file['properties'].items()
                                 if v['type'] == 'integer' and v['maximum'] > v['minimum']
                                 and not any(k in json.dumps(c) for c in schema_file.get('x-checks', [])))
        other = int_spec['minimum'] if default_file[int_key] != int_spec['minimum'] else int_spec['maximum']
        empty = call('GET', '/behavior', params={'scope':'bot','subject':'b1'})[1]
        assert empty['json'] == {} and empty['problems'] == []
        eff = call('GET', '/behavior/effective', params={'id':'b1'})[1]
        assert eff['problems'] == [] and set(eff['values']) == set(schema_file['properties'])
        assert eff['values'][int_key] == {'value': default_file[int_key], 'origin': 'default'}
        # 200: ghi một khóa, file chỉ chứa khóa đó; dry_run không ghi.
        status, body = call('POST', '/behavior', params={'scope':'bot','subject':'b1','base':empty['sha'],
                                                         'actor':'test','dry_run':'1'}, body={int_key: other})
        assert status == 200 and body['dry_run'] is True
        assert not (behavior_dir / 'bots' / 'b1.json').exists()
        status, body = call('POST', '/behavior', params={'scope':'bot','subject':'b1','base':empty['sha'],'actor':'test'},
                            body={int_key: other})
        assert status == 200 and body['json'] == {int_key: other}, body
        assert json.loads((behavior_dir / 'bots' / 'b1.json').read_text()) == {int_key: other}
        first_sha = body['sha']
        eff = call('GET', '/behavior/effective', params={'id':'b1'})[1]
        assert eff['values'][int_key] == {'value': other, 'origin': 'bot:b1'}
        # 409: base cũ.
        status, body = call('POST', '/behavior', params={'scope':'bot','subject':'b1','base':empty['sha']},
                            body={bool_key: not default_file[bool_key]})
        assert status == 409 and body['problems'], body
        # 422: ngoài khoảng, sai kiểu, khóa lạ, JSON hỏng; lý do tiếng Việt, đúng khóa.
        for patch, key in [({int_key: int_spec['maximum'] + 1}, int_key), ({bool_key: 'enabled'}, bool_key),
                           ({'khoa_khong_co': 1}, 'khoa_khong_co'), ('{', '')]:
            status, body = call('POST', '/behavior', params={'scope':'bot','subject':'b1','base':first_sha}, body=patch)
            assert status == 422 and body['problems'], (patch, body)
            if key:
                assert any(p['key'] == key for p in body['problems']), (patch, body)
        assert json.loads((behavior_dir / 'bots' / 'b1.json').read_text()) == {int_key: other}
        # Bot không có: 404.
        assert call('POST', '/behavior', params={'scope':'bot','subject':'nobody'}, body={int_key: other})[0] == 404
        # Về mặc định ({khóa: null}) xóa file khi rỗng.
        status, body = call('POST', '/behavior', params={'scope':'bot','subject':'b1','base':first_sha,'actor':'test'},
                            body={int_key: None})
        assert status == 200 and body['json'] == {} and not (behavior_dir / 'bots' / 'b1.json').exists()
        # World scope, lịch sử và khôi phục.
        status, body = call('POST', '/behavior', params={'scope':'world','subject':'qa','actor':'test'},
                            body={bool_key: not default_file[bool_key]})
        assert status == 200
        rows = call('GET', '/behavior/history', params={'scope':'bot','subject':'b1'})[1]['rows']
        assert [r['detail']['patch'] for r in rows] == [{int_key: None}, {int_key: other}], rows
        assert rows[1]['detail']['actor'] == 'test' and rows[1]['detail']['before_sha'] == ''
        assert len(call('GET', '/behavior/history')[1]['rows']) == 3
        status, body = call('POST', '/behavior/rollback', params={'scope':'bot','subject':'b1','audit':rows[0]['id'],
                                                                  'actor':'test'})
        assert status == 200 and body['json'] == {int_key: other}, body
        assert call('POST', '/behavior/rollback', params={'scope':'world','subject':'qa','audit':rows[0]['id']})[0] == 404
        eff = call('GET', '/behavior/effective', params={'id':'b1'})[1]
        assert eff['values'][bool_key]['origin'] == 'world:qa' and eff['values'][int_key]['origin'] == 'bot:b1'
        # File sửa tay sai: effective báo problems, không có values.
        (behavior_dir / 'bots' / 'b1.json').write_text('{"%s": "x"}' % int_key)
        eff = call('GET', '/behavior/effective', params={'id':'b1'})[1]
        assert eff['values'] == {} and eff['problems'] and eff['problems'][0]['origin'] == 'bot:b1'
        (behavior_dir / 'bots' / 'b1.json').write_text('{bad')
        assert call('GET', '/behavior', params={'scope':'bot','subject':'b1'})[1]['problems']
        (behavior_dir / 'bots' / 'b1.json').unlink()

        # ----- Kho bận (KiemTheMobile#275): tiến trình khác giữ khóa ghi đúng lúc manager nhận lệnh -----
        look = sqlite3.connect(db, isolation_level=None)
        def held(seconds, *args, **kwargs):
            holder = sqlite3.connect(db, isolation_level=None, check_same_thread=False)
            holder.execute('BEGIN IMMEDIATE')
            timer = threading.Timer(seconds, holder.rollback)
            timer.start()
            began = time.monotonic()
            try:
                return call(*args, **kwargs), time.monotonic() - began
            finally:
                timer.join()
                holder.close()
        desired = lambda: look.execute("SELECT desired FROM bots WHERE id='b1'").fetchone()[0]
        audits = lambda action: look.execute('SELECT count(*) FROM audit WHERE action=?', (action,)).fetchone()[0]
        # Bận ngắn: lệnh tự chờ rồi chạy đúng một lần.
        for step, expect in (('start', 'online'), ('stop', 'offline')):
            count = audits('desired')
            (status, body), took = held(.4, 'POST', '/' + step, params={'id': 'b1'})
            assert (status, body, desired(), audits('desired')) == (200, {'id': 'b1', 'desired': expect}, expect, count + 1), (status, body)
            assert took > .3, took
        # Bận lâu: trả lời trong hạn, nói rõ kho bận, chưa ghi gì; gửi lại thì được.
        count = audits('desired')
        (status, body), took = held(3, 'POST', '/start', params={'id': 'b1'})
        assert (status, body) == (503, {'error': 'kho đang bận, thử lại'}), (status, body)
        assert took < 2.5 and desired() == 'offline' and audits('desired') == count, took
        assert call('POST', '/start', params={'id': 'b1'})[0] == 200 and desired() == 'online'
        # Ghi hành vi: file đổi một lần, chỉ dòng lịch sử được làm lại.
        sha = call('GET', '/behavior', params={'scope': 'bot', 'subject': 'b1'})[1]['sha']
        count = audits('behavior_set')
        (status, body), _ = held(.4, 'POST', '/behavior', params={'scope': 'bot', 'subject': 'b1', 'base': sha, 'actor': 'test'}, body={int_key: other})
        assert status == 200 and audits('behavior_set') == count + 1, body
        (status, body), _ = held(3, 'POST', '/behavior', params={'scope': 'bot', 'subject': 'b1', 'base': body['sha'], 'actor': 'test'}, body={int_key: None})
        assert status == 400 and 'đã lưu cấu hình' in body['error'] and not (behavior_dir / 'bots' / 'b1.json').exists(), body
        # Lỗi khác không bị làm lại.
        began = time.monotonic()
        reply, took = call('POST', '/start', params={'id': 'nobody'}), time.monotonic() - began
        assert reply == (400, {'error': 'Bot does not exist'}) and took < 1, (reply, took)     # làm lại thì mất ít nhất 1 giây
        look.close()
    finally:
        p.terminate()
        try:
            out,err = p.communicate(timeout=4)
        except subprocess.TimeoutExpired:
            p.kill();out,err=p.communicate()
        if p.returncode not in (0,-15):
            raise RuntimeError(f'Manager exit {p.returncode}: {err}')
    # ----- behavior-migrate trên bản DB có khóa hành vi cũ (ghi thẳng như bản cũ đã lưu) -----
    db2 = Path(d) / 'old.db'
    with sqlite3.connect(db) as src, sqlite3.connect(db2) as dst:
        src.backup(dst)
    con = sqlite3.connect(db2)
    rename = json.loads((config / 'behavior.migrate.json').read_text(encoding='utf-8'))['settings_rename']
    old_bool = next(k for k, v in rename.items() if schema_file['properties'][v]['type'] == 'boolean')
    list_key = next(k for k, v in schema_file['properties'].items() if v['type'] == 'array' and v.get('x-ordered'))
    order = list(reversed(default_file[list_key]))
    con.executemany('INSERT INTO settings(scope,subject,key,value) VALUES(?,?,?,?)', [
        ('bot', 'b1', old_bool, 'disabled'), ('bot', 'b1', list_key, ','.join(order)),
        ('world', 'qa', int_key, str(other)), ('world', 'qa', 'trace', 'enabled')])
    con.commit()
    knowledge = Path(d) / 'knowledge'
    knowledge.mkdir()
    table = json.loads((config / 'behavior.migrate.json').read_text(encoding='utf-8'))
    hunt = next(f for f in table['files'] if len(f['fields']) == 1 and 'skip' not in f and 'word' not in f)
    hunt_key = hunt['fields'][0]
    hunt_spec = schema_file['properties'][hunt_key]
    hunt_value = hunt_spec['minimum'] if default_file[hunt_key] != hunt_spec['minimum'] else hunt_spec['maximum']
    (knowledge / hunt['file']).write_text(f'{hunt_value}\n')
    mig_dir = Path(d) / 'mig'
    shutil.copytree(behavior_dir, mig_dir)
    shutil.rmtree(mig_dir / 'bots', ignore_errors=True)
    shutil.rmtree(mig_dir / 'worlds', ignore_errors=True)
    # Giá trị sai: dừng, không ghi gì.
    con.execute("INSERT INTO settings(scope,subject,key,value) VALUES('group','helpers',?,'x')", (int_key,))
    con.commit()
    r = subprocess.run([str(manager), 'behavior-migrate', str(db2), str(mig_dir), str(knowledge), 'qa'],
                       capture_output=True, text=True, timeout=10)
    assert r.returncode == 1 and 'behavior-migrate=FAIL' in r.stdout and int_key in r.stdout, r.stdout + r.stderr
    assert not (mig_dir / 'bots').exists() and not (mig_dir / 'worlds').exists()
    con.execute("DELETE FROM settings WHERE scope='group'")
    con.commit()
    r = subprocess.run([str(manager), 'behavior-migrate', str(db2), str(mig_dir), str(knowledge), 'qa'],
                       capture_output=True, text=True, timeout=10)
    assert r.returncode == 0 and 'behavior-migrate=PASS files=2 settings_removed=3' in r.stdout, r.stdout + r.stderr
    assert json.loads((mig_dir / 'bots' / 'b1.json').read_text()) == {rename[old_bool]: False, list_key: order}
    assert json.loads((mig_dir / 'worlds' / 'qa.json').read_text()) == {int_key: other, hunt_key: hunt_value}
    left = con.execute('SELECT scope,subject,key FROM settings ORDER BY 1,2,3').fetchall()
    assert ('world', 'qa', 'trace') in left and not any(k in (old_bool, list_key, int_key) for _, _, k in left), left
    audits = con.execute("SELECT bot_id FROM audit WHERE action='behavior_set' AND detail LIKE '%\"actor\":\"migrate\"%'").fetchall()
    assert sorted(a[0] for a in audits) == ['bot:b1', 'world:qa'], audits
    con.close()
    # overrides_drop (KiemTheMobile#298): khóa đã bỏ khỏi schema được xóa khỏi file ghi đè, khóa khác giữ nguyên.
    drop = table['overrides_drop']
    assert drop and not any(k in schema_file['properties'] for k in drop), drop
    (mig_dir / 'groups').mkdir(exist_ok=True)
    b1, helpers, qa, gone = (mig_dir / 'bots' / 'b1.json', mig_dir / 'groups' / 'helpers.json',
                             mig_dir / 'worlds' / 'qa.json', mig_dir / 'bots' / 'da-xoa.json')
    b1.write_text(json.dumps({drop[0]: 20000, rename[old_bool]: False}))
    helpers.write_text(json.dumps({drop[1]: 60000}))
    qa.write_text(json.dumps({drop[1]: 60000, int_key: other}))
    gone.write_text(json.dumps({drop[0]: 20000}))   # bot không còn trong store
    migrate = lambda: subprocess.run([str(manager), 'behavior-migrate', str(db2), str(mig_dir)],
                                     capture_output=True, text=True, timeout=10)
    # Khóa lạ khác vẫn báo lỗi, và báo trước khi ghi file nào.
    odd = mig_dir / 'groups' / 'la.json'
    odd.write_text('{"khoa_la": 1}')
    before = [f.read_text() for f in (b1, helpers, qa, gone)]
    r = migrate()
    assert r.returncode == 1 and 'khoa_la' in r.stdout, r.stdout + r.stderr
    assert [f.read_text() for f in (b1, helpers, qa, gone)] == before
    odd.unlink()
    r = migrate()
    assert r.returncode == 0 and 'behavior-migrate=PASS files=4' in r.stdout, r.stdout + r.stderr
    assert f'dropped={drop[0]} scope=bot subject=b1' in r.stdout and f'dropped={drop[1]} scope=group subject=helpers' in r.stdout, r.stdout
    assert json.loads(b1.read_text()) == {rename[old_bool]: False} and json.loads(qa.read_text()) == {int_key: other}
    assert not helpers.exists() and not gone.exists(), 'file chỉ có khóa đã bỏ thì xóa'
    r = migrate()
    assert r.returncode == 0 and 'files=0' in r.stdout and 'dropped=' not in r.stdout, 'chạy lại không đổi gì: ' + r.stdout
print('manager-http-test=PASS auth=401 config-precedence=PASS bot-lifecycle=PASS audit=PASS '
      'behavior=200/409/422 history=PASS rollback=PASS migrate=PASS')
