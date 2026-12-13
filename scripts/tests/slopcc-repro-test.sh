#!/bin/sh
# ARCHITECTURE.md §8 for the slopcc build of sloplibc (Stage 8 #14i, D-145): two clean
# builds of `make slopcc-libc slopcc-libc-initramfs` in build directories with different
# names must give byte-identical start.o, libraries, programs and initramfs archives.
# Kept apart from repro-test.sh (make repro-check) and run last in make check (D-145
# choice 13), so that a failure of the slopcc build cannot stop make check before a
# target of the default build.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

TMP=$BUILD/test/repro-slopcc
B1=$TMP/b1
B2=$TMP/b2
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
NOTES=$TMP/failures
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/slopcc-repro-$stamp.txt"
log1="$LOGS/slopcc-repro-b1-$stamp.log"
log2="$LOGS/slopcc-repro-b2-$stamp.log"
failures=0

mkdir -p "$REPORTS" "$LOGS" || exit 1
rm -rf "$TMP"
mkdir -p "$TMP" || exit 1
: >"$NOTES"

fail() {
    echo "slopcc-libc-repro: FAIL: $*" >&2
    echo "$*" >>"$NOTES"
    failures=$((failures + 1))
}

if ! make --no-print-directory BUILD="$B1" slopcc-libc slopcc-libc-initramfs \
        >"$log1" 2>&1; then
    fail "first build failed; log: $log1"
fi
if ! make --no-print-directory BUILD="$B2" slopcc-libc slopcc-libc-initramfs \
        >"$log2" 2>&1; then
    fail "second build failed; log: $log2"
fi

compare_pair() {
    if [ -f "$2" ] && [ -f "$3" ]; then
        if ! cmp -s "$2" "$3"; then
            fail "two clean builds produced different $1"
        fi
    else
        fail "a clean build did not produce $1"
    fi
}

for f in slop/obj/sloplibc/arch/x86_64/start.o slop/lib/libsloplibc.a \
         slop/lib/libsloplibc-debug.a slop/bin/libc-test slop/bin/libc-test-debug \
         slopcc-libc-test-initramfs.cpio slopcc-libc-test-debug-initramfs.cpio; do
    compare_pair "$f" "$B1/$f" "$B2/$f"
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi
{
    echo "test: reproducibility of the slopcc build of sloplibc"
    echo "when: $stamp"
    echo "builds: $B1, $B2"
    echo "checks: slop/ start.o, libsloplibc.a, libsloplibc-debug.a, libc-test, libc-test-debug and the two slopcc-libc-test initramfs archives are byte-identical"
    echo "result: $result"
    if [ -s "$NOTES" ]; then
        sed 's/^/failure: /' "$NOTES"
    fi
    echo "logs: $log1, $log2"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "slopcc-libc-repro: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "slopcc-libc-repro: PASS (two clean builds of the slopcc build are byte-identical); report: $report"
exit 0
