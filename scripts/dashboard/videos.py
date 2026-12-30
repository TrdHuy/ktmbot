"""Video các lượt quay bot (KiemTheMobile#366): đọc thư mục kết quả của skill bot-visual-check, không ghi gì vào đó.

Skill tự xóa video quá hạn; lượt nào hết video thì không còn trong danh sách."""
import re

RUN = re.compile(r'\d{8}-\d{4,6}')
CLIP = re.compile(r'[A-Za-z0-9][A-Za-z0-9_-]{0,80}\.mp4')
REPORT = 'bao-cao.md'


class Videos:
    def __init__(self, folder):
        self.dir = folder

    def file(self, run, name):
        """File video của một lượt, hoặc None khi tên lạ hay không có."""
        path = self.dir / run / name
        if not RUN.fullmatch(run) or not CLIP.fullmatch(name) or path.is_symlink() or not path.is_file():
            return None
        return path

    def list(self):
        """Mọi lượt còn video, mới nhất trước."""
        rows = []
        for folder in sorted(self.dir.iterdir() if self.dir.is_dir() else [], reverse=True):
            clips = [{'name': p.stem, 'size': p.stat().st_size} for p in sorted(folder.glob('*.mp4')) if self.file(folder.name, p.name)]
            if clips:
                report = folder / REPORT
                rows.append({'id': folder.name, 'clips': clips,
                             'report': report.read_text(errors='replace')[:65536] if report.is_file() else ''})
        return rows
