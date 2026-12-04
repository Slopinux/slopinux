#!/bin/sh
# Run a command in the Slopinux test VM: a QEMU guest booted from the development
# container's own Arch Linux userland and kernel (D-040).
#
# Why: on a machine that is not x86_64 Linux the container runs under an emulator
# that is good enough to compile but not to test (static binaries are loaded and run
# by the emulator, not by Linux). The guest is a real x86_64 Linux kernel, so the
# "host" test suites behave there as they do on the build host of DEPENDENCIES.md.
#
# Usage: scripts/dev-container/vm-run.sh <shell command>
#        e.g. scripts/dev-container/vm-run.sh 'BUILD=$PWD/build scripts/tests/slopbox-test.sh'
#
# Build first (scripts/dev-container/run.sh make ...): the guest has no compiler. The
# command runs as an unprivileged user (VM_USER=root to change) in a tmpfs copy of the
# tree at the repository's own path; build/reports and build/logs are copied back.
# Environment: VM_MEM (default 2G), VM_CPUS (default 2), VM_TIMEOUT seconds (default
# 1800), VM_USER (default slop).

set -eu

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)

if [ "$#" -eq 0 ]; then
    echo "usage: $0 <shell command>" >&2
    exit 2
fi

if [ ! -f /vm/rootfs.ext4 ]; then
    # Not inside the development container yet.
    exec "$here/run.sh" env VM_MEM="${VM_MEM-2G}" VM_CPUS="${VM_CPUS-2}" \
        VM_TIMEOUT="${VM_TIMEOUT-1800}" VM_USER="${VM_USER-slop}" "$0" "$@"
fi

case "$repo" in
    *[!A-Za-z0-9_./-]*)
        echo "$0: the repository path must not contain spaces or special characters" >&2
        exit 2 ;;
esac

job="$(date +%Y%m%dT%H%M%S)-$$"
jobdir="$repo/build/vm/$job"
mkdir -p "$jobdir"
printf '%s\n' "$*" > "$jobdir/command"

status=125
set +e
timeout --foreground "${VM_TIMEOUT-1800}" qemu-system-x86_64 \
    -accel tcg,thread=multi -cpu max -m "${VM_MEM-2G}" -smp "${VM_CPUS-2}" \
    -kernel /boot/vmlinuz-linux-zen \
    -drive file=/vm/rootfs.ext4,if=virtio,format=raw,snapshot=on \
    -virtfs "local,path=$repo,mount_tag=repo,security_model=none,id=repo" \
    -append "root=/dev/vda rw console=ttyS0 quiet loglevel=3 panic=-1 init=/usr/local/sbin/slop-vm-init slop_repo=$repo slop_job=$job slop_user=${VM_USER-slop}" \
    -display none -serial stdio -monitor none -no-reboot < /dev/null
qemu_status=$?
set -e
if [ -f "$jobdir/status" ]; then
    status=$(cat "$jobdir/status")
else
    echo "$0: the VM ended without reporting a status (qemu exit $qemu_status)" >&2
fi
rm -rf "$jobdir"
exit "$status"
