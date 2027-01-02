#!/bin/bash
# Runs a command in the Arch container, in the current folder. Usage: run.sh <command...>
# The sources and the temporary folder have the same paths as outside, and the variables CCACHE_*, CI, GITHUB_* and XOPP_* are handed on.
set -eu
variables=()
for name in $(compgen -e | grep -E '^(CCACHE_.*|CI|GITHUB_.*|RUNNER_TEMP|XOPP_.*)$'); do
    variables+=(-e "$name")
done
# --privileged: the image loaders of GTK start in a sandbox of their own, which an ordinary container may not create.
# --init: ends the processes which a scenario leaves behind. --shm-size: the compositors keep their pictures there.
exec docker run --rm --init --privileged --shm-size=6g --ulimit core=-1:-1 -u "$(id -u)" \
    -e LANG=C.UTF-8 "${variables[@]}" \
    -v "$GITHUB_WORKSPACE:$GITHUB_WORKSPACE" -v "$RUNNER_TEMP:$RUNNER_TEMP" -w "$PWD" \
    "$("$(dirname "$(realpath "$0")")/image-name.sh")" "$@"
