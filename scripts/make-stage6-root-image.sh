#!/bin/sh
# Build the real Stage 6 root tree and its ext4 image (Stage 6 #9).
#
# Usage:
#   make-stage6-root-image.sh <bin-dir> <config-dir> <overlay> <image> <rootfs>
#   make-stage6-root-image.sh --installed <spam> <state> <config-dir> <overlay> <image> <rootfs>
#
# The programs come from <bin-dir>, or with --installed from the default profile of the
# SPAM state directory <state> and nowhere else; everything after that is the same
# (D-237). There passwd is libexec/passwd, not in bin/, where it would come before
# /bin/passwd on the login PATH, but without the set-user-ID bit (D-243). A program that
# is missing, or packages that <spam> check refuses, stop the build before the image is
# touched.
#
# The tree carries slopinit as /init, the full userspace, the login/persistent-journal
# units, the fixed test accounts from the overlay and a per-user service. The journal
# test writer and the unclean power-off writer (stage6-crash-writer) are test-only. make-disk-image.sh --tree turns the tree into a
# reproducible ext4 image with a fixed UUID and hash seed.
set -eu

SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-0}
export SOURCE_DATE_EPOCH

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

spam=
if [ "${1:-}" = --installed ] && [ $# -eq 7 ]; then
    spam=$2
    state=$3
    shift 2
fi
if [ $# -ne 5 ]; then
    echo "usage: $0 BIN_DIR CONFIG_DIR OVERLAY IMAGE ROOTFS" >&2
    echo "       $0 --installed SPAM STATE CONFIG_DIR OVERLAY IMAGE ROOTFS" >&2
    exit 2
fi

bin=$1
passwd=$bin/passwd
if [ -n "$spam" ]; then
    bin=$state/profiles/default/current/tree/bin
    passwd=$state/profiles/default/current/tree/libexec/passwd
fi
config=$2
overlay=$3
image=$4
rootfs=$5

case "$rootfs" in
    ""|"/"|"."|"..")
        echo "make-stage6-root-image: refusing unsafe rootfs path: '$rootfs'" >&2
        exit 2
        ;;
esac

build_dir=$(realpath -m "$root/build")
rootfs_abs=$(realpath -m "$rootfs")
image_abs=$(realpath -m "$image")
overlay_abs=$(realpath -m "$overlay")
case "$rootfs_abs" in
    "$build_dir"/?*) ;;
    *)
        echo "make-stage6-root-image: rootfs must be under $build_dir: '$rootfs'" >&2
        exit 2
        ;;
esac
case "$image_abs" in
    "$build_dir"/?*) ;;
    *)
        echo "make-stage6-root-image: image must be under $build_dir: '$image'" >&2
        exit 2
        ;;
esac
case "$overlay_abs" in
    "$root"/?*) ;;
    *)
        echo "make-stage6-root-image: overlay must be inside $root: '$overlay'" >&2
        exit 2
        ;;
esac
rootfs=$rootfs_abs
image=$image_abs
overlay=$overlay_abs

for file in "$bin/slopinit" "$bin/slopctl" "$bin/sloplogd" "$bin/sloplog" "$bin/slopbox" \
            "$bin/slopsh" "$bin/getty" "$bin/login" "$passwd" "$bin/slopuser" \
            "$bin/stage6-journal-record" "$bin/stage6-crash-writer"; do
    if [ ! -f "$file" ]; then
        echo "make-stage6-root-image: missing binary: $file" >&2
        exit 2
    fi
done
if [ ! -d "$config/available" ] || [ ! -d "$config/enabled" ]; then
    echo "make-stage6-root-image: missing unit directories under $config" >&2
    exit 2
fi
if [ ! -d "$overlay/etc" ]; then
    echo "make-stage6-root-image: missing overlay /etc: $overlay" >&2
    exit 2
fi

rm -rf "$rootfs"
mkdir -p "$rootfs/bin" "$rootfs/etc/slop/services" "$rootfs/proc" \
    "$rootfs/sys" "$rootfs/dev" "$rootfs/run" "$rootfs/tmp" "$rootfs/root" \
    "$rootfs/var/log/slop" "$rootfs/var/lib/slop" "$rootfs/home"

cp "$bin/slopinit" "$rootfs/init"
for file in slopctl sloplogd sloplog slopbox slopsh getty login slopuser \
            stage6-journal-record stage6-crash-writer; do
    cp "$bin/$file" "$rootfs/bin/$file"
done
cp "$passwd" "$rootfs/bin/passwd"
# After the copies, so that a program changed before it was copied is noticed.
if [ -n "$spam" ] && ! "$spam" check --root "$state"; then
    echo "make-stage6-root-image: the packages installed in $state are not intact; no image was built" >&2
    exit 1
fi
for command in base64 cat chmod chown cp cut date df dmesg echo env find grep head \
               hexdump id kill ln ls mkdir mount mv printf ps pwd readlink rm rmdir \
               seq sleep sort stat strings tail tee touch umount uname uniq wc whoami \
               xxd; do
    ln -s slopbox "$rootfs/bin/$command"
done

cp -a "$config/available" "$config/enabled" "$rootfs/etc/slop/services/"
cp "$root/config/slop/sloplog.conf" "$rootfs/etc/slop/sloplog.conf"
cp -a "$overlay"/. "$rootfs"/

chmod 0755 "$rootfs" "$rootfs/init" "$rootfs/bin" "$rootfs/etc" "$rootfs/etc/slop" \
    "$rootfs/etc/slop/services" "$rootfs/proc" "$rootfs/sys" "$rootfs/dev" \
    "$rootfs/run" "$rootfs/var" "$rootfs/var/log" \
    "$rootfs/var/log/slop" "$rootfs/var/lib" "$rootfs/var/lib/slop" \
    "$rootfs/home"
chmod 1777 "$rootfs/tmp"
chmod 0700 "$rootfs/root" "$rootfs/var/log/slop" "$rootfs/var/lib/slop"
chmod 0755 "$rootfs/bin/"*
chmod 4755 "$rootfs/bin/passwd"
chmod 0644 "$rootfs/etc/passwd" "$rootfs/etc/group" "$rootfs/etc/slop/sloplog.conf"
chmod 0600 "$rootfs/etc/shadow"
if [ -d "$rootfs/home/alice" ]; then
    chmod 0700 "$rootfs/home/alice"
    chmod 0644 "$rootfs/home/alice/.profile" 2>/dev/null || true
    if ! command -v mkfifo >/dev/null 2>&1; then
        echo "make-stage6-root-image: missing tool: mkfifo" >&2
        exit 2
    fi
    mkfifo "$rootfs/home/alice/userdemo.fifo"
    chmod 0600 "$rootfs/home/alice/userdemo.fifo"
fi
chmod 0644 "$rootfs/etc/slop/services/available/"*.conf

find "$rootfs" -exec touch -h -d "@${SOURCE_DATE_EPOCH}" {} +
IMAGE_SIZE=${IMAGE_SIZE:-256M} scripts/make-disk-image.sh --tree "$rootfs" "$image" \
    "$rootfs.image-work"
rm -rf "$rootfs.image-work"

echo "make-stage6-root-image: built $image (real Stage 6 root, ext4, virtio)"
