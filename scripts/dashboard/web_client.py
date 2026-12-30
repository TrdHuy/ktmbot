"""Mã bản client web mà trang xem đang phục vụ và tình trạng tự lên bản (KiemTheMobile#375).

Chỉ đọc: BUILD.txt trong web_client_dir và file trạng thái do tu_len_web.py ghi."""
import json
from pathlib import Path
import re

STATUS_FILE = 'web-client-status.json'    # nằm cạnh file cấu hình của dashboard


def build_commit(folder):
    """Commit 40 ký tự đầu tiên trong BUILD.txt, hoặc None."""
    try:
        text = (Path(folder) / 'BUILD.txt').read_text(errors='replace')
    except (OSError, TypeError):
        return None
    found = re.search(r'\b[0-9a-f]{40}\b', text)
    return found[0] if found else None


def info(commit, status_file):
    """commit: bản dashboard đang phục vụ (đọc lúc khởi động, vì web_client_dir chỉ đọc lúc đó)."""
    try:
        status = json.loads(Path(status_file).read_text())
        latest, error = str(status.get('latest') or ''), str(status.get('error') or '')
    except (OSError, ValueError, AttributeError):
        latest, error = '', ''
    pending = bool(commit and latest and latest != commit)
    return {'commit': commit[:8] if commit else None, 'latest': latest[:8] or None,
            'pending': pending, 'error': error[:300] or None}


# Nhãn trên trang xem: không nhận chuột, không che nút của game. __LOADED__ là bản trang này đã nạp.
PAGE_BADGE = """(()=>{const loaded=__LOADED__;const box=document.createElement('div');
box.id='ktm-client-version';
box.style.cssText='position:fixed;left:50%;top:0;transform:translateX(-50%);z-index:10;pointer-events:none;'
+'font:11px sans-serif;color:#fff;background:rgba(0,0,0,.55);padding:1px 8px;border-radius:0 0 6px 6px;white-space:nowrap;max-width:90vw;overflow:hidden;text-overflow:ellipsis';
const show=x=>{let t='Client '+(loaded.commit||'không rõ mã');
if(x.commit&&x.commit!==loaded.commit)t+=' · đã lên bản '+x.commit+', tải lại trang';
else if(x.pending)t+=' · đang chờ bản mới '+x.latest;
if(x.error)t+=' · lỗi lên bản: '+x.error;box.textContent=t};
show(loaded);addEventListener('DOMContentLoaded',()=>document.body.append(box));
setInterval(()=>fetch('/api/web-client').then(r=>r.ok?r.json():null).then(x=>x&&show(x)).catch(()=>{}),30000);})();"""


def page_script(loaded):
    return PAGE_BADGE.replace('__LOADED__', json.dumps(loaded, ensure_ascii=False).replace('<', '\\u003c'))
