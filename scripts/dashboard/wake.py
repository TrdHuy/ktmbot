"""Giao tin nhắn của Owner cho một phiên Claude Code chạy nền đang dừng, bằng `claude --bg --resume`. Xem README.md, mục "Trả lời agent".

Ba điều đã đo trên Claude Code 2.1.358 và phải giữ:
- Không kèm cờ nào khi mở lại, vì có cờ thì Claude Code tạo bản sao thay vì tiếp tục phiên cũ.
- Phiên còn tiến trình mà mở lại cũng thành bản sao, nên phải dừng và chờ tiến trình tắt hẳn.
- Mở lại bằng `sessionId` gốc của job thì vào đúng cuộc trò chuyện mới nhất, kể cả khi phiên đã đổi mã.
"""
import json
import os
from pathlib import Path
import re
import subprocess
import time

SETTLE = 20     # giây chờ tiến trình cũ tắt hẳn


class Failed(Exception):
    """Không giao được; nội dung viết cho Owner đọc."""


class Later(Exception):
    """Phiên đang bận, giao sau."""


def has_shell(pid):
    """Phiên còn lệnh nền không: dừng phiên lúc đó sẽ giết lệnh."""
    done = subprocess.run(['ps', '--ppid', str(pid), '-o', 'comm='], capture_output=True, text=True, timeout=10)
    return any(name.strip() in ('bash', 'sh', 'zsh') for name in done.stdout.splitlines())


class Waker:
    def __init__(self, command, claude_dir, project_dir):
        self.command, self.jobs, self.cwd = command, Path(os.path.expanduser(claude_dir)) / 'jobs', os.path.expanduser(project_dir)
        # Dashboard có thể được bật từ trong một phiên Claude; phiên mở lại không được nhận nhầm biến của phiên đó.
        self.env = {k: v for k, v in os.environ.items() if not k.startswith('CLAUDE')}

    def run(self, *args, timeout=60):
        try:
            return subprocess.run([self.command, *args], capture_output=True, text=True, timeout=timeout, cwd=self.cwd, env=self.env, stdin=subprocess.DEVNULL)
        except (OSError, subprocess.TimeoutExpired) as error:
            raise Failed(f'Không chạy được Claude Code ({type(error).__name__})')

    def pid(self, job):
        """(pid, status) của phiên theo Claude Code, (None, None) khi không còn tiến trình."""
        done = self.run('agents', '--json', '--all')
        try:
            row = next(x for x in json.loads(done.stdout) if x.get('id') == job)
        except (ValueError, StopIteration):
            raise Failed('Claude Code không còn phiên này')
        return row.get('pid'), row.get('status')

    def send(self, session, text):
        """Giao `text` như một tin Owner gõ vào phiên. Later khi phiên đang bận, Failed khi chắc chắn không giao được."""
        job = session[:8]
        pid, status = self.pid(job)
        if pid:
            try:
                flight = json.loads((self.jobs / job / 'state.json').read_text()).get('inFlight') or {}
            except (OSError, ValueError):
                raise Later()
            if status != 'idle' or flight.get('tasks') or flight.get('queued') or has_shell(pid):
                raise Later()
            self.run('stop', job)
            end = time.monotonic() + SETTLE
            while self.pid(job)[0]:
                if time.monotonic() > end:
                    raise Failed('Phiên không dừng được để nhận tin')
                time.sleep(.5)
        try:
            done = self.run('--bg', '--resume', session, text)
        except Failed as error:
            raise Failed(f'{error}. Chưa chắc phiên đã nhận, hãy xem phiên trước khi gửi lại')
        started = re.search(r'^backgrounded · ([0-9a-f]{8})', done.stdout, re.M)
        if not started:
            raise Failed('Claude Code không mở lại được phiên')
        if started[1] != job:
            self.run('stop', started[1])
            raise Failed(f'Claude Code tạo bản sao {started[1]} thay vì mở lại phiên; em đã dừng bản sao')
