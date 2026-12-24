#!/usr/bin/env python3
"""Test bảo vệ contract "luôn ở trong game" (owner chốt 24/12/2026).

Bot ở trong game như client thật và không bao giờ tự đăng nhập lại. Chỉ vào lại game khi người vận hành tắt rồi bật
bot trên dashboard (worker dựng Brain và kết nối mới ở start_bot). Test này đọc mã nguồn và bảo đảm không còn đường
nào tới đăng nhập lại:

- contract: TickResult chỉ còn idle/working/done/failed; GameConnection không có reload()/suspend(); có end(),
  ended(); ConnectionHooks không có approve_region_entry/on_disconnect; ConnectionConfig không có reconnect_budget;
- cài đặt (src/, libs/, app/ktmbot-*.cpp, trừ tests/): không gọi reload()/suspend() của kết nối, không trả
  TickResult::reload, không có cờ reload_requested, ngân sách đăng nhập lại, pha backoff, log đăng nhập lại;
- dashboard: không còn trạng thái "Đang vào lại game", có trạng thái disconnected;
- schema config hành vi: không mô tả nào bảo bot đăng nhập lại.

app/poc/ (ktmbot-pool-poc, công cụ đo tải A2, không phải bot) nằm ngoài phạm vi: xem "Điểm cần anh chốt" của PR
contract. Chạy: python3 tests/in_game_guard_test.py <gốc repo>.
"""
import json
import pathlib
import re
import sys
import unittest

ROOT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else '.').resolve()

# (mẫu, vì sao cấm). Mẫu khớp trên từng dòng mã đã bỏ chú thích //.
FORBIDDEN = [
    (r'TickResult::reload\b', 'bộ não/module xin worker đăng nhập lại'),
    (r'(?<![\w.])reload\s*\(', 'gọi GameConnection::reload (đăng nhập lại có chủ đích)'),
    (r'(?:->|\.)reload\s*\(', 'gọi GameConnection::reload (đăng nhập lại có chủ đích)'),
    (r'\bsuspend\s*\(', 'suspend hẹn đăng nhập lại sau backoff; dùng end(SessionEnd)'),
    (r'\breload_requested\b', 'cờ "bot vào lại phiên" của worker'),
    (r'\breconnect_budget\b', 'ngân sách tự đăng nhập lại'),
    (r'\bretry_backoff_ms\b', 'hẹn giờ tự đăng nhập lại'),
    (r'\brecoveries_\b', 'đếm lần tự đăng nhập lại'),
    (r'Phase::backoff\b', 'pha chờ đăng nhập lại'),
    (r'ConnectionPhase::failed\b', 'pha quarantine của đường đăng nhập lại; dùng ended'),
    (r'\bapprove_region_entry\b', 'duyệt đổi map; từ chối thì kết nối đăng nhập lại'),
    (r'hooks_?\.on_disconnect\b', 'hook cũ; dùng on_ended kèm SessionEnd'),
    (r'async-bot-retry', 'log lần tự đăng nhập lại'),
    (r'gameplay-session-reload', 'log đăng nhập lại'),
    (r'brain-reload', 'lý do đăng nhập lại của bộ não'),
    (r'bot vào lại phiên', 'lý do đóng kết nối "vào lại phiên"'),
    (r'server-map-transition-resync', 'từ chối đổi map của server rồi đăng nhập lại'),
]
CODE = ('.cpp', '.hpp', '.h')


def strip_comment(line):
    """Bỏ phần chú thích // ngoài chuỗi (đủ cho mã của repo: không có // trong chuỗi ở các dòng bị cấm)."""
    out, quote, i = [], None, 0
    while i < len(line):
        ch = line[i]
        if quote:
            out.append(ch)
            if ch == '\\' and i + 1 < len(line):
                out.append(line[i + 1]); i += 2; continue
            if ch == quote:
                quote = None
        elif ch in '"\'':
            quote = ch; out.append(ch)
        elif line.startswith('//', i):
            break
        else:
            out.append(ch)
        i += 1
    return ''.join(out)


def sources():
    files = []
    for top in ('src', 'libs'):
        for path in sorted((ROOT / top).rglob('*')):
            if path.suffix in CODE and 'tests' not in path.relative_to(ROOT).parts:
                files.append(path)
    files += sorted((ROOT / 'app').glob('ktmbot-*.cpp'))
    return files


def hits(path, patterns=FORBIDDEN):
    found = []
    block = False
    for number, raw in enumerate(path.read_text(encoding='utf-8', errors='replace').splitlines(), 1):
        line = raw
        if block:
            if '*/' not in line:
                continue
            line, block = line.split('*/', 1)[1], False
        if '/*' in line and '*/' not in line.split('/*', 1)[1]:
            line, block = line.split('/*', 1)[0], True
        code = strip_comment(line)
        for pattern, why in patterns:
            if re.search(pattern, code):
                found.append(f'{path.relative_to(ROOT)}:{number}: {why}: {raw.strip()}')
    return found


class InGameGuard(unittest.TestCase):
    def test_contract_tick_result_has_no_reload(self):
        text = (ROOT / 'libs/gametypes/src/contract/game_io.hpp').read_text(encoding='utf-8')
        enum = re.search(r'enum class TickResult[^{]*\{(.*?)\};', text, re.S)
        self.assertIsNotNone(enum, 'không thấy enum TickResult')
        names = [strip_comment(l).strip().rstrip(',') for l in enum.group(1).splitlines()]
        names = [n.split('=')[0].strip() for n in names if n]
        self.assertEqual(names, ['idle', 'working', 'done', 'failed'], 'TickResult chỉ còn idle, working, done, failed')

    def test_contract_connection_cannot_relogin(self):
        text = (ROOT / 'libs/gametypes/src/contract/connection.hpp').read_text(encoding='utf-8')
        code = '\n'.join(strip_comment(l) for l in text.splitlines())
        for name in ('reload', 'suspend'):
            self.assertNotRegex(code, rf'virtual\s+void\s+{name}\s*\(', f'GameConnection còn {name}()')
        self.assertRegex(code, r'virtual\s+void\s+end\s*\(\s*SessionEnd\s+\w+\s*\)\s*=\s*0', 'end(SessionEnd) = 0')
        self.assertRegex(code, r'virtual\s+std::optional<SessionEnd>\s+ended\s*\(\s*\)\s*const\s*=\s*0', 'ended() = 0')
        phase = re.search(r'enum class ConnectionPhase[^{]*\{([^}]*)\}', code)
        self.assertIsNotNone(phase)
        self.assertEqual([p.strip() for p in phase.group(1).split(',') if p.strip()],
                         ['offline', 'connecting', 'online', 'ended'])
        for gone in ('approve_region_entry', 'on_disconnect', 'reconnect_budget', 'retry_backoff_ms', 'reconnects'):
            self.assertNotRegex(code, rf'\b{gone}\b', f'connection.hpp còn {gone}')
        for kept in ('on_online', 'on_map_change', 'on_region_entered', 'on_ended'):
            self.assertRegex(code, rf'\b{kept}\b', f'connection.hpp thiếu hook {kept}')
        self.assertNotIn('CHUYỂN TIẾP', text, 'còn phần chuyển tiếp chưa xóa trong connection.hpp')
        self.assertNotIn('CHUYỂN TIẾP', (ROOT / 'libs/gametypes/src/contract/game_io.hpp').read_text(encoding='utf-8'))

    def test_no_relogin_path_in_sources(self):
        found = [hit for path in sources() for hit in hits(path)]
        self.assertEqual(found, [], 'còn đường tự đăng nhập lại:\n' + '\n'.join(found))

    def test_dashboard_has_no_relogin_state(self):
        app = (ROOT / 'scripts/dashboard/static/app.js').read_text(encoding='utf-8')
        self.assertNotIn('Đang vào lại game', app)
        self.assertNotRegex(app, r'\brecovering\s*:', 'dashboard còn trạng thái recovering')
        self.assertRegex(app, r'\bdisconnected\s*:', 'dashboard thiếu trạng thái disconnected (chờ người vận hành bật lại)')
        collector = (ROOT / 'scripts/dashboard/collector.py').read_text(encoding='utf-8')
        self.assertNotIn("'recovering'", collector)
        self.assertNotIn('async-bot-retry', collector)

    def test_schema_never_tells_bot_to_relogin(self):
        schema = json.loads((ROOT / 'config/behavior.schema.json').read_text(encoding='utf-8'))
        bad = []
        for key, prop in schema.get('properties', {}).items():
            for field in ('description', 'x-label'):
                text = re.sub(r'không đăng nhập lại', '', str(prop.get(field, '')), flags=re.I)
                if re.search(r'đăng nhập lại|vào lại game', text):
                    bad.append(f'{key}.{field}: {prop.get(field)}')
        self.assertEqual(bad, [])

    def test_guard_sees_the_old_paths(self):
        # Mẫu phải bắt đúng các dạng mã cũ (để test không đạt "giả" vì mẫu sai), và không bắt các tên hợp lệ.
        sample = ROOT / 'tests' / '.in_game_guard_sample.cpp'
        try:
            sample.write_text('\n'.join([
                'if(r==TickResult::reload)return r;',
                'bot.connection->reload("x");',
                'self->connection->suspend("y");',
                'bool reload_requested=false;',
                'cfg.reconnect_budget=3;',
                'reload_behavior(bot, *record);',               # nạp lại config hành vi: hợp lệ
                'if(frame.command==237&&ev.goods.reload){}',     # túi đồ được server ghi lại: hợp lệ
                '// reload() trong chú thích: hợp lệ',
            ]) + '\n', encoding='utf-8')
            found = hits(sample)
        finally:
            sample.unlink(missing_ok=True)
        lines = sorted({int(h.split(':')[1]) for h in found})
        self.assertEqual(lines, [1, 2, 3, 4, 5], found)


if __name__ == '__main__':
    unittest.main(argv=[sys.argv[0]], verbosity=1)
