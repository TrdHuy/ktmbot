"""Trang /agents: PR chờ duyệt, phiên Claude, ticket, bảng tin và rule chung. Chạy ở luồng riêng, chỉ đọc. Xem README.md, mục "Trang agent"."""
import ipaddress
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import threading
import time

import board as boards
from push import Push, allowed
import review
import wake

KINDS = ('pr', 'question', 'failed')
CONTRACT = re.compile(r'(^|/)contract/|^docs/architecture\.md$')
LOCAL_PATH = re.compile(r'(?<![\w:/.])(~|/(home|tmp|root|run|media|mnt|var|opt))/[^\s"\'`),;]*|\b[A-Z]:\\[^\s"\'`),;]*')
PULLS = '''query($owner:String!,$name:String!){repository(owner:$owner,name:$name){pullRequests(states:OPEN,first:50,orderBy:{field:CREATED_AT,direction:DESC}){
totalCount nodes{number title url body isDraft createdAt headRefName baseRefName headRefOid mergeable author{login}
timelineItems(itemTypes:READY_FOR_REVIEW_EVENT,last:1){nodes{...on ReadyForReviewEvent{createdAt}}}
latestReviews(first:20){nodes{state author{login} commit{oid}}} commits(last:1){nodes{commit{statusCheckRollup{state contexts(first:50){totalCount nodes{...on CheckRun{name conclusion checkSuite{workflowRun{workflow{name}}}} ...on StatusContext{context state}}}}}}} files(first:100){nodes{path}}}}}}'''
ISSUES = '''query($owner:String!,$name:String!,$after:String){repository(owner:$owner,name:$name){issues(states:OPEN,first:100,after:$after,
orderBy:{field:CREATED_AT,direction:DESC}){pageInfo{hasNextPage endCursor} nodes{number title url createdAt
projectItems(first:10){nodes{project{number} fieldValueByName(name:"Status"){...on ProjectV2ItemFieldSingleSelectValue{name}}}}}}}}'''


def scrub(text, limit=200):
    """Bỏ đường dẫn máy khỏi chữ hiện lên trang."""
    return LOCAL_PATH.sub('…', ' '.join(str(text or '').split()))[:limit]


def stamp(text):
    """Giờ ISO của GitHub hoặc Claude Code sang giây."""
    try:
        return int(time.mktime(time.strptime(text[:19], '%Y-%m-%dT%H:%M:%S')) - time.timezone) if text else None
    except ValueError:
        return None


def tickets_of(repo, tickets_repo, title, body):
    """Số ticket của repo tổng mà PR nhắc tới, tiêu đề trước. `#12` trần chỉ tính khi PR nằm ngay ở repo tổng."""
    name = re.escape(tickets_repo.split('/')[1])
    pattern = rf'(?<![\w.-]){name}(?:#|/issues/)(\d+)' + (r'|(?<![\w/])#(\d+)' if repo == tickets_repo else '')
    found = lambda text: [int(next(filter(None, m.groups()))) for m in re.finditer(pattern, text or '')]
    return list(dict.fromkeys(found(title) or found(body)))[:6]


def pull_row(repo, node, spec):
    """Một PR từ GraphQL sang dòng của trang, chưa gắn phiên."""
    ready = node['timelineItems']['nodes']
    commit = (node['commits']['nodes'] or [{}])[0].get('commit') or {}
    rollup = commit.get('statusCheckRollup') or {}
    ci = rollup.get('state')
    contexts = rollup.get('contexts') or {}
    checks = [((((c.get('checkSuite') or {}).get('workflowRun') or {}).get('workflow') or {}).get('name'), c.get('name') or c.get('context'), c.get('conclusion') or c.get('state'))
              for c in contexts.get('nodes', [])]
    # Lượt bị hủy không tính là đỏ khi cùng check đó đã có lượt đạt trên cùng commit; GitHub vẫn tính là đỏ.
    passed = {c[:2] for c in checks if c[2] == 'SUCCESS'}
    red = [name for flow, name, result in checks if result in ('FAILURE', 'ERROR', 'TIMED_OUT', 'STARTUP_FAILURE', 'ACTION_REQUIRED')
           or result == 'CANCELLED' and (flow, name) not in passed]
    if ci == 'FAILURE' and checks and not red and contexts.get('totalCount', len(checks)) <= len(checks):
        ci = 'PENDING' if any(c[2] in (None, 'PENDING', 'EXPECTED') for c in checks) else 'SUCCESS'
    owner, head = spec['owner_github'], node['headRefOid']
    approvals = [(r.get('commit') or {}).get('oid') for r in node['latestReviews']['nodes']
                 if r['state'] == 'APPROVED' and (r.get('author') or {}).get('login') == owner]
    author = (node.get('author') or {}).get('login', '')
    contract = any(CONTRACT.search(f['path']) for f in node['files']['nodes'])
    generated = spec.get('generated') or {}
    made = bool(generated) and node['headRefName'].startswith(generated['branch_prefix'])
    source = re.search(re.escape(generated['source_repo']) + r'/commit/([0-9a-f]{40})', node.get('body') or '') if made else None
    return {'repo': repo, 'number': node['number'], 'title': scrub(node['title'], 300), 'url': node['url'], 'head': head,
            'created': stamp(node['createdAt']), 'since': stamp(ready[0]['createdAt'] if ready else node['createdAt']),
            'branch': node['headRefName'], 'base': node['baseRefName'], 'draft': node['isDraft'], 'conflict': node['mergeable'] == 'CONFLICTING',
            'pending': ci in ('PENDING', 'EXPECTED'), 'red': red, 'tickets': tickets_of(repo, spec['tickets_repo'], node['title'], node.get('body')),
            'ci': ci, 'contract': contract, 'generated': made, 'source': source and source[1],
            'own': author == owner, 'approved': head in approvals, 'stale_approval': bool(approvals) and head not in approvals}


def session_rows(spec):
    """Mọi phiên Claude của dự án từ file trạng thái của Claude Code. Không đọc nội dung chat và file khóa."""
    root, project = Path(os.path.expanduser(spec['claude_dir'])), os.path.expanduser(spec['project_dir'])
    inside = lambda row: str(row.get('cwd', '')) == project or str(row.get('cwd', '')).startswith(project + '/')

    def load(paths):
        for path in paths:
            try:
                row = json.loads(path.read_text())
            except (OSError, ValueError):
                continue
            if isinstance(row, dict) and row.get('sessionId') and inside(row):
                yield row

    runs = [r for r in load(root.glob('sessions/*.json')) if Path(f"/proc/{int(r.get('pid', 0))}").exists()]
    live, out = {r['jobId']: r for r in runs if r.get('jobId')}, {}
    for job in load(root.glob('jobs/*/state.json')):
        # Phiên chạy lại thì đổi sessionId nhưng giữ mã job; `ids` là mọi mã của cùng một phiên.
        sid, run = job['sessionId'], live.pop(job['sessionId'][:8], None)
        state, waiting = job.get('state'), job.get('state') == 'blocked' and job.get('tempo') == 'blocked'
        # Vừa nhận tin mới thì `detail` là nguyên văn tin nhắn của Owner, không đưa lên trang.
        doing = 'Đang xử lý tin nhắn mới' if state == 'blocked' and not waiting or str(job.get('detail')).startswith(boards.REPLY_HEADS) else scrub(job.get('detail'))
        status = 'failed' if state == 'failed' else 'waiting' if waiting else 'done' if state == 'done' or not run else \
            'busy' if run.get('status') == 'busy' else 'idle'
        out[sid] = {'id': sid, 'ids': list({sid, job.get('resumeSessionId') or sid, run['sessionId'] if run else sid}), 'terminal': False,
                    'current': run['sessionId'] if run else job.get('resumeSessionId') or sid,
                    'name': scrub(job.get('name') or sid[:8], 80), 'status': status, 'doing': doing, 'running': run and run.get('status'),
                    'question': scrub(job.get('needs'), 600) if waiting else None, 'at': stamp(job.get('updatedAt')),
                    'pulls': [m[1] for c in job.get('children') or [] if c.get('kind') == 'pr'
                              and (m := re.search(r'github\.com/([^/]+/[^/]+/pull/\d+)', str(c.get('href'))))]}
    for run in [*live.values(), *(r for r in runs if not r.get('jobId'))]:
        sid = run['sessionId']
        if sid not in out:
            out[sid] = {'id': sid, 'ids': [sid], 'current': sid, 'terminal': run.get('kind') == 'interactive', 'name': scrub(run.get('name') or sid[:8], 80), 'status': 'busy' if run.get('status') == 'busy' else 'idle',
                        'doing': '', 'running': run.get('status'), 'question': None, 'at': int(run.get('updatedAt', 0) / 1000) or None, 'pulls': []}
    return sorted(out.values(), key=lambda r: -(r['at'] or 0))


def creator(folder, repo, number, since):
    """Mã phiên đã mở PR này, tra trong nhật ký phiên; '' khi không có đúng một phiên. Chỉ trả về mã phiên.

    Phiên chạy `gh pr create` ra link này là chủ. Không có thì lấy phiên có link hiện ra trong 3 phút sau khi PR mở (mở bằng script riêng)."""
    url, found = f'https://github.com/{repo}/pull/{number}', set()
    early = set()
    exact, needle = re.compile(re.escape(url) + r'(?!\d)'), url.encode()
    for path in folder.glob('**/*.jsonl'):
        if path.stat().st_mtime < since:
            continue
        calls = set()
        with path.open('rb') as lines:
            for line in lines:
                if b'gh pr create' not in line and needle not in line:
                    continue
                try:
                    entry = json.loads(line)
                    content = entry['message']['content']
                except (ValueError, KeyError, TypeError):
                    continue
                for part in content if isinstance(content, list) else []:
                    if part.get('type') == 'tool_use' and 'gh pr create' in str((part.get('input') or {}).get('command')):
                        calls.add(part['id'])
                    if part.get('type') == 'tool_result' and exact.search(json.dumps(part.get('content'))):
                        name = path.relative_to(folder).parts[0].removesuffix('.jsonl')
                        if part.get('tool_use_id') in calls:
                            found.add(name)
                        elif since <= (stamp(entry.get('timestamp')) or 0) <= since + 180:
                            early.add(name)
    found = found or early
    return found.pop() if len(found) == 1 else ''


class Agents:
    def __init__(self, spec, base):
        missing = [k for k in ('claude_dir', 'project_dir', 'board', 'repos', 'tickets_repo', 'owner_github') if not spec.get(k)]
        if missing:
            raise ValueError('agents thiếu ' + ', '.join(missing))
        for network in spec.get('owner_networks', []):
            if ipaddress.ip_network(network).is_loopback or not ipaddress.ip_network(network).is_private:
                raise ValueError('agents.owner_networks chỉ nhận mạng riêng')
        self.spec, self.gh = spec, os.path.expanduser(spec.get('gh', 'gh'))
        self.board = boards.Board(base / os.path.expanduser(spec['board']))
        self.push = Push(base / os.path.expanduser(spec['push_key']) if spec.get('push_key') else None)
        self.waker = wake.Waker(os.path.expanduser(spec['claude']), spec['claude_dir'], spec['project_dir']) if spec.get('claude') else None
        # Dashboard tắt giữa lúc giao thì không biết phiên đã nhận chưa; không tự gửi lại để khỏi giao hai lần.
        for row in self.board.replies(state='sending'):
            self.board.move_reply(row['id'], 'sending', 'failed', 'Dashboard khởi động lại lúc đang gửi. Xem phiên đã nhận chưa rồi hãy gửi lại.')
        self.cache = self.board.path.with_suffix('.github.json')
        self.lock = threading.Lock()
        self.sessions, self.sessions_at, self.reported = [], None, {}
        self.github = {'pulls': {}, 'pulls_at': {}, 'issues': [], 'issues_at': None, 'sources': {}, 'creators': {}, 'errors': {}, 'truncated': []}
        try:
            self.github.update(json.loads(self.cache.read_text()))
            self.github['creators'] = {k: v for k, v in self.github['creators'].items() if v}      # chưa rõ thì tra lại
            # Bản lưu của phiên bản cũ thiếu trường mới: bỏ, đợi lượt lấy đầu tiên.
            if any('branch' not in r for rows in self.github['pulls'].values() for r in rows):
                self.github['pulls'], self.github['pulls_at'] = {}, {}
        except (OSError, ValueError):
            pass

    # Thu thập

    def start(self):
        for step, every in ((self.poll_sessions, 10), (self.poll_github, 120), *([(self.deliver, 3)] if self.waker else [])):
            threading.Thread(target=self.loop, args=(step, every), daemon=True).start()

    def loop(self, step, every):
        while True:
            try:
                step()
                if step != self.deliver:
                    self.notify()
            except Exception as error:  # lỗi ở đây không được đụng tới trang bot
                print(time.strftime('%F %T'), f'agents {step.__name__} {type(error).__name__}: {error}', flush=True)
            time.sleep(every)

    def api(self, *args):
        done = subprocess.run([self.gh, 'api', *args], capture_output=True, text=True, timeout=60)
        if done.returncode:
            raise RuntimeError(' '.join(done.stderr.split())[:200] or 'gh lỗi')
        return json.loads(done.stdout)

    def query(self, text, repo, **values):
        owner, name = repo.split('/')
        fields = [x for k, v in {'owner': owner, 'name': name, **values}.items() if v for x in ('-f', f'{k}={v}')]
        return self.api('graphql', '-f', 'query=' + text, *fields)['data']['repository']

    def poll_sessions(self):
        rows = session_rows(self.spec)
        with self.lock:
            self.sessions, self.sessions_at = rows, int(time.time())

    def wake_at(self, rows):
        """Lúc được gọi phiên dậy vì các tin approve này: đủ lâu không có approve mới, hoặc tin đầu đã chờ hết mức."""
        quiet, longest = self.spec.get('approve_quiet_seconds', 300), self.spec.get('approve_max_seconds', 900)
        return min(max(r['at'] for r in rows) + quiet, min(r['at'] for r in rows) + longest)

    def deliver(self):
        """Giao các tin đang chờ, mỗi phiên một lần gọi cho mọi tin. Phiên đang bận thì để đó: hook sẽ đưa vào ở lượt kế tiếp."""
        waiting = {}
        for row in reversed(self.board.replies(state='queued')):
            waiting.setdefault(row['session'], []).append(row)
        rows = session_rows(self.spec) if waiting else ()
        busy = {s['id'] for s in rows if s['running'] == 'busy'}
        asking = {s['id'] for s in rows if s['status'] == 'waiting'}      # gọi dậy lúc này thì câu hỏi cho Owner biến khỏi trang
        for session, group in waiting.items():
            only_approved = all(r['question'] == boards.APPROVED for r in group)
            if session in busy or only_approved and (session in asking or time.time() < self.wake_at(group)):
                continue
            group.sort(key=lambda r: r['question'] == boards.APPROVED)     # lời Owner đứng trước tin tự động
            group = [r for r in group if self.board.move_reply(r['id'], 'queued', 'sending')]
            if not group:
                continue
            after, error = 'failed', 'Lỗi trong dashboard, chưa chắc phiên đã nhận'
            try:
                self.waker.send(session, '\n\n'.join(boards.reply_text(r) for r in group))
                after, error = 'delivered', None
            except wake.Later:
                after, error = 'queued', None
            except wake.Failed as problem:
                error = str(problem)
            finally:
                for row in group:
                    self.board.move_reply(row['id'], 'sending', after, error)

    def source_pull(self, commit):
        """PR nguồn của commit mà CI dùng để tạo PR, dạng owner/repo/pull/N; None khi không xác định được đúng một PR."""
        if commit not in self.github['sources']:
            repo = self.spec['generated']['source_repo']
            found = [p['number'] for p in self.api(f'repos/{repo}/commits/{commit}/pulls')]
            if len(found) != 1:
                return None
            self.github['sources'][commit] = f'{repo}/pull/{found[0]}'
        return self.github['sources'][commit]

    def poll_github(self):
        errors, truncated, approved = {}, [], {}
        for repo in self.spec['repos']:
            try:
                found = self.query(PULLS, repo)['pullRequests']
                rows = [pull_row(repo, node, self.spec) for node in found['nodes']]
                for row in rows:
                    row['source'] = self.source_pull(row['source']) if row['source'] else None
                if found['totalCount'] > len(rows):
                    truncated.append(repo)
                before = {r['number']: r for r in self.github['pulls'].get(repo, [])}
                with self.lock:
                    self.github['pulls'][repo], self.github['pulls_at'][repo] = rows, int(time.time())
                for row in rows:
                    if row['approved'] and row['number'] in before and not before[row['number']]['approved']:
                        owners = self.owners(row)
                        text = f"{repo.split('/')[1]}#{row['number']} (commit {row['head'][:7]}): {row['title']}"
                        if self.waker and len(owners) == 1 and any(s['id'] == owners[0]['id'] and not s['terminal'] for s in self.sessions):
                            approved.setdefault((owners[0]['id'], owners[0]['name']), []).append(text)
                        else:
                            self.board.add('system', 'hệ thống', 'Owner đã approve ' + text, hours=24, target=self.current(owners[0]['id']) if len(owners) == 1 else None)
            except (RuntimeError, OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
                errors[repo] = scrub(error)
        for (session, name), texts in approved.items():      # một tin cho mỗi phiên, để phiên đang nghỉ chỉ bị gọi dậy một lần
            self.board.reply(session, name, boards.APPROVED, 'Owner đã approve trên GitHub: ' + '; '.join(texts) +
                             '. Kiểm lại trên GitHub rồi làm bước tiếp theo đúng rule dự án và thứ tự xếp chồng.')
        try:
            issues, after = [], None
            while True:
                page = self.query(ISSUES, self.spec['tickets_repo'], after=after)['issues']
                for node in page['nodes']:
                    status = next(((i.get('fieldValueByName') or {}).get('name') for i in node['projectItems']['nodes']
                                   if i['project']['number'] == self.spec.get('project_number')), None)
                    issues.append({'number': node['number'], 'title': scrub(node['title'], 300), 'url': node['url'],
                                   'at': stamp(node['createdAt']), 'status': status})
                if not page['pageInfo']['hasNextPage']:
                    break
                after = page['pageInfo']['endCursor']
            with self.lock:
                self.github['issues'], self.github['issues_at'] = issues, int(time.time())
        except (RuntimeError, OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
            errors['ticket'] = scrub(error)
        self.find_creators()
        with self.lock:
            reports = self.board.reports()
            missing = review.todo(self.pulls(), reports)
        self.board.set_todo(missing)
        with self.lock:
            self.github['errors'], self.github['truncated'] = errors, truncated
            text = json.dumps(self.github, ensure_ascii=False)
        part = self.cache.with_suffix('.tmp')
        part.write_text(text)
        part.replace(self.cache)

    def find_creators(self):
        """PR chưa rõ phiên thì tra nhật ký một lần rồi nhớ kết quả. PR dưới 10 phút mà chưa thấy thì lượt sau tra lại, vì nhật ký có thể chưa ghi xong. PR mới xét trước vì PR càng cũ phải đọc càng nhiều nhật ký."""
        folder = self.spec.get('transcripts_dir')
        for row in sorted(self.pulls(), key=lambda r: -r['since']) if folder else []:
            key = self.key(row)
            if key and not row['agents'] and key not in self.github['creators'] and row['created'] < time.time() - 20:
                repo, number = key.split('/pull/')
                found = creator(Path(os.path.expanduser(folder)), repo, number, row['created'] if not row['generated'] else 0)
                if found or row['created'] < time.time() - 600:
                    self.github['creators'][key] = found

    # Ghép dữ liệu

    @staticmethod
    def key(row):
        """PR quyết định phiên phụ trách; PR do CI tạo thì tính theo PR nguồn."""
        return row['source'] if row['generated'] else f"{row['repo']}/pull/{row['number']}"

    def owners(self, row):
        """Các phiên đã mở PR này. Nhiều hơn một phiên là chưa rõ."""
        key = self.key(row)
        made = self.github['creators'].get(key)
        found = [{'id': s['id'], 'name': s['name']} for s in self.sessions if key and (key in s['pulls'] or made and made in s['ids'])]
        report = None if found else self.reported.get(review.key(row))
        return found or [{'id': s['id'], 'name': s['name']} for s in self.sessions if report and s['id'] == report['session']]

    def current(self, session):
        """Mã phiên mà hook đang dùng: mã của tiến trình đang chạy, khác mã gốc khi phiên đã chạy lại."""
        return next((s['current'] for s in self.sessions if s['id'] == session), session)

    def pulls(self):
        self.reported = self.board.reports()
        return [{**r, 'agents': self.owners(r)} for rows in self.github['pulls'].values() for r in rows]

    def table(self):
        """(PR đã ghép báo cáo, dòng "đang bị chặn", phiên). Gọi khi đang giữ khóa."""
        pulls, sessions = self.pulls(), [dict(s) for s in self.sessions]
        claims = self.board.sessions()[1]
        for s in sessions:
            claim = max((claims[i] for i in s['ids'] if i in claims), key=lambda c: c['at'], default=None)
            named = [int(n) for n in re.findall(r'#(\d+)', claim['work'])] if claim else []
            s['opened'] = [p for p in pulls if any(a['id'] == s['id'] for a in p['agents'])]
            s['claim'], s['tickets'] = claim, list(dict.fromkeys([t for p in s['opened'] for t in p['tickets']] + named))
        blocked = review.build(pulls, self.reported, sessions, self.github['issues'], self.spec['tickets_repo'], self.spec.get('self_merge_repos', []))
        return pulls, blocked, sessions

    def state(self, owner):
        loaded = self.board.sessions()[0]
        # Tin riêng của Owner chỉ hiện cho Owner.
        notices, history = self.board.notices(), self.board.replies() if owner else []
        told = [r for r in self.board.replies() if r['question'] == boards.APPROVED]
        history = [r for r in history if r['question'] != boards.APPROVED]
        replies = {r['session']: {k: r[k] for k in ('id', 'at', 'text', 'question', 'state', 'error', 'done_at')} for r in reversed(history)}
        rules = [{**r, 'text': scrub(r['text'], 400)} for r in boards.rules(self.spec)]
        with self.lock:
            pulls, blocked, sessions = self.table()
            pulls.sort(key=lambda r: (-r['weight'], r['since'] or 0))
            github = {k: self.github[k] for k in ('issues', 'issues_at', 'errors', 'truncated')}
            times = [self.github['pulls_at'].get(r) for r in self.spec['repos']]
            sessions_at = self.sessions_at
        resting = {s['id'] for s in sessions if s['running'] != 'busy' and s['status'] != 'waiting'}
        for s in sessions:
            s['open'] = [{'repo': p['repo'], 'number': p['number'], 'url': p['url']} for p in s.pop('opened')]
            claim, last = s['claim'], max((r for r in self.reported.values() if r['session'] == s['id']), key=lambda r: r['at'], default=None)
            s['report'] = last and {k: scrub(last[k], 1500) if isinstance(last[k], str) else last[k] for k in ('at', 'done', 'checked', 'need', 'ask')}
            s['claim'] = claim and {**claim, 'work': scrub(claim['work'], 300)}
            s['loaded_at'] = max((loaded[i] or 0 for i in s['ids'] if i in loaded), default=0) or None
            s['reply'] = replies.get(s['id'])
            s['can_reply'] = bool(self.waker) and not s['terminal']
            del s['pulls'], s['ids'], s['current'], s['running']
        held = {}
        for r in told:
            if r['state'] == 'queued' and r['session'] in resting:
                held.setdefault(r['session'], []).append(r)
        for p in pulls if owner else ():
            mark = f"{p['repo'].split('/')[1]}#{p['number']} (commit {p['head'][:7]})"
            p['told'] = next(({**{k: r[k] for k in ('name', 'state', 'at', 'done_at')}, 'wake_at': self.wake_at(held[r['session']]) if r in held.get(r['session'], ()) else None} for r in told if mark in r['text']), None) if p['approved'] else None
        for row in [b for p in pulls for b in p['blocks']] + [i for b in blocked for i in b['items']]:
            row['text'] = scrub(row['text'], 300)
        for p in pulls:
            if p['report']:
                p['report'].update({k: scrub(p['report'][k], 1500) for k in ('ask', 'done', 'checked', 'ci_note')})
        return {'now': int(time.time()), 'owner': owner, 'owner_url': self.spec.get('owner_url'), 'pulls': pulls, 'blocked': blocked, 'sessions': sessions, 'sessions_at': sessions_at,
                'issues': github['issues'], 'issues_at': github['issues_at'], 'pulls_at': min(times) if all(times) else None,
                'errors': github['errors'], 'truncated': github['truncated'], 'tickets_repo': self.spec['tickets_repo'],
                'notices': [{**n, 'text': n['text'] if n['kind'] == 'owner' else scrub(n['text'], 2000)} for n in notices],
                'replies': [{k: r[k] for k in ('id', 'at', 'name', 'question', 'text', 'state', 'error', 'done_at')} for r in history[:50]],
                'rules': rules, 'push_key': self.push.public}

    # Báo về điện thoại

    def pending(self):
        """Việc cần Owner ngay lúc này: (khóa, loại, tiêu đề, neo trên trang)."""
        with self.lock:
            for r in self.table()[0]:
                if r['group'] == 'owner':
                    short = r['repo'].split('/')[1]
                    yield f"pr:{r['repo']}#{r['number']}", 'pr', f"{short}#{r['number']}: {r['title']}", f"pr-{short}-{r['number']}"
            for s in self.sessions:
                if s['status'] == 'waiting':
                    yield f"question:{s['id']}:{s['question']}", 'question', f"{s['name']} đang chờ anh trả lời", f"agent-{s['id']}"
                if s['status'] == 'failed':
                    yield f"failed:{s['id']}:{s['at']}", 'failed', f"{s['name']} bị lỗi, đã dừng", f"agent-{s['id']}"

    def notify(self):
        if self.sessions_at is None or not self.github['pulls_at']:
            return
        now, rows = int(time.time()), list(self.pending())
        with self.board.open() as db:
            db.execute('BEGIN IMMEDIATE')
            first = db.execute("INSERT OR IGNORE INTO event(key,at) VALUES('start',0)").rowcount == 1
            # Lần đầu chỉ ghi mốc, không báo dồn những việc đã có từ trước.
            fresh = [r for r in rows if db.execute('INSERT OR IGNORE INTO event(key,at,kind,title,anchor) VALUES(?,?,?,?,?)',
                                                   (r[0], 0 if first else now, *r[1:])).rowcount]
            devices = [(d['endpoint'], d['kinds'].split(',')) for d in db.execute('SELECT * FROM device')]
        if first or not fresh or not self.push.public:
            return
        kinds = {r[1] for r in fresh}
        for endpoint, wants in devices:
            if kinds & set(wants) and self.push.send(endpoint) == 'gone':
                self.unsubscribe(endpoint)

    def events(self, kinds):
        """Các việc vừa báo trong 10 phút, cho service worker dựng thông báo."""
        with self.board.open() as db:
            rows = [dict(r) for r in db.execute('SELECT kind,title,anchor FROM event WHERE at>? ORDER BY id DESC LIMIT 20', (int(time.time()) - 600,))]
        return {'events': [r for r in rows if r['kind'] in kinds]}

    def subscribe(self, endpoint, kinds):
        if not self.push.public:
            raise boards.Refusal('Dashboard chưa có khóa để báo về điện thoại')
        if not allowed(endpoint) or not isinstance(kinds, list) or not kinds or not all(k in KINDS for k in kinds):
            raise boards.Refusal('Đăng ký thông báo không hợp lệ')
        with self.board.open() as db:
            db.execute('INSERT OR REPLACE INTO device VALUES(?,?,?)', (endpoint, ','.join(kinds), int(time.time())))
        return {'ok': True}

    def unsubscribe(self, endpoint):
        with self.board.open() as db:
            db.execute('DELETE FROM device WHERE endpoint=?', (str(endpoint),))
        return {'ok': True}

    def post(self, path, body):
        """Lệnh của Owner. Nơi gọi phải kiểm `is_owner` trước."""
        if path == '/api/agents/notice':
            if not isinstance(body.get('pinned', False), bool):
                raise boards.Refusal('Nội dung không hợp lệ')
            return {'id': self.board.add('owner', 'Owner', body.get('text'), None, body.get('hours'), body.get('pinned', False))}
        if path == '/api/agents/notice-end':
            if type(body.get('id')) is not int or not self.board.end(body['id']):
                raise boards.Refusal('Tin này không còn hiệu lực')
            return {'ok': True}
        if path == '/api/agents/subscribe':
            return self.subscribe(body.get('endpoint'), body.get('kinds'))
        if path == '/api/agents/unsubscribe':
            return self.unsubscribe(body.get('endpoint'))
        if path == '/api/agents/reply':
            return self.reply(body.get('session'), body.get('question'), body.get('text'))
        if path == '/api/agents/reply-retry':
            if type(body.get('id')) is not int or not self.board.move_reply(body['id'], 'failed', 'queued'):
                raise boards.Refusal('Tin này không còn ở trạng thái lỗi')
            return {'ok': True}
        return None

    def reply(self, session, question, text):
        """Xếp hàng một câu trả lời. `question` là câu Owner nhìn thấy lúc gửi; None là tin nhắn thường."""
        row = next((s for s in session_rows(self.spec) if s['id'] == session and not s['terminal']), None)
        if not self.waker or row is None:
            raise boards.Refusal('Không nhắn được cho phiên này')
        if question is not None and question != row['question']:
            raise boards.Refusal('Agent đã đổi câu hỏi hoặc đang chạy tiếp. Hãy xem lại rồi gửi.')
        return {'id': self.board.reply(session, row['name'], question, text)}


def is_local(address):
    """Địa chỉ có thuộc chính máy này không."""
    try:
        with socket.socket(socket.AF_INET6 if ':' in address else socket.AF_INET) as probe:
            probe.bind((address, 0))
        return True
    except OSError:
        return False


def peer_uid(peer, server_port, table='/proc/net/tcp'):
    """UID của tiến trình trên máy này đang giữ đầu kia của kết nối 127.0.0.1, hoặc None."""
    want = (f'{peer[1]:04X}', f'{server_port:04X}')
    for line in Path(table).read_text().splitlines()[1:]:
        cells = line.split()
        if (cells[1].split(':')[1], cells[2].split(':')[1]) == want and cells[1].startswith('0100007F'):
            return int(cells[7])
    return None


def is_owner(spec, headers, peer, server_port, address, secure=False, uid=peer_uid, local=is_local):
    """Request có đến từ Owner không: thiết bị Tailscale của Owner qua `tailscale serve`, hoặc máy trong `owner_networks` mở thẳng bằng HTTPS.

    Header danh tính ai trên máy này cũng giả được, nên phải do tailscaled (chạy bằng root) chuyển tới.
    Máy chạy dashboard cũng thuộc tài khoản của Owner, nên loại chính nó: agent chạy trên đó không phải Owner.
    """
    try:
        # Địa chỉ của chính kết nối TCP, không phải header. Agent trên máy này mang địa chỉ của máy nên bị loại.
        if secure and any(ipaddress.ip_address(peer[0]) in ipaddress.ip_network(n) for n in spec.get('owner_networks', [])):
            return not local(peer[0])
    except ValueError:
        return False
    login = spec.get('owner_login')
    return bool(login) and headers.get('Tailscale-User-Login') == login and headers.get('X-Forwarded-Proto') == 'https' \
        and peer[0] == '127.0.0.1' and address != peer[0] and uid(peer, server_port) == 0 and not local(address)


def from_config(path):
    spec = json.loads(Path(path).read_text()).get('agents')
    return Agents(spec, Path(path).resolve().parent) if spec else None
