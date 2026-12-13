#!/usr/bin/env bash
# Interactive end-to-end suite for Xournal++ (GTK4).
#
#   scripts/e2e/run-e2e.sh <build-dir> [scenario-filter] [extra run_e2e.py options]
#
# Needs: cage, grim, ffmpeg, gdbus + dbus-daemon, wayland-scanner, a C compiler, python3 with numpy, and the
# wayland-client / xkbcommon development files. The suite runs a *private* headless compositor and a private session
# bus; it never touches the user's desktop session or configuration.
#
# Optional env: E2E_HELPER_DIR (where the helper is compiled), XOPP_E2E_GSK_RENDERER, XOPP_E2E_JOBS (parallel
# sessions; default min(4, cores/2)). Extra args: -j/--jobs N (--jobs 1 for the video), --no-retry, --out DIR, --no-video,
# --allow-fail, --list.
# Artifacts land in <build-dir>/e2e-artifacts/ (results.json, index.html gallery, e2e.mp4, e2e.gif, shots/).
set -euo pipefail

if [ $# -lt 1 ]; then
    echo "usage: $0 <build-dir> [scenario-filter] [run_e2e.py options]" >&2
    exit 2
fi
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$(cd "$HERE/../.." && pwd)"
BUILD="$(cd "$1" && pwd)"
shift
FILTER=""
if [[ $# -gt 0 && $1 != --* ]]; then
    FILTER="$1"
    shift
fi

for tool in cage grim ffmpeg gdbus dbus-daemon wayland-scanner cc python3 pkg-config; do
    command -v "$tool" >/dev/null || { echo "e2e: missing tool '$tool'" >&2; exit 77; }
done
[ -x "$BUILD/xournalpp" ] || { echo "e2e: $BUILD/xournalpp not built (run ninja first)" >&2; exit 2; }
python3 -c 'import numpy' 2>/dev/null || { echo "e2e: python3 numpy missing" >&2; exit 77; }

# --- build the input-injection helper (single C file + two scanner-generated protocol stubs) --------------------
# The helper normally lives in <build>/e2e; set E2E_HELPER_DIR to keep a read-only build dir untouched.
OUT="${E2E_HELPER_DIR:-$BUILD/e2e}"
mkdir -p "$OUT/gen"
PROTO="$SRC/test/e2e/protocols"
need_build=0
[ -x "$OUT/xopp-inject" ] || need_build=1
[ "$SRC/test/e2e/xopp-inject.c" -nt "$OUT/xopp-inject" ] && need_build=1
if [ "$need_build" = 1 ]; then
    for x in virtual-keyboard-unstable-v1 wlr-virtual-pointer-unstable-v1; do
        wayland-scanner client-header "$PROTO/$x.xml" "$OUT/gen/$x-client-protocol.h"
        wayland-scanner private-code "$PROTO/$x.xml" "$OUT/gen/$x-protocol.c"
    done
    # shellcheck disable=SC2046
    cc -O1 -Wall -Wextra -Wno-unused-parameter -I"$OUT/gen" "$SRC/test/e2e/xopp-inject.c" "$OUT"/gen/*-protocol.c \
        -o "$OUT/xopp-inject" $(pkg-config --cflags --libs wayland-client xkbcommon)
fi

exec python3 -I -B "$SRC/test/e2e/run_e2e.py" --build-dir "$BUILD" --src-dir "$SRC" --inject "$OUT/xopp-inject" ${FILTER:+--filter "$FILTER"} "$@"
