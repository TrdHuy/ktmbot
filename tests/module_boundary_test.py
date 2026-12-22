#!/usr/bin/env python3
"""Kiểm quy tắc 1–2 của architecture §8 trên src/.

Module = folder có AGENTS.md. Chỉ module có dòng "Trạng thái: đã chuyển" mới bị ép,
để đợt refactor/module chuyển dần từng module mà build vẫn xanh.

Một file thuộc module M (không nằm trong module con) chỉ được include:
- file khác trong chính M (kể cả contract/ của M);
- contract/ của module con trực tiếp của M;
- contract/ của module tổ tiên (kiểu dùng chung đặt ở tổ tiên chung gần nhất, quy tắc 5);
- header ngoài src/ (ktmcore, thư viện chuẩn).
File trong contract/ chỉ được include contract/ khác (không include phần cài đặt).
"""
import os
import re
import sys
import tempfile

INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)
MIGRATED = "Trạng thái: đã chuyển"


def modules(src):
    found = {}
    for d, _, files in os.walk(src):
        if "AGENTS.md" in files and os.path.basename(d) != "contract":
            rel = os.path.relpath(d, src)
            rel = "" if rel == "." else rel
            with open(os.path.join(d, "AGENTS.md"), encoding="utf-8") as f:
                found[rel] = MIGRATED in f.read()
    return found


def owner(rel, mods):
    """Module sâu nhất chứa đường dẫn rel."""
    best = None
    for m in mods:
        if m == "" or rel == m or rel.startswith(m + "/"):
            if best is None or len(m) > len(best):
                best = m
    return best


def parent(m):
    return "" if "/" not in m else m.rsplit("/", 1)[0]


def in_contract(rel, m):
    prefix = (m + "/" if m else "") + "contract/"
    return rel.startswith(prefix)


def check(src):
    mods = modules(src)
    errors = []
    for d, _, files in os.walk(src):
        for name in files:
            if not name.endswith((".hpp", ".cpp", ".h")):
                continue
            path = os.path.join(d, name)
            rel = os.path.relpath(path, src)
            m = owner(rel, mods)
            if m is None or not mods[m]:
                continue
            with open(path, encoding="utf-8", errors="replace") as f:
                text = f.read()
            for inc in INCLUDE.findall(text):
                t = os.path.relpath(os.path.abspath(os.path.join(d, inc)), os.path.abspath(src))
                if t.startswith(".."):
                    continue  # ngoài src/
                tm = owner(t, mods)
                ok = False
                if in_contract(rel, m) and not in_contract(t, tm):
                    errors.append(f"{rel}: contract include phần cài đặt {t}")
                    continue
                if tm == m:
                    ok = True
                elif parent(tm) == m and in_contract(t, tm):
                    ok = True                      # contract của con trực tiếp
                elif (m == tm or m.startswith(tm + "/") or tm == "") and in_contract(t, tm):
                    ok = True                      # contract của tổ tiên
                if not ok:
                    errors.append(f"{rel}: include {t} vượt ranh giới module {m or 'src'}")
    return errors


def self_test():
    with tempfile.TemporaryDirectory() as root:
        def w(p, text=""):
            full = os.path.join(root, p)
            os.makedirs(os.path.dirname(full), exist_ok=True)
            with open(full, "w", encoding="utf-8") as f:
                f.write(text)
        w("AGENTS.md", MIGRATED)
        w("contract/common.hpp")
        w("a/AGENTS.md", MIGRATED)
        w("a/contract/a.hpp", '#include "../../contract/common.hpp"\n')
        w("a/impl.hpp")
        w("a/x/AGENTS.md", MIGRATED)
        w("a/x/contract/x.hpp", '#include "../../../contract/common.hpp"\n')
        w("a/x/inner.hpp")
        w("b/AGENTS.md", MIGRATED)
        w("b/contract/b.hpp")
        w("legacy/AGENTS.md", "Trạng thái: đang chuyển")
        w("legacy/old.hpp", '#include "../a/impl.hpp"\n')         # chưa chuyển: bỏ qua
        w("a/good.cpp", '#include "contract/a.hpp"\n#include "x/contract/x.hpp"\n#include "../contract/common.hpp"\n#include <vector>\n')
        assert check(root) == [], check(root)
        w("a/bad1.cpp", '#include "x/inner.hpp"\n')                # cài đặt của con
        w("a/bad2.cpp", '#include "../b/contract/b.hpp"\n')        # anh em
        w("a/x/bad3.cpp", '#include "../impl.hpp"\n')              # cha, không phải contract
        w("a/contract/bad4.hpp", '#include "../impl.hpp"\n')       # contract include cài đặt
        errs = check(root)
        assert len(errs) == 4, errs


if __name__ == "__main__":
    self_test()
    src = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "src")
    errs = check(src)
    for e in errs:
        print(e)
    n = sum(modules(src).values())
    print(f"module_boundary: {len(modules(src))} module, {n} đã chuyển, {len(errs)} lỗi")
    sys.exit(1 if errs else 0)
