#!/bin/sh
# Stage 2 #7 (D-010): the QEMU runner's kernel handling, without booting anything.
# - A missing or unset KERNEL fails in both modes with a message that names KERNEL=.
# - kernel-version.py reads the version from a bzImage header and rejects bad headers.
# - If the default kernel exists on this host, its version can be read.
# The runner's own reports go to a scratch BUILD so they do not mix with real QEMU runs.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

PYTHON=${PYTHON:-python3}
KERNEL_DEFAULT=${KERNEL_DEFAULT:-}
TMP=$BUILD/test/run-qemu
REPORTS=$BUILD/reports
LOGS=$BUILD/logs
stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
report="$REPORTS/run-qemu-$stamp.txt"
log="$LOGS/run-qemu-test-$stamp.log"
failures=0
cases=0

rm -rf "$TMP"
mkdir -p "$TMP" "$REPORTS" "$LOGS" || exit 1
: >"$log"

fail() {
    echo "run-qemu-test: FAIL: $*" >&2
    echo "FAIL: $*" >>"$log"
    failures=$((failures + 1))
}

# An initramfs file that exists, so a failure can only come from KERNEL.
initramfs=$TMP/present.cpio
: >"$initramfs" || exit 1
missing=$TMP/no-such-vmlinuz

# expect_refusal <name> <mode> <kernel> <text that must appear in stderr>
expect_refusal() {
    name=$1
    mode=$2
    kernel=$3
    want=$4
    cases=$((cases + 1))
    BUILD="$TMP/build" KERNEL="$kernel" INITRAMFS="$initramfs" TIMEOUT=5 \
        PYTHON="$PYTHON" scripts/run-qemu.sh "$mode" \
        </dev/null >"$TMP/$name.out" 2>"$TMP/$name.err"
    status=$?
    echo "$name: exit $status" >>"$log"
    sed 's/^/    /' "$TMP/$name.err" >>"$log"
    if [ "$status" -eq 0 ]; then
        fail "$name: runner exited 0"
    fi
    if ! grep -qF -- "$want" "$TMP/$name.err"; then
        fail "$name: stderr does not say '$want'"
    fi
    if ! grep -qF -- 'KERNEL=' "$TMP/$name.err"; then
        fail "$name: stderr does not tell the user to set KERNEL="
    fi
}

expect_refusal test-missing test "$missing" "kernel not found: $missing"
expect_refusal test-unset test "" "KERNEL is not set"
expect_refusal run-missing run "$missing" "kernel not found: $missing"
expect_refusal run-unset run "" "KERNEL is not set"

# The test-mode report must record the failure and an unknown version.
cases=$((cases + 1))
r=$(ls "$TMP"/build/reports/qemu-test-*.txt 2>/dev/null | head -n 1)
if [ -z "$r" ]; then
    fail "test mode wrote no report for a missing kernel"
else
    grep -qx 'result: FAIL' "$r" || fail "missing-kernel report does not say FAIL"
    grep -qx 'kernel version: unknown' "$r" ||
        fail "missing-kernel report does not record an unknown kernel version"
fi

# Header parser unit tests.
cases=$((cases + 1))
if "$PYTHON" -I scripts/tests/kernel-version-test.py >>"$log" 2>&1; then
    echo "kernel-version-test: PASS" >>"$log"
else
    fail "kernel-version-test.py reported problems (see $log)"
fi

# The default kernel is host-specific (D-010): read its version if it is present.
if [ -n "$KERNEL_DEFAULT" ] && [ -f "$KERNEL_DEFAULT" ]; then
    cases=$((cases + 1))
    if v=$("$PYTHON" -I scripts/kernel-version.py "$KERNEL_DEFAULT" 2>>"$log"); then
        echo "default kernel $KERNEL_DEFAULT: $v" >>"$log"
    else
        fail "cannot read the version of the default kernel $KERNEL_DEFAULT"
    fi
else
    echo "run-qemu-test: SKIP: default kernel '$KERNEL_DEFAULT' not present" >&2
    echo "SKIP: default kernel '$KERNEL_DEFAULT' not present" >>"$log"
fi

if [ "$failures" -eq 0 ]; then
    result=PASS
else
    result=FAIL
fi

{
    echo "test: QEMU runner kernel handling (no boot)"
    echo "when: $stamp"
    echo "checks: missing and unset KERNEL refused in run and test mode, naming KERNEL=; report records FAIL and an unknown version; bzImage version parser unit tests; default kernel version readable when present"
    echo "result: $result"
    echo "log: $log"
} >"$report"

if [ "$failures" -ne 0 ]; then
    echo "run-qemu-test: FAIL ($failures problem(s)); report: $report" >&2
    exit 1
fi
echo "run-qemu-test: PASS ($cases cases); report: $report"
exit 0
