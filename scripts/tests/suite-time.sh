#!/bin/sh
# usage: suite-time.sh NAME COMMAND [ARG...]
# Runs a test suite unchanged and prints its run time and exit status in one line, so a
# log of many suites shows at once which failed and which are slow (D-149 choice 1). The
# exit status is the suite's.
if [ "$#" -lt 2 ]; then
    echo "usage: suite-time.sh NAME COMMAND [ARG...]" >&2
    exit 2
fi
name=$1
shift
start=$(date +%s)
"$@"
status=$?
if [ "$status" -eq 0 ]; then
    result=PASS
else
    result="FAIL (status $status)"
fi
echo "suite-time: $name: $result in $(($(date +%s) - start)) s"
exit "$status"
