#!/bin/sh
# ARCHITECTURE.md §8: two clean builds on the same host must be bit-identical.
# Builds twice into separate build directories and compares every runtime and test
# binary, both sloplibc libraries and every initramfs archive.
#
# REPRO_TARGETS (make targets) and REPRO_ARTIFACTS (paths relative to the build
# directory) override the lists, to check the subset of components that exists in a
# partial tree. The report names the lists that were used.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

MAKE=${MAKE:-make}
TMP=$BUILD/test/repro
B1=$TMP/b1
B2=$TMP/b2
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
NOTES=$TMP/failures
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/repro-$stamp.txt"
log1="$LOGS/repro-b1-$stamp.log"
log2="$LOGS/repro-b2-$stamp.log"
failures=0

DEFAULT_TARGETS="all toolchain-probe initramfs libc-test-initramfs \
    libc-test libc-test-debug malloc-debug panic-probe \
    slopinit-test logfwd-test slopinit-selftest slopinit-test-service \
    slopbox-guard-test slopbox-ps-race-test slopsh-fault-test \
    slopinit-initramfs slopinit-reboot-initramfs slopinit-sigterm-initramfs \
    slopinit-sigint-initramfs slopinit-nolog-initramfs slopsh-initramfs"

DEFAULT_ARTIFACTS="lib/libsloplibc.rlib lib/debug/libsloplibc.rlib \
    bin/slophello bin/slopinit bin/slopctl bin/sloplogd bin/sloplog bin/slopbox \
    bin/slopsh bin/toolchain-probe \
    bin/libc-test bin/libc-test-debug bin/malloc-debug bin/panic-probe \
    bin/slopinit-test bin/logfwd-test bin/slopinit-selftest bin/slopinit-test-service \
    bin/slopbox-guard-test bin/slopbox-ps-race-test bin/slopsh-fault-test \
    slopinux-initramfs.cpio sloplibc-test-initramfs.cpio \
    slopinit-initramfs.cpio slopinit-reboot-initramfs.cpio \
    slopinit-sigterm-initramfs.cpio slopinit-sigint-initramfs.cpio \
    slopinit-nolog-initramfs.cpio slopsh-initramfs.cpio"

TARGETS=${REPRO_TARGETS-$DEFAULT_TARGETS}
ARTIFACTS=${REPRO_ARTIFACTS-$DEFAULT_ARTIFACTS}

mkdir -p "$REPORTS" "$LOGS" || exit 1
rm -rf "$TMP"
mkdir -p "$TMP" || exit 1
: >"$NOTES"

fail() {
    echo "repro-test: FAIL: $*" >&2
    echo "$*" >>"$NOTES"
    failures=$((failures + 1))
}

if [ -z "$(echo $TARGETS)" ] || [ -z "$(echo $ARTIFACTS)" ]; then
    fail "nothing to build or compare (REPRO_TARGETS or REPRO_ARTIFACTS is empty)"
fi

# The lists are split on whitespace on purpose.
# shellcheck disable=SC2086
if ! $MAKE --no-print-directory BUILD="$B1" $TARGETS >"$log1" 2>&1; then
    fail "first build failed; log: $log1"
fi
# shellcheck disable=SC2086
if ! $MAKE --no-print-directory BUILD="$B2" $TARGETS >"$log2" 2>&1; then
    fail "second build failed; log: $log2"
fi

compared=0
for artifact in $ARTIFACTS; do
    compared=$((compared + 1))
    if [ -f "$B1/$artifact" ] && [ -f "$B2/$artifact" ]; then
        if ! cmp -s "$B1/$artifact" "$B2/$artifact"; then
            fail "two clean builds produced different $artifact"
        fi
    else
        fail "a clean build did not produce $artifact"
    fi
done

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: build reproducibility"
    echo "when: $stamp"
    echo "builds: $B1, $B2"
    if [ "${REPRO_TARGETS+set}${REPRO_ARTIFACTS+set}" != "" ]; then
        echo "lists: overridden (REPRO_TARGETS/REPRO_ARTIFACTS); this is a subset check"
    else
        echo "lists: complete"
    fi
    echo "targets:" $TARGETS
    echo "checks: these $compared artifacts are byte-identical:" $ARTIFACTS
    echo "result: $result"
    if [ -s "$NOTES" ]; then
        sed 's/^/failure: /' "$NOTES"
    fi
    echo "logs: $log1, $log2"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "repro-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "repro-test: PASS ($compared artifacts of two clean builds are byte-identical); report: $report"
exit 0
