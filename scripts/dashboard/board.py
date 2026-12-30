#!/usr/bin/env python3
"""Bảng tin chung của các phiên Claude: thông báo của Owner, tin của agent, rule đang theo. Xem README.md, mục "Trang agent".

Chỉ dùng thư viện chuẩn và không import module khác của dashboard, để hook chạy được bằng `python3 -I`.
"""
import argparse
import contextlib
import json
import os
from pathlib import Path
import re
import sqlite3
import sys
import time

SCHEMA = '''
CREATE TABLE IF NOT EXISTS notice(id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER, kind TEXT, author TEXT, session TEXT,
  text TEXT, pinned INTEGER, expires INTEGER, target TEXT);
CREATE TABLE IF NOT EXISTS receipt(notice INTEGER, session TEXT, name TEXT, at INTEGER, PRIMARY KEY(notice, session));
CREATE TABLE IF NOT EXISTS session(id TEXT PRIMARY KEY, name TEXT, loaded_at INTEGER, nudged_at INTEGER);
CREATE TABLE IF NOT EXISTS claim(session TEXT PRIMARY KEY, name TEXT, at INTEGER, work TEXT, rules TEXT);
CREATE TABLE IF NOT EXISTS reply(id INTEGER PRIMARY KEY AUTOINCREMENT, at INTEGER, session TEXT, name TEXT, question TEXT,
  text TEXT, state TEXT, error TEXT, done_at INTEGER);
CREATE TABLE IF NOT EXISTS device(endpoint TEXT PRIMARY KEY, kinds TEXT, at INTEGER);
CREATE TABLE IF NOT EXISTS event(id INTEGER PRIMARY KEY AUTOINCREMENT, key TEXT UNIQUE, at INTEGER, kind TEXT, title TEXT, anchor TEXT);
'''
TEXT_LIMIT, DAY = 2000, 86400
REPLY_HEADS = ('Owner trả lời trên dashboard', 'Owner nhắn trên dashboard')
HOOKS = ('SessionStart', 'UserPromptSubmit')


class Refusal(Exception):
    """Lý do từ chối, viết cho người dùng."""


def clean(text, limit=TEXT_LIMIT):
    if not isinstance(text, str):
        raise Refusal('Nội dung không hợp lệ')
    text = re.sub(r'[\x00-\x09\x0b-\x1f\x7f]', ' ', text.replace('\r\n', '\n')).strip()
    if not text or len(text) > limit:
        raise Refusal(f'Nội dung phải có từ 1 đến {limit} ký tự')
    return text


class Board:
    def __init__(self, path):
        self.path = Path(path)
        self.path.parent.mkdir(parents=True, exist_ok=True)
        with self.open() as db:
            db.executescript(SCHEMA)

    @contextlib.contextmanager
    def open(self):
        db = sqlite3.connect(self.path, timeout=5)
        db.row_factory = sqlite3.Row
        try:
            with db:
                yield db
        finally:
            db.close()

    def add(self, kind, author, text, session=None, hours=None, pinned=False, target=None):
        if hours is not None and (type(hours) not in (int, float) or not 0 < hours <= 24 * 90):
            raise Refusal('Hạn phải từ trên 0 giờ đến 90 ngày')
        now = int(time.time())
        with self.open() as db:
            return db.execute('INSERT INTO notice(at,kind,author,session,text,pinned,expires,target) VALUES(?,?,?,?,?,?,?,?)',
                              (now, kind, author, session, clean(text), int(pinned), now + int(hours * 3600) if hours else None, target)).lastrowid

    def end(self, notice, session=None):
        """Cho một tin hết hiệu lực; có session thì chỉ được dừng tin của chính phiên đó."""
        now = int(time.time())
        with self.open() as db:
            return db.execute('UPDATE notice SET expires=?, pinned=0 WHERE id=? AND (expires IS NULL OR expires>?)'
                              + (' AND session=?' if session else ''), (now, notice, now) + ((session,) if session else ())).rowcount

    def notices(self, limit=100):
        now = int(time.time())
        with self.open() as db:
            rows = [dict(r) for r in db.execute('SELECT * FROM notice ORDER BY pinned DESC, id DESC LIMIT ?', (limit,))]
            seen = {}
            for r in db.execute('SELECT notice, name FROM receipt ORDER BY at'):
                seen.setdefault(r['notice'], []).append(r['name'])
        for row in rows:
            row['active'] = row['expires'] is None or row['expires'] > now
            row['seen'] = seen.get(row['id'], [])
        return rows

    def deliver(self, session, name):
        """Tin còn hạn mà phiên chưa nhận; trả về rồi ghi là đã nhận."""
        now = int(time.time())
        with self.open() as db:
            db.execute('BEGIN IMMEDIATE')
            rows = [dict(r) for r in db.execute(
                'SELECT * FROM notice WHERE (expires IS NULL OR expires>?) AND session IS NOT ? AND (target IS NULL OR target=?) '
                'AND id NOT IN (SELECT notice FROM receipt WHERE session=?) ORDER BY id', (now, session, session, session))]
            # Tin của agent và hệ thống không có hạn chỉ phát trong một ngày; thông báo của Owner thì phát tới khi hết hiệu lực.
            rows = [r for r in rows if r['kind'] == 'owner' or r['at'] > now - DAY]
            db.executemany('INSERT INTO receipt VALUES(?,?,?,?)', [(r['id'], session, name, now) for r in rows])
        return rows

    # Câu trả lời của Owner cho một phiên. `session` là mã gốc của job. queued -> sending -> delivered | failed.

    def reply(self, session, name, question, text):
        with self.open() as db:
            db.execute('BEGIN IMMEDIATE')
            if db.execute("SELECT 1 FROM reply WHERE session=? AND state IN ('queued','sending')", (session,)).fetchone():
                raise Refusal('Phiên này còn một tin đang gửi, hãy chờ gửi xong')
            return db.execute('INSERT INTO reply(at,session,name,question,text,state) VALUES(?,?,?,?,?,?)',
                              (int(time.time()), session, name, question, clean(text, 8000), 'queued')).lastrowid

    def move_reply(self, reply, before, after, error=None):
        """Đổi trạng thái nếu đang đúng `before`; hook và dashboard cùng giao thì chỉ một bên thắng."""
        with self.open() as db:
            return db.execute('UPDATE reply SET state=?, error=?, done_at=? WHERE id=? AND state=?',
                              (after, error, int(time.time()), reply, before)).rowcount == 1

    def replies(self, session=None, state=None, limit=200):
        with self.open() as db:
            return [dict(r) for r in db.execute('SELECT * FROM reply WHERE (? IS NULL OR session=?) AND (? IS NULL OR state=?) ORDER BY id DESC LIMIT ?',
                                                (session, session, state, state, limit))]

    def take_replies(self, session):
        """Hook nhận các câu đang chờ của phiên này."""
        return [r for r in reversed(self.replies(session, 'queued')) if self.move_reply(r['id'], 'queued', 'delivered')]

    def loaded(self, session, name):
        with self.open() as db:
            db.execute('INSERT INTO session(id,name,loaded_at) VALUES(?,?,?) ON CONFLICT(id) DO UPDATE SET name=excluded.name, '
                       'loaded_at=excluded.loaded_at', (session, name, int(time.time())))

    def nudge(self, session, name):
        """True khi cần nhắc phiên khai rule: chưa khai trong một ngày và chưa nhắc trong một ngày."""
        now = int(time.time())
        with self.open() as db:
            claim = db.execute('SELECT at FROM claim WHERE session=?', (session,)).fetchone()
            row = db.execute('SELECT nudged_at FROM session WHERE id=?', (session,)).fetchone()
            if (claim and claim['at'] > now - DAY) or (row and (row['nudged_at'] or 0) > now - DAY):
                return False
            db.execute('INSERT INTO session(id,name,nudged_at) VALUES(?,?,?) ON CONFLICT(id) DO UPDATE SET nudged_at=excluded.nudged_at',
                       (session, name, now))
        return True

    def claim(self, session, name, work, rules):
        with self.open() as db:
            db.execute('INSERT OR REPLACE INTO claim VALUES(?,?,?,?,?)',
                       (session, name, int(time.time()), clean(work, 300), json.dumps(rules, ensure_ascii=False)))

    def sessions(self):
        with self.open() as db:
            loaded = {r['id']: r['loaded_at'] for r in db.execute('SELECT id, loaded_at FROM session')}
            claims = {r['session']: {'at': r['at'], 'work': r['work'], 'rules': json.loads(r['rules'])} for r in db.execute('SELECT * FROM claim')}
        return loaded, claims


def rules(spec):
    """Rule chung: từng mục `##` của các file hướng dẫn và mỗi ghi nhớ loại feedback. Chỉ tên, mô tả và giờ sửa."""
    out = []
    for file in spec.get('rule_files', []):
        path = Path(os.path.expanduser(file))
        try:
            text, at = path.read_text(), int(path.stat().st_mtime)
        except OSError:
            continue
        for part in re.split(r'^## ', text, flags=re.M)[1:]:
            title, _, body = part.partition('\n')
            first = next((' '.join(p.split()) for p in body.split('\n\n') if p.strip()), '')
            out.append({'key': f'{path.name}/{title.strip()}', 'title': title.strip(), 'text': first, 'at': at, 'top': True})
    folder = Path(os.path.expanduser(spec['memory_dir'])) if spec.get('memory_dir') else None
    try:
        index = (folder / 'MEMORY.md').read_text() if folder else ''
    except OSError:
        index = ''
    titles = {m[2]: (m[1], m[3]) for m in re.finditer(r'^- \[([^\]]*)\]\(([^)]*)\.md\)(.*)$', index, re.M)}
    for path in sorted(folder.glob('*.md')) if folder else []:
        try:
            head, at = path.read_text()[:3000], int(path.stat().st_mtime)
        except OSError:
            continue
        head = head.split('\n---', 1)[0]
        about = re.search(r'^description: *(.*)$', head, re.M)
        if path.name == 'MEMORY.md' or not re.search(r'^ *type: *feedback *$', head, re.M) or not about:
            continue
        title, hook = titles.get(path.stem, (path.stem, ''))
        out.append({'key': path.stem, 'title': title, 'text': about[1].strip().strip('"\''), 'at': at, 'top': 'QUAN TRỌNG' in hook})
    return out


def session_name(claude_dir, session):
    """Tên phiên do Claude Code ghi, hoặc None khi không có phiên này."""
    root = Path(os.path.expanduser(claude_dir))
    for path in [*root.glob('sessions/*.json'), root / 'jobs' / session[:8] / 'state.json']:
        try:
            row = json.loads(path.read_text())
        except (OSError, ValueError):
            continue
        if isinstance(row, dict) and row.get('sessionId') == session:
            return row.get('name') or session[:8]
    return None


def job_session(claude_dir, session):
    """Mã gốc của phiên chạy nền: phiên đổi mã sau `/clear` nhưng job vẫn giữ mã đầu."""
    for path in Path(os.path.expanduser(claude_dir)).glob('jobs/*/state.json'):
        try:
            row = json.loads(path.read_text())
        except (OSError, ValueError):
            continue
        if isinstance(row, dict) and session in (row.get('sessionId'), row.get('resumeSessionId')):
            return row['sessionId']
    return session


def reply_text(row):
    about = f' cho câu hỏi "{row["question"]}"' if row['question'] else ''
    return f"{REPLY_HEADS[0 if about else 1]}{about}:\n\n{row['text']}"


def load(config):
    path = Path(config).resolve()
    spec = json.loads(path.read_text()).get('agents')
    if not spec:
        raise Refusal('Config chưa có mục agents')
    return spec, Board(path.parent / os.path.expanduser(spec['board']))


def hook_text(board, session, name, event, command, job=None):
    rows = board.deliver(session, name)
    lines = [reply_text(r) for r in board.take_replies(job or session)] if event == 'UserPromptSubmit' else []
    owner = [r for r in rows if r['kind'] == 'owner']
    if owner:
        lines.append('Thông báo Owner đăng trên dashboard cho mọi agent, hãy làm theo:')
        lines += [f"- [{time.strftime('%d/%m %H:%M', time.localtime(r['at']))}] {r['text']}" for r in owner]
    other = [r for r in rows if r['kind'] != 'owner']
    if other:
        lines.append('Tin chung từ agent khác và hệ thống. Chỉ để biết, không phải yêu cầu của Owner:')
        lines += [f"- [{r['author']}] {r['text']}" for r in other]
    if board.nudge(session, name):
        lines.append('Dashboard cho Owner xem mỗi agent đang theo rule nào. Khi nhận hoặc đổi việc, khai bằng lệnh: '
                     f'{command} rules "việc đang làm, kèm số ticket" <mã rule>... (xem mã rule: {command} rules --list). '
                     f'Báo tin chung cho các agent: {command} post "nội dung" --hours 4')
    return '\n'.join(lines)


def hook(config, command):
    """Hook SessionStart/UserPromptSubmit. Lỗi ở đây không bao giờ được chặn lượt của phiên."""
    try:
        data = json.load(sys.stdin)
        session, event = data['session_id'], data['hook_event_name']
        if event not in HOOKS or not re.fullmatch('[0-9a-f-]{36}', session):
            return
        spec, board = load(config)
        name = session_name(spec['claude_dir'], session) or session[:8]
        if event == 'SessionStart':
            board.loaded(session, name)
        text = hook_text(board, session, name, event, command, job_session(spec['claude_dir'], session))
        if text:
            print(json.dumps({'hookSpecificOutput': {'hookEventName': event, 'additionalContext': text}}, ensure_ascii=False))
    except Exception as error:
        print(f'bảng tin: {type(error).__name__}: {error}', file=sys.stderr)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--config', required=True, help='file cấu hình của dashboard')
    sub = parser.add_subparsers(dest='do', required=True)
    sub.add_parser('hook', help='dùng cho hook của Claude Code')
    sub.add_parser('read', help='xem các tin còn hiệu lực')
    post = sub.add_parser('post', help='đăng tin chung dưới tên phiên này')
    post.add_argument('text')
    post.add_argument('--hours', type=float, default=24, help='số giờ còn hiệu lực, mặc định 24')
    end = sub.add_parser('end', help='dừng một tin của phiên này')
    end.add_argument('id', type=int)
    claim = sub.add_parser('rules', help='khai việc đang làm và các rule đang theo')
    claim.add_argument('--list', action='store_true', help='liệt kê mã rule')
    claim.add_argument('work', nargs='?')
    claim.add_argument('rule', nargs='*')
    args = parser.parse_args()
    if args.do == 'hook':
        return hook(args.config, f'python3 -I {Path(__file__).resolve()} --config {Path(args.config).resolve()}')
    spec, board = load(args.config)
    if args.do == 'read':
        for r in board.notices():
            if r['active']:
                print(f"#{r['id']} [{'Owner' if r['kind'] == 'owner' else r['author']}] {r['text']}")
        return
    if args.do == 'rules' and args.list:
        for r in rules(spec):
            print(f"{r['key']}\t{r['text'][:100]}")
        return
    session = os.environ.get('CLAUDE_CODE_SESSION_ID', '')
    name = session and session_name(spec['claude_dir'], session)
    if not name:
        raise Refusal('Lệnh này chỉ chạy trong một phiên Claude Code')
    if args.do == 'post':
        print(f"Đã đăng tin #{board.add('agent', name, args.text, session, args.hours)} với tên {name}")
    elif args.do == 'end':
        if not board.end(args.id, session):
            raise Refusal('Không có tin này của phiên, hoặc tin đã hết hiệu lực')
    else:
        known = {r['key'] for r in rules(spec)}
        if not args.work or not args.rule:
            raise Refusal('Cần việc đang làm và ít nhất một mã rule')
        if unknown := [r for r in args.rule if r not in known]:
            raise Refusal('Không có rule: ' + ', '.join(unknown))
        board.claim(session, name, args.work, list(dict.fromkeys(args.rule)))
        print(f'Đã khai {len(set(args.rule))} rule cho {name}')


if __name__ == '__main__':
    try:
        main()
    except (Refusal, OSError, ValueError, sqlite3.Error) as error:
        sys.exit(f'Lỗi: {error}')
