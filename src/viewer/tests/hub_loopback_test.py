#!/usr/bin/env python3
"""Nối thật vào FeedHub do hub_fixture dựng, theo đúng giao thức loopback mà dashboard dùng."""
import socket
import struct
import subprocess
import sys

FIXTURE = sys.argv[1]
SECRET = 'S3cr3t-Pass-from-test'


def records(sock):
    """Đọc bản ghi [u8 loại][u32 LE độ dài][nội dung] tới khi phía hub đóng."""
    data = b''
    sock.settimeout(5)
    while True:
        chunk = sock.recv(65536)
        if not chunk:
            break
        data += chunk
    out, at = [], 0
    while at + 5 <= len(data):
        kind, size = struct.unpack_from('<BI', data, at)
        out.append((kind, data[at + 5:at + 5 + size]))
        at += 5 + size
    assert at == len(data), 'bản ghi bị cắt'
    return data, out


def until_live(sock):
    sock.settimeout(5)
    data = b''
    out = []
    while not out or out[-1][0] != 2:
        chunk = sock.recv(65536)
        assert chunk, 'hub đóng trước bản ghi loại 2'
        data += chunk
        out, at = [], 0
        while at + 5 <= len(data):
            kind, size = struct.unpack_from('<BI', data, at)
            if at + 5 + size > len(data):
                break
            out.append((kind, data[at + 5:at + 5 + size]))
            at += 5 + size
    return out


def frame(content):
    length, command = struct.unpack_from('<IH', content)
    assert length == len(content) - 4
    return command, content[6:]


def main():
    proc = subprocess.Popen([FIXTURE], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    try:
        port = int(proc.stdout.readline().strip().split('=', 1)[1])

        def send(line):
            proc.stdin.write(line + '\n')
            proc.stdin.flush()
            assert proc.stdout.readline().strip() == 'ok'

        for line in ('B 100 qa_user:' + SECRET, 'S 100 ok:' + SECRET, 'S 101 1:roster',
                     'S 104 role-data', 'B 105 42:' + SECRET, 'S 600 world',
                     'S 123 enter-map', 'S 601 npc', 'B 107 move', 'B 20 ' + SECRET):
            send(line)
        viewer = socket.create_connection(('127.0.0.1', port))
        viewer.sendall(b'WATCH bot-a\n')
        snap = until_live(viewer)
        got = [(kind, *frame(content)) if kind in (0, 1) else (kind,) for kind, content in snap]
        assert got == [(0, 104, b'role-data'), (0, 123, b'enter-map'), (0, 601, b'npc'),
                       (1, 107, b'move'), (2,)], got
        send('S 602 live')
        # Vào lại phiên: người xem được giữ, gói đăng nhập trong khoảng trống không lọt ra.
        send('D bot vào lại phiên')
        for line in ('B 100 qa_user:' + SECRET, 'S 100 ok:' + SECRET, 'S 101 1:roster', 'S 104 role-2'):
            send(line)
        send('D bot dừng')
        data, tail = records(viewer)
        assert [k for k, _ in tail] == [0, 0, 3], tail
        assert frame(tail[0][1]) == (602, b'live')
        assert frame(tail[1][1]) == (104, b'role-2')
        assert tail[2][1].decode() == 'bot dừng'
        assert SECRET.encode() not in data

        other = socket.create_connection(('127.0.0.1', port))
        other.sendall(b'WATCH bot-b\n')
        _, end = records(other)
        assert end == [(3, 'bot không online'.encode())], end
        print('viewer hub loopback: PASS')
    finally:
        try:
            proc.stdin.write('Q\n')
            proc.stdin.flush()
        except OSError:
            pass
        proc.wait(timeout=5)


if __name__ == '__main__':
    main()
