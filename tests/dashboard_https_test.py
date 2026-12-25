#!/usr/bin/env python3
"""Dashboard nghe https:// bằng tls_cert/tls_key: trang xem live dùng wss, http vẫn dùng ws."""
import http.client
import json
import socket
import ssl
import subprocess
import sys
import tempfile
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
    for failure in failures:
        print('FAIL', failure)
    print('dashboard_https', 'FAIL' if failures else 'PASS')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
