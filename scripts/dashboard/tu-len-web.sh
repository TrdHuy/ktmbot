#!/usr/bin/env bash
# tu-len-web.sh <tu-len-web.json> [tùy chọn của tu_len_web.py]: một lượt đưa bản client web mới lên trang xem (KiemTheMobile#375).
# Một khóa flock chống chạy chồng. Khóa nằm cạnh file cấu hình.
set -euo pipefail
D=$(cd "$(dirname "$0")" && pwd); C=$(realpath "$1"); shift
exec 8>"${C%.json}.lock"
flock -n 8 || { echo "đang có một lượt tự lên bản khác"; exit 0; }
exec nice -n 19 python3 -B "$D/tu_len_web.py" --config "$C" "$@"
