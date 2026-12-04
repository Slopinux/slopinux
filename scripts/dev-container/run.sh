#!/bin/sh
# Run a command inside the Slopinux development container with the repository mounted
# at the same absolute path as on the host (the build refuses paths outside the tree).
#
# Usage: scripts/dev-container/run.sh <command> [args...]
#        e.g. scripts/dev-container/run.sh make check
#
# The image is built on first use:
#   docker build --platform linux/amd64 -t slopinux-dev scripts/dev-container

set -eu

repo=$(cd "$(dirname "$0")/../.." && pwd)
image=${SLOPINUX_DEV_IMAGE-slopinux-dev}

if [ "$#" -eq 0 ]; then
    echo "usage: $0 <command> [args...]" >&2
    exit 2
fi

if ! docker image inspect "$image" >/dev/null 2>&1; then
    docker build --platform linux/amd64 -t "$image" "$repo/scripts/dev-container"
fi

tty=""
if [ -t 0 ] && [ -t 1 ]; then
    tty="-it"
fi

# shellcheck disable=SC2086
exec docker run --rm $tty --platform linux/amd64 \
    -v "$repo":"$repo" -w "$repo" \
    -e SOURCE_DATE_EPOCH -e KERNEL -e TIMEOUT \
    "$image" "$@"
