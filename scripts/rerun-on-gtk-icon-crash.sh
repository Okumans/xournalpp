#!/bin/bash
# Runs a test program, and once more if it died of one known crash inside GTK.
# Usage: rerun-on-gtk-icon-crash.sh <folder of the core dumps> <command...>
#
# GTK (seen with 4.14) has a race in its icon cache: an icon is freed by the thread that loaded it while the main thread
# takes it from the cache. This ends about one of twenty runs of the GTK tests. No code of ours is involved.
# Any other crash, and any failed test, is reported as it is. All of these have to hold for another run:
#   - the program died of SIGSEGV and no test had failed,
#   - GObject complained about a reference to a finalized object,
#   - the crash is in the icon lookup, called from GTK.
# Where several test programs run at once, XOPP_CRASH_PID_FILE names a file with the process ID of this one, and only
# the core dump of that process is looked at. The core dumps' names have to begin with it then.
set -u
cores=$1
shift
log=$(mktemp)

run() {
    "$@" 2>&1 | tee "$log"
    return "${PIPESTATUS[0]}"
}

is_known_crash() {
    [ "$1" = 139 ] || return 1
    ! grep -aq '^\[  FAILED  \]' "$log" || return 1
    grep -aq "object_ref: assertion '!object_already_finalized' failed" "$log" || return 1
    name='*'
    [ -z "${XOPP_CRASH_PID_FILE:-}" ] || name="$(cat "$XOPP_CRASH_PID_FILE").*"
    core=$(find "$cores" -type f -newer "$started" -name "$name" | head -n 1)
    [ -n "$core" ] || return 1
    command -v gdb > /dev/null || sudo apt-get -o DPkg::Lock::Timeout=300 install -y --no-install-recommends gdb > /dev/null || return 1
    program=$(basename "$core")
    program=${program#*.}
    # The first frames of the thread that crashed
    gdb -q -batch -ex 'set debuginfod enabled off' -ex 'bt 4' "${program//!//}" "$core" 2> /dev/null |
        grep -E '^#[0-3] ' | grep -q ' in gtk_icon_theme_lookup_icon '
}

started=$(mktemp)
run "$@"
status=$?
if is_known_crash "$status"; then
    echo "::warning::The tests hit the known crash in the icon cache of GTK and are run once more"
    rm -f "$core"
    run "$@"
    status=$?
fi
exit "$status"
