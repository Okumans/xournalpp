#!/bin/bash
# Prints the name of the image of the Dockerfile beside it. The tag is the checksum of the file: a commit always gets the
# image it was written for.
set -eu
owner=${GITHUB_REPOSITORY_OWNER:-Okumans}
echo "ghcr.io/${owner,,}/xournalpp-arch-tests:$(sha256sum "$(dirname "$(realpath "$0")")/Dockerfile" | cut -c1-16)"
