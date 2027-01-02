#!/bin/bash
# Runs the GTK tests in several parts at the same time, each with its own display and its own folders.
# Usage: run-gtk-tests-in-parts.sh wayland|x11 <test program> <folder of the core dumps>
# wayland needs cage, x11 needs xvfb-run. XOPP_TEST_PARTS sets the number of parts instead of the number of processors.
#
# Several machines can share the tests: XOPP_TEST_SLICE=2/3 runs the second of three slices.
# XOPP_TEST_NAMES=<folder> writes the names of all the tests of the program to all.txt there, and those which ran to
# ran.txt. check-test-slices.sh compares them.
#
# XOPP_TEST_PRELOAD=<library> loads the library into the test program, and only there (see poison-freed-memory.c).
#
# The exit status is 0 only if every part ran at least one test and passed, and if the parts together ran every test of
# the slice.
set -u

usage() {
    sed -n '3,4s/^# //p' "$0" >&2
    exit 2
}
[ $# -ge 3 ] || usage
display=$1
program=$(realpath "$2")
cores=$3
command=("$program")
[ -z "${XOPP_TEST_PRELOAD:-}" ] || command=(env "LD_PRELOAD=$(realpath "$XOPP_TEST_PRELOAD")" "$program")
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

slice=${XOPP_TEST_SLICE:-1/1}
if ! [[ $slice =~ ^([1-9][0-9]?)/([1-9][0-9]?)$ ]] || [ "${BASH_REMATCH[1]}" -gt "${BASH_REMATCH[2]}" ]; then
    echo "XOPP_TEST_SLICE is '$slice', but has to be like 1/2 or 2/2" >&2
    exit 2
fi
slice=${BASH_REMATCH[1]}
slices=${BASH_REMATCH[2]}
shards=$((parts * slices))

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
                "$scripts/rerun-on-gtk-icon-crash.sh" "$cores" in_cage "${command[@]}" "--gtest_filter=$2" "--gtest_output=xml:$dir/results.xml"
        else
            # The server numbers are far apart: two calls of xvfb-run -a can otherwise pick the same one.
            GDK_BACKEND=x11 "$scripts/rerun-on-gtk-icon-crash.sh" "$cores" \
                xvfb-run -a -n $((100 + 20 * number)) \
                sh -c "$write_pid" sh "${command[@]}" "--gtest_filter=$2" "--gtest_output=xml:$dir/results.xml"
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

# Writes the names of the program's tests, without the disabled ones, in the order of the program
list_tests() {
    "$program" --gtest_list_tests "--gtest_filter=$1" 2> /dev/null | awk '
        /^[^ ]+\.( |$)/ { suite = $1; off = /^DISABLED_|\/DISABLED_/ }
        /^  [^ ]/ && !off && !/^  DISABLED_/ { print suite $1 }'
}
(
    own_folders "$root/list"
    list_tests '*' > "$root/all.txt"
    list_tests "$alone" > "$root/alone.txt"
    list_tests "-$alone" > "$root/others.txt"
)

# The slices share the shards: slice 1 takes the first ones. gtest gives test number i to shard i % shards.
first=$(((slice - 1) * parts))
awk -v n="$shards" -v from="$first" -v to="$((first + parts))" \
    '(NR - 1) % n >= from && (NR - 1) % n < to' "$root/others.txt" > "$root/expected.txt"
for ((i = 0; i < parts; i++)); do
    start "part$((i + 1))" "-$alone" "$shards" "$((first + i))"
done
if [ "$slice" = "$slices" ] && [ -s "$root/alone.txt" ]; then
    cat "$root/alone.txt" >> "$root/expected.txt"
    start random-undo "$alone" 1 0
fi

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
    # Some tests crash a second process on purpose. The dump of the part itself is to be shown before those: with zeros
    # before its number it is the first in the folder
    for core in "$cores/$(cat "$root/$name/pid" 2> /dev/null)".*; do
        [ ! -f "$core" ] || mv "$core" "$cores/0000$(basename "$core")"
    done
    # A part without the line which ends a run has stopped in the middle of a test
    [ -n "$ran" ] || grep -a '^\[ RUN      \]' "$log" | tail -n 1
done

# The names of the tests which ran, from the files gtest writes at the end of a run
for name in "${names[@]}"; do
    [ ! -f "$root/$name/results.xml" ] ||
        sed -nE 's/^ *<testcase name="([^"]*)".* status="run" .* classname="([^"]*)".*/\2.\1/p' "$root/$name/results.xml"
done | sort > "$root/ran.txt"
whole=$(wc -l < "$root/all.txt")
echo "Slice $slice of $slices: $total of $(wc -l < "$root/expected.txt") tests ran. The whole program has $whole."
if [ -n "${XOPP_TEST_NAMES:-}" ]; then
    mkdir -p "$XOPP_TEST_NAMES"
    sort "$root/all.txt" > "$XOPP_TEST_NAMES/all.txt"
    cp "$root/ran.txt" "$XOPP_TEST_NAMES/ran.txt"
fi
if [ "$whole" = 0 ] || [ "$total" != "$(wc -l < "$root/ran.txt")" ] ||
    ! difference=$(diff <(sort "$root/expected.txt") "$root/ran.txt"); then
    echo "NOT OK: these are not the tests of this slice (< is missing, > is too much)"
    echo "${difference:-}" | grep '^[<>]' | head -n 20
    result=1
fi
exit $result
