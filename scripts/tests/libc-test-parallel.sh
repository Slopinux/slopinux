#!/bin/sh
# Pause a second invocation between the two writes of stdout.expected
# exactly when the first is about to compare it. Both run the real test.
set -eu
work=$(mktemp -d "$BUILD/test-libc-overlap.XXXXXX")
trap 'rm -rf "$work"' EXIT
export BUILD=$work
mkfifo "$work/ready" "$work/resume"
runner=scripts/tests/libc-test.sh

# Exercise a relative binary even when make supplied an absolute BUILD.
relative=${1#"$PWD"/}
LIBC_TEST_SUITES="normal=$relative" sh -c '
    cmp() {
        if [ ! -f "$BUILD/compared" ]; then
            : >"$BUILD/compared"
            echo ready >"$BUILD/ready"
            read -r other <"$BUILD/resume"
            command cmp "$@"
            result=$?
            echo done >"$BUILD/ready"
            [ "$other" != "$STDIN_FILE" ] && return "$result"
            return 1
        fi
        command cmp "$@"
    }
    . "$0"
' "$runner" &
first=$!
read -r _ <"$work/ready"
status=0
LIBC_TEST_SUITES="slopcc=$1" sh -c '
    printf() {
        if [ "${2:-}" = "libc-test: exit-flush" ]; then
            echo "$STDIN_FILE" >"$BUILD/resume"
            read -r _ <"$BUILD/ready"
        fi
        command printf "$@"
    }
    . "$0"
' "$runner" || status=1
wait "$first" || status=1
exit "$status"
