#!/bin/sh
# The SHELL of the slopcc build (Stage 8 #14i, D-145, docs/slopcc/README.md §15): make
# runs every recipe line and every $(shell ...) through it. It appends the command to
# the file named by SLOPCC_BUILD_RECORD, terminated by a NUL byte, and then runs it with
# /bin/sh. scripts/slopcc-build.py reads the record, holds every command to its fixed
# forms and replays it. Programs those commands start, and make's own built-ins such as
# $(file ...), are not recorded; the replay of slopcc-build.py is what covers them.
#
# The name must not start with the name of a POSIX shell ("sh", "bash", "dash", ...):
# GNU make runs simple commands without a shell when SHELL looks like one, and those
# commands would not be recorded.
if [ "$#" -ne 2 ] || [ "$1" != -c ]; then
    echo "slopcc-record: expected -c COMMAND, got $# argument(s)" >&2
    exit 2
fi
if [ -z "${SLOPCC_BUILD_RECORD:-}" ]; then
    echo "slopcc-record: SLOPCC_BUILD_RECORD is not set" >&2
    exit 2
fi
printf '%s\0' "$2" >>"$SLOPCC_BUILD_RECORD" || exit 1
exec /bin/sh -c "$2"
