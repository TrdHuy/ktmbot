#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../.." && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
"${CXX:-c++}" -std=c++20 -O1 -Wall -Wextra -Werror -pedantic \
  -I"${ROOT}/src" "${ROOT}/src/gameplay/social/tests/b6_engine_test.cpp" -o "$OUT/b6_engine_test"
"$OUT/b6_engine_test"
