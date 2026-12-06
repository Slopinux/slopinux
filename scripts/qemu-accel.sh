#!/bin/sh
# Choose the QEMU accelerator for every boot test (D-081).
#
# Prints one line, "<accel> (<reason>)", where <accel> is kvm or tcg; callers pass
# "-accel <accel>" to qemu-system-x86_64 and record the whole line in their report.
#   - KVM when the KVM device is a character device the current user can read and
#     write AND QEMU can start KVM with it; TCG otherwise. The second step matters on
#     hosts where /dev/kvm exists with mode 0666 but KVM cannot run (a static device
#     node without VT-x/AMD-V, a VM without nested virtualization): the device test
#     passes there, but every boot with "-accel kvm" would fail. The probe is a QEMU
#     with no machine ("-machine none -accel kvm"), which opens the device and creates
#     a VM without running anything, and quits through its monitor.
#   - Probing ourselves, instead of "-machine accel=kvm:tcg", keeps QEMU from printing
#     a KVM warning into the captured serial log on every host without KVM, and lets
#     the report say which accelerator actually ran.
#   - QEMU_ACCEL=kvm or QEMU_ACCEL=tcg forces the choice (tcg reproduces the slow path
#     on a KVM host; CI forces kvm). Forcing kvm where the device is not usable or
#     QEMU cannot start KVM is an error, not a silent fallback.
#   - QEMU_KVM_DEVICE overrides the device path of the first step (default /dev/kvm);
#     the runner test uses it, with a fake QEMU, to exercise every branch on a host
#     without KVM. QEMU itself always opens /dev/kvm.
# Callers check that qemu-system-x86_64 exists before calling this script.
# Exit status: 0 with the line on stdout, 2 with a message on stderr.
set -u

device=${QEMU_KVM_DEVICE:-/dev/kvm}
problem=""

kvm_device_usable() {
    [ -c "$device" ] && [ -r "$device" ] && [ -w "$device" ]
}

# kvm_starts: QEMU starts KVM and quits; on failure, problem is QEMU's last line.
kvm_starts() {
    if out=$(printf 'quit\n' | timeout 30 qemu-system-x86_64 -machine none -accel kvm \
                 -nodefaults -display none -monitor stdio 2>&1); then
        return 0
    fi
    problem=$(printf '%s\n' "$out" | sed '/^[[:space:]]*$/d' | tail -n 1)
    [ -n "$problem" ] || problem="QEMU exited with an error and no message"
    return 1
}

case "${QEMU_ACCEL:-}" in
    "")
        if ! kvm_device_usable; then
            if [ -e "$device" ]; then
                echo "tcg ($device is not a character device this user can read and write)"
            else
                echo "tcg ($device is absent)"
            fi
        elif kvm_starts; then
            echo "kvm ($device is usable and QEMU starts KVM)"
        else
            echo "tcg ($device is usable but QEMU cannot start KVM: $problem)"
        fi
        ;;
    tcg)
        echo "tcg (forced by QEMU_ACCEL=tcg)"
        ;;
    kvm)
        if ! kvm_device_usable; then
            echo "qemu-accel: QEMU_ACCEL=kvm but $device is not a character device this user can read and write" >&2
            exit 2
        fi
        if ! kvm_starts; then
            echo "qemu-accel: QEMU_ACCEL=kvm but QEMU cannot start KVM: $problem" >&2
            exit 2
        fi
        echo "kvm (forced by QEMU_ACCEL=kvm)"
        ;;
    *)
        echo "qemu-accel: QEMU_ACCEL must be kvm, tcg or empty, got '$QEMU_ACCEL'" >&2
        exit 2
        ;;
esac
exit 0
