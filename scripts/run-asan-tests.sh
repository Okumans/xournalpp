#!/bin/sh
# Builds the unit and GTK tests with AddressSanitizer (preset "asan", folder build-asan) and runs them.
#
#   scripts/run-asan-tests.sh [gtest filter for the suite names, e.g. 'Sidebar*']
#
# Every test suite runs in a process of its own, so that a crash or a report ends that suite only, and with a HOME of
# its own. The GTK tests run on a headless cage compositor if cage is installed, else on the current display.
#
# Environment: JOBS (default 2: the build needs much memory), ASAN_OPTIONS (default detect_leaks=0, as GTK and its
# libraries report many leaks of their own), GSK_RENDERER (default cairo: under AddressSanitizer the Vulkan renderer of
# GTK 4.24 overflows the stack as soon as a window is shown), ASAN_LOGS (where the output of each suite goes, default build-asan/logs).
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
build=$root/build-asan
logs=${ASAN_LOGS:-$build/logs}
export ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=0}"
export GSK_RENDERER="${GSK_RENDERER:-cairo}"

cmake --preset asan
cmake --build --preset asan -j "${JOBS:-2}"
mkdir -p "$logs"

home=$(mktemp -d "${TMPDIR:-/tmp}/xournalpp-asan.XXXXXX")
trap 'rm -rf "$home"' EXIT

# run <binary> <suite> <log>
run() {
    rm -rf "$home/suite" "$home/rc"
    mkdir -p "$home/suite/config" "$home/suite/data" "$home/suite/state" "$home/suite/cache"
    (
        export HOME="$home/suite" XDG_CONFIG_HOME="$home/suite/config" XDG_DATA_HOME="$home/suite/data" \
            XDG_STATE_HOME="$home/suite/state" XDG_CACHE_HOME="$home/suite/cache"
        if [ "${1##*/}" = test-gtk-integration ] && command -v cage > /dev/null; then
            # cage does not pass on the exit status of its client
            WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 \
                cage -- sh -c '"$0" --gtest_filter="$1"; echo $? > "$2"' "$1" "$2.*" "$home/rc"
        else
            "$1" --gtest_filter="$2.*" && echo 0 > "$home/rc" || echo $? > "$home/rc"
        fi
    ) > "$3" 2>&1 || true
    [ "$(cat "$home/rc" 2> /dev/null)" = 0 ]
}

failed=""
for binary in "$build/test/test-units" "$build/test/test-gtk-integration"; do
    # The lines of the suites are the ones without indentation: "Suite." or "Prefix/Suite/0.  # TypeParam = ..."
    suites=$("$binary" --gtest_list_tests ${1:+--gtest_filter="$1.*"} | sed -n 's/^\([^ ][^ ]*\)\.\( .*\)\{0,1\}$/\1/p')
    for suite in $suites; do
        log=$logs/$(basename "$binary").$(echo "$suite" | tr / _).log
        if run "$binary" "$suite" "$log"; then
            echo "ok      $(basename "$binary") $suite"
        else
            echo "FAILED  $(basename "$binary") $suite  ($log)"
            failed="$failed $suite"
        fi
    done
done

if [ -n "$failed" ]; then
    echo "Failed suites:$failed"
    exit 1
fi
echo "All suites passed"
