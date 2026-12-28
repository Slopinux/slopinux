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
#
# Finding neither C nor Rust is an error, because then the search is wrong. Only a component that
# consists of slopsh scripts has none: component.mk names them in ONLY_SCRIPTS.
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
# sloplibc's sources and tests use its private headers.
PRIVATE="-Isloplibc/arch/x86_64 -Isloplibc/src -Islopcrypto/include"
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/analyze-$stamp.txt"
failures=0
checked=0
copied=
[ ! -d sdk/source ] || [ -f sloplibc/library.mk ] || copied=./sloplibc

mkdir -p "$REPORTS" "$LOGS" "$OUT" || exit 1

# Discover every C source in the repository, excluding build output, VCS data, fetched
# external sources and, in a component's own repository, the SDK this script is in (D-249).
# A new top-level component must never be skipped because nobody edited a list here.
# There a ./sloplibc without library.mk is a copy of the SDK's source, which is analysed where it
# comes from. With it, it is sloplibc's own repository or a candidate (D-260).
# ANALYZE_ROOTS overrides discovery for the self-test.
search_desc=${ANALYZE_ROOTS:-the repository}
find_out="$OUT/analyze-sources-$stamp.list"
find_err="$OUT/analyze-sources-$stamp.err"
discovery_failed() {
    echo "analyze: FAIL: $1" >&2
    {
        echo "test: GCC -fanalyzer static analysis"
        echo "when: $stamp"
        echo "result: FAIL"
        echo "reason: $1"
    } >"$report"
    rm -f "$find_out" "$find_err" "$find_out.sorted"
    exit 1
}

# Keep discovery out of pipelines: a successful sort cannot certify find.
find_sources() {
    find_status=0
    find "$@" >"$find_out" 2>"$find_err" || find_status=$?
    if [ "$find_status" -ne 0 ] || [ -s "$find_err" ]; then
        reason="source search failed under: $search_desc"
        if [ "$find_status" -ne 0 ]; then
            reason="$reason (find exited with status $find_status)"
        fi
        discovery_failed "$reason: $(tr '\n' ' ' <"$find_err")"
    fi
}

if [ -n "${ANALYZE_ROOTS:-}" ]; then
    # shellcheck disable=SC2086
    find_sources $ANALYZE_ROOTS -type f -name '*.c'
    sources=$(LC_ALL=C sort <"$find_out")
else
    find_sources . \
        \( -path ./.git -o -path ./build -o -path ./external -o -path ./images \
           -o -path ./sdk ${copied:+-o -path "$copied"} \) -prune -o \
        -type f -name '*.c' -print
    sources=$(sed 's|^\./||' "$find_out" | LC_ALL=C sort)
fi
rm -f "$find_out" "$find_err"

# A component may be Rust only: then the search below must find its crates.
if [ -z "$sources" ] && [ -z "${ONLY_SCRIPTS:-}" ] &&
    { [ -n "${ANALYZE_ROOTS:-}" ] || [ -z "${CLIPPY_ROOTS:-}" ]; }; then
    discovery_failed "no C sources found under: $search_desc"
fi

for src in $sources; do
    log="$LOGS/analyze-$(echo "$src" | tr '/' '_')-$stamp.log"
    obj="$OUT/$(echo "$src" | tr '/' '_').o"
    checked=$((checked + 1))
    # CFLAGS is intentionally word-split.
    # shellcheck disable=SC2086
    if $CC $CFLAGS $PRIVATE -Islopbox -Islopuser -Islopauth/include -Islopauth/src -Islopnet \
        -Islopinit/include -Isloplogd/include -Islopgfx \
        -fanalyzer -c -o "$obj" "$src" >"$log" 2>&1; then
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
    search_desc="the repository (Rust)"
    find_sources . \
        \( -path ./.git -o -path ./build -o -path ./external -o -path ./images \
           -o -path ./sdk -o -path ./tests/toolchain/audit \) -prune -o \
        -type f -name '*.rs' -print
    LC_ALL=C sort <"$find_out" >"$find_out.sorted" ||
        discovery_failed "cannot sort Rust source list"
    while IFS= read -r path; do
        src=${path#./}
        grep_status=0
        grep '^#!\[no_std\]' "$path" >/dev/null || grep_status=$?
        case "$grep_status" in
            0) ;;
            1) continue ;;
            *) discovery_failed "cannot read Rust source: $src (grep exited with status $grep_status)" ;;
        esac
        rust_crates=$((rust_crates + 1))
        case " ${CLIPPY_ROOTS:-} " in
            *" $src "*) echo "analyze: PASS $src (Clippy)" ;;
            *)
                echo "analyze: FAIL $src is a Rust crate root that no Clippy target covers" >&2
                failures=$((failures + 1))
                ;;
        esac
    done <"$find_out.sorted"
    rm -f "$find_out" "$find_err" "$find_out.sorted"
    if [ "$checked" -eq 0 ] && [ "$rust_crates" -eq 0 ] && [ -z "${ONLY_SCRIPTS:-}" ]; then
        discovery_failed "no C sources and no Rust crates found under: $search_desc"
    fi
fi

# The debug allocator branches are compiled out of the default build.
if [ -z "$copied" ] && [ -f sloplibc/src/malloc.c ]; then
    log="$LOGS/analyze-malloc-debug-$stamp.log"
    obj="$OUT/malloc-debug.o"
    checked=$((checked + 1))
    # shellcheck disable=SC2086
    if $CC $CFLAGS -DSLOP_MALLOC_DEBUG=1 $PRIVATE -Islopuser -fanalyzer \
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
    if $CC $CFLAGS -DSLOP_MALLOC_DEBUG=1 $PRIVATE -Islopuser -fanalyzer \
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
