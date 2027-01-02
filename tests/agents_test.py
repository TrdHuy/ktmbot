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
import review
import server as dashboard
import wake

SID, OLD, OTHER = ('11111111-0000-4000-8000-000000000001', '22222222-0000-4000-8000-000000000002', '33333333-0000-4000-8000-000000000003')
HEAD, SOURCE = 'a' * 40, 'b' * 40
FAKE_GH = '''#!/usr/bin/env python3
import json, pathlib, sys
data = json.loads((pathlib.Path(__file__).parent / 'gh.json').read_text())
args = sys.argv[2:]
if data.get('down'): sys.exit('gh: khong ket noi duoc')
if args[0] != 'graphql':
    if args[0] not in data['rest']: sys.exit('gh: Not Found (HTTP 404)')
    print(json.dumps(data['rest'][args[0]])); sys.exit()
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
           'createdAt': '2026-01-02T03:04:05Z', 'headRefName': f'feat/{number}', 'baseRefName': 'master', 'headRefOid': HEAD, 'mergeable': 'MERGEABLE', 'author': {'login': 'bot'},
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
        def group(repo='me/app', need=None, **c):
            return review.group(agents.pull_row(repo, node(1, **c), self.spec), need and {'need': need}, repo == 'me/app')
        contract = {'files': {'nodes': [{'path': 'src/a/contract/x.hpp'}]}}
        checks = lambda state, *contexts: {'commits': {'nodes': [{'commit': {'statusCheckRollup': state and {'state': state, 'contexts': {'nodes': list(contexts)}}}}]}}
        self.assertEqual((group(), group(**contract), group('me/goi')), ('agent', 'owner', 'owner'))
        self.assertEqual(group(isDraft=True, need='review', **contract), 'notready')
        self.assertEqual(group('me/goi', mergeable='CONFLICTING'), 'notready')
        self.assertEqual(group('me/goi', **checks('PENDING')), 'notready')
        self.assertEqual(group('me/goi', **checks('FAILURE')), 'owner')           # CI đỏ vẫn phải hiện cho Owner
        self.assertEqual(group('me/goi', **checks(None)), 'owner')
        self.assertEqual([group('me/goi', need=n) for n in board.NEEDS], ['owner', 'owner', 'hold', 'agent'])
        self.assertEqual(group(need='none', **contract), 'owner')                 # contract thì agent không tự miễn duyệt được
        self.assertEqual(group(need='review', **checks('PENDING')), 'owner')
        red = agents.pull_row('me/goi', node(1, **checks('FAILURE', {'name': 'verify', 'conclusion': 'FAILURE'}, {'name': 'x', 'conclusion': 'SUCCESS'}, {'context': 'y', 'state': 'ERROR'})), self.spec)
        self.assertEqual(red['red'], ['verify', 'y'])
        ok, off, bad = [{'name': 'atlas', 'conclusion': c} for c in ('SUCCESS', 'CANCELLED', 'FAILURE')]
        ci = lambda *runs: [agents.pull_row('me/goi', node(1, **checks('FAILURE', *runs)), self.spec)[k] for k in ('ci', 'red')]
        self.assertEqual((ci(off, ok), ci(off), ci(bad, ok)), (['SUCCESS', []], ['FAILURE', ['atlas']], ['FAILURE', ['atlas']]))
        self.assertEqual(ci(off, ok, {'name': 'khác', 'conclusion': None}), ['PENDING', []])

    def test_approval_belongs_to_the_seen_commit(self):
        def row(reviews):
            pull = agents.pull_row('me/goi', node(1, latestReviews=reviews), self.spec)
            return {**pull, 'group': review.group(pull, None, False)}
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

    def test_new_pull_is_looked_up_again_until_found(self):
        self.job(SID)
        old, new = time.time() - 3600, time.time() - 60
        iso = lambda t: time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(t))
        self.github(pulls={'app': [node(8, createdAt=iso(old)), node(9, createdAt=iso(new))]})
        app = self.app()
        app.spec['transcripts_dir'] = str(self.root / 'logs')
        with mock.patch.object(agents, 'creator', return_value='') as look:
            app.poll_sessions(), app.poll_github(), app.poll_github()
            self.assertEqual(sorted(c.args[2] for c in look.call_args_list), ['8', '9', '9'])      # PR cũ chỉ tra một lần
            look.return_value = SID
            app.poll_github()
        self.assertEqual({p['number']: [a['name'] for a in p['agents']] for p in app.pulls()}, {8: [], 9: ['Thợ']})

    def test_creator_through_a_script_is_the_first_to_show_the_link(self):
        line = lambda at, **part: json.dumps({'timestamp': at, 'message': {'content': [part]}}) + '\n'
        out = dict(type='tool_result', content='https://github.com/me/app/pull/9')
        created = agents.stamp('2026-01-02T03:04:05Z')
        (self.root / 'logs' / f'{SID}.jsonl').write_text(line('2026-01-02T03:04:08.1Z', tool_use_id='a', **out))
        (self.root / 'logs' / f'{OTHER}.jsonl').write_text(line('2026-01-02T04:00:00.1Z', tool_use_id='b', **out))
        self.assertEqual(agents.creator(self.root / 'logs', 'me/app', 9, created), SID)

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

    REPORT = ('report', '--pr', 'app#9', '--ticket', '3', '--done', 'Làm x', '--checked', 'Test đạt', '--need', 'review', '--ask', 'Duyệt x', '--blocks', 'app#10: chờ x', '--after', 'app#8')

    def rest(self, *closed):
        pull = lambda n: {'state': 'closed' if n in closed else 'open', 'head': {'sha': HEAD}}
        return {**{f'repos/me/app/pulls/{n}': pull(n) for n in (8, 9, 10)}, **{f'repos/me/app/issues/{n}': {'pull_request': {}} for n in (8, 9, 10)}, 'repos/me/Tong/issues/3': {}}

    def test_report_is_stored_and_checked(self):
        self.github(rest=self.rest())
        done = self.cli(*self.REPORT)
        self.assertEqual(done.returncode, 0, done.stderr)
        row = self.board.reports()['me/app/pull/9']
        self.assertEqual((row['name'], row['session'], row['head'], row['blocks'], row['after']), ('Thợ', SID, HEAD, [['me/app/pull/10', 'chờ x']], ['me/app/pull/8']))
        swap = lambda a, b: [b if x == a else x for x in self.REPORT]
        drop = lambda *names: [x for i, x in enumerate(self.REPORT) if x not in names and (i == 0 or self.REPORT[i - 1] not in names)]
        for bad, why in ((swap('app#9', 'app#77'), 'GitHub không có'), (swap('app#9', 'la#9'), 'Không rõ repo'), (swap('app#8', 'app#9'), 'chính nó'), (swap('3', '4'), 'GitHub không có'),
                         (drop('--ask'), '--ask'), (drop('--blocks'), '--blocks'), (drop('--checked'), '--checked'), (drop('--pr'), '--pr'), (swap('app#10: chờ x', 'app10'), 'Không hiểu')):
            done = self.cli(*bad)
            self.assertNotEqual(done.returncode, 0, bad)
            self.assertIn(why, done.stderr)
        self.github(rest=self.rest(9))
        self.assertIn('không còn mở', self.cli(*self.REPORT).stderr)
        self.assertEqual(list(self.board.reports()), ['me/app/pull/9'])

    def test_missing_report_is_asked_for_once(self):
        self.hook()
        self.board.set_todo({SID: [['me/app/pull/9', 'missing'], ['me/app/pull/8', 'stale']]})
        stop = self.cli('hook', data=json.dumps({'session_id': SID, 'hook_event_name': 'Stop'}))
        self.assertEqual((json.loads(stop.stdout)['decision'], 'app#9' in stop.stdout, 'app#8' in stop.stdout), ('block', True, False))
        self.assertEqual(self.cli('hook', data=json.dumps({'session_id': SID, 'hook_event_name': 'Stop'})).stdout, '')
        self.assertIn('app#8', self.hook())
        self.assertEqual(self.hook(), '')
        self.board.set_todo({SID: [['me/app/pull/10', 'missing']]})
        self.assertEqual(self.cli('hook', data=json.dumps({'session_id': SID, 'hook_event_name': 'Stop', 'stop_hook_active': True})).stdout, '')
        self.board.report('me/app/pull/10', SID, 'Thợ', HEAD, {})
        self.assertEqual(self.hook(), '')                                       # vừa báo cáo xong thì không nhắc nữa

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

    def pass_time(self, seconds):
        with self.agents.board.open() as db:
            db.execute('UPDATE reply SET at=at-?', (seconds,))

    def tell(self, number):
        self.agents.board.reply(SID, 'Thợ', board.APPROVED, f'goi#{number}')

    def approve(self):
        self.agents.poll_sessions()
        for change in ({}, {'latestReviews': approval(HEAD)}):
            self.github(pulls={'goi': [node(1, **change), node(2, **change)]})
            self.agents.poll_github()

    def test_approval_wakes_the_session_once(self):
        self.job(SID, children=[{'kind': 'pr', 'href': f'https://github.com/me/goi/pull/{n}'} for n in (1, 2)])
        self.approve(), self.agents.poll_github()
        self.assertEqual(self.agents.state(True)['pulls'][0]['told']['state'], 'queued')
        self.agents.reply(SID, None, 'Owner vẫn nhắn được')
        self.agents.board.move_reply(2, 'queued', 'delivered')
        self.pass_time(300)
        self.agents.deliver(), self.agents.deliver()
        sent = self.calls('--bg')
        self.assertEqual((len(sent), 'goi#1' in sent[0][-1], 'goi#2' in sent[0][-1], 'Tin tự động' in sent[0][-1]), (1, True, True, True))
        state = self.agents.state(True)
        self.assertEqual((state['pulls'][0]['told']['state'], [r['text'] for r in state['replies']]), ('delivered', ['Owner vẫn nhắn được']))
        self.assertNotIn('told', self.agents.state(False)['pulls'][0])

    def test_scattered_approvals_wake_the_session_once(self):
        self.job(SID)
        for number in (1, 2, 3):
            self.tell(number), self.agents.deliver(), self.pass_time(240), self.agents.deliver()
        self.assertEqual(self.calls('--bg'), [])
        self.pass_time(60), self.agents.deliver(), self.agents.deliver()
        sent = self.calls('--bg')
        self.assertEqual((len(sent), [f'goi#{n}' in sent[0][-1] for n in (1, 2, 3)]), (1, [True] * 3))
        self.assertEqual({r['state'] for r in self.agents.board.replies()}, {'delivered'})

    def test_steady_approvals_are_told_after_the_longest_wait(self):
        self.job(SID)
        for number in range(1, 5):
            self.tell(number), self.pass_time(220), self.agents.deliver()
        self.assertEqual(self.calls('--bg'), [])                                  # 880 giây
        self.tell(5), self.pass_time(20), self.agents.deliver()
        self.assertEqual((len(self.calls('--bg')), 'goi#5' in self.calls('--bg')[0][-1]), (1, True))

    def test_busy_session_takes_approvals_without_waiting(self):
        self.job(SID), self.fake(pid=999999, status='busy')
        self.tell(1), self.pass_time(2000), self.agents.deliver()
        self.assertEqual((self.last()[0], self.calls('--bg')), ('queued', []))
        self.tell(2)
        text = board.hook_text(self.agents.board, SID, 'Thợ', 'UserPromptSubmit', 'x', SID)
        self.agents.deliver()
        self.assertEqual(('goi#1' in text, 'goi#2' in text, self.calls('--bg')), (True, True, []))

    def test_owner_message_goes_now_and_takes_the_approvals(self):
        self.tell(1)
        self.agents.reply(SID, 'A hay B?', 'chọn A')
        self.agents.deliver(), self.agents.deliver()
        sent = self.calls('--bg')
        self.assertEqual((len(sent), sent[0][-1].index('chọn A') < sent[0][-1].index('goi#1')), (1, True))
        self.assertEqual({r['state'] for r in self.agents.board.replies()}, {'delivered'})

    def test_page_shows_when_the_session_will_be_told(self):
        self.job(SID, children=[{'kind': 'pr', 'href': 'https://github.com/me/goi/pull/1'}])
        self.approve()
        told = next(p for p in self.agents.state(True)['pulls'] if p['number'] == 1)['told']
        self.assertEqual(told['wake_at'], told['at'] + 300)

    def test_approval_waits_while_the_session_asks_the_owner(self):
        self.ask(children=[{'kind': 'pr', 'href': 'https://github.com/me/goi/pull/1'}])
        self.approve(), self.pass_time(2000), self.agents.deliver()
        self.assertEqual((self.last()[0], self.calls('--bg')), ('queued', []))
        self.agents.reply(SID, 'A hay B?', 'A')                   # tin tự báo không chặn Owner trả lời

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


class Table(Case):
    """Chuỗi 1 <- 2 <- 3 (xếp chồng), PR 1 còn chặn ticket #5, PR 4 riêng lẻ, PR 9 đã đóng."""
    def setUp(self):
        super().setUp()
        self.job(SID, children=[{'kind': 'pr', 'href': f'https://github.com/me/goi/pull/{n}'} for n in (1, 2, 4)])
        self.job(OTHER, name='Bạn', state='blocked', tempo='blocked', needs='A hay B?', children=[{'kind': 'pr', 'href': 'https://github.com/me/goi/pull/3'}])
        self.nodes = [node(1), node(2, baseRefName='feat/1'), node(3, baseRefName='feat/2'), node(4)]
        self.issue = {'number': 5, 'title': 'Việc sau', 'url': 'u5', 'createdAt': '2026-01-01T00:00:00Z', 'projectItems': {'nodes': []}}
        self.load()
        self.agents = self.app()
        self.agents.poll_sessions(), self.agents.poll_github()

    def load(self):
        self.github(pulls={'goi': self.nodes}, issues=[self.issue])

    def report(self, number, head=HEAD, **changes):
        body = {'tickets': [5], 'done': 'x', 'checked': 'y', 'need': 'review', 'ask': 'Duyệt', 'blocks': [], 'after': [], 'ci_note': '', **changes}
        self.agents.board.report(f'me/goi/pull/{number}', SID, 'Thợ', head, body)

    def rows(self):
        state = self.agents.state(True)
        return {p['number']: p for p in state['pulls']}, state

    def test_order_blocks_and_waiting(self):
        self.report(1, blocks=[['me/Tong/issues/5', 'làm tiếp'], ['me/goi/pull/9', 'đã đóng']])
        rows, state = self.rows()
        self.assertEqual([p['number'] for p in state['pulls']][0], 1)                      # chặn nhiều nhất nằm trên cùng
        self.assertEqual(({b['label'] for b in rows[1]['blocks']}, rows[1]['weight']), ({'goi#2', 'Tong#5'}, 3))
        self.assertEqual(([a['label'] for a in rows[2]['after']], [a['label'] for a in rows[3]['after']]), (['goi#1'], ['goi#2']))
        blocked = {r['agent']: r for r in state['blocked'] if r['wait']}
        self.assertEqual({k: sorted(i['label'] for i in r['items']) for k, r in blocked.items()}, {'Thợ': ['Tong#5', 'goi#2'], 'Bạn': ['goi#3']})
        self.assertEqual([r['question'] for r in state['blocked'] if not r['wait']], ['A hay B?'])

    def test_merging_frees_the_waiting_work(self):
        self.report(1, blocks=[['me/Tong/issues/5', '']])
        self.nodes = [node(2), node(3, baseRefName='feat/2'), node(4)]
        self.load(), self.agents.poll_github()
        rows, state = self.rows()
        self.assertEqual((rows[2]['after'], [r['wait']['label'] for r in state['blocked'] if r['wait']]), ([], ['goi#2']))

    def test_warnings(self):
        self.report(1, head='c' * 40), self.report(2), self.report(3, after=['me/goi/pull/2'])
        rows, _ = self.rows()
        self.assertIn('Báo cáo cũ', rows[1]['warnings'][0])
        self.assertIn('xếp trên goi#1', rows[2]['warnings'][0])
        self.assertEqual((rows[3]['warnings'], rows[4]['report'], rows[4]['group']), ([], None, 'owner'))

    def test_todo_reaches_the_hook_table(self):
        self.report(1), self.report(2, head='c' * 40)
        self.agents.poll_github()
        self.assertEqual({tuple(x) for x in self.agents.board.due(SID)}, {('me/goi/pull/2', 'stale'), ('me/goi/pull/4', 'missing')})
        self.assertEqual(self.agents.board.due(OTHER), [['me/goi/pull/3', 'missing']])

    def test_cycle_does_not_hang(self):
        self.report(1, after=['me/goi/pull/3'])
        self.assertEqual(self.rows()[0][1]['weight'], 2)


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
