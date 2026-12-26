#!/usr/bin/env python3
"""Dashboard nghe https:// bằng tls_cert/tls_key: trang xem live dùng wss, http vẫn dùng ws."""
import http.client
import json
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def fetch(port, path, secure):
    if secure:
        context = ssl.create_default_context()
        context.check_hostname = False
        context.verify_mode = ssl.CERT_NONE
        connection = http.client.HTTPSConnection('127.0.0.1', port, timeout=5, context=context)
    else:
        connection = http.client.HTTPConnection('127.0.0.1', port, timeout=5)
    connection.request('GET', path, headers={'Host': f'127.0.0.1:{port}'})
    response = connection.getresponse()
    return response.status, response.read().decode(errors='replace')


def bridged(watch, folder, secure):
    """Trình duyệt đọc chậm hơn hub gửi, và gửi ping dở dang. Trả về (đủ dữ liệu không, có pong không)."""
    size, count = 60000, 69    # 4 MB: cỡ ảnh chụp lớn nhất hub gửi cho người vừa mở trang
    page, browser = socket.socketpair()
    worker, hub = socket.socketpair()
    for end in (page, browser):
        end.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 8192)
        end.settimeout(10)
    if secure:
        server = ssl.create_default_context(ssl.Purpose.CLIENT_AUTH)
        server.load_cert_chain(folder / 'cert.pem', folder / 'key.pem')
        client = ssl.create_default_context()
        client.check_hostname, client.verify_mode = False, ssl.CERT_NONE
        browser = server.wrap_socket(browser, server_side=True, do_handshake_on_connect=False)
        shake = threading.Thread(target=browser.do_handshake, daemon=True)
        shake.start()
        page = client.wrap_socket(page)
        shake.join(10)
    thread = threading.Thread(target=watch.bridge, args=(browser, hub, 'bot1'), daemon=True)
    thread.start()
    record = b'\x01' + struct.pack('<I', size) + bytes(size)
    feed = threading.Thread(target=worker.sendall, args=(record * count,), daemon=True)
    feed.start()
    time.sleep(0.5)            # bộ đệm gửi về trình duyệt đã đầy
    ping = b'\x89\x84' + bytes(4) + b'ping'
    page.sendall(ping[:3])
    time.sleep(0.1)
    page.sendall(ping[3:])
    want = count * (len(record) + 4) + len(b'\x8a\x04ping')   # khung 60005 byte có 4 byte đầu
    got = bytearray()
    try:
        while len(got) < want:
            data = page.recv(65536)
            if not data:
                break
            got += data
    except OSError:
        pass
    alive = thread.is_alive()
    for end in (page, worker):
        end.close()
    thread.join(5)
    return len(got) == want and alive, b'\x8a\x04ping' in got


def main():
    failures = []
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1', '-subj', '/CN=127.0.0.1',
                        '-keyout', str(folder / 'key.pem'), '-out', str(folder / 'cert.pem')],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        (folder / 'web').mkdir()
        (folder / 'web/index.html').write_text('<html><head></head><body></body></html>')
        plain, secure = free_port(), free_port()
        (folder / 'config.json').write_text(json.dumps({
            'listen': [f'127.0.0.1:{plain}', f'https://127.0.0.1:{secure}'],
            'tls_cert': 'cert.pem', 'tls_key': 'key.pem', 'web_client_dir': 'web', 'clusters': []}))
        sys.path.insert(0, str(ROOT / 'scripts/dashboard'))
        import server as dashboard
        app = dashboard.App(folder / 'config.json')
        # Vé xem cần bot online thật; ở đây chỉ kiểm địa chỉ kênh xem mà trang nhận.
        app.watch.issue = lambda cluster, bot, page=False: {'ticket': 't' * 43, 'expires_in': 60}
        servers = dashboard.start(app)
        try:
            for port, is_secure, scheme in ((secure, True, 'wss'), (plain, False, 'ws')):
                status, body = fetch(port, '/watch-page/bot1', is_secure)
                if status != 200 or f'"{scheme}://127.0.0.1:{port}/watch/bot1"' not in body:
                    failures.append(f'{"https" if is_secure else "http"}: {status} không thấy {scheme}://')
            try:
                fetch(secure, '/', False)
                failures.append('cổng https trả lời http thường')
            except (http.client.HTTPException, OSError):
                pass
            status, _ = fetch(secure, '/', True)  # cổng https vẫn sống sau yêu cầu hỏng
            if status != 200:
                failures.append(f'https sau yêu cầu hỏng: {status}')
        finally:
            for server in servers:
                server.shutdown()
        import watch
        for secure in (False, True):
            result = bridged(watch, folder, secure)
            if result != (True, True):
                failures.append(f'kênh xem {"wss" if secure else "ws"}, trình duyệt đọc chậm: (đủ dữ liệu, pong)={result}')
    for failure in failures:
        print('FAIL', failure)
    print('dashboard_https', 'FAIL' if failures else 'PASS')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
