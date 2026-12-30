#!/usr/bin/env python3
"""thu_vao_game.py <scripts của skill bot-visual-check> <cấu hình skill> <thư mục bản web> <bot> <thư mục kết quả>

Mở trang xem một bot bằng Chrome của máy Windows, chỉ tab này nhận bản web đang thử (KiemTheMobile#375).
Đạt khi client in MAP_PRESENTED rồi còn xem được thêm 10 giây. Không giành quyền điều khiển bot.
Mã thoát: 0 đạt, 1 bản web không vào được game, 75 chưa thử được."""
import sys
import time
from pathlib import Path

skill, config, web, bot, out = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3]).resolve(), sys.argv[4], Path(sys.argv[5]).resolve()
sys.path.insert(0, str(skill))
from chung import Run, load_config
from kiem import lock
from quay import Recorder

LIMIT, STAY = 120, 10
DIALOG = 'HỘP BÁO LỖI '
ENDED = ('WATCH_END', DIALOG)


def listen(tab):
    """Dòng console của client và lỗi script, gom từ sự kiện DevTools."""
    lines, read = [], tab.read

    def wrapped():
        event = read()
        if event.get('method') == 'Runtime.consoleAPICalled':
            lines.append(' '.join(str(a.get('value', '')) for a in event['params']['args'])[:300])
        elif event.get('method') == 'Runtime.exceptionThrown':
            lines.append('LỖI SCRIPT ' + str(event['params']['exceptionDetails'].get('text'))[:300])
        elif event.get('method') == 'Page.javascriptDialogOpening':    # Godot báo lỗi nặng bằng alert, trang đứng tới khi đóng
            lines.append(DIALOG + event['params']['message'][:300])
            tab.send('Page.handleJavaScriptDialog', accept=True)
        return event
    tab.read = wrapped
    return lines


def attempt(recorder, run, lines, number):
    lines.clear()
    recorder.navigate(bot)
    begin = time.time()
    while time.time() - begin < LIMIT and recorder.proc.poll() is None:
        recorder.tab.pause(1)
        if time.time() - begin > 15 and not recorder.tab.ev('Boolean(window.watchRoute)'):
            raise SystemExit('dashboard không trả trang xem (bot offline?)')
        if any(x.startswith(ENDED) for x in lines):
            break
        if any(x.startswith('MAP_PRESENTED') for x in lines):
            run.say(f'lần {number}: vào game sau {time.time() - begin:.0f}s')
            recorder.tab.pause(STAY)
            if not any(x.startswith(ENDED) for x in lines):
                recorder.tab.shot().save(out / 'trong-game.jpg')
                return True
            break
    run.say(f'lần {number}: không vào được, các dòng cuối: ' + ' / '.join(lines[-8:]))
    if recorder.proc.poll() is None:
        recorder.tab.shot().save(out / f'hong-{number}.jpg')
    return False


def main():
    cfg = load_config(config)
    cfg.update(bots=[bot], panels=[], seconds_per_bot=2 * (LIMIT + STAY), ready=None)
    cfg['client'] = {**cfg.get('client', {}), 'override_dir': str(web)}
    held = lock()    # đang có lượt quay bot khác thì thoát
    run = Run(out)
    recorder = Recorder(cfg, run)
    try:
        recorder.start()
        lines = listen(recorder.tab)
        recorder.tab.call('Runtime.enable')
        for number in (1, 2):
            if attempt(recorder, run, lines, number):
                return 0
        return 1 if recorder.proc.poll() is None else 75
    finally:
        recorder.stop()
        held.close()


if __name__ == '__main__':
    try:
        sys.exit(main())
    except SystemExit as e:
        if isinstance(e.code, int):
            raise
        print(e.code)    # skill báo máy Windows, Chrome hay khóa bằng SystemExit có chữ
        sys.exit(75)
    except Exception as e:
        print(f'{type(e).__name__}: {e}')
        sys.exit(75)
