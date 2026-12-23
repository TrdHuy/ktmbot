#!/usr/bin/env python3
"""Cổng CI kiến trúc (docs/architecture.md §8, §8.1).

Kiểm trên mọi module của src/ và libs/<tên>/src/, không phụ thuộc cờ "đã chuyển":
  1. include theo quy tắc 1, 2, 9;
  2. mỗi folder có AGENTS.md, contract/, tests/;
  3. không có hàm main ngoài tests/;
  4. CMakeLists.txt chỉ công khai thư mục contract/;
  5. phụ thuộc giữa thư viện được khai báo và không tạo vòng.

Vi phạm có sẵn ghi trong tests/architecture_baseline.txt. Cổng hỏng khi có vi phạm mới, hoặc khi
danh sách còn dòng đã hết vi phạm (danh sách chỉ được giảm).

Cách dùng:
  architecture_gate.py [repo]                    kiểm, so với danh sách
  architecture_gate.py [repo] --print            in mọi vi phạm hiện có, không so danh sách
  architecture_gate.py [repo] --require-empty    như trên và hỏng nếu danh sách chưa rỗng (PR vào master)
"""
import os
import re
import sys
import tempfile

INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)
MAIN = re.compile(r'^\s*(?:int|auto)\s+main\s*\(', re.M)
USES = re.compile(r'^\s*Dùng thư viện:\s*(.*)$', re.M)
TARGET_INCLUDE = re.compile(r'target_include_directories\s*\((.*?)\)', re.S)
SOURCE_EXT = (".hpp", ".cpp", ".h")
SPECIAL = ("contract", "tests")
BASELINE = os.path.join("tests", "architecture_baseline.txt")


def posix(p):
    return p.replace(os.sep, "/")


class Repo:
    def __init__(self, root):
        self.root = os.path.abspath(root)
        self.trees = {}                       # tên cây -> đường dẫn tương đối của gốc cây
        if os.path.isdir(self.path("src")):
            self.trees["src"] = "src"
        libs = self.path("libs")
        if os.path.isdir(libs):
            for name in sorted(os.listdir(libs)):
                if os.path.isdir(os.path.join(libs, name)):
                    self.trees["libs/" + name] = f"libs/{name}/src"
        self.folders = {}                     # cây -> danh sách folder (tương đối với repo)
        self.modules = {}                     # cây -> tập folder có AGENTS.md
        self.sources = []
        for tree, base in self.trees.items():
            self.folders[tree], self.modules[tree] = [], set()
            if not os.path.isdir(self.path(base)):
                continue
            for d, dirs, files in os.walk(self.path(base)):
                dirs.sort()
                rel = posix(os.path.relpath(d, self.root))
                inside = os.path.relpath(d, self.path(base))
                parts = [] if inside == "." else posix(inside).split("/")
                if not any(p in SPECIAL for p in parts):
                    self.folders[tree].append(rel)
                    if "AGENTS.md" in files:
                        self.modules[tree].add(rel)
                for f in files:
                    if f.endswith(SOURCE_EXT):
                        self.sources.append((tree, f"{rel}/{f}"))
        self.by_suffix = {}
        for _, f in self.sources:
            self.by_suffix.setdefault(os.path.basename(f), []).append(f)

    def path(self, rel):
        return os.path.join(self.root, rel)

    def read(self, rel):
        with open(self.path(rel), encoding="utf-8", errors="replace") as f:
            return f.read()

    def tree_of(self, rel):
        for tree, base in self.trees.items():
            if rel == base or rel.startswith(base + "/"):
                return tree
        return None

    def owner(self, tree, rel):
        """Module sâu nhất (folder có AGENTS.md) chứa rel trong cây tree."""
        best = self.trees[tree]
        for m in self.modules[tree]:
            if (rel == m or rel.startswith(m + "/")) and len(m) > len(best):
                best = m
        return best

    def parent(self, tree, m):
        """Module cha gần nhất của m trong cùng cây; None nếu m là gốc cây."""
        if m == self.trees[tree]:
            return None
        return self.owner(tree, m.rsplit("/", 1)[0])

    def uses(self, tree):
        """Thư viện mà thư viện tree khai báo trong AGENTS.md gốc của nó."""
        agents = self.trees[tree] + "/AGENTS.md"
        if not os.path.isfile(self.path(agents)):
            return set()
        names = set()
        for line in USES.findall(self.read(agents)):
            names.update("libs/" + n.strip().strip("`") for n in line.split(",") if n.strip())
        return names


def in_contract(rel, module):
    return rel.startswith(module + "/contract/")


def check_includes(repo):
    errors = []
    for tree, rel in repo.sources:
        m = repo.owner(tree, rel)
        here = os.path.dirname(rel)
        src_contract = in_contract(rel, m)
        for inc in INCLUDE.findall(repo.read(rel)):
            target = posix(os.path.normpath(os.path.join(here, inc)))
            if not os.path.isfile(repo.path(target)):
                hits = [f for f in repo.by_suffix.get(os.path.basename(inc), []) if f.endswith("/" + inc)]
                if hits:
                    errors.append(f"{rel}: include \"{inc}\" không theo đường tương đối (trỏ tới {hits[0]})")
                continue                                   # header ngoài repo
            if target.startswith(("app/", "tests/")):
                errors.append(f"{rel}: include {target} ngoài src/ và libs/")
                continue
            ttree = repo.tree_of(target)
            if ttree is None:
                continue                                   # ngoài src/ và libs/ (ví dụ external/)
            tm = repo.owner(ttree, target)
            if src_contract and "/contract/" not in target:
                errors.append(f"{rel}: contract include phần cài đặt {target}")
                continue
            if ttree == tree:
                if tm == m:
                    continue
                if repo.parent(tree, tm) == m and in_contract(target, tm):
                    continue
                if (m + "/").startswith(tm + "/"):
                    kind = "contract của tổ tiên" if in_contract(target, tm) else "cài đặt của tổ tiên"
                elif tm.startswith(m + "/"):
                    kind = "cài đặt của module con" if repo.parent(tree, tm) == m else "module cháu"
                else:
                    kind = "module khác nhánh"
                errors.append(f"{rel}: include {target} ({kind}) vượt ranh giới module {m}")
                continue
            if not ttree.startswith("libs/"):
                errors.append(f"{rel}: thư viện {tree} include {target} trong src/")
                continue
            if tm != repo.trees[ttree] or not in_contract(target, tm):
                errors.append(f"{rel}: include {target} không phải contract public của {ttree}")
                continue
            if tree.startswith("libs/") and ttree not in repo.uses(tree):
                errors.append(f"{rel}: dùng {ttree} chưa khai báo trong {repo.trees[tree]}/AGENTS.md")
    return errors


def check_structure(repo):
    errors = []
    for tree in repo.trees:
        for d in repo.folders[tree]:
            for need in ("AGENTS.md", "contract", "tests"):
                if not os.path.exists(repo.path(f"{d}/{need}")):
                    errors.append(f"{d}: thiếu {need}")
    return errors


def check_main(repo):
    errors = []
    for _, rel in repo.sources:
        if "/tests/" in rel:
            continue
        if MAIN.search(repo.read(rel)):
            errors.append(f"{rel}: có hàm main (chỉ app/ được có main)")
    return errors


def check_cmake(repo):
    errors = []
    files = ["CMakeLists.txt"] if os.path.isfile(repo.path("CMakeLists.txt")) else []
    for top in ("src", "libs"):
        for d, dirs, fs in os.walk(repo.path(top)):
            dirs.sort()
            if "CMakeLists.txt" in fs:
                files.append(posix(os.path.relpath(os.path.join(d, "CMakeLists.txt"), repo.root)))
    for f in files:
        for body in TARGET_INCLUDE.findall(repo.read(f)):
            tokens = re.findall(r'"[^"]*"|\S+', body)
            mode = None
            for tok in tokens[1:]:
                if tok in ("PUBLIC", "INTERFACE", "PRIVATE", "SYSTEM", "BEFORE", "AFTER"):
                    if tok in ("PUBLIC", "INTERFACE", "PRIVATE"):
                        mode = tok
                    continue
                path = tok.strip('"')
                if mode in ("PUBLIC", "INTERFACE") and re.search(r'(^|/)(src|libs)(/|$)', path) \
                        and not path.rstrip("/").endswith("/contract"):
                    errors.append(f"{f}: công khai {path} ({mode}), chỉ được công khai contract/")
    return errors


def check_lib_cycles(repo):
    errors = []
    libs = [t for t in repo.trees if t.startswith("libs/")]
    graph = {t: repo.uses(t) for t in libs}
    for t, deps in graph.items():
        for d in sorted(deps):
            if d not in graph:
                errors.append(f"{repo.trees[t]}/AGENTS.md: khai báo thư viện không tồn tại {d}")
    state = {}

    def visit(n, stack):
        state[n] = 1
        for d in sorted(graph.get(n, ())):
            if d not in graph:
                continue
            if state.get(d) == 1:
                cyc = stack[stack.index(d):] + [d]
                errors.append("vòng phụ thuộc thư viện: " + " -> ".join(cyc))
            elif d not in state:
                visit(d, stack + [d])
        state[n] = 2

    for n in libs:
        if n not in state:
            visit(n, [n])
    return errors


def violations(root):
    repo = Repo(root)
    found = check_includes(repo) + check_structure(repo) + check_main(repo) + check_cmake(repo) + check_lib_cycles(repo)
    return sorted(set(found))


def read_baseline(root):
    p = os.path.join(root, BASELINE)
    if not os.path.isfile(p):
        return []
    with open(p, encoding="utf-8") as f:
        return [l.rstrip("\n") for l in f if l.strip() and not l.startswith("#")]


def gate(root):
    now = set(violations(root))
    base = read_baseline(root)
    dup = sorted({l for l in base if base.count(l) > 1})
    base = set(base)
    new = sorted(now - base)
    gone = sorted(base - now)
    return new, gone, dup, len(now)


def self_test():
    def w(root, p, text=""):
        full = os.path.join(root, p)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "w", encoding="utf-8") as f:
            f.write(text)

    def module(root, d, uses=""):
        w(root, f"{d}/AGENTS.md", f"Dùng thư viện: {uses}\n" if uses else "")
        w(root, f"{d}/contract/api.hpp")
        w(root, f"{d}/tests/t.cpp", "int main() { return 0; }\n")

    with tempfile.TemporaryDirectory() as root:
        for d in ("src", "src/a", "src/a/x", "src/b", "libs/geo/src", "libs/geo/src/grid", "libs/store/src"):
            module(root, d, "geo" if d == "libs/store/src" else "")
        w(root, "src/a/impl.hpp")
        w(root, "src/a/x/inner.hpp")
        w(root, "libs/geo/src/impl.hpp")
        w(root, "libs/geo/src/grid/cell.hpp")
        w(root, "src/a/good.cpp", '#include "contract/api.hpp"\n#include "x/contract/api.hpp"\n'
                                 '#include "impl.hpp"\n#include "../../libs/geo/src/contract/api.hpp"\n#include <vector>\n'
                                 '#include "ktmcore/session.hpp"\n')
        w(root, "libs/geo/src/good.cpp", '#include "grid/contract/api.hpp"\n#include "impl.hpp"\n')
        w(root, "libs/store/src/good.cpp", '#include "../../geo/src/contract/api.hpp"\n')
        w(root, "CMakeLists.txt", 'target_include_directories(t INTERFACE "${X}/src/a/contract")\n'
                                  'target_include_directories(u PRIVATE "${X}/src")\n')
        assert violations(root) == [], violations(root)

        bad = {
            "src/a/bad1.cpp": '#include "x/inner.hpp"\n',                          # cài đặt của con
            "src/a/bad2.cpp": '#include "../b/contract/api.hpp"\n',                # anh em
            "src/a/x/bad3.cpp": '#include "../contract/api.hpp"\n',                # contract của cha
            "src/a/x/bad4.cpp": '#include "../../contract/api.hpp"\n',             # contract của tổ tiên
            "src/a/contract/bad5.hpp": '#include "../impl.hpp"\n',                 # contract include cài đặt
            "src/a/bad6.cpp": '#include "../../libs/geo/src/impl.hpp"\n',          # cài đặt của thư viện
            "src/a/bad7.cpp": '#include "../../libs/geo/src/grid/contract/api.hpp"\n',  # module con của thư viện
            "libs/geo/src/bad8.cpp": '#include "../../../src/a/contract/api.hpp"\n',     # thư viện include src/
            "libs/geo/src/bad9.cpp": '#include "../../store/src/contract/api.hpp"\n',    # chưa khai báo
            "src/a/bad10.cpp": '#include "x/inner.hpp"\n#include "a/x/inner.hpp"\n',     # không tương đối
            "src/a/bad11.cpp": "int main() {}\n",                                   # main ngoài tests/
            "src/a/bad12.cpp": '#include "../../tests/helper.hpp"\n',              # ngoài src/
        }
        w(root, "tests/helper.hpp")
        for p, text in bad.items():
            w(root, p, text)
        os.makedirs(os.path.join(root, "src/a/loose"))                             # folder thiếu cả ba
        w(root, "src/b/CMakeLists.txt", 'target_include_directories(b PUBLIC "${P}/src")\n')
        w(root, "libs/geo/src/AGENTS.md", "Dùng thư viện: store\n")                 # vòng geo <-> store
        errs = violations(root)
        expect = [
            "bad1.cpp: include src/a/x/inner.hpp (cài đặt của module con)",
            "bad2.cpp: include src/b/contract/api.hpp (module khác nhánh)",
            "bad3.cpp: include src/a/contract/api.hpp (contract của tổ tiên)",
            "bad4.cpp: include src/contract/api.hpp (contract của tổ tiên)",
            "bad5.hpp: contract include phần cài đặt",
            "bad6.cpp: include libs/geo/src/impl.hpp không phải contract public",
            "bad7.cpp: include libs/geo/src/grid/contract/api.hpp không phải contract public",
            "bad8.cpp: thư viện libs/geo include src/a/contract/api.hpp trong src/",
            "bad10.cpp: include \"a/x/inner.hpp\" không theo đường tương đối",
            "bad11.cpp: có hàm main",
            "bad12.cpp: include tests/helper.hpp ngoài src/",
            "src/a/loose: thiếu AGENTS.md", "src/a/loose: thiếu contract", "src/a/loose: thiếu tests",
            "src/b/CMakeLists.txt: công khai ${P}/src (PUBLIC)",
            "vòng phụ thuộc thư viện: libs/geo -> libs/store -> libs/geo",
        ]
        for e in expect:
            assert any(e in x for x in errs), (e, errs)
        assert not any("bad9.cpp" in x for x in errs), errs                      # đã khai báo qua vòng
        w(root, "libs/geo/src/AGENTS.md", "")
        assert any("bad9.cpp: dùng libs/store chưa khai báo" in x for x in violations(root))

        w(root, BASELINE, "# chú thích\n" + "\n".join(violations(root)) + "\n")
        assert gate(root)[:3] == ([], [], [])
        os.remove(os.path.join(root, "src/a/bad1.cpp"))                            # sửa xong nhưng chưa xóa dòng
        new, gone, _, _ = gate(root)
        assert new == [] and len(gone) == 1, (new, gone)
        w(root, "src/a/bad1.cpp", '#include "x/inner.hpp"\n')
        w(root, "src/b/bad13.cpp", '#include "../a/impl.hpp"\n')                  # vi phạm mới
        new, gone, _, _ = gate(root)
        assert len(new) == 1 and "bad13.cpp" in new[0] and gone == [], (new, gone)


def main(argv):
    self_test()
    args = [a for a in argv if not a.startswith("--")]
    root = os.path.abspath(args[0]) if args else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    if "--print" in argv:
        for v in violations(root):
            print(v)
        return 0
    new, gone, dup, total = gate(root)
    for v in new:
        print(f"MỚI: {v}")
    for v in gone:
        print(f"ĐÃ HẾT, xóa dòng khỏi {BASELINE}: {v}")
    for v in dup:
        print(f"TRÙNG trong {BASELINE}: {v}")
    left = total - len(new)
    print(f"architecture_gate: {total} vi phạm, {len(new)} mới, {len(gone)} cần xóa khỏi danh sách, "
          f"{left} còn trong danh sách")
    if "--require-empty" in argv and left:
        print(f"PR vào master cần {BASELINE} rỗng (architecture §8.1): còn {left} vi phạm cũ")
        return 1
    return 1 if new or gone or dup else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
