#!/usr/bin/env python3
"""Tự đưa bản client web của ktmcli lên trang xem sau mỗi lần merge vào master (KiemTheMobile#375).

tu_len_web.py --config tu-len-web.json            một lượt (timer gọi); không có bản mới thì thôi
tu_len_web.py --config … --lui                    lùi về bản trước và không tự lên lại bản vừa bỏ
tu_len_web.py --config … --thu-lai                quên các lần hỏng, lượt sau thử lại
Phép thử (đừng dùng khi chạy thường): --gia-dinh-dang-phuc-vu <commit>, --lam-hong, --status <file>.

Mã thoát: 0 xong hoặc không có việc, 75 hoãn tới lượt sau, 1 lỗi đã ghi vào file trạng thái."""
import argparse
from contextlib import contextmanager
from datetime import datetime
import fcntl
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import signal
import ssl
import subprocess
import sys
import tarfile
import time
import urllib.request

import web_client

SKILL = '.agents/skills/agent-tester/bot-visual-check'
MARK = '.tu-len-web'          # chỉ thư mục có file này mới được script xóa
TESTED = '.da-thu'
NAME = re.compile(r'web-(dang-build-|dang-thu-)?[0-9a-f]{8}')
PACKED = ('index.js', 'index.pck', 'index.side.wasm', 'index.wasm', 'libktmbridge.wasm')
MAX_FAILURES = 2              # một lần đầu và tối đa một lần thử lại


class Later(Exception):
    """Chưa làm được vì hoàn cảnh (máy bận, Windows tắt, hết giờ chờ): không tính là commit hỏng."""


class Bad(Exception):
    """Commit này build hỏng hoặc không vào được game."""


def say(text):
    print(f'{datetime.now():%F %T} {text}', flush=True)


def path(value):
    return Path(os.path.expandvars(os.path.expanduser(str(value))))


def write_atomic(file, text):
    """Ghi file tạm cùng thư mục rồi đổi tên, giữ quyền của file cũ."""
    temporary = file.with_name(f'.{file.name}.{os.getpid()}.tmp')
    temporary.write_text(text)
    if file.exists():
        shutil.copymode(file, temporary)
    os.replace(temporary, file)


class Updater:
    def __init__(self, cfg, status_file=None, assume=None, corrupt=False):
        self.cfg, self.assume, self.corrupt = cfg, assume, corrupt
        self.dashboard = path(cfg['dashboard_config']).resolve()
        self.root = self.dashboard.parent
        self.work = path(cfg['work_dir'])
        self.status_file = Path(status_file) if status_file else self.root / web_client.STATUS_FILE
        try:
            self.status = json.loads(self.status_file.read_text())
        except (OSError, ValueError):
            self.status = {}
        self.status.setdefault('failures', {})
        self.status.setdefault('history', [])
        self.env = dict(os.environ)
        self.env['PATH'] = os.pathsep.join([str(path(x)) for x in cfg.get('path_prepend', [])] + [self.env.get('PATH', '')])
        # Kho HTTPS lấy bằng đăng nhập của gh, không ghi mật khẩu vào đâu.
        self.env.update(GIT_CONFIG_COUNT='1', GIT_CONFIG_KEY_0='credential.helper',
                        GIT_CONFIG_VALUE_0='!gh auth git-credential', GIT_TERMINAL_PROMPT='0')

    # Dùng chung
    def run(self, args, timeout=600, cwd=None, env=None, log=None):
        with open(log, 'ab') if log else open(os.devnull, 'wb') as sink:
            done = subprocess.run([str(a) for a in args], cwd=cwd, env={**self.env, **(env or {})}, timeout=timeout,
                                  stdin=subprocess.DEVNULL, stdout=sink if log else subprocess.PIPE,
                                  stderr=subprocess.STDOUT if log else subprocess.PIPE)
        return done.returncode, '' if log else done.stdout.decode(errors='replace').strip()

    def git(self, repo, *args, timeout=600):
        code, out = self.run(['git', '-C', path(repo), *args], timeout)
        if code:
            raise Later(f'git {args[0]} lỗi (mạng hoặc kho)')
        return out

    def save(self, **values):
        self.status.update(values, checked_at=datetime.now().astimezone().isoformat(timespec='seconds'))
        write_atomic(self.status_file, json.dumps(self.status, ensure_ascii=False, indent=1) + '\n')

    def web_dir(self):
        value = path(json.loads(self.dashboard.read_text())['web_client_dir'])
        return value if value.is_absolute() else self.root / value

    def set_web_dir(self, folder):
        """Chỉ sửa đúng dòng web_client_dir; phiên khác cũng sửa file này theo từng dòng."""
        text = self.dashboard.read_text()
        new, count = re.subn(r'(?m)^([ \t]*"web_client_dir"[ \t]*:[ \t]*)"(?:[^"\\\n]|\\.)*"',
                             lambda m: m[1] + json.dumps(str(folder)), text)
        if count != 1:
            raise Later(f'{self.dashboard.name} không có đúng một dòng web_client_dir')
        json.loads(new)
        write_atomic(self.dashboard, new)

    def remove(self, folder):
        """Xóa một thư mục bản web do script này tạo, nằm ngay trong thư mục dashboard."""
        folder = Path(folder)
        if folder.is_symlink() or not folder.is_dir():
            return
        real = folder.resolve()
        if real.parent != self.root or not NAME.fullmatch(real.name) or not (real / MARK).is_file():
            say(f'KHÔNG xóa {real}: không phải thư mục do script tạo')
            return
        shutil.rmtree(real)
        say(f'đã xóa {real}')

    # Phát hiện
    def latest(self):
        tree = path(self.cfg['build_tree'])
        branch = self.cfg.get('branch', 'master')
        if not (tree / '.git').exists():
            self.git(self.cfg['source_repo'], 'fetch', '-q', 'origin', branch)
            self.git(self.cfg['source_repo'], 'worktree', 'add', '--detach', tree, f'origin/{branch}')
        self.git(tree, 'fetch', '-q', 'origin', branch)
        return self.git(tree, 'rev-parse', f'origin/{branch}')

    # Build
    @contextmanager
    def heavy_slot(self):
        """Hàng đợi việc nặng dùng chung của máy (cùng khóa với build-wt.sh), và còn đủ RAM."""
        lock = path(self.cfg['lock'])
        with open(lock, 'a') as handle:
            wait_lock(handle, self.cfg.get('lock_wait_seconds', 1500))
            need = self.cfg.get('min_free_ram_mb', 4000)
            second = lock.with_name(lock.stem + '-2.lock')
            for _ in range(120):
                with open(second, 'a') as other:    # chỗ 2 đang chạy (trần 3000M) thì chừa thêm
                    try:
                        fcntl.flock(other, fcntl.LOCK_EX | fcntl.LOCK_NB)
                        want = need
                    except OSError:
                        want = need + 2500
                if free_ram_mb() >= want:
                    break
                time.sleep(5)
            else:
                raise Later('chờ 10 phút vẫn thiếu RAM')
            yield

    def build(self, commit, target):
        """Build đúng commit ở worktree cố định (giữ out/ làm bộ đệm) rồi mới đặt tên thư mục đích."""
        tree = path(self.cfg['build_tree'])
        work = self.root / f'web-dang-build-{commit[:8]}'
        self.remove(work)
        log = self.work / f'build-{commit[:8]}.log'
        log.write_bytes(b'')
        export = work / 'export'
        emsdk, godot = path(self.cfg['emsdk']), path(self.cfg['godot'])
        env = {'EMSDK': str(emsdk), 'EM_CONFIG': str(emsdk / '.emscripten'), 'GODOT': str(godot), 'G': str(godot),
               'JOBS': str(self.cfg.get('jobs', 3))}
        begin = time.time()
        with self.heavy_slot():
            self.git(tree, 'checkout', '-q', '-f', '--detach', commit)
            self.git(tree, 'submodule', 'update', '-q', '--init', '--recursive', timeout=900)
            work.mkdir()
            (work / MARK).write_text(commit + '\n')
            say(f'build {commit[:8]}, log {log}')
            for step in (['bash', 'native/build.sh', 'linux'], ['bash', 'native/build.sh', 'web'],
                         [sys.executable, '-B', 'scripts/export_web.py', '--release', '--tpz', path(self.cfg['tpz']),
                          '--output', export]):
                try:
                    code = self.run(['nice', '-n', '19', *step], 2400, tree, env, log)[0]
                except subprocess.TimeoutExpired:
                    code = 'quá 40 phút'
                if code:
                    self.remove(work)
                    raise Bad(f'build hỏng ở {step[-1] if step[0] == "bash" else "export_web"} (mã {code}), xem {log.name}')
        lines = [f'bản web release từ ktmcli {commit}', f'Ngày build: {datetime.now().astimezone():%F %T %z}']
        for name in PACKED:
            file = export / name
            if not file.is_file():
                self.remove(work)
                raise Bad(f'bản export thiếu {name}')
            lines.append(f'{name}: sha256 {sha256(file)}')
            self.run(['nice', '-n', '19', 'gzip', '-k', '-9', file], 600)
        (export / 'BUILD.txt').write_text('\n'.join(lines) + '\n')
        (export / MARK).write_text(commit + '\n')
        self.remove(target)
        os.replace(export, target)
        self.remove(work)
        say(f'build xong sau {time.time() - begin:.0f}s')

    # Thử vào game
    def busy(self):
        """Đang có lượt quay bot (của skill hoặc phiên khác)?"""
        for pid, argv in processes():
            if pid != os.getpid() and any(a.endswith('kiem.py') and b in ('chay', 'mau') for a, b in zip(argv, argv[1:])):
                return True
        return False

    def smoke(self, folder):
        """Một bot, chỉ tab kiểm nhận bản mới (client.override_dir); đạt khi script nhận ra giao diện trong game."""
        if self.busy():
            raise Later('đang có lượt quay bot khác')
        spec = json.loads(path(self.cfg['skill_config']).read_text())
        reference = (spec.get('ready') or {}).get('reference')
        if not reference or not path(reference).is_file():
            raise Later('thiếu ảnh mẫu HUD của skill bot-visual-check')
        if self.run(['ssh', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=15', spec['windows']['ssh'], 'exit'], 60)[0]:
            raise Later('máy Windows không kết nối được')
        skill = self.skill()
        cluster = spec['view']['cluster']
        online = [b['id'] for c in self.state()['clusters'] if c['id'] == cluster for b in c['bots'] if b.get('state') == 'online']
        if not online:
            raise Later('không có bot nào online để xem')
        bot = next((b for b in spec.get('bots', []) if b in online), online[0])
        output = self.work / 'thu'
        spec.update(bots=[bot], panel_bot=bot, panels=[], seconds_per_bot=20, output=str(output), retention_days=2,
                    client={'dashboard_config': str(self.dashboard), 'repo': str(path(self.cfg['build_tree'])),
                            'branch': f"origin/{self.cfg.get('branch', 'master')}", 'override_dir': str(folder)})
        config = self.work / 'bot-visual-check.json'
        config.write_text(json.dumps(spec, ensure_ascii=False, indent=1))
        before = set(output.glob('2*')) if output.is_dir() else set()
        log = self.work / 'thu.log'
        log.write_bytes(b'')
        say(f'thử vào game bằng {folder.name}, bot {bot}, log {log}')
        try:
            self.run([sys.executable, '-B', skill / 'scripts/kiem.py', '--config', config, 'chay', '--giay', '20'], 900, log=log)
        except subprocess.TimeoutExpired:
            raise Later('lượt thử quá 15 phút') from None
        runs = sorted((set(output.glob('2*')) if output.is_dir() else set()) - before)
        if not runs:
            raise Later('lượt thử không chạy được, xem thu.log')
        note = (runs[-1] / 'nhat-ky.txt').read_text(errors='replace')
        try:
            row = json.loads((runs[-1] / 'khung.json').read_text())['bots'][bot]
        except (OSError, ValueError, KeyError):
            row = {}
        if f'dùng bản client {folder.name}' not in note or 'frames' not in row:
            raise Later(f'không quay được bằng bản mới (Windows hoặc Chrome), xem {runs[-1]}')
        if row.get('mo_sau') is None:
            if bot not in self.online():    # server game dừng hay bot rớt thì không đổ cho bản mới
                raise Later(f'bot {bot} rớt khỏi game trong lúc thử, chờ lượt sau')
            raise Bad(f'bản mới không vào được game, xem {runs[-1]} (giao diện HUD đổi thì làm lại ảnh mẫu bằng kiem.py mau)')
        say(f'thử đạt: vào game sau {row["mo_sau"]:.0f}s, bằng chứng {runs[-1]}')

    def skill(self):
        """Bản skill đã merge trên KiemTheMobile, không phụ thuộc worktree tạm của phiên nào."""
        target = self.work / 'skill'
        repo, ref = path(self.cfg['skill_repo']), self.cfg.get('skill_ref', 'origin/dev')
        try:
            if ref.startswith('origin/'):
                self.git(repo, 'fetch', '-q', 'origin', ref[7:])
            done = subprocess.run(['git', '-C', str(repo), 'archive', ref, SKILL], capture_output=True, env=self.env, timeout=120)
            if done.returncode:
                raise Later('không lấy được skill')
            with tarfile.open(fileobj=io.BytesIO(done.stdout)) as archive:
                archive.extractall(target, filter='data')
        except Later:
            if not (target / SKILL / 'scripts/kiem.py').is_file():
                raise
        return target / SKILL

    # Dashboard
    def fetch(self, part):
        context = ssl._create_unverified_context()    # dashboard LAN dùng chứng chỉ tự ký
        with urllib.request.urlopen(self.cfg['check_url'].rstrip('/') + part, timeout=30, context=context) as r:
            return r.status, r.read()

    def state(self):
        try:
            return json.loads(self.fetch('/api/state')[1])
        except (OSError, ValueError):
            raise Later('dashboard không trả lời') from None

    def online(self):
        try:
            return sorted(b['id'] for c in self.state()['clusters'] for b in c['bots'] if b.get('state') == 'online')
        except Later:
            return []

    def workers(self):
        """PID worker của các cụm dashboard quản lý (không tính worker của lượt test khác trên máy)."""
        return {c['id']: (c.get('worker') or {}).get('pid') for c in self.state()['clusters']}

    def restart(self):
        if self.run(['systemctl', '--user', 'restart', self.cfg['service']], 120)[0]:
            raise OSError('không restart được dashboard')

    def verify(self, folder, workers, bot):
        """Trang trả 200, đang phục vụ đúng index.pck, worker giữ nguyên PID. Trả về lý do nếu sai."""
        want, problem = sha256(folder / 'index.pck'), 'dashboard chưa trả lời'
        deadline = time.time() + self.cfg.get('verify_seconds', 60)
        while time.time() < deadline:
            try:
                pages = ['/'] + ([f"/watch-page/{bot}?cluster={self.cfg['cluster']}"] if bot else [])
                codes = [self.fetch(x)[0] for x in pages]
                served = hashlib.sha256(self.fetch('/game/index.pck')[1]).hexdigest()
                if any(c != 200 for c in codes):
                    problem = f'trang trả {codes}'
                elif served != want:
                    problem = 'index.pck đang phục vụ không khớp'
                elif (now := self.workers()) != workers:
                    problem = f'PID worker đổi {workers} -> {now}'
                else:
                    return None
            except (OSError, Later) as e:
                problem = f'không tải được trang ({type(e).__name__})'
            time.sleep(2)
        return problem

    def switch(self, folder):
        """Đổi trang xem sang `folder`; kiểm sai thì tự trả về thư mục đang dùng."""
        if self.busy():
            raise Later('đang có lượt quay bot, chưa khởi động lại dashboard')
        previous, workers, before = self.web_dir(), self.workers(), self.online()
        say(f'lên {folder.name} (đang {previous.name}); worker {workers}, {len(before)} bot online')
        self.set_web_dir(folder)
        try:
            self.restart()
            problem = self.verify(folder, workers, before[0] if before else None)
        except (OSError, subprocess.TimeoutExpired) as e:
            problem = str(e)
        if problem:
            say(f'kiểm sai: {problem}; lùi về {previous.name}')
            self.set_web_dir(previous)
            self.restart()
            kind = Later if problem.startswith('PID worker') else Bad    # worker khởi động lại không phải lỗi của bản mới
            raise kind(f'đã lùi về {previous.name}: {problem}')
        after = self.online()
        for _ in range(30):
            if len(after) >= len(before):
                break
            time.sleep(2)
            after = self.online()
        say(f'đã lên {folder.name}: trang 200, index.pck khớp, worker {self.workers()}, {len(after)} bot online (trước {len(before)})')
        return previous

    def prune(self):
        keep = {str(self.web_dir()), *self.status['history'][:self.cfg.get('keep', 2) + 1]}
        used = ''.join(f.read_text(errors='replace') for f in self.root.glob('config*.json'))
        for folder in sorted(self.root.glob('web-*')):
            if str(folder) not in keep and not re.search(re.escape(folder.name) + r'(?![0-9a-z-])', used):
                if (folder / MARK).is_file():
                    self.remove(folder)

    # Một lượt
    def update(self):
        served = self.assume or web_client.build_commit(self.web_dir())
        latest = self.latest()
        if served == latest:
            say(f'đang ở bản mới nhất {latest[:8]}, không làm gì')
            self.save(served=served, latest=latest, pending=False, error=None)
            return 0
        self.save(served=served, latest=latest, pending=True)
        if self.status['failures'].get(latest, 0) >= MAX_FAILURES:
            say(f'{latest[:8]} đã hỏng {MAX_FAILURES} lần, chờ commit mới (hoặc --thu-lai)')
            return 1
        final, staging = self.root / f'web-{latest[:8]}', self.root / f'web-dang-thu-{latest[:8]}'
        begin = time.time()
        try:
            free = shutil.disk_usage(self.root).free / 1e9
            if free < self.cfg.get('min_free_gb_disk', 20):
                raise Later(f'ổ đĩa chỉ còn {free:.0f} GB')
            if final == self.web_dir():
                raise Later(f'{final.name} đang được phục vụ nhưng BUILD.txt ghi commit khác')
            say(f'có bản mới {latest[:8]} (đang {str(served)[:8]})')
            if web_client.build_commit(staging) != latest:
                self.build(latest, staging)
            if self.corrupt:
                (staging / 'index.pck').write_bytes(b'ban hong co y')
                (staging / TESTED).unlink(missing_ok=True)
                say('PHÉP THỬ: đã làm hỏng index.pck')
            if not (staging / TESTED).is_file():
                self.smoke(staging)
                (staging / TESTED).touch()
            if self.busy():
                raise Later('đang có lượt quay bot, chưa khởi động lại dashboard')
            self.remove(final)
            os.replace(staging, final)
            try:
                previous = self.switch(final)
            except Later:
                os.replace(final, staging)
                raise
        except Later as e:
            say(f'hoãn: {e}')
            self.save(error=str(e))
            return 75
        except Bad as e:
            count = self.status['failures'].get(latest, 0) + 1
            self.status['failures'] = {latest: count}
            self.remove(staging)
            if final != self.web_dir():
                self.remove(final)
            say(f'HỎNG lần {count}: {e}. Giữ bản đang chạy.')
            self.save(error=f'{latest[:8]} hỏng lần {count}: {e}')
            return 1
        history = [str(final), str(previous)] + self.status['history']
        self.status['history'] = list(dict.fromkeys(history))[:self.cfg.get('keep', 2) + 1]
        self.status['failures'] = {}
        self.save(served=latest, pending=False, error=None, last_deploy_seconds=round(time.time() - begin))
        self.prune()
        say(f'xong {latest[:8]} sau {time.time() - begin:.0f}s')
        return 0

    def roll_back(self):
        current = self.web_dir()
        older = [Path(x) for x in self.status['history'] if x != str(current) and (Path(x) / 'index.pck').is_file()]
        if not older:
            say('không còn bản trước để lùi')
            return 1
        skipped = web_client.build_commit(current)
        try:
            self.switch(older[0])
        except (Later, Bad) as e:
            say(f'không lùi được: {e}')
            return 1
        self.status['history'] = [x for x in self.status['history'] if x != str(current)]
        if skipped:
            self.status['failures'] = {skipped: MAX_FAILURES}
        self.save(served=web_client.build_commit(older[0]), pending=True,
                  error=f'đã lùi tay, không tự lên lại {str(skipped)[:8]}')
        return 0


def wait_lock(handle, seconds):
    """flock chờ chặn như `flock -w`: hỏi thăm dò thì các lượt đang chờ chặn luôn giành trước."""
    def late(*_):
        raise Later('chờ hàng đợi việc nặng quá lâu')
    previous = signal.signal(signal.SIGALRM, late)
    signal.alarm(seconds)
    try:
        fcntl.flock(handle, fcntl.LOCK_EX)
    finally:
        signal.alarm(0)
        signal.signal(signal.SIGALRM, previous)


def sha256(file):
    digest = hashlib.sha256()
    with open(file, 'rb') as stream:
        while chunk := stream.read(1 << 20):
            digest.update(chunk)
    return digest.hexdigest()


def free_ram_mb():
    for line in open('/proc/meminfo'):
        if line.startswith('MemAvailable'):
            return int(line.split()[1]) // 1024
    return 0


def processes():
    for entry in os.scandir('/proc'):
        if entry.name.isdigit():
            try:
                argv = Path(entry.path, 'cmdline').read_bytes().decode(errors='replace').split('\0')[:-1]
            except OSError:
                continue
            yield int(entry.name), argv


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--config', required=True)
    ap.add_argument('--lui', action='store_true')
    ap.add_argument('--thu-lai', action='store_true')
    ap.add_argument('--gia-dinh-dang-phuc-vu')
    ap.add_argument('--lam-hong', action='store_true')
    ap.add_argument('--status')
    args = ap.parse_args(argv)
    updater = Updater(json.loads(Path(args.config).read_text()), args.status, args.gia_dinh_dang_phuc_vu, args.lam_hong)
    updater.work.mkdir(parents=True, exist_ok=True)
    if args.thu_lai:
        updater.status['failures'] = {}
        updater.save(error=None)
        return 0
    try:
        return updater.roll_back() if args.lui else updater.update()
    except Later as e:
        say(f'hoãn: {e}')
        updater.save(error=str(e))
        return 75
    except Exception as e:    # lỗi lạ vẫn phải thấy được trên trang
        updater.save(error=f'{type(e).__name__}: {e}'[:300])
        raise


if __name__ == '__main__':
    sys.exit(main())
