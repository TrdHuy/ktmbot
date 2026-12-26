#!/usr/bin/env python3
"""Kho bản client nội bộ cho trang /client: đăng, ngừng dùng, ghim. Xem README.md, mục "Trang tải bản client"."""
import argparse
import contextlib
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

APK, META, HIGHEST, STAGING = 'client.apk', 'release.json', 'highest.json', '.tam-'
RELEASE_ID = re.compile(r'[1-9][0-9]{0,9}')


class Reject(Exception):
    """Lý do từ chối, để in cho người chạy lệnh."""


class Store:
    def __init__(self, spec, base):
        missing = [k for k in ('dir', 'package', 'signer_sha256', 'build_tools') if not isinstance(spec.get(k), str) or not spec[k]]
        if missing:
            raise ValueError('client_releases thiếu ' + ', '.join(missing))
        self.dir, self.tools = (base / os.path.expanduser(spec[k]) for k in ('dir', 'build_tools'))
        self.package, self.signer = spec['package'], spec['signer_sha256'].replace(':', '').lower()
        self.keep = spec.get('keep', 20)
        if not re.fullmatch('[0-9a-f]{64}', self.signer):
            raise ValueError('client_releases.signer_sha256 phải là 64 ký tự hex')
        if type(self.keep) is not int or self.keep < 1:
            raise ValueError('client_releases.keep phải là số nguyên từ 1')

    def get(self, name):
        """Thông tin một bản, hoặc None khi mã lạ hay thư mục không do lệnh này tạo."""
        folder = self.dir / name
        if not RELEASE_ID.fullmatch(name) or folder.is_symlink():
            return None
        try:
            row = json.loads((folder / META).read_text())
        except (OSError, ValueError):
            return None
        return row if isinstance(row, dict) and row.get('id') == name else None

    def list(self):
        """Mọi bản, mới nhất trước."""
        names = os.listdir(self.dir) if self.dir.is_dir() else []
        return sorted(filter(None, map(self.get, names)), key=lambda row: int(row['id']), reverse=True)

    @contextlib.contextmanager
    def lock(self):
        self.dir.mkdir(parents=True, exist_ok=True)
        with (self.dir / '.lock').open('w') as handle:
            fcntl.flock(handle, fcntl.LOCK_EX)
            yield

    def run(self, tool, *args):
        try:
            done = subprocess.run([self.tools / tool, *args], capture_output=True, text=True, errors='replace', timeout=180)
        except (OSError, subprocess.TimeoutExpired) as error:
            raise Reject(f'Không chạy được {tool} trong build_tools: {error}')
        return done.stdout if done.returncode == 0 else ''

    def inspect(self, apk):
        """(versionCode, versionName) sau khi kiểm tên gói và chữ ký."""
        found = re.search(r"^package: name='([^']*)' versionCode='([0-9]+)' versionName='([^']*)'", self.run('aapt', 'dump', 'badging', apk), re.M)
        if not found:
            raise Reject('File không phải APK đọc được (aapt không đọc ra tên gói và số bản)')
        package, code, version = found.groups()
        if package != self.package:
            raise Reject(f'Sai tên gói: APK là {package}, cần {self.package}')
        if not RELEASE_ID.fullmatch(code) or not re.fullmatch(r'[0-9A-Za-z][0-9A-Za-z._-]{0,39}', version):
            raise Reject(f'Số bản không hợp lệ: versionCode {code}, versionName "{version}"')
        signers = set(re.findall(r'^(?!Source Stamp).*certificate SHA-256 digest: ([0-9a-f]{64})', self.run('apksigner', 'verify', '--print-certs', apk), re.M))
        if not signers:
            raise Reject('APK chưa ký hoặc chữ ký hỏng (apksigner không xác nhận)')
        if signers != {self.signer}:
            raise Reject(f'Sai chữ ký: APK ký bằng {", ".join(sorted(signers))}, cần {self.signer}')
        return int(code), version

    def highest(self):
        """versionCode cao nhất từng đăng, kể cả bản đã dọn."""
        path = self.dir / HIGHEST
        try:
            saved = json.loads(path.read_text())['version_code'] if path.exists() else 0
            return max([int(saved)] + [int(x) for x in os.listdir(self.dir) if RELEASE_ID.fullmatch(x)])
        except (ValueError, KeyError, TypeError):
            raise Reject(f'{path} bị hỏng, không biết số bản cao nhất đã đăng')

    def publish(self, apk, commit, notes, tickets, server):
        if not re.fullmatch('[0-9a-fA-F]{40}', commit):
            raise Reject('Thiếu --commit hoặc commit không đủ 40 ký tự hex')
        if not notes.strip() or not server.strip():
            raise Reject('Cần ghi chú cần thử (--notes hoặc --notes-file) và tên server (--server)')
        if not Path(apk).is_file():
            raise Reject(f'Không có file APK: {apk or "thiếu --apk"}')
        with self.lock():
            for old in self.dir.glob(STAGING + '*'):    # lượt đăng trước bị tắt ngang
                self.remove(old)
            folder = Path(tempfile.mkdtemp(prefix=STAGING, dir=self.dir))
            try:
                # Kiểm trên chính bản đã chép vào kho, file gốc đổi giữa chừng cũng không lọt.
                digest = hashlib.sha256()
                with open(apk, 'rb') as source, (folder / APK).open('wb') as target:
                    while chunk := source.read(1 << 20):
                        digest.update(chunk)
                        target.write(chunk)
                code, version = self.inspect(folder / APK)
                if code <= (highest := self.highest()):
                    raise Reject(f'versionCode {code} phải cao hơn bản cao nhất đã đăng ({highest})')
                row = {'id': str(code), 'version': version, 'size': (folder / APK).stat().st_size, 'sha256': digest.hexdigest(),
                       'commit': commit.lower(), 'server': server.strip(), 'notes': notes.strip(), 'tickets': tickets,
                       'published_at': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()), 'pinned': False, 'withdrawn': None}
                write(folder / META, row)
                folder.rename(self.dir / row['id'])
            finally:
                if folder.exists():
                    self.remove(folder)
            write(self.dir / HIGHEST, {'version_code': code})
            for old in self.list()[self.keep:]:
                if not old['pinned']:
                    self.remove(self.dir / old['id'])
        return row

    def remove(self, folder):
        """Chỉ xóa thư mục do lệnh này tạo và không có gì lạ bên trong."""
        ours = folder.name.startswith(STAGING) or self.get(folder.name)
        names = os.listdir(folder) if ours and not folder.is_symlink() and folder.is_dir() else None
        if names is None or not set(names) <= {APK, META, META + '.moi'}:
            return print(f'Bỏ qua, không dọn {folder}: có nội dung lạ', file=sys.stderr)
        for name in sorted(names):    # release.json xóa sau APK: tắt ngang thì lượt sau vẫn nhận ra mà dọn tiếp
            (folder / name).unlink()
        folder.rmdir()

    def change(self, name, **values):
        with self.lock():
            row = self.get(name)
            if row is None:
                raise Reject(f'Không có bản {name}')
            write(self.dir / name / META, {**row, **values})


def write(path, value):
    fresh = path.with_name(path.name + '.moi')
    fresh.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n')
    fresh.replace(path)


def from_config(path):
    path = Path(path).resolve()
    spec = json.loads(path.read_text()).get('client_releases')
    return Store(spec, path.parent) if spec else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--config', required=True, help='file cấu hình của dashboard')
    commands = parser.add_subparsers(dest='command', required=True)
    publish = commands.add_parser('publish', help='đăng một APK')
    for name in ('--apk', '--commit', '--server'):
        publish.add_argument(name, default='')
    notes = publish.add_mutually_exclusive_group()
    notes.add_argument('--notes', default='', help='cần thử gì')
    notes.add_argument('--notes-file')
    publish.add_argument('--ticket', type=int, nargs='+', action='extend', default=[], help='số ticket của repo tổng')
    commands.add_parser('list', help='liệt kê các bản')
    for name, text in (('withdraw', 'ngừng dùng'), ('restore', 'cho dùng lại'), ('pin', 'ghim, không tự dọn'), ('unpin', 'bỏ ghim')):
        command = commands.add_parser(name, help=text)
        command.add_argument('id', help='mã bản (versionCode)')
        if name == 'withdraw':
            command.add_argument('--reason', default='')
    args = parser.parse_args()
    try:
        store = from_config(args.config)
        if store is None:
            raise Reject('Config chưa có client_releases')
        if args.command == 'publish':
            text = Path(args.notes_file).read_text() if args.notes_file else args.notes
            row = store.publish(args.apk, args.commit, text, args.ticket, args.server)
            print(f"Đã đăng bản {row['version']}, mã {row['id']}, SHA-256 {row['sha256']}")
        elif args.command == 'list':
            for row in store.list():
                marks = [' [ghim]'] * row['pinned'] + [f" [ngừng dùng: {row['withdrawn']}]"] * bool(row['withdrawn'])
                print(row['id'], row['version'], row['published_at'], row['server'], row['commit'][:12] + ''.join(marks))
        else:
            if args.command == 'withdraw' and not args.reason.strip():
                raise Reject('Cần lý do ngừng dùng (--reason)')
            store.change(args.id, **{'withdraw': {'withdrawn': getattr(args, 'reason', '').strip()}, 'restore': {'withdrawn': None},
                                     'pin': {'pinned': True}, 'unpin': {'pinned': False}}[args.command])
            print('Đã cập nhật bản', args.id)
    except (Reject, OSError, ValueError) as error:
        print('Từ chối:', error, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
