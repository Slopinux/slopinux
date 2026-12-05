#!/bin/sh
# Choose the QEMU accelerator for every boot test (D-NEW-E2).
#
# Prints one line, "<accel> (<reason>)", where <accel> is kvm or tcg; callers pass
# "-accel <accel>" to qemu-system-x86_64 and record the whole line in their report.
#   - KVM when the KVM device is a character device the current user can read and
#     write; TCG otherwise. Probing the device ourselves, instead of
#     "-machine accel=kvm:tcg", keeps QEMU from printing a KVM warning into the
#     captured serial log on every host without KVM.
#   - QEMU_ACCEL=kvm or QEMU_ACCEL=tcg forces the choice (tcg reproduces the slow path
#     on a KVM host). Forcing kvm on a host where the device is not usable is an
#     error, not a silent fallback.
#   - QEMU_KVM_DEVICE overrides the device path (default /dev/kvm); the runner test
#     uses it to exercise both branches on a host without KVM.
# Exit status: 0 with the line on stdout, 2 with a message on stderr.
set -u

device=${QEMU_KVM_DEVICE:-/dev/kvm}

kvm_usable() {
    [ -c "$device" ] && [ -r "$device" ] && [ -w "$device" ]
}

case "${QEMU_ACCEL:-}" in
    "")
        if kvm_usable; then
            echo "kvm ($device is usable)"
        elif [ -e "$device" ]; then
            echo "tcg ($device is not a character device this user can read and write)"
        else
            echo "tcg ($device is absent)"
        fi
        ;;
    tcg)
        echo "tcg (forced by QEMU_ACCEL=tcg)"
        ;;
    kvm)
        if ! kvm_usable; then
            echo "qemu-accel: QEMU_ACCEL=kvm but $device is not a character device this user can read and write" >&2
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
