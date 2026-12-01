#!/bin/sh
# Boot the Stage 1 initramfs in QEMU.
#
# Usage: run-qemu.sh run|test
#   run   interactive serial console
#   test  boot with a timeout, verify the banner and clean power-off, write a report
#
# KERNEL, INITRAMFS and TIMEOUT come from the Makefile.
set -u

mode=${1:-test}
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

KERNEL=${KERNEL:-/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz}
INITRAMFS=${INITRAMFS:-build/slopinux-initramfs.cpio}
TIMEOUT=${TIMEOUT:-60}
BANNER='Slopinux slophello: boot ok'

stamp=$(date -u +%Y%m%dT%H%M%SZ)
log="build/logs/qemu-$mode-$stamp.log"
report="build/reports/qemu-$mode-$stamp.txt"
mkdir -p build/logs build/reports || exit 1

if [ "$mode" = run ]; then
    if [ ! -f "$KERNEL" ] || [ ! -f "$INITRAMFS" ]; then
        echo "run: missing kernel or initramfs (KERNEL=$KERNEL INITRAMFS=$INITRAMFS)" >&2
        exit 1
    fi
    echo "run: booting $KERNEL with $INITRAMFS (Ctrl-A X quits QEMU)"
    qemu-system-x86_64 \
        -kernel "$KERNEL" \
        -initrd "$INITRAMFS" \
        -nographic \
        -no-reboot \
        -m 256 \
        -append "console=ttyS0 panic=1" 2>&1 | tee "$log"
    exit 0
fi

result=PASS
reason=""
qemu_status="not run"
banner_lines=0
panic_lines=0

if [ ! -f "$KERNEL" ]; then
    result=FAIL
    reason="kernel not found: $KERNEL"
elif [ ! -f "$INITRAMFS" ]; then
    result=FAIL
    reason="initramfs not found: $INITRAMFS"
else
    timeout "$TIMEOUT" qemu-system-x86_64 \
        -kernel "$KERNEL" \
        -initrd "$INITRAMFS" \
        -nographic \
        -no-reboot \
        -m 256 \
        -append "console=ttyS0 panic=1" >"$log" 2>&1
    qemu_status=$?

    banner_lines=$(grep -cF "$BANNER" "$log" || true)
    panic_lines=$(grep -cF "Kernel panic" "$log" || true)

    if [ "$qemu_status" -eq 124 ]; then
        result=FAIL
        reason="QEMU did not exit within ${TIMEOUT}s"
    elif [ "$qemu_status" -ne 0 ]; then
        result=FAIL
        reason="QEMU exited with status $qemu_status"
    elif [ "$banner_lines" -eq 0 ]; then
        result=FAIL
        reason="serial log does not contain the banner"
    elif [ "$panic_lines" -ne 0 ]; then
        result=FAIL
        reason="serial log contains a kernel panic"
    fi
fi

{
    echo "test: QEMU boot (run-test)"
    echo "when: $stamp"
    echo "kernel: $KERNEL"
    echo "initramfs: $INITRAMFS"
    echo "timeout: ${TIMEOUT}s"
    echo "qemu exit: $qemu_status"
    echo "banner lines: $banner_lines"
    echo "kernel panic lines: $panic_lines"
    echo "result: $result"
    [ -n "$reason" ] && echo "reason: $reason"
    echo "log: $log"
} >"$report"

if [ "$result" = PASS ]; then
    echo "run-test: PASS (banner printed, VM powered off, no panic); log: $log"
    exit 0
fi
echo "run-test: FAIL: $reason; report: $report" >&2
exit 1
