#!/bin/bash
# Runs the GTK tests in several parts at the same time, each with its own display and its own folders.
# Usage: run-gtk-tests-in-parts.sh wayland|x11 <test program> <folder of the core dumps>
# wayland needs cage, x11 needs xvfb-run. XOPP_TEST_PARTS sets the number of parts instead of the number of processors.
#
# The exit status is 0 only if every part ran at least one test and passed, and if the parts together ran as many tests
# as the whole program has.
set -u

usage() {
    sed -n '3,4s/^# //p' "$0" >&2
    exit 2
}
[ $# -ge 3 ] || usage
display=$1
program=$(realpath "$2")
cores=$3
case $display in
    wayland | x11) ;;
    *) usage ;;
esac
scripts=$(dirname "$(realpath "$0")")

# These tests take about as long as one of the parts of all others: they get a process of their own.
alone='RandomUndoGtk.*'
# One processor stays for them. More than 3 parts would not end before they do.
parts=${XOPP_TEST_PARTS:-$(($(nproc) - 1))}
[ "$parts" -ge 1 ] || parts=1
[ "$parts" -le 3 ] || parts=3

root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT

names=()
pids=()
shown=0

# Gives the process its own HOME, XDG folders, temporary folder and runtime folder under $1
own_folders() {
    mkdir -p "$1"/{home,config,data,state,cache,tmp,run}
    chmod 700 "$1/run"
    export HOME=$1/home XDG_CONFIG_HOME=$1/config XDG_DATA_HOME=$1/data XDG_STATE_HOME=$1/state \
        XDG_CACHE_HOME=$1/cache TMPDIR=$1/tmp XDG_RUNTIME_DIR=$1/run
}

# A shell which writes its process ID to XOPP_CRASH_PID_FILE and then becomes the command: the name of the core dump
# begins with it. Plain sh, as no function of this script gets through the shells of cage and xvfb-run.
export write_pid='echo $$ > "$XOPP_CRASH_PID_FILE"; exec "$@"'

# Runs a command in a compositor of its own and returns its exit status, which cage may not hand on: it is written down
in_cage() {
    local status=$XOPP_CRASH_PID_FILE.status code
    rm -f "$status"
    # The first shell stays to write the status down, whatever the second one's program dies of
    cage -- sh -c 'sh -c "$write_pid" sh "$@"; echo $? > "$0"' "$status" "$@"
    code=$?
    [ -s "$status" ] && return "$(cat "$status")"
    # cage itself failed, or was killed: never a success
    [ "$code" != 0 ] || code=1
    return "$code"
}
export -f in_cage

# start <name> <gtest filter> <number of shards> <shard>
start() {
    local dir=$root/$1 number=${#names[@]}
    (
        own_folders "$dir"
        export GTEST_TOTAL_SHARDS=$3 GTEST_SHARD_INDEX=$4
        # The process ID names the core dump of this part, so that a crash of another part is not taken for it
        export XOPP_CRASH_PID_FILE=$dir/pid
        if [ "$display" = wayland ]; then
            WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 \
                "$scripts/rerun-on-gtk-icon-crash.sh" "$cores" in_cage "$program" "--gtest_filter=$2"
        else
            # The server numbers are far apart: two calls of xvfb-run -a can otherwise pick the same one.
            GDK_BACKEND=x11 "$scripts/rerun-on-gtk-icon-crash.sh" "$cores" \
                xvfb-run -a -n $((100 + 20 * number)) \
                sh -c "$write_pid" sh "$program" "--gtest_filter=$2"
        fi
        echo $? > "$dir/status"
    ) > "$dir.log" 2>&1 &
    names+=("$1")
    pids+=($!)
}

show_log() {
    echo "::group::Log of $1"
    cat "$root/$1.log"
    echo
    echo '::endgroup::'
}

# A cancelled run still shows what the unfinished parts wrote
interrupted() {
    for name in "${names[@]:shown}"; do
        show_log "$name"
    done
    kill "${pids[@]}" 2> /dev/null
    exit 1
}
trap interrupted INT TERM

# The number of tests of the whole program, without the disabled ones
whole=$(own_folders "$root/list" && "$program" --gtest_list_tests 2> /dev/null | awk '
    /^[^ ]/ { off = /^DISABLED_|\/DISABLED_/ }
    /^  [^ ]/ && !off && !/^  DISABLED_/ { n++ }
    END { print n + 0 }')

for ((i = 0; i < parts; i++)); do
    start "part$((i + 1))" "-$alone" "$parts" "$i"
done
start random-undo "$alone" 1 0

for i in "${!names[@]}"; do
    wait "${pids[$i]}"
    show_log "${names[$i]}"
    shown=$((i + 1))
done

result=0
total=0
echo
for name in "${names[@]}"; do
    log=$root/$name.log
    status=$(cat "$root/$name/status" 2> /dev/null)
    # The last of these lines: a part which was run again has the first run in its log too
    ran=$(sed -nE 's/^\[==========\] ([0-9]+) tests? from .* ran\..*/\1/p' "$log" | tail -n 1)
    passed=$(sed -nE 's/^\[  PASSED  \] ([0-9]+) tests?\..*/\1/p' "$log" | tail -n 1)
    total=$((total + ${ran:-0}))
    if [ "$status" = 0 ] && [ "${passed:-0}" -gt 0 ]; then
        echo "$name: ${ran:-0} tests ran, $passed passed"
        continue
    fi
    result=1
    echo "$name: NOT OK, ${ran:-0} tests ran, ${passed:-0} passed, exit status ${status:-none (the part was killed)}"
    grep -aE '^\[  FAILED  \]|: Failure$|Segmentation fault' "$log" | sort -u
    # A part without the line which ends a run has stopped in the middle of a test
    [ -n "$ran" ] || grep -a '^\[ RUN      \]' "$log" | tail -n 1
done
echo "All parts: $total of $whole tests ran"
if [ "$total" != "$whole" ] || [ "$whole" = 0 ]; then
    echo "NOT OK: the parts did not run all the tests"
    result=1
fi
exit $result
