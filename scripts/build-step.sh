#!/bin/sh
# Run one build command, capturing its combined output.
#
# Usage: build-step.sh LOG COMMAND [ARG...]
#
# The log always receives the full output. On success nothing is printed (pass V=1 to
# make to see the logs anyway); on failure the command line, the log path and the log
# contents go to stderr, and the command's exit status is returned.
set -u

if [ $# -lt 2 ]; then
    echo "usage: $0 LOG COMMAND [ARG...]" >&2
    exit 2
fi

log=$1
shift

mkdir -p "$(dirname "$log")" || exit 1

"$@" >"$log" 2>&1
status=$?

if [ "$status" -ne 0 ]; then
    echo "build-step: command failed: $*" >&2
    echo "build-step: log: $log" >&2
    sed 's/^/    /' "$log" >&2
    exit "$status"
fi

if [ "${V:-0}" = 1 ]; then
    sed 's/^/    /' "$log"
fi

exit 0
