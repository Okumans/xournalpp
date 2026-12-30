#!/bin/bash
# Checks that machines which shared the tests of a program ran each of them exactly once.
# Usage: check-test-slices.sh <folder> <group...>
#
# <folder> has one folder for each slice, <group>.<anything>, with the files all.txt and ran.txt of XOPP_TEST_NAMES (see
# run-gtk-tests-in-parts.sh). The slices of a group together have to give the whole program. All groups have to be there.
set -u

if [ $# -lt 2 ] || [ ! -d "$1" ]; then
    sed -n '3s/^# //p' "$0" >&2
    exit 2
fi
folder=$1
shift

result=0
not_ok() {
    echo "NOT OK: $*"
    result=1
}
shopt -s nullglob
for group in "$@"; do
    slices=("$folder/$group".*/)
    if [ ${#slices[@]} = 0 ]; then
        not_ok "$group: no results"
        continue
    fi
    all=${slices[0]}all.txt
    if [ ! -s "$all" ]; then
        not_ok "$group: $all is missing or empty"
        continue
    fi
    ran=()
    for slice in "${slices[@]}"; do
        cmp -s "$all" "${slice}all.txt" || not_ok "$group: $(basename "$slice") has other tests than $(basename "${slices[0]}")"
        if [ -s "${slice}ran.txt" ]; then
            ran+=("${slice}ran.txt")
        else
            not_ok "$group: $(basename "$slice") ran no test"
        fi
    done
    [ ${#ran[@]} -gt 0 ] || continue
    if difference=$(diff "$all" <(sort "${ran[@]}")); then
        echo "$group: ${#slices[@]} slices ran all $(wc -l < "$all") tests"
    else
        not_ok "$group: the slices did not run each test once (< is missing, > ran twice)"
        echo "$difference" | grep '^[<>]' | head -n 20
    fi
done
exit $result
