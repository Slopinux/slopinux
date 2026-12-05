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

# Discover every C source in the repository, excluding build output, VCS data and
# fetched external sources. A new top-level component must never be skipped because
# nobody edited a list here. ANALYZE_ROOTS overrides discovery for the self-test.
search_desc=${ANALYZE_ROOTS:-the repository}
if [ -n "${ANALYZE_ROOTS:-}" ]; then
    # shellcheck disable=SC2086
    sources=$(find $ANALYZE_ROOTS -type f -name '*.c' 2>/dev/null | LC_ALL=C sort)
else
    sources=$(find . \
        \( -path ./.git -o -path ./build -o -path ./external -o -path ./images \) -prune -o \
        -type f -name '*.c' -print 2>/dev/null | sed 's|^\./||' | LC_ALL=C sort)
fi

if [ -z "$sources" ]; then
    echo "analyze: FAIL: no C sources found under: $search_desc" >&2
    {
        echo "test: GCC -fanalyzer static analysis"
        echo "when: $stamp"
        echo "result: FAIL"
        echo "reason: no C sources found under: $search_desc"
    } >"$report"
    exit 1
fi

for src in $sources; do
    log="$LOGS/analyze-$(echo "$src" | tr '/' '_')-$stamp.log"
    obj="$OUT/$(echo "$src" | tr '/' '_').o"
    checked=$((checked + 1))
    # CFLAGS is intentionally word-split.
    # shellcheck disable=SC2086
    if $CC $CFLAGS -Isloplibc/src -Islopcrypto/include -Islopbox -Islopuser -Islopnet -fanalyzer -c -o "$obj" "$src" >"$log" 2>&1; then
        echo "analyze: PASS $src"
    else
        echo "analyze: FAIL $src (log: $log)" >&2
        sed 's/^/    /' "$log" >&2
        failures=$((failures + 1))
    fi
done

# The debug allocator branches are compiled out of the default build.
if [ -f sloplibc/src/stdlib.c ]; then
    log="$LOGS/analyze-stdlib-debug-$stamp.log"
    obj="$OUT/stdlib-debug.o"
    checked=$((checked + 1))
    # shellcheck disable=SC2086
    if $CC $CFLAGS -DSLOP_MALLOC_DEBUG=1 -Isloplibc/src -Islopcrypto/include -Islopuser -fanalyzer \
            -c -o "$obj" sloplibc/src/stdlib.c >"$log" 2>&1; then
        echo "analyze: PASS sloplibc/src/stdlib.c (debug mode)"
    else
        echo "analyze: FAIL sloplibc/src/stdlib.c (debug mode) (log: $log)" >&2
        sed 's/^/    /' "$log" >&2
        failures=$((failures + 1))
    fi
fi

# The libc test has debug-only layout guards.
if [ -f tests/sloplibc/libc-test.c ]; then
    log="$LOGS/analyze-libc-test-debug-$stamp.log"
    obj="$OUT/libc-test-debug.o"
    checked=$((checked + 1))
    # shellcheck disable=SC2086
    if $CC $CFLAGS -DSLOP_MALLOC_DEBUG=1 -Isloplibc/src -Islopcrypto/include -Islopuser -fanalyzer \
            -c -o "$obj" tests/sloplibc/libc-test.c >"$log" 2>&1; then
        echo "analyze: PASS tests/sloplibc/libc-test.c (debug mode)"
    else
        echo "analyze: FAIL tests/sloplibc/libc-test.c (debug mode) (log: $log)" >&2
        sed 's/^/    /' "$log" >&2
        failures=$((failures + 1))
    fi
fi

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
