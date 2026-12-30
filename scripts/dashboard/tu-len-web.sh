#!/usr/bin/env bash
# tu-len-web.sh [tùy chọn của tu_len_web.py]: một lượt đưa bản client web mới lên trang xem (KiemTheMobile#375).
# Một khóa flock chống chạy chồng. Cấu hình: tu-len-web.json cạnh file này.
set -euo pipefail
D=$(cd "$(dirname "$0")" && pwd)
exec 8>"$D/tu-len-web.lock"
flock -n 8 || { echo "đang có một lượt tự lên bản khác"; exit 0; }
exec nice -n 19 python3 -B "$D/tu_len_web.py" --config "$D/tu-len-web.json" "$@"
