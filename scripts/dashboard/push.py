"""Báo về điện thoại bằng Web Push. Tin gửi đi không có nội dung: trình duyệt nhận tín hiệu rồi tự hỏi dashboard.

Khóa VAPID do người vận hành tạo (README, mục "Trang agent"); thiếu khóa thì tính năng này tắt.
"""
import base64
import json
from pathlib import Path
import re
import subprocess
import time
import urllib.error
import urllib.request
from urllib.parse import urlsplit

# Chỉ gửi tới dịch vụ push của trình duyệt, không gửi tới địa chỉ tùy ý mà client đưa lên.
HOSTS = re.compile(r'(fcm\.googleapis\.com|updates\.push\.services\.mozilla\.com|([a-z0-9-]+\.)*push\.apple\.com|([a-z0-9-]+\.)*notify\.windows\.com)')
b64 = lambda data: base64.urlsafe_b64encode(data).rstrip(b'=').decode()


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *_):
        return None


def allowed(endpoint):
    if not isinstance(endpoint, str) or len(endpoint) > 1000:
        return False
    url = urlsplit(endpoint)
    return url.scheme == 'https' and url.netloc == url.hostname and bool(HOSTS.fullmatch(url.hostname))


def raw_signature(der):
    """Chữ ký ECDSA P-256 từ DER sang 64 byte r||s theo JWS."""
    out, at = b'', 2
    for _ in range(2):
        size = der[at + 1]
        out += der[at + 2:at + 2 + size].lstrip(b'\0').rjust(32, b'\0')
        at += 2 + size
    return out


class Push:
    def __init__(self, key):
        self.key = Path(key) if key else None
        self.public = None
        if self.key and self.key.is_file():
            der = subprocess.run(['openssl', 'ec', '-in', self.key, '-pubout', '-outform', 'DER'], capture_output=True, check=True, timeout=10).stdout
            if len(der) != 91 or der[-65] != 4:
                raise ValueError('agents.push_key phải là khóa P-256')
            self.public = b64(der[-65:])

    def token(self, endpoint):
        url = urlsplit(endpoint)
        part = lambda row: b64(json.dumps(row, separators=(',', ':')).encode())
        body = part({'typ': 'JWT', 'alg': 'ES256'}) + '.' + part({
            'aud': f'https://{url.netloc}', 'exp': int(time.time()) + 6 * 3600, 'sub': 'mailto:noreply@example.com'})
        der = subprocess.run(['openssl', 'dgst', '-sha256', '-sign', self.key], input=body.encode(), capture_output=True, check=True, timeout=10).stdout
        return body + '.' + b64(raw_signature(der))

    def send(self, endpoint):
        """'ok', 'gone' (thiết bị đã hủy) hoặc 'error'."""
        try:
            request = urllib.request.Request(endpoint, data=b'', method='POST', headers={
                'TTL': '86400', 'Urgency': 'high', 'Authorization': f'vapid t={self.token(endpoint)}, k={self.public}'})
            urllib.request.build_opener(NoRedirect).open(request, timeout=15).close()
            return 'ok'
        except urllib.error.HTTPError as error:
            return 'gone' if error.code in (404, 410) else 'error'
        except (OSError, subprocess.SubprocessError):
            return 'error'
