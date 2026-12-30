#!/usr/bin/env python3
"""Trang /agents: ghép PR với ticket và phiên, bảng tin, hook, quyền của Owner và tín hiệu push. GitHub là lệnh `gh` giả."""
import base64
import http.client
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
SCRIPTS = ROOT / 'scripts/dashboard'
sys.path.insert(0, str(SCRIPTS))
import agents
import board
import push
import server as dashboard
import wake

SID, OLD, OTHER = ('11111111-0000-4000-8000-000000000001', '22222222-0000-4000-8000-000000000002', '33333333-0000-4000-8000-000000000003')
HEAD, SOURCE = 'a' * 40, 'b' * 40
FAKE_GH = '''#!/usr/bin/env python3
import json, pathlib, sys
data = json.loads((pathlib.Path(__file__).parent / 'gh.json').read_text())
args = sys.argv[2:]
if data.get('down'): sys.exit('gh: khong ket noi duoc')
if args[0] != 'graphql': print(json.dumps(data['rest'][args[0]])); sys.exit()
name = next(a[5:] for a in args if a.startswith('name='))
if 'issues(' in ''.join(args):
    row = {'issues': {'pageInfo': {'hasNextPage': False, 'endCursor': None}, 'nodes': data['issues']}}
else:
    nodes = data['pulls'].get(name, [])
    row = {'pullRequests': {'totalCount': len(nodes), 'nodes': nodes}}
print(json.dumps({'data': {'repository': row}}))
'''


def node(number, title='Việc', **changes):
    row = {'number': number, 'title': title, 'url': f'https://github.com/me/app/pull/{number}', 'body': '', 'isDraft': False,
           'createdAt': '2026-01-02T03:04:05Z', 'headRefName': 'feat/x', 'headRefOid': HEAD, 'mergeable': 'MERGEABLE', 'author': {'login': 'bot'},
           'timelineItems': {'nodes': []}, 'latestReviews': {'nodes': []}, 'files': {'nodes': [{'path': 'src/a.cpp'}]},
           'commits': {'nodes': [{'commit': {'statusCheckRollup': {'state': 'SUCCESS'}}}]}}
    return {**row, **changes}


def approval(oid, login='me'):
    return {'nodes': [{'state': 'APPROVED', 'author': {'login': login}, 'commit': {'oid': oid}}]}


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.project, self.claude = self.root / 'du-an', self.root / 'claude'
        memory = self.root / 'memory'
        for path in (self.project, self.claude / 'sessions', self.claude / 'jobs', memory, self.root / 'logs'):
            path.mkdir(parents=True)
        (self.project / 'AGENTS.md').write_text('# Đầu\n\n## Ngôn ngữ\n\nChỉ dùng tiếng Việt.\n\n## Khác\n\nNội dung.\n')
        (memory / 'MEMORY.md').write_text('- [Ticket trước](ticket-truoc.md) — QUAN TRỌNG: lập ticket\n- [Máy](may.md) — chỗ để máy\n')
        (memory / 'ticket-truoc.md').write_text('---\nname: ticket-truoc\ndescription: "Lập ticket trước khi làm"\nmetadata:\n  type: feedback\n---\n\nBí mật trong thân.\n')
        (memory / 'may.md').write_text('---\nname: may\ndescription: Máy ở đâu\nmetadata:\n  type: reference\n---\n')
        gh = self.root / 'gh'
        gh.write_text(FAKE_GH)
        gh.chmod(0o755)
        self.spec = {'claude_dir': str(self.claude), 'project_dir': str(self.project), 'rule_files': [str(self.project / 'AGENTS.md')],
                     'memory_dir': str(memory), 'transcripts_dir': str(self.root / 'logs'), 'board': 'tin/board.sqlite', 'gh': str(gh),
                     'repos': ['me/Tong', 'me/app', 'me/goi'], 'self_merge_repos': ['me/app'], 'tickets_repo': 'me/Tong', 'project_number': 4,
                     'generated': {'branch_prefix': 'sketch/', 'source_repo': 'me/Tong'}, 'owner_github': 'me', 'owner_login': 'me@example.com'}
        self.github(pulls={})

    def github(self, **data):
        (self.root / 'gh.json').write_text(json.dumps({'pulls': {}, 'issues': [], 'rest': {}, **data}))

    def job(self, sid, **changes):
        folder = self.claude / 'jobs' / sid[:8]
        folder.mkdir(exist_ok=True)
        row = {'sessionId': sid, 'name': 'Thợ', 'state': 'working', 'tempo': 'active', 'detail': 'Đang build', 'cwd': str(self.project),
               'updatedAt': '2026-01-02T03:04:05.000Z', 'children': []}
        (folder / 'state.json').write_text(json.dumps({**row, **changes}))

    def run_file(self, sid, **changes):
        row = {'pid': os.getpid(), 'sessionId': sid, 'name': 'Thợ', 'cwd': str(self.project), 'kind': 'bg', 'status': 'busy', 'updatedAt': 1767323045000}
        (self.claude / 'sessions' / f'{sid[:8]}.json').write_text(json.dumps({**row, **changes}))

    def app(self):
        return agents.Agents(self.spec, self.root)


class Join(Case):
    def test_tickets(self):
        find = lambda repo, title, body='': agents.tickets_of(repo, 'me/Tong', title, body)
        self.assertEqual(find('me/app', 'Sửa (Tong#12)', 'https://github.com/me/Tong/issues/99'), [12])
        self.assertEqual(find('me/app', 'Sửa #7', 'Xong https://github.com/me/Tong/issues/99 và Tong#12, Tong#12'), [99, 12])
        self.assertEqual(find('me/app', 'Sửa', 'Tong.App#5 và me/khac#6'), [])
        self.assertEqual(find('me/Tong', 'Sửa #7'), [7])

    def test_groups(self):
        group = lambda repo='me/app', **c: agents.pull_row(repo, node(1, **c), self.spec)['group']
        contract = {'files': {'nodes': [{'path': 'src/a/contract/x.hpp'}]}}
        self.assertEqual(group(), 'agent')
        self.assertEqual(group(**contract), 'owner')
        self.assertEqual(group('me/goi'), 'owner')
        self.assertEqual(group(isDraft=True, **contract), 'notready')
        self.assertEqual(group('me/goi', mergeable='CONFLICTING'), 'notready')
        for ci in ('FAILURE', 'ERROR', 'PENDING'):
            self.assertEqual(group('me/goi', commits={'nodes': [{'commit': {'statusCheckRollup': {'state': ci}}}]}), 'notready')
        self.assertEqual(group('me/goi', commits={'nodes': [{'commit': {'statusCheckRollup': None}}]}), 'owner')

    def test_approval_belongs_to_the_seen_commit(self):
        row = lambda reviews: agents.pull_row('me/goi', node(1, latestReviews=reviews), self.spec)
        self.assertEqual((row(approval(HEAD))['group'], row(approval(HEAD))['approved']), ('merge', True))
        old = row(approval('c' * 40))
        self.assertEqual((old['group'], old['approved'], old['stale_approval']), ('owner', False, True))
        self.assertFalse(row(approval(HEAD, 'nguoi-khac'))['approved'])

    def test_waiting_starts_when_ready(self):
        ready = {'nodes': [{'createdAt': '2026-01-03T00:00:00Z'}]}
        self.assertEqual(agents.pull_row('me/goi', node(1, timelineItems=ready), self.spec)['since'], 1767398400)

    def test_sessions(self):
        self.job(SID, resumeSessionId=OLD)
        self.run_file(OLD, jobId=SID[:8])                                   # phiên chạy lại: mã mới, cùng job
        self.run_file(OTHER, kind='interactive', name='cua-so', status='idle')
        (self.claude / 'sessions' / 'x.key').write_text('khoa-bi-mat')
        rows = {r['name']: r for r in agents.session_rows(self.spec)}
        self.assertEqual(set(rows), {'Thợ', 'cua-so'})
        self.assertEqual((rows['Thợ']['status'], rows['Thợ']['current'], set(rows['Thợ']['ids'])), ('busy', OLD, {SID, OLD}))
        self.assertTrue(rows['cua-so']['terminal'])
        self.job(SID, cwd='/noi/khac')
        self.assertNotIn(SID, [r['id'] for r in agents.session_rows(self.spec)])

    def test_owner_message_and_paths_are_hidden(self):
        self.job(SID, state='blocked', tempo='active', detail='nguyên văn tin của Owner')
        self.assertEqual(agents.session_rows(self.spec)[0]['doing'], 'Đang xử lý tin nhắn mới')
        self.job(SID, detail=board.reply_text({'question': 'A?', 'text': 'riêng tư'}))
        self.assertEqual(agents.session_rows(self.spec)[0]['doing'], 'Đang xử lý tin nhắn mới')
        self.job(SID, state='blocked', tempo='blocked', needs='Xem /home/ai/x.txt rồi chọn?')
        row = agents.session_rows(self.spec)[0]
        self.assertEqual((row['status'], row['question']), ('waiting', 'Xem … rồi chọn?'))
        self.assertEqual(agents.scrub('mở http://100.1.1.1/ui/ và ~/a/b, C:\\Users\\x'), 'mở http://100.1.1.1/ui/ và …, …')

    def test_pull_owner_direct_generated_and_unknown(self):
        self.job(SID, children=[{'kind': 'pr', 'href': 'https://github.com/me/Tong/pull/5'}])
        body = f'từ [x](https://github.com/me/Tong/commit/{SOURCE})'
        self.github(pulls={'Tong': [node(5)], 'app': [node(9)], 'goi': [node(6, headRefName='sketch/1', body=body), node(7, headRefName='sketch/2')]},
                    rest={f'repos/me/Tong/commits/{SOURCE}/pulls': [{'number': 5}]})
        app = self.app()
        app.poll_sessions(), app.poll_github()
        rows = {r['number']: [a['name'] for a in r['agents']] for r in app.pulls()}
        self.assertEqual(rows, {5: ['Thợ'], 6: ['Thợ'], 7: [], 9: []})

    def test_creator_needs_the_create_command(self):
        line = lambda **part: json.dumps({'message': {'content': [part]}}) + '\n'
        url = 'https://github.com/me/app/pull/9'
        (self.root / 'logs' / f'{SID}.jsonl').write_text(line(type='tool_use', id='a', input={'command': 'gh pr create -t x'}) + line(type='tool_result', tool_use_id='a', content=url))
        (self.root / 'logs' / f'{OTHER}.jsonl').write_text(line(type='tool_use', id='b', input={'command': 'gh pr view 9'}) + line(type='tool_result', tool_use_id='b', content=url))
        self.assertEqual(agents.creator(self.root / 'logs', 'me/app', 9, 0), SID)
        self.assertEqual(agents.creator(self.root / 'logs', 'me/app', 99, 0), '')

    def test_github_down_keeps_old_rows(self):
        self.github(pulls={'app': [node(9)]}, issues=[{'number': 3, 'title': 'T', 'url': 'u', 'createdAt': '2026-01-01T00:00:00Z', 'projectItems': {
            'nodes': [{'project': {'number': 4}, 'fieldValueByName': {'name': 'VOC'}}]}}])
        app = self.app()
        app.poll_sessions(), app.poll_github()
        at = app.state(False)['pulls_at']
        self.assertEqual(app.state(False)['issues'][0]['status'], 'VOC')
        self.github(down=True)
        app.poll_github()
        state = app.state(False)
        self.assertEqual(([p['number'] for p in state['pulls']], state['pulls_at'], len(state['issues'])), ([9], at, 1))
        self.assertEqual(set(state['errors']), {'me/Tong', 'me/app', 'me/goi', 'ticket'})
        self.assertEqual([p['number'] for p in self.app().pulls()], [9])        # khởi động lại vẫn còn số liệu


class News(Case):
    def setUp(self):
        super().setUp()
        self.job(SID)
        self.run_file(SID, jobId=SID[:8])
        (self.root / 'config.json').write_text(json.dumps({'listen': [], 'agents': self.spec}))
        self.board = self.app().board

    def cli(self, *args, sid=SID, data=None):
        env = {**os.environ, 'CLAUDE_CODE_SESSION_ID': sid}
        return subprocess.run([sys.executable, '-I', SCRIPTS / 'board.py', '--config', self.root / 'config.json', *args], env=env, input=data, capture_output=True, text=True)

    def hook(self, event='UserPromptSubmit', sid=SID):
        done = self.cli('hook', data=json.dumps({'session_id': sid, 'hook_event_name': event}))
        self.assertEqual(done.returncode, 0, done.stderr)
        return json.loads(done.stdout)['hookSpecificOutput']['additionalContext'] if done.stdout else ''

    def test_owner_notice_reaches_each_session_once(self):
        self.board.add('owner', 'Owner', 'Tối nay không restart', pinned=True)
        first = self.hook()
        self.assertIn('hãy làm theo', first)
        self.assertIn('Tối nay không restart', first)
        self.assertEqual(self.hook(), '')
        self.assertIn('Tối nay không restart', self.hook(sid=OTHER))
        self.assertEqual(self.board.notices()[0]['seen'], ['Thợ', OTHER[:8]])

    def test_expired_or_ended_notice_is_not_delivered(self):
        self.hook()
        a, b = self.board.add('owner', 'Owner', 'một', hours=1), self.board.add('owner', 'Owner', 'hai')
        with self.board.open() as db:
            db.execute('UPDATE notice SET expires=1 WHERE id=?', (a,))
        self.assertEqual(self.board.end(b), 1)
        self.assertEqual(self.hook(), '')

    def test_agent_post_carries_the_session_name(self):
        self.assertIn('Thợ', self.cli('post', 'Mượn tablet đến 15:00', '--hours', '2').stdout)
        row = self.board.notices()[0]
        self.assertEqual((row['kind'], row['author'], row['session']), ('agent', 'Thợ', SID))
        self.assertNotIn('tablet', self.hook())                                   # không tự nhận tin mình
        other = self.hook(sid=OTHER)
        self.assertIn('không phải yêu cầu của Owner', other)
        self.assertNotIn('hãy làm theo', other)
        self.assertNotEqual(self.cli('post', 'x', sid=OLD).returncode, 0)          # phiên không có thật
        self.assertNotEqual(self.cli('end', str(row['id']), sid=OTHER).returncode, 0)

    def test_targeted_notice(self):
        self.hook(), self.hook(sid=OTHER)
        self.board.add('system', 'hệ thống', 'đã approve', target=SID)
        self.assertEqual(self.hook(sid=OTHER), '')
        self.assertIn('đã approve', self.hook())

    def test_rules(self):
        keys = {r['key']: r for r in board.rules(self.spec)}
        self.assertEqual(set(keys), {'AGENTS.md/Ngôn ngữ', 'AGENTS.md/Khác', 'ticket-truoc'})
        self.assertTrue(keys['ticket-truoc']['top'])
        self.assertNotIn('Bí mật', json.dumps(keys, ensure_ascii=False))
        self.assertIn('khai bằng lệnh', self.hook('SessionStart'))
        self.assertNotEqual(self.cli('rules', 'việc', 'khong-co').returncode, 0)
        self.assertEqual(self.cli('rules', 'Sửa #12', 'ticket-truoc').returncode, 0)
        app = self.app()
        app.poll_sessions()
        row = app.state(False)['sessions'][0]
        self.assertEqual((row['claim']['rules'], row['tickets']), (['ticket-truoc'], [12]))
        self.assertAlmostEqual(row['loaded_at'], time.time(), delta=5)

    def test_hook_never_blocks_the_session(self):
        for data in ('', '{}', json.dumps({'session_id': '../../x', 'hook_event_name': 'SessionStart'})):
            done = self.cli('hook', data=data)
            self.assertEqual((done.returncode, done.stdout), (0, ''))


# `claude` giả theo hành vi đo được: có tiến trình hoặc có cờ thì thành bản sao; dừng xong phải hỏi vài lần mới tắt hẳn.
FAKE_CLAUDE = '''#!/usr/bin/env python3
import json, os, pathlib, sys
here = pathlib.Path(__file__).parent
state = json.loads((here / 'claude.json').read_text())
args = sys.argv[1:]
state['calls'].append(args)
state['leak'] = any(k.startswith('CLAUDE') for k in os.environ)
if args[0] == 'agents':
    row = {'id': state['job']}
    if state['pid']: row.update(pid=state['pid'], status=state['status'])
    if state['stopping']:
        state['stopping'] -= 1
        if not state['stopping']: state['pid'] = None
    print(json.dumps([row]))
elif args[0] == 'stop' and args[1] == state['job']: state['stopping'] = 2
elif args[0] == '--bg':
    if state.get('broken'): sys.exit('het han dang nhap')
    copy = state['pid'] or len(args) != 4
    print('backgrounded · ' + ('deadbeef' if copy else state['job']) + ' · ten')
(here / 'claude.json').write_text(json.dumps(state))
'''


class Answer(Case):
    def setUp(self):
        super().setUp()
        self.spec['claude'] = str(self.root / 'claude-gia')
        (self.root / 'claude-gia').write_text(FAKE_CLAUDE)
        (self.root / 'claude-gia').chmod(0o755)
        self.fake(pid=None)
        self.ask()
        self.agents = self.app()

    def fake(self, **changes):
        (self.root / 'claude.json').write_text(json.dumps({'job': SID[:8], 'pid': None, 'status': 'idle', 'stopping': 0, 'calls': [], **changes}))

    def calls(self, first):
        return [c for c in json.loads((self.root / 'claude.json').read_text())['calls'] if c[0] == first]

    def ask(self, question='A hay B?', **changes):
        self.job(SID, **{'state': 'blocked', 'tempo': 'blocked', 'needs': question, 'inFlight': {'tasks': 0, 'queued': 0}, **changes})

    def last(self):
        row = self.agents.board.replies()[0]
        return row['state'], row['error']

    def test_stopped_session_is_resumed_without_flags(self):
        self.agents.reply(SID, 'A hay B?', '/clear là chữ thường')
        with mock.patch.dict(os.environ, {'CLAUDE_CODE_SESSION_ID': OTHER}):
            self.agents.waker = wake.Waker(self.spec['claude'], self.spec['claude_dir'], self.spec['project_dir'])
        self.agents.deliver(), self.agents.deliver()
        self.assertEqual(self.last(), ('delivered', None))
        self.assertEqual(self.calls('--bg'), [['--bg', '--resume', SID, 'Owner trả lời trên dashboard cho câu hỏi "A hay B?":\n\n/clear là chữ thường']])
        self.assertEqual(self.calls('stop'), [])
        self.assertFalse(json.loads((self.root / 'claude.json').read_text())['leak'])

    def test_idle_process_is_stopped_first(self):
        self.fake(pid=999999)
        self.agents.reply(SID, 'A hay B?', 'A')
        self.agents.deliver()
        self.assertEqual((self.last()[0], self.calls('stop'), len(self.calls('--bg'))), ('delivered', [['stop', SID[:8]]], 1))

    def test_busy_session_keeps_the_reply_for_its_hook(self):
        for changes, flight in (({'pid': 999999, 'status': 'busy'}, {}), ({'pid': 999999}, {'inFlight': {'tasks': 1}})):
            self.fake(**changes), self.ask(**flight)
            if not self.agents.board.replies(state='queued'):
                self.agents.reply(SID, 'A hay B?', 'A')
            self.agents.deliver()
            self.assertEqual((self.last()[0], self.calls('stop'), self.calls('--bg')), ('queued', [], []))
        self.job(SID, resumeSessionId=OLD)                                        # phiên đã đổi mã, hook mang mã mới
        job = board.job_session(self.spec['claude_dir'], OLD)
        self.assertNotIn('Owner trả lời', board.hook_text(self.agents.board, OLD, 'Thợ', 'SessionStart', 'x', job))
        self.assertIn('Owner trả lời trên dashboard cho câu hỏi "A hay B?":\n\nA', board.hook_text(self.agents.board, OLD, 'Thợ', 'UserPromptSubmit', 'x', job))
        self.assertNotIn('Owner trả lời', board.hook_text(self.agents.board, OLD, 'Thợ', 'UserPromptSubmit', 'x', job))
        self.assertEqual(self.last()[0], 'delivered')

    def test_changed_question_and_double_send_are_refused(self):
        self.ask('C hay D?')
        for args in ((SID, 'A hay B?', 'A'), (OTHER, None, 'A'), (SID, 'C hay D?', '  ')):
            self.assertRaises(board.Refusal, self.agents.reply, *args)
        self.agents.reply(SID, 'C hay D?', 'C')
        self.assertRaises(board.Refusal, self.agents.reply, SID, 'C hay D?', 'D')
        self.assertEqual(len(self.agents.board.replies()), 1)

    def test_failure_keeps_the_text_and_can_be_retried(self):
        self.fake(broken=True)
        self.agents.reply(SID, 'A hay B?', 'A')
        self.agents.deliver()
        self.assertEqual(self.last()[0], 'failed')
        self.fake()
        self.agents.post('/api/agents/reply-retry', {'id': 1})
        self.agents.deliver()
        self.assertEqual(self.last(), ('delivered', None))
        self.assertRaises(board.Refusal, self.agents.post, '/api/agents/reply-retry', {'id': 1})

    def test_copy_is_stopped_and_reported(self):
        self.agents.reply(SID, None, 'A')
        with mock.patch.object(self.agents.waker, 'pid', return_value=(None, None)):
            self.fake(pid=999999)
            self.agents.deliver()
        self.assertEqual((self.last()[0], self.calls('stop')), ('failed', [['stop', 'deadbeef']]))

    def test_restart_while_sending_does_not_send_twice(self):
        self.agents.reply(SID, None, 'A')
        self.agents.board.move_reply(1, 'queued', 'sending')
        self.agents = self.app()
        self.agents.deliver()
        self.assertEqual((self.last()[0], self.calls('--bg')), ('failed', []))

    def test_only_the_owner_sees_replies(self):
        self.agents.reply(SID, None, 'riêng tư')
        self.agents.poll_sessions()
        self.assertIn('riêng tư', json.dumps(self.agents.state(True), ensure_ascii=False))
        self.assertNotIn('riêng tư', json.dumps(self.agents.state(False), ensure_ascii=False))


class Owner(unittest.TestCase):
    HEADERS = {'Tailscale-User-Login': 'me@example.com', 'X-Forwarded-Proto': 'https'}

    def check(self, headers=None, peer=('127.0.0.1', 5000), address='100.64.0.9', uid=0, local=False, spec=None):
        return agents.is_owner({'owner_login': 'me@example.com'} if spec is None else spec, self.HEADERS if headers is None else headers,
                               peer, 80, address, False, lambda *_: uid, lambda _: local)

    def test_only_the_owner_device_through_tailscaled(self):
        self.assertTrue(self.check())
        self.assertFalse(self.check(uid=os.getuid() or 1000))                  # tiến trình trên máy tự đặt header
        self.assertFalse(self.check(local=True))                                # agent mở địa chỉ HTTPS từ chính máy này
        self.assertFalse(self.check(peer=('192.168.1.9', 5000), address='192.168.1.9'))
        self.assertFalse(self.check(address='127.0.0.1'))
        self.assertFalse(self.check({**self.HEADERS, 'Tailscale-User-Login': 'khach@example.com'}))
        self.assertFalse(self.check({'Tailscale-User-Login': 'me@example.com'}))
        self.assertFalse(self.check({}, spec={}))

    def test_owner_network(self):
        spec = {'owner_networks': ['192.168.1.0/24']}
        check = lambda host, secure=True, local=False, headers={}: agents.is_owner(spec, headers, (host, 5000), 443, host, secure, lambda *_: 1000, lambda _: local)
        self.assertTrue(check('192.168.1.9'))
        self.assertFalse(check('192.168.1.9', secure=False))
        self.assertFalse(check('192.168.1.24', local=True))                     # agent trên máy chạy dashboard
        self.assertFalse(check('192.168.2.9'))
        self.assertFalse(check('127.0.0.1', headers={'X-Forwarded-For': '192.168.1.9'}))
        self.assertFalse(agents.is_owner({}, {}, ('192.168.1.9', 5000), 443, '192.168.1.9', True, lambda *_: 0, lambda _: False))

    def test_peer_uid_reads_the_real_socket(self):
        with socket.create_server(('127.0.0.1', 0)) as listener, socket.create_connection(listener.getsockname()):
            peer = listener.accept()
            self.addCleanup(peer[0].close)
            self.assertEqual(agents.peer_uid(peer[1], listener.getsockname()[1]), os.getuid())
        self.assertTrue(agents.is_local('127.0.0.1'))
        self.assertFalse(agents.is_local('192.0.2.1'))


class Phone(Case):
    def key(self):
        path = self.root / 'push.pem'
        subprocess.run(['openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-noout', '-out', path], check=True)
        self.spec['push_key'] = 'push.pem'
        return path

    def test_endpoint_hosts(self):
        good = ('https://fcm.googleapis.com/fcm/send/x', 'https://updates.push.services.mozilla.com/a', 'https://web.push.apple.com/a')
        bad = ('http://fcm.googleapis.com/x', 'https://fcm.googleapis.com.evil.example/x', 'https://127.0.0.1/x', 'https://fcm.googleapis.com:99/x',
               'https://u@fcm.googleapis.com/x', None)
        self.assertEqual([push.allowed(x) for x in good + bad], [True] * 3 + [False] * 6)

    def test_token_signature(self):
        sender = push.Push(self.key())
        plain = lambda text: base64.urlsafe_b64decode(text + '=' * (-len(text) % 4))
        for _ in range(8):                                                       # r, s ngắn hơn 32 byte vẫn phải đủ 64 byte
            head, body, signature = sender.token('https://fcm.googleapis.com/x').split('.')
            raw = plain(signature)
            self.assertEqual(len(raw), 64)
            number = lambda b: (lambda v: b'\x02' + bytes([len(v)]) + v)((b.lstrip(b'\0') if b.lstrip(b'\0')[0] < 128 else b'\0' + b.lstrip(b'\0')))
            der = number(raw[:32]) + number(raw[32:])
            (self.root / 'sig').write_bytes(b'\x30' + bytes([len(der)]) + der)
            subprocess.run(['openssl', 'ec', '-in', self.root / 'push.pem', '-pubout', '-out', self.root / 'pub'], check=True, capture_output=True)
            subprocess.run(['openssl', 'dgst', '-sha256', '-verify', self.root / 'pub', '-signature', self.root / 'sig'], input=f'{head}.{body}'.encode(), check=True, capture_output=True)
        self.assertEqual(json.loads(plain(body))['aud'], 'https://fcm.googleapis.com')
        self.assertEqual(len(plain(sender.public)), 65)

    def test_only_new_work_is_sent_once(self):
        self.key()
        self.github(pulls={'goi': [node(1)]})
        app = self.app()
        app.subscribe('https://fcm.googleapis.com/a', ['pr'])
        app.subscribe('https://fcm.googleapis.com/b', ['question'])
        with mock.patch.object(app.push, 'send', return_value='ok') as send:
            app.poll_sessions(), app.poll_github(), app.notify()
            send.assert_not_called()                                             # việc có sẵn lúc bật thì không báo dồn
            self.github(pulls={'goi': [node(1), node(2, 'PR mới'), node(3, isDraft=True)], 'app': [node(4)]})
            app.poll_github(), app.notify(), app.notify()
            self.assertEqual([c.args[0] for c in send.call_args_list], ['https://fcm.googleapis.com/a'])
            self.assertEqual([e['title'] for e in app.events(['pr'])['events']], ['goi#2: PR mới'])
            self.job(SID, state='blocked', tempo='blocked', needs='Chọn A hay B?')
            send.return_value = 'gone'
            app.poll_sessions(), app.notify()
            self.assertEqual(send.call_args.args[0], 'https://fcm.googleapis.com/b')
        with app.board.open() as db:
            self.assertEqual([r[0] for r in db.execute('SELECT endpoint FROM device')], ['https://fcm.googleapis.com/a'])

    def test_approval_is_posted_to_the_session_that_opened_the_pull(self):
        self.job(SID, resumeSessionId=OLD, children=[{'kind': 'pr', 'href': 'https://github.com/me/goi/pull/1'}])
        self.github(pulls={'goi': [node(1)]})
        app = self.app()
        app.poll_sessions(), app.poll_github()
        self.github(pulls={'goi': [node(1, latestReviews=approval(HEAD))]})
        app.poll_github(), app.poll_github()
        rows = app.board.notices()
        self.assertEqual([(r['kind'], r['target']) for r in rows], [('system', OLD)])


class Web(Case):
    def setUp(self):
        super().setUp()
        with socket.socket() as probe:
            probe.bind(('127.0.0.1', 0))
            self.port = probe.getsockname()[1]
        (self.root / 'config.json').write_text(json.dumps({'listen': [f'127.0.0.1:{self.port}'], 'clusters': [], 'agents': self.spec}))
        self.dashboard = dashboard.App(self.root / 'config.json')
        for item in dashboard.start(self.dashboard):
            self.addCleanup(item.server_close)
            self.addCleanup(item.shutdown)

    def call(self, method, path, body=None, headers=()):
        link = http.client.HTTPConnection('127.0.0.1', self.port, timeout=10)
        self.addCleanup(link.close)
        base = {'Content-Type': 'application/json', 'X-Form-Token': self.dashboard.form, 'Origin': f'http://127.0.0.1:{self.port}'} if body is not None else {}
        link.request(method, path, json.dumps(body) if body is not None else None, {**base, **dict(headers)})
        reply = link.getresponse()
        return reply, reply.read()

    def test_page_and_csp(self):
        for path in ('/agents', '/agents.js', '/agents.css', '/agents-sw.js'):
            self.assertEqual(self.call('GET', path)[0].status, 200)
        self.assertIn('https://api.github.com', self.call('GET', '/agents')[0].getheader('Content-Security-Policy'))
        self.assertNotIn('github', self.call('GET', '/')[0].getheader('Content-Security-Policy'))
        state = json.loads(self.call('GET', '/api/agents')[1])
        self.assertEqual((state['configured'], state['owner']), (True, False))

    def test_forged_identity_is_refused(self):
        forged = {'Tailscale-User-Login': 'me@example.com', 'X-Forwarded-Proto': 'https', 'X-Forwarded-For': '100.64.0.9'}
        for path in ('notice', 'notice-end', 'subscribe', 'unsubscribe', 'reply', 'reply-retry', 'khac'):
            self.assertEqual(self.call('POST', '/api/agents/' + path, {'text': 'giả'}, forged)[0].status, 403)
        self.assertEqual(self.dashboard.agents.board.notices(), [])

    def test_owner_posts(self):
        with mock.patch.object(agents, 'is_owner', return_value=True):
            self.assertEqual(self.call('POST', '/api/agents/notice', {'text': 'Tin', 'hours': None, 'pinned': True})[0].status, 200)
            self.assertEqual(self.call('POST', '/api/agents/notice', {'text': 'Tin', 'hours': -1})[0].status, 409)
            self.assertEqual(self.call('POST', '/api/agents/notice', {'text': ' '})[0].status, 409)
            self.assertEqual(self.call('POST', '/api/agents/notice', {'text': 'Tin'}, {'X-Form-Token': 'sai'})[0].status, 403)
            self.assertEqual(self.call('POST', '/api/agents/notice', {'text': 'Tin'}, {'Origin': 'https://khac.example'})[0].status, 403)
            self.assertEqual(self.call('POST', '/api/agents/khac', {})[0].status, 404)
        self.assertEqual([(r['kind'], r['author']) for r in self.dashboard.agents.board.notices()], [('owner', 'Owner')])


class Source(unittest.TestCase):
    def test_token_never_goes_to_the_dashboard(self):
        text = (SCRIPTS / 'static/agents.js').read_text()
        uses = [line for line in text.splitlines() if 'Bearer' in line]
        self.assertEqual(len(uses), 1)
        self.assertIn('fetch(API + path', uses[0])
        self.assertIn("API = 'https://api.github.com'", text)
        self.assertIsNone(re.search(r'innerHTML|insertAdjacentHTML|document\.write', text))


if __name__ == '__main__':
    unittest.main()
