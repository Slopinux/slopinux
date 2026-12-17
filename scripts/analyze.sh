#!/bin/sh
# Static analysis with GCC -fanalyzer (docs/TESTING.md).
#
# Compiles every C source without linking and treats analyzer diagnostics as errors
# (-Werror is part of CFLAGS). Writes a report like the other suites.
#
# Rust (D-065): `make analyze` runs Clippy on every crate first (`make clippy`) and
# passes the crate roots it covered in CLIPPY_ROOTS. This script fails if a Rust crate
# root (a file with #![no_std]) exists that no Clippy target covers, so a new crate
# cannot be skipped because nobody added it to the Makefile. The known-bad audit
# fixtures in tests/toolchain/audit/ use std on purpose and are not crates of Slopinux.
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
find_out="$OUT/analyze-sources-$stamp.list"
find_err="$OUT/analyze-sources-$stamp.err"
find_status=0
if [ -n "${ANALYZE_ROOTS:-}" ]; then
    # shellcheck disable=SC2086
    find $ANALYZE_ROOTS -type f -name '*.c' >"$find_out" 2>"$find_err" || find_status=$?
else
    find . \
        \( -path ./.git -o -path ./build -o -path ./external -o -path ./images \) -prune -o \
        -type f -name '*.c' -print >"$find_out" 2>"$find_err" || find_status=$?
fi
if [ "$find_status" -ne 0 ] || [ -s "$find_err" ]; then
    reason="source search failed under: $search_desc"
    if [ "$find_status" -ne 0 ]; then
        reason="$reason (find exited with status $find_status)"
    fi
    if [ -s "$find_err" ]; then
        find_message=$(tr '\n' ' ' <"$find_err")
        reason="$reason: $find_message"
    fi
    echo "analyze: FAIL: source search failed under: $search_desc" >&2
    if [ "$find_status" -ne 0 ]; then
        echo "    find exited with status $find_status" >&2
    fi
    if [ -s "$find_err" ]; then
        sed 's/^/    /' "$find_err" >&2
    fi
    {
        echo "test: GCC -fanalyzer static analysis"
        echo "when: $stamp"
        echo "result: FAIL"
        echo "reason: $reason"
    } >"$report"
    rm -f "$find_out" "$find_err"
    exit 1
fi
if [ -n "${ANALYZE_ROOTS:-}" ]; then
    sources=$(LC_ALL=C sort <"$find_out")
else
    sources=$(sed 's|^\./||' "$find_out" | LC_ALL=C sort)
fi
rm -f "$find_out" "$find_err"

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
    if $CC $CFLAGS -Isloplibc/src -Islopcrypto/include -Islopbox -Islopuser -Islopnet \
        -Islopgfx -fanalyzer -c -o "$obj" "$src" >"$log" 2>&1; then
        echo "analyze: PASS $src"
    else
        echo "analyze: FAIL $src (log: $log)" >&2
        sed 's/^/    /' "$log" >&2
        failures=$((failures + 1))
    fi
done

# Rust crate roots without Clippy coverage. Skipped for the self-test (ANALYZE_ROOTS).
rust_crates=0
if [ -z "${ANALYZE_ROOTS:-}" ]; then
    rust_roots=$(find . \
        \( -path ./.git -o -path ./build -o -path ./external -o -path ./images \
           -o -path ./tests/toolchain/audit \) -prune -o \
        -type f -name '*.rs' -print 2>/dev/null | sed 's|^\./||' | LC_ALL=C sort)
    for src in $rust_roots; do
        grep -q '^#!\[no_std\]' "$src" || continue
        rust_crates=$((rust_crates + 1))
        case " ${CLIPPY_ROOTS:-} " in
            *" $src "*) echo "analyze: PASS $src (Clippy)" ;;
            *)
                echo "analyze: FAIL $src is a Rust crate root that no Clippy target covers" >&2
                failures=$((failures + 1))
                ;;
        esac
    done
fi

# The debug allocator branches are compiled out of the default build.
if [ -f sloplibc/src/malloc.c ]; then
    log="$LOGS/analyze-malloc-debug-$stamp.log"
    obj="$OUT/malloc-debug.o"
    checked=$((checked + 1))
    # shellcheck disable=SC2086
    if $CC $CFLAGS -DSLOP_MALLOC_DEBUG=1 -Isloplibc/src -Islopcrypto/include -Islopuser -fanalyzer \
            -c -o "$obj" sloplibc/src/malloc.c >"$log" 2>&1; then
        echo "analyze: PASS sloplibc/src/malloc.c (debug mode)"
    else
        echo "analyze: FAIL sloplibc/src/malloc.c (debug mode) (log: $log)" >&2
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
    echo "rust crates (Clippy): $rust_crates"
    echo "result: $result"
    echo "logs: $LOGS/analyze-*-$stamp.log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "analyze: FAIL ($failures of $checked source(s)); report: $report" >&2
    exit 1
fi
echo "analyze: PASS ($checked C source(s), $rust_crates Rust crate(s)); report: $report"
exit 0
