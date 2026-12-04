#!/bin/sh
# Build the Stage 3 test initramfs: slopinit as /init, its tools, test services, units
# and a real /dev/console device node (the node is written by mkcpio, not created on
# the build host).
#
# Usage: make-slopinit-initramfs.sh <bin-dir> <config-dir> <archive> <rootfs-workdir>
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

if [ $# -ne 4 ]; then
    echo "usage: $0 BIN_DIR CONFIG_DIR ARCHIVE ROOTFS" >&2
    exit 2
fi

bin=$1
config=$2
archive=$3
rootfs=$4
python=${PYTHON:-python3}

case "$rootfs" in
    ""|"/"|"."|"..")
        echo "make-slopinit-initramfs: refusing unsafe rootfs path: '$rootfs'" >&2
        exit 2
        ;;
esac

build_dir=$(realpath -m "$root/build")
rootfs_abs=$(realpath -m "$rootfs")
case "$rootfs_abs" in
    "$build_dir"/?*) ;;
    *)
        echo "make-slopinit-initramfs: rootfs must be under $build_dir: '$rootfs'" >&2
        exit 2
        ;;
esac
rootfs=$rootfs_abs

for file in slopinit slopctl sloplogd sloplog slopbox slopsh getty login passwd \
            slopinit-selftest slopinit-test-service; do
    if [ ! -f "$bin/$file" ]; then
        echo "make-slopinit-initramfs: missing binary: $bin/$file" >&2
        exit 2
    fi
done
if [ ! -d "$config/available" ] || [ ! -d "$config/enabled" ]; then
    echo "make-slopinit-initramfs: missing unit directories under $config" >&2
    exit 2
fi

work="$archive.tmp.$$"
trap 'rm -f "$work"' 0

rm -rf "$rootfs"
mkdir -p "$rootfs/bin" "$rootfs/etc/slop/services" "$rootfs/proc" \
    "$rootfs/sys" "$rootfs/dev" "$rootfs/run" "$rootfs/tmp"
cp "$bin/slopinit" "$rootfs/init"
# SLOPINIT_NO_SLOPLOGD=1 builds the fallback-test image without the daemon binary.
for file in slopctl sloplogd sloplog slopbox slopsh getty login passwd \
            slopinit-selftest slopinit-test-service; do
    if [ "${SLOPINIT_NO_SLOPLOGD:-0}" = 1 ] && [ "$file" = sloplogd ]; then
        continue
    fi
    cp "$bin/$file" "$rootfs/bin/$file"
done
cp tests/slopsh/smoke.sl "$rootfs/bin/slopsh-smoke"
cp tests/slopsh/posix.sl "$rootfs/bin/slopsh-posix"
for command in cat chmod chown cp date df dmesg echo env find grep head id kill ln ls mkdir mount mv printf ps pwd readlink rm rmdir sort stat tail touch umount uname wc whoami; do
    ln -s slopbox "$rootfs/bin/$command"
done
cp -a "$config/available" "$config/enabled" "$rootfs/etc/slop/services/"
# Stage 6 #4 identity fixtures: a root entry and an unprivileged test account with
# supplementary groups, plus a file only root may read.
cp tests/slopinit/passwd tests/slopinit/group "$rootfs/etc/"
cp tests/slopinit/root-only "$rootfs/etc/slop/root-only"
# Stage 6 #7 journal limits, shared with the Stage 6 #6 parser.
cp "$root/config/slop/sloplog.conf" "$rootfs/etc/slop/sloplog.conf"
# An optional overlay supplies the login image's /etc databases and home directories.
# It must stay inside the repository and is copied without following its own root.
if [ -n "${SLOPINIT_OVERLAY:-}" ]; then
    overlay_abs=$(realpath -m "$SLOPINIT_OVERLAY")
    case "$overlay_abs" in
        "$root"/?*) ;;
        *)
            echo "make-slopinit-initramfs: overlay must be inside $root: '$SLOPINIT_OVERLAY'" >&2
            exit 2
            ;;
    esac
    if [ ! -d "$overlay_abs" ]; then
        echo "make-slopinit-initramfs: missing overlay directory: $SLOPINIT_OVERLAY" >&2
        exit 2
    fi
    cp -a "$overlay_abs"/. "$rootfs"/
fi

mode=${SLOPINIT_SELFTEST_MODE:-}
if [ -n "$mode" ]; then
    printf '%s\n' "$mode" >"$rootfs/etc/slop/selftest-mode"
    chmod 0644 "$rootfs/etc/slop/selftest-mode"
fi

chmod 0755 "$rootfs" "$rootfs/bin" "$rootfs/etc" "$rootfs/etc/slop" \
    "$rootfs/etc/slop/services" "$rootfs/proc" "$rootfs/sys" "$rootfs/dev" \
    "$rootfs/run" "$rootfs/init"
chmod 1777 "$rootfs/tmp"
chmod 0755 "$rootfs/bin/"*
# passwd is the only setuid-root binary (D-045, D-048).
chmod 4755 "$rootfs/bin/passwd"
if [ -e "$rootfs/etc/shadow" ]; then
    chmod 0600 "$rootfs/etc/shadow"
fi
if [ -d "$rootfs/home" ]; then
    find "$rootfs/home" -type d -exec chmod 0755 {} +
    find "$rootfs/home" -type f -exec chmod 0644 {} +
fi
chmod 0644 "$rootfs/etc/slop/services/available/"*.conf
chmod 0644 "$rootfs/etc/passwd" "$rootfs/etc/group"
chmod 0600 "$rootfs/etc/slop/root-only"
chmod 0644 "$rootfs/etc/slop/sloplog.conf"
find "$rootfs" -exec touch -h -d "@${SOURCE_DATE_EPOCH:-0}" {} +

$python "$root/scripts/mkcpio.py" "$rootfs" "$work" \
    --device dev/console:600:5:1
mv "$work" "$archive"
trap - 0
