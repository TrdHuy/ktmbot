#!/usr/bin/env python3
"""Kiểm riêng cho PR (docs/architecture.md §8.1, §9).

- Lỗi: PR thêm dòng vào tests/architecture_baseline.txt (danh sách vi phạm chỉ được giảm).
- Cảnh báo: PR vừa sửa contract/ vừa sửa phần cài đặt (§9 yêu cầu PR contract riêng).

Cách dùng: architecture_pr_check.py <nhánh gốc, ví dụ origin/refactor/module>
"""
import subprocess
import sys

BASELINE = "tests/architecture_baseline.txt"
SOURCE_EXT = (".hpp", ".cpp", ".h")


def git(*args):
    return subprocess.run(["git", *args], check=True, capture_output=True, text=True).stdout


def classify(paths):
    contract, impl = [], []
    for p in paths:
        if not p.startswith(("src/", "libs/")) or not p.endswith(SOURCE_EXT):
            continue
        parts = p.split("/")
        if "contract" in parts:
            contract.append(p)
        elif "tests" not in parts:
            impl.append(p)
    return contract, impl


def added_baseline_lines(base):
    try:
        git("cat-file", "-e", f"{base}:{BASELINE}")
    except subprocess.CalledProcessError:
        return []                                  # nhánh gốc chưa có danh sách: PR bật cổng
    diff = git("diff", "--unified=0", f"{base}...HEAD", "--", BASELINE)
    return [l[1:] for l in diff.splitlines()
            if l.startswith("+") and not l.startswith("+++") and l[1:].strip() and not l.startswith("+#")]


def self_test():
    c, i = classify(["src/a/contract/x.hpp", "src/a/impl.cpp", "src/a/tests/t.cpp", "docs/x.md",
                     "libs/geo/src/contract/g.hpp", "tests/x.py"])
    assert c == ["src/a/contract/x.hpp", "libs/geo/src/contract/g.hpp"] and i == ["src/a/impl.cpp"], (c, i)


def main(argv):
    self_test()
    if not argv:
        print(__doc__)
        return 2
    base = argv[0]
    paths = git("diff", "--name-only", f"{base}...HEAD").split()
    contract, impl = classify(paths)
    if contract and impl:
        print(f"::warning title=Kiến trúc §9::PR vừa sửa contract ({len(contract)} file, ví dụ {contract[0]}) "
              f"vừa sửa cài đặt ({len(impl)} file, ví dụ {impl[0]}). Đổi contract cần PR riêng owner duyệt.")
    added = added_baseline_lines(base)
    for l in added:
        print(f"::error title=Kiến trúc §8.1::Thêm vi phạm vào {BASELINE}: {l}")
    print(f"architecture_pr_check: {len(contract)} file contract, {len(impl)} file cài đặt, "
          f"{len(added)} dòng thêm vào danh sách vi phạm")
    return 1 if added else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
