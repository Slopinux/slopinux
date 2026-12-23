#!/bin/sh
# Stage 6 #1: boot the same ext4 disk image twice and prove the marker written by
# the first boot is still there in the second. Runs only inside QEMU.
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

BUILD=${BUILD:-build}
case "$BUILD" in
    /*) ;;
    *) BUILD="$root/$BUILD" ;;
esac

KERNEL=${KERNEL:-}
PYTHON=${PYTHON-python3}
IMAGE=${IMAGE:-$BUILD/stage6-disk.img}
case "$IMAGE" in
    /*) ;;
    *) IMAGE="$root/$IMAGE" ;;
esac
build_dir=$(realpath -m "$root/build")
image_abs=$(realpath -m "$IMAGE")
case "$image_abs" in
    "$build_dir"/?*) ;;
    *)
        echo "disk-persistence-test: image must be under $build_dir: '$IMAGE'" >&2
        exit 2
        ;;
esac
IMAGE=$image_abs
TIMEOUT=${TIMEOUT:-60}

stamp=$(date -u +%Y%m%dT%H%M%SZ)-$$
log1="$BUILD/logs/stage6-disk-boot1-$stamp.log"
log2="$BUILD/logs/stage6-disk-boot2-$stamp.log"
report="$BUILD/reports/stage6-disk-$stamp.txt"
mkdir -p "$BUILD/logs" "$BUILD/reports" || exit 1

result=FAIL
reason="not run"
qemu1=not-run
qemu2=not-run
phase1=0
phase2=0
panic=0
powerdown1=0
powerdown2=0
fail1=0
fail2=0
kernel_version=unknown
image_hash=unavailable
mke2fs_version=unavailable
qemu_version=unavailable
accel_line="not chosen"
# One "qemu-timing:" line per boot (D-081), for the report and the console.
timing_lines=""

KERNEL_HINT="set KERNEL=/path/to/vmlinuz, e.g. make run-tests KERNEL=/boot/vmlinuz-linux"

if [ -z "$KERNEL" ]; then
    reason="KERNEL is not set; $KERNEL_HINT"
elif [ ! -f "$KERNEL" ]; then
    reason="kernel not found: $KERNEL; $KERNEL_HINT"
elif [ ! -f "$IMAGE" ]; then
    reason="disk image not found: $IMAGE"
elif ! command -v qemu-system-x86_64 >/dev/null 2>&1; then
    reason="qemu-system-x86_64 not found"
elif ! accel_line=$(scripts/qemu-accel.sh 2>"$log1"); then
    reason="no usable accelerator: $(cat "$log1")"
    accel_line="not chosen"
else
    accel=${accel_line%% *}
    if v=$($PYTHON -I scripts/kernel-version.py "$KERNEL" 2>&1); then
        kernel_version=$v
    else
        kernel_version="unknown ($v)"
    fi
    if command -v sha256sum >/dev/null 2>&1; then
        image_hash=$(sha256sum "$IMAGE" | awk '{print $1}')
    fi
    mke2fs_version=$(mke2fs -V 2>&1 | sed -n '1p')
    qemu_version=$(qemu-system-x86_64 --version 2>/dev/null | sed -n '1p')

    run_boot() {
        label=$1
        log=$2
        expected=$3
        qemu_status=not-run

        started=$(date +%s)
        timeout "$TIMEOUT" qemu-system-x86_64 \
            -accel "$accel" \
            -kernel "$KERNEL" \
            -drive "file=$IMAGE,format=raw,if=virtio,cache=writethrough" \
            -display none -monitor none -serial stdio \
            -no-reboot \
            -m 256 \
            -append "root=/dev/vda rw rootfstype=ext4 rootwait init=/init console=ttyS0 panic=1" \
            >"$log" 2>&1
        qemu_status=$?
        timing_lines="${timing_lines}qemu-timing: accel=$accel duration=$(($(date +%s) - started))s deadline=${TIMEOUT}s Stage 6 #1 ext4 persistence, boot $label
"

        banner=$(awk -v want="$expected" '
            { line = $0; sub(/\r$/, "", line); if (line == want) count++ }
            END { print count + 0 }' "$log")
        panics=$(grep -cF -- "Kernel panic" "$log")
        powerdowns=$(grep -cF -- "reboot: Power down" "$log")
        failures=$(grep -cF -- "disk-test: FAIL" "$log")

        echo "$qemu_status" >"$BUILD/logs/.stage6-disk-$label.status"
        echo "$banner" >"$BUILD/logs/.stage6-disk-$label.banner"
        echo "$panics" >"$BUILD/logs/.stage6-disk-$label.panic"
        echo "$powerdowns" >"$BUILD/logs/.stage6-disk-$label.powerdown"
        echo "$failures" >"$BUILD/logs/.stage6-disk-$label.fail"

        case "$qemu_status" in
            ''|*[!0-9]*) return 1 ;;
        esac
        [ "$qemu_status" -eq 0 ] || return 1
        [ "$banner" -gt 0 ] || return 1
        [ "$panics" -eq 0 ] || return 1
        [ "$powerdowns" -gt 0 ] || return 1
        [ "$failures" -eq 0 ] || return 1
        return 0
    }

    if run_boot 1 "$log1" "disk-test: phase 1 wrote marker"; then
        qemu1=$(cat "$BUILD/logs/.stage6-disk-1.status")
        phase1=$(cat "$BUILD/logs/.stage6-disk-1.banner")
        panic=$(cat "$BUILD/logs/.stage6-disk-1.panic")
        powerdown1=$(cat "$BUILD/logs/.stage6-disk-1.powerdown")
        fail1=$(cat "$BUILD/logs/.stage6-disk-1.fail")

        if run_boot 2 "$log2" "disk-test: phase 2 verified marker"; then
            qemu2=$(cat "$BUILD/logs/.stage6-disk-2.status")
            phase2=$(cat "$BUILD/logs/.stage6-disk-2.banner")
            panic=$((panic + $(cat "$BUILD/logs/.stage6-disk-2.panic")))
            powerdown2=$(cat "$BUILD/logs/.stage6-disk-2.powerdown")
            fail2=$(cat "$BUILD/logs/.stage6-disk-2.fail")
            result=PASS
            reason=""
        else
            qemu2=$(cat "$BUILD/logs/.stage6-disk-2.status" 2>/dev/null || echo not-run)
            phase2=$(cat "$BUILD/logs/.stage6-disk-2.banner" 2>/dev/null || echo 0)
            panic=$((panic + $(cat "$BUILD/logs/.stage6-disk-2.panic" 2>/dev/null || echo 0)))
            powerdown2=$(cat "$BUILD/logs/.stage6-disk-2.powerdown" 2>/dev/null || echo 0)
            fail2=$(cat "$BUILD/logs/.stage6-disk-2.fail" 2>/dev/null || echo 0)
            reason="second boot did not verify the marker; see $log2"
        fi
    else
        qemu1=$(cat "$BUILD/logs/.stage6-disk-1.status" 2>/dev/null || echo not-run)
        phase1=$(cat "$BUILD/logs/.stage6-disk-1.banner" 2>/dev/null || echo 0)
        panic=$(cat "$BUILD/logs/.stage6-disk-1.panic" 2>/dev/null || echo 0)
        powerdown1=$(cat "$BUILD/logs/.stage6-disk-1.powerdown" 2>/dev/null || echo 0)
        fail1=$(cat "$BUILD/logs/.stage6-disk-1.fail" 2>/dev/null || echo 0)
        reason="first boot did not write the marker; see $log1"
    fi
    rm -f "$BUILD"/logs/.stage6-disk-*.status "$BUILD"/logs/.stage6-disk-*.banner \
          "$BUILD"/logs/.stage6-disk-*.panic "$BUILD"/logs/.stage6-disk-*.powerdown \
          "$BUILD"/logs/.stage6-disk-*.fail
fi

{
    echo "test: Stage 6 #1 ext4 persistence"
    echo "when: $stamp"
    echo "kernel: $KERNEL"
    echo "kernel version: $kernel_version"
    echo "image: $IMAGE"
    echo "image sha256: $image_hash"
    echo "mke2fs: $mke2fs_version"
    echo "qemu: $qemu_version"
    echo "timeout: ${TIMEOUT}s"
    echo "accelerator: $accel_line"
    printf '%s' "$timing_lines"
    echo "boot 1 qemu exit: $qemu1"
    echo "boot 1 phase markers: $phase1"
    echo "boot 1 power-down lines: $powerdown1"
    echo "boot 1 failure lines: $fail1"
    echo "boot 2 qemu exit: $qemu2"
    echo "boot 2 phase markers: $phase2"
    echo "boot 2 power-down lines: $powerdown2"
    echo "boot 2 failure lines: $fail2"
    echo "kernel panic lines: $panic"
    echo "result: $result"
    [ -n "$reason" ] && echo "reason: $reason"
    echo "log 1: $log1"
    echo "log 2: $log2"
} >"$report"

printf '%s' "$timing_lines"
if [ "$result" = PASS ]; then
    echo "Stage 6 #1 disk persistence: PASS (marker survived two boots); log: $log1 $log2"
    exit 0
fi
echo "Stage 6 #1 disk persistence: FAIL: $reason; report: $report" >&2
exit 1
