#!/bin/sh
# Static analysis with GCC -fanalyzer (docs/TESTING.md).
#
# Compiles every C source without linking and treats analyzer diagnostics as errors
# (-Werror is part of CFLAGS). Writes a report like the other suites.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

CC=${CC:-gcc}
CFLAGS=${CFLAGS:-}
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
OUT=$BUILD/test/analyze
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/analyze-$stamp.txt"
failures=0
checked=0

mkdir -p "$REPORTS" "$LOGS" "$OUT" || exit 1

sources="sloplibc/src/errno.c sloplibc/src/startup.c sloplibc/src/unistd.c
slophello/slophello.c tests/sloplibc/libc-test.c"

for src in $sources; do
    log="$LOGS/analyze-$(echo "$src" | tr '/' '_')-$stamp.log"
    obj="$OUT/$(echo "$src" | tr '/' '_').o"
    checked=$((checked + 1))
    # CFLAGS is intentionally word-split.
    # shellcheck disable=SC2086
    if $CC $CFLAGS -Isloplibc/src -fanalyzer -c -o "$obj" "$src" >"$log" 2>&1; then
        echo "analyze: PASS $src"
    else
        echo "analyze: FAIL $src (log: $log)" >&2
        sed 's/^/    /' "$log" >&2
        failures=$((failures + 1))
    fi
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: GCC -fanalyzer static analysis"
    echo "when: $stamp"
    echo "sources: $checked"
    echo "result: $result"
    echo "logs: $LOGS/analyze-*-$stamp.log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "analyze: FAIL ($failures of $checked source(s)); report: $report" >&2
    exit 1
fi
echo "analyze: PASS ($checked source(s)); report: $report"
exit 0
