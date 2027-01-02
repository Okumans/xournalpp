#!/bin/bash
# Prints where programs crashed. Usage: show-crashes.sh <folder of the core dumps>
# At most five, in the order of their names.
# The names of the dumps have to be <process>.<path of the program with ! for each />. Needs gdb.
set -u
shopt -s nullglob
cores=("$1"/*)
if [ ${#cores[@]} = 0 ]; then
    echo "No program crashed."
    exit 0
fi
# With DEBUGINFOD_URLS gdb fetches the names of the functions in the libraries of the system
debuginfod=${DEBUGINFOD_URLS:+on}
debuginfod=${debuginfod:-off}
for core in "${cores[@]:0:5}"; do
    program="$(basename "$core")"
    program="${program#*.}"
    program="${program//!//}"
    echo "::group::Crash of $program"
    gdb -q -batch -iex "set debuginfod enabled $debuginfod" -ex 'bt 60' -ex 'echo \nAll threads:\n' \
        -ex 'thread apply all bt 30' "$program" "$core" || true
    echo '::endgroup::'
done
