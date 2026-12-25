"""Kênh xem (#228): vé xem, cầu WebSocket tới hub của worker và phục vụ bản web của ktmcli.

Chỉ dùng thư viện chuẩn. Hub nghe trên 127.0.0.1 của máy chạy worker (xem viewer.hpp);
dashboard là bên nối vào, gửi `WATCH <bot>\\n` rồi chuyển từng bản ghi
`[u8 loại][u32 LE độ dài][nội dung]` thành đúng một message WebSocket binary.
"""
import base64
import gzip
import os
import hashlib
import mimetypes
from pathlib import Path
import secrets
import selectors
import socket
import ssl
import struct
import threading
import time

from cluster import Refused

GUID = b'258EAFA5-E914-47DA-95CA-C5AB0DC85B11'
SUBPROTOCOL = 'ktm-watch'
TICKET_SECONDS = 60
# Vé nhúng trong trang xem sống gấp PAGE_TICKET_FACTOR lần (mặc định 10 phút): game web phải tải engine và
# content (lần đầu ~70 MB) rồi mới nối kênh xem, điện thoại qua mạng di động mất hơn một phút.
# Vé vẫn dùng một lần và gắn đúng một bot.
PAGE_TICKET_FACTOR = 10
MAX_TICKETS = 256
MAX_RECORD = 8 << 20          # bản ghi hub lớn hơn mức này là lỗi giao thức
# Trình duyệt chậm hơn mức này thì đóng. Người vừa mở trang nhận ngay ảnh chụp tới 4 MiB (max_snapshot_bytes,
# viewer.hpp), nên phải chứa đủ ảnh chụp cộng 2 MiB khung live (#240).
MAX_BACKLOG = 6 << 20
MAX_CLIENT_FRAME = 1 << 16    # trình duyệt không có lý do gì gửi nhiều hơn ping/close
CLOSE_WAIT = 2.0
MIME = {'.wasm': 'application/wasm', '.js': 'text/javascript', '.html': 'text/html', '.json': 'application/json',
        '.pck': 'application/octet-stream', '.png': 'image/png', '.css': 'text/css', '.svg': 'image/svg+xml',
        '.ogg': 'audio/ogg', '.wav': 'audio/wav', '.mp3': 'audio/mpeg', '.webp': 'image/webp'}


def accept_key(key):
    return base64.b64encode(hashlib.sha1(key.encode() + GUID).digest()).decode()


def frame(opcode, payload=b''):
    """Khung server -> trình duyệt, không che."""
    n = len(payload)
    head = bytes([0x80 | opcode]) + (bytes([n]) if n < 126 else b'\x7e' + struct.pack('>H', n) if n < 65536 else b'\x7f' + struct.pack('>Q', n))
    return head + payload


def close_frame(code, reason=''):
    return frame(8, struct.pack('>H', code) + reason.encode()[:100])


class Tickets:
    """Vé ngẫu nhiên, sống TICKET_SECONDS, dùng một lần, gắn đúng một bot của một cụm."""

    def __init__(self, seconds=TICKET_SECONDS, clock=time.monotonic):
        self.seconds, self.clock = seconds, clock
        self.items, self.lock = {}, threading.Lock()

    def issue(self, cluster, bot, page=False):
        with self.lock:
            now = self.clock()
            self.items = {t: v for t, v in self.items.items() if v[2] > now}
            if len(self.items) >= MAX_TICKETS:
                raise Refused('Có quá nhiều vé xem đang chờ, hãy thử lại sau ít giây')
            ticket = secrets.token_urlsafe(32)
            self.items[ticket] = (cluster, bot, now + self.seconds * (PAGE_TICKET_FACTOR if page else 1))
            return ticket

    def redeem(self, ticket, bot):
        """(cụm) nếu vé đúng và còn hạn; vé luôn bị hủy dù đúng hay sai bot."""
        with self.lock:
            found = self.items.pop(ticket, None)
        if found is None or found[2] <= self.clock() or found[1] != bot:
            return None
        return found[0]


def read_frames(buffer):
    """Tách các khung client -> server đã đủ byte. (danh sách (opcode, payload), phần dư) hoặc ValueError."""
    out = []
    while len(buffer) >= 2:
        opcode, length, at = buffer[0] & 15, buffer[1] & 127, 2
        if not buffer[1] & 128 or buffer[0] & 0x70:
            raise ValueError('khung không che hoặc có bit dành riêng')
        if length == 126:
            if len(buffer) < 4:
                break
            length, at = struct.unpack('>H', buffer[2:4])[0], 4
        elif length == 127:
            if len(buffer) < 10:
                break
            length, at = struct.unpack('>Q', buffer[2:10])[0], 10
        if length > MAX_CLIENT_FRAME:
            raise ValueError('khung quá lớn')
        if len(buffer) < at + 4 + length:
            break
        mask, data = buffer[at:at + 4], buffer[at + 4:at + 4 + length]
        out.append((opcode, bytes(b ^ mask[i & 3] for i, b in enumerate(data))))
        buffer = buffer[at + 4 + length:]
    return out, buffer


# Socket không chặn báo "chưa đọc/ghi được lúc này". TLS dùng ngoại lệ riêng, không phải BlockingIOError (#240).
NOT_READY = (BlockingIOError, InterruptedError, ssl.SSLWantReadError, ssl.SSLWantWriteError)


def receive(sock):
    """Mọi dữ liệu đang có. b'' là bên kia đã đóng, None là chưa có gì (TLS mới nhận một phần bản ghi)."""
    try:
        data = sock.recv(65536)
        # Dữ liệu TLS đã giải mã nằm sẵn trong bộ nhớ không làm selector báo lại.
        while data and isinstance(sock, ssl.SSLSocket) and sock.pending():
            data += sock.recv(sock.pending())
        return data
    except NOT_READY:
        return None


def bridge(browser, hub, bot):
    """Chuyển bản ghi hub sang WebSocket cho tới khi một bên đóng. Dữ liệu trình duyệt gửi lên bị bỏ."""
    hub.sendall(f'WATCH {bot}\n'.encode())
    browser.setblocking(False)
    hub.setblocking(False)
    selector = selectors.DefaultSelector()
    selector.register(browser, selectors.EVENT_READ, 'browser')
    selector.register(hub, selectors.EVENT_READ, 'hub')
    out, incoming, records = bytearray(), b'', bytearray()
    closing = None   # thời điểm bắt đầu đóng
    hub_open = True

    def queue(data):
        out.extend(data)

    def finish(code, reason):
        nonlocal closing, hub_open
        if closing is None:
            queue(close_frame(code, reason))
            closing = time.monotonic()
        if hub_open:
            selector.unregister(hub)
            hub_open = False

    try:
        while True:
            writing = selectors.EVENT_READ | (selectors.EVENT_WRITE if out else 0)
            selector.modify(browser, writing, 'browser')
            if closing is not None and (not out or time.monotonic() - closing > CLOSE_WAIT):
                return
            for key, events in selector.select(0.5):
                if key.data == 'hub':
                    data = hub.recv(65536)
                    if not data:
                        finish(1001, 'hub đã đóng')
                        continue
                    records.extend(data)
                    while len(records) >= 5:
                        size = struct.unpack('<I', records[1:5])[0]
                        if size > MAX_RECORD:
                            finish(1011, 'bản ghi quá lớn')
                            break
                        if len(records) < 5 + size:
                            break
                        queue(frame(2, bytes(records[:5 + size])))
                        last = records[0]
                        del records[:5 + size]
                        if last == 3:
                            finish(1000, 'kết thúc')
                            break
                    if len(out) > MAX_BACKLOG:
                        return  # trình duyệt chậm: bỏ, không cố đẩy thêm
                    continue
                if events & selectors.EVENT_WRITE and out:
                    try:
                        sent = browser.send(out)
                    except NOT_READY:
                        sent = 0
                    del out[:sent]
                if events & selectors.EVENT_READ:
                    data = receive(browser)
                    if data is None:
                        continue
                    if not data:
                        return
                    try:
                        frames, incoming = read_frames(incoming + data)
                    except ValueError:
                        finish(1002, 'giao thức')
                        continue
                    for opcode, payload in frames:
                        if opcode == 8:
                            finish(1000, '')
                        elif opcode == 9 and closing is None:
                            queue(frame(10, payload[:125]))
                        # mọi thứ còn lại bị bỏ, không bao giờ tới hub
    except (OSError, ConnectionError):
        return
    finally:
        selector.close()


class Watch:
    """Vé, tìm hub của cụm, trang host và tệp tĩnh của bản web."""

    def __init__(self, app, web_dir, extra_globals, isolation):
        self.app, self.tickets = app, Tickets()
        self.web_dir = Path(web_dir).resolve() if web_dir else None
        self.globals, self.isolation = extra_globals, isolation

    def online(self, cluster, bot):
        found = next((b for b in cluster.source.snapshot()['bots'] if b['id'] == bot), None)
        return found is not None and found['state'] == 'online'

    def issue(self, cluster_name, bot, page=False):
        cluster = self.app.cluster(cluster_name)
        if not self.online(cluster, bot):
            raise Refused('Bot chưa online')
        if cluster.viewer_port() is None:
            raise Refused('Worker chưa mở kênh xem')
        return {'ticket': self.tickets.issue(cluster_name, bot, page), 'expires_in': self.tickets.seconds * (PAGE_TICKET_FACTOR if page else 1)}

    def connect(self, ticket, bot):
        """Socket tới hub nếu vé đúng; ngược lại None (vé đã bị hủy)."""
        name = self.tickets.redeem(ticket, bot)
        cluster = self.app.clusters.get(name) if name else None
        port = cluster.viewer_port() if cluster else None
        if port is None:
            return None
        return socket.create_connection(('127.0.0.1', port), timeout=3)

    def file(self, relative):
        """Đường dẫn tệp trong web_client_dir, hoặc None."""
        if self.web_dir is None:
            return None
        path = (self.web_dir / (relative or 'index.html')).resolve()
        if self.web_dir not in path.parents or not path.is_file():
            return None
        return path

    PACKABLE = {'.wasm', '.js', '.pck'}
    _pack_lock = threading.Lock()

    def gzipped(self, path):
        """Bản gzip của tệp game lớn (tạo một lần cạnh tệp gốc), hoặc None nếu không nên/không tạo được.

        index.side.wasm bản web khoảng 44 MB; điện thoại qua mạng di động tải bản nén nhanh hơn nhiều."""
        if path.suffix.lower() not in self.PACKABLE or path.stat().st_size < 1 << 16:
            return None
        packed = path.with_name(path.name + '.gz')
        with self._pack_lock:
            try:
                if not packed.exists() or packed.stat().st_mtime < path.stat().st_mtime:
                    temporary = packed.with_name(packed.name + '.part')
                    with path.open('rb') as source, gzip.open(temporary, 'wb', compresslevel=6) as target:
                        while chunk := source.read(1 << 20):
                            target.write(chunk)
                    os.replace(temporary, packed)
            except OSError:
                return None
        return packed

    @staticmethod
    def kind(path):
        return MIME.get(path.suffix.lower()) or mimetypes.guess_type(path.name)[0] or 'application/octet-stream'

    def isolation_headers(self):
        return [('Cross-Origin-Opener-Policy', 'same-origin'), ('Cross-Origin-Embedder-Policy', 'require-corp')] if self.isolation else []
