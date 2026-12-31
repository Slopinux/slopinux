#!/bin/sh
# Boot the Stage 1 initramfs in QEMU.
#
# Usage: run-qemu.sh run|test
#   run   interactive serial console
#   test  boot with a timeout, verify the banner and a clean power-off, write a report
#
# The same file is scripts/run-qemu.sh in the Slopinux repository and sdk/run-qemu.sh in a
# component's (D-240). It runs in the directory above its own, and finds qemu-accel.sh and
# kernel-version.py beside itself.
#
# BUILD, KERNEL, INITRAMFS, TIMEOUT and PYTHON come from the Makefile. KERNEL has no
# default here: the Makefile and sdk.mk have it (D-283, D-288). The accelerator comes from
# qemu-accel.sh (KVM when usable, TCG otherwise, QEMU_ACCEL forces it;
# D-081) and is printed in run mode and recorded in the test-mode report. Test mode
# also prints and records one "qemu-timing: accel=A duration=Ns deadline=Ns LABEL"
# line per boot, so a run's accelerator and its margin to the deadline can be
# checked from the console output or the report alone. In test mode
# UNEXPECTED_PATTERN (fixed string) fails the run if it appears in the serial log.
set -u

mode=${1:-test}
tools=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(dirname -- "$tools")
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

KERNEL=${KERNEL:-}
# PYTHON may contain arguments (e.g. "python3 -X dev"); it is split on purpose below.
PYTHON=${PYTHON-python3}
INITRAMFS=${INITRAMFS:-$BUILD/slopinux-initramfs.cpio}
TIMEOUT=${TIMEOUT:-60}
LABEL=${LABEL:-QEMU boot}
BANNER=${BANNER:-'Slopinux slophello: boot ok'}
BANNER_PREFIX=${BANNER_PREFIX:-}
BANNER_WHOLE=${BANNER_WHOLE:-0}
FAIL_PATTERN=${FAIL_PATTERN:-}
UNEXPECTED_PATTERN=${UNEXPECTED_PATTERN:-}
EXPECT=${EXPECT:-poweroff}
# QEMU_NET: network options for both modes, split into words, e.g.
# "-nic user,model=virtio-net-pci" (Stage 9 #7); empty keeps QEMU's default.
# QEMU_DISPLAY: empty keeps the serial-only -nographic boot. none keeps the serial
# console on this terminal without a window (used by the headless VGA test). gtk or sdl
# opens a QEMU window for the VGA console and keeps the serial console on this terminal.
# curses is deliberately not accepted here: it owns the terminal that -serial mon:stdio
# needs. QEMU_QMP: optional QMP socket path (server mode) for a test harness.
# APPEND_EXTRA: words added to the kernel command line in both modes.
QEMU_NET=${QEMU_NET:-}
QEMU_DISPLAY=${QEMU_DISPLAY:-}
QEMU_QMP=${QEMU_QMP:-}
QEMU_MEM=${QEMU_MEM:-256}
# QEMU_SMP: optional CPU count passed as -smp N (positive decimal). Empty keeps
# QEMU's default. The libc and Rust suites set QEMU_SMP=2 for their thread tests.
QEMU_SMP=${QEMU_SMP:-}
APPEND_EXTRA=${APPEND_EXTRA:-}

stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
log="$BUILD/logs/qemu-$mode-$stamp.log"
report="$BUILD/reports/qemu-$mode-$stamp.txt"
mkdir -p "$BUILD/logs" "$BUILD/reports" || exit 1

# How to point the runner at another kernel; part of every "kernel not found" message.
KERNEL_HINT="set KERNEL=/path/to/vmlinuz, e.g. make run-tests KERNEL=/boot/vmlinuz-linux"

is_uint() {
    case "$1" in
        ''|*[!0-9]*) return 1 ;;
        *) return 0 ;;
    esac
}

smp_args=
if [ -n "$QEMU_SMP" ]; then
    if ! is_uint "$QEMU_SMP" || [ "$QEMU_SMP" -lt 1 ]; then
        echo "qemu: QEMU_SMP must be a positive decimal integer (got '$QEMU_SMP')" >&2
        exit 2
    fi
    smp_args="-smp $QEMU_SMP"
fi

if [ "$mode" = run ]; then
    if [ -z "$KERNEL" ]; then
        echo "run: KERNEL is not set; $KERNEL_HINT" >&2
        exit 1
    fi
    if [ ! -f "$KERNEL" ]; then
        echo "run: kernel not found: $KERNEL; $KERNEL_HINT" >&2
        exit 1
    fi
    if [ ! -f "$INITRAMFS" ]; then
        echo "run: initramfs not found: $INITRAMFS" >&2
        exit 1
    fi
    if ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
        echo "run: qemu-system-x86_64 not found" >&2
        exit 127
    fi
    if ! accel_line=$("$tools/qemu-accel.sh"); then
        exit 2
    fi
    accel=${accel_line%% *}
    case "$QEMU_DISPLAY" in
        "") display_args="-nographic" ;;
        none) display_args="-display none -serial mon:stdio" ;;
        gtk|sdl) display_args="-display $QEMU_DISPLAY -serial mon:stdio" ;;
        *)
            echo "run: QEMU_DISPLAY must be empty, none, gtk or sdl (got '$QEMU_DISPLAY')" >&2
            exit 2
            ;;
    esac
    qmp_args=""
    if [ -n "$QEMU_QMP" ]; then
        # Keep the word safe for the unquoted expansion below: no whitespace, glob
        # characters or other shell-special bytes.
        case "$QEMU_QMP" in
            *[!A-Za-z0-9_./:-]*)
                echo "run: QEMU_QMP has unsupported characters: '$QEMU_QMP'" >&2
                exit 2
                ;;
        esac
        qmp_args="-qmp unix:$QEMU_QMP,server=on,wait=off"
    fi
    echo "run: booting $KERNEL with $INITRAMFS (Ctrl-A X quits QEMU)"
    echo "run: accelerator: $accel_line"
    case "$QEMU_DISPLAY" in
        "") echo "run: display: none (serial only)" ;;
        none) echo "run: display: none (serial console on this terminal)" ;;
        *) echo "run: display: $QEMU_DISPLAY (VGA in the window, serial in this terminal)" ;;
    esac
    statusfile="$BUILD/logs/qemu-run-$stamp.status"
    exec 3>"$statusfile"
    # G4b uses relative PS/2 events. The default VMware port can redirect them
    # to a second, absolute evdev device after psmouse loads.
    mouse_args=
    if [ "${QEMU_PS2_ONLY:-}" = 1 ]; then
        mouse_args="-machine vmport=off"
    fi
    # display_args, qmp_args and smp_args are built above from validated values;
    # QEMU_NET is intentionally split into words by its caller (Makefile).
    # shellcheck disable=SC2086
    { qemu-system-x86_64 \
        -accel "$accel" \
        -kernel "$KERNEL" \
        -initrd "$INITRAMFS" \
        $display_args \
        $mouse_args \
        $qmp_args \
        $smp_args \
        -no-reboot \
        -m "$QEMU_MEM" \
        $QEMU_NET \
        -append "console=ttyS0 panic=1${APPEND_EXTRA:+ $APPEND_EXTRA}" 2>&1; echo $? >&3; } | tee "$log"
    exec 3>&-
    status=$(cat "$statusfile" 2>/dev/null || echo 1)
    rm -f "$statusfile"
    if ! is_uint "$status"; then
        status=1
    fi
    exit "$status"
fi

result=PASS
reason=""
qemu_status="not run"
accel_line="not chosen"
duration=0
timing_line=""
# The default KERNEL path follows host upgrades, so record what actually booted.
kernel_version=unknown
if [ -n "$KERNEL" ] && [ -f "$KERNEL" ]; then
    # shellcheck disable=SC2086
    if v=$($PYTHON -I "$tools/kernel-version.py" "$KERNEL" 2>&1); then
        kernel_version=$v
    else
        kernel_version="unknown ($v)"
    fi
fi
banner_lines=0
fail_lines=0
unexpected_lines=0
panic_lines=0
powerdown_lines=0
restart_lines=0

# Inputs first, then the tool, in the same order as run mode.
if [ -z "$KERNEL" ]; then
    result=FAIL
    reason="KERNEL is not set; $KERNEL_HINT"
elif [ ! -f "$KERNEL" ]; then
    result=FAIL
    reason="kernel not found: $KERNEL; $KERNEL_HINT"
elif [ ! -f "$INITRAMFS" ]; then
    result=FAIL
    reason="initramfs not found: $INITRAMFS"
elif ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
    result=FAIL
    reason="qemu-system-x86_64 not found"
elif ! accel_line=$("$tools/qemu-accel.sh" 2>"$log"); then
    result=FAIL
    reason="no usable accelerator: $(cat "$log")"
    accel_line="not chosen"
else
    accel=${accel_line%% *}
    started=$(date +%s)
    # Not -nographic: with it the BIOS writes to the serial console too, and a program's first
    # line may follow on the BIOS's last one when the kernel prints nothing before it.
    # shellcheck disable=SC2086
    timeout "$TIMEOUT" qemu-system-x86_64 \
        -accel "$accel" \
        -kernel "$KERNEL" \
        -initrd "$INITRAMFS" \
        -display none -monitor none -serial stdio \
        $smp_args \
        -no-reboot \
        -m "$QEMU_MEM" \
        $QEMU_NET \
        -append "console=ttyS0 panic=1${APPEND_EXTRA:+ $APPEND_EXTRA}" >"$log" 2>&1
    qemu_status=$?
    duration=$(($(date +%s) - started))
    timing_line="qemu-timing: accel=$accel duration=${duration}s deadline=${TIMEOUT}s $LABEL"

    if [ "$BANNER_WHOLE" = 1 ]; then
        banner_lines=$(awk -v want="${BANNER_PREFIX}${BANNER}" '
            { line = $0; sub(/\r$/, "", line); if (line == want) count++ }
            END { print count + 0 }' "$log")
    else
        banner_lines=$(grep -cF -- "$BANNER" "$log")
    fi
    if [ -n "$FAIL_PATTERN" ]; then
        fail_lines=$(grep -cF -- "$FAIL_PATTERN" "$log")
    fi
    if [ -n "$UNEXPECTED_PATTERN" ]; then
        unexpected_lines=$(grep -cF -- "$UNEXPECTED_PATTERN" "$log")
    fi
    panic_lines=$(grep -cF -- "Kernel panic" "$log")
    powerdown_lines=$(grep -cF -- "reboot: Power down" "$log")
    restart_lines=$(grep -cF -- "reboot: Restarting system" "$log")

    if ! is_uint "$qemu_status" || ! is_uint "$banner_lines" ||
       ! is_uint "$fail_lines" || ! is_uint "$unexpected_lines" ||
       ! is_uint "$panic_lines" || ! is_uint "$powerdown_lines" ||
       ! is_uint "$restart_lines"; then
        result=FAIL
        reason="could not read the QEMU result or serial-log counts (missing grep?)"
    elif [ "$qemu_status" -eq 124 ]; then
        result=FAIL
        reason="QEMU did not exit within ${TIMEOUT}s"
    elif [ "$qemu_status" -ne 0 ]; then
        result=FAIL
        reason="QEMU exited with status $qemu_status"
    elif [ "$banner_lines" -eq 0 ]; then
        result=FAIL
        reason="serial log does not contain the exact banner line"
    elif [ "$fail_lines" -ne 0 ]; then
        result=FAIL
        reason="serial log contains a failure line"
    elif [ "$unexpected_lines" -ne 0 ]; then
        result=FAIL
        reason="serial log contains an unexpected line"
    elif [ "$panic_lines" -ne 0 ]; then
        result=FAIL
        reason="serial log contains a kernel panic"
    elif [ "$EXPECT" != poweroff ] && [ "$EXPECT" != reboot ]; then
        result=FAIL
        reason="EXPECT must be poweroff or reboot, got '$EXPECT'"
    elif [ "$EXPECT" = poweroff ] && [ "$powerdown_lines" -eq 0 ]; then
        result=FAIL
        reason="serial log does not show 'reboot: Power down'"
    elif [ "$EXPECT" = poweroff ] && [ "$restart_lines" -ne 0 ]; then
        result=FAIL
        reason="serial log shows a reboot instead of a power-off"
    elif [ "$EXPECT" = reboot ] && [ "$restart_lines" -eq 0 ]; then
        result=FAIL
        reason="serial log does not show 'reboot: Restarting system'"
    elif [ "$EXPECT" = reboot ] && [ "$powerdown_lines" -ne 0 ]; then
        result=FAIL
        reason="serial log shows a power-off instead of a reboot"
    fi
fi

{
    echo "test: $LABEL"
    echo "when: $stamp"
    echo "kernel: $KERNEL"
    echo "kernel version: $kernel_version"
    echo "initramfs: $INITRAMFS"
    [ -n "$QEMU_SMP" ] && echo "smp: $QEMU_SMP"
    [ -n "$QEMU_NET" ] && echo "network: $QEMU_NET"
    [ -n "$APPEND_EXTRA" ] && echo "extra kernel arguments: $APPEND_EXTRA"
    echo "expected banner: ${BANNER_PREFIX}${BANNER}"
    echo "banner whole line: $BANNER_WHOLE"
    echo "expected outcome: $EXPECT"
    echo "timeout: ${TIMEOUT}s"
    echo "accelerator: $accel_line"
    echo "duration: ${duration}s"
    [ -n "$timing_line" ] && echo "$timing_line"
    echo "qemu exit: $qemu_status"
    echo "banner lines: $banner_lines"
    echo "failure lines: $fail_lines"
    [ -n "$UNEXPECTED_PATTERN" ] && echo "unexpected pattern: $UNEXPECTED_PATTERN"
    echo "unexpected lines: $unexpected_lines"
    echo "kernel panic lines: $panic_lines"
    echo "power-down lines: $powerdown_lines"
    echo "restart lines: $restart_lines"
    echo "result: $result"
    [ -n "$reason" ] && echo "reason: $reason"
    echo "log: $log"
} >"$report"

[ -n "$timing_line" ] && echo "$timing_line"
if [ "$result" = PASS ]; then
    echo "$LABEL: PASS (banner printed, VM ended as expected: $EXPECT, no panic); log: $log"
    exit 0
fi
echo "$LABEL: FAIL: $reason; report: $report" >&2
exit 1
