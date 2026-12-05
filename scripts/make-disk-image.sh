#!/bin/sh
# Build a small ext4 root image for the Stage 6 persistence probe.
#
# Usage: make-disk-image.sh <disk-test-binary> <image> <rootfs-workdir>
#
# The image contains /init (the probe), an empty /persist and a real /dev/console
# character device (5:1). The device node and the root-owned files are created inside
# fakeroot, so the build does not need root; mke2fs copies that metadata into the image.
set -eu

# A direct invocation must produce the same image as the Makefile target.
SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-0}
export SOURCE_DATE_EPOCH

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

if [ $# -ne 3 ]; then
    echo "usage: $0 BINARY IMAGE ROOTFS" >&2
    exit 2
fi

binary=$1
image=$2
rootfs=$3

case "$rootfs" in
    ""|"/"|"."|"..")
        echo "make-disk-image: refusing unsafe rootfs path: '$rootfs'" >&2
        exit 2
        ;;
esac

build_dir=$(realpath -m "$root/build")
image_abs=$(realpath -m "$image")
rootfs_abs=$(realpath -m "$rootfs")
case "$image_abs" in
    "$build_dir"/?*) ;;
    *)
        echo "make-disk-image: image must be under $build_dir: '$image'" >&2
        exit 2
        ;;
esac
case "$rootfs_abs" in
    "$build_dir"/?*) ;;
    *)
        echo "make-disk-image: rootfs must be under $build_dir: '$rootfs'" >&2
        exit 2
        ;;
esac
image=$image_abs
rootfs=$rootfs_abs

if [ ! -f "$binary" ]; then
    echo "make-disk-image: missing binary: $binary" >&2
    exit 2
fi

for tool in mke2fs fakeroot truncate; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "make-disk-image: missing tool: $tool" >&2
        exit 2
    fi
done

rm -rf "$rootfs"
mkdir -p "$rootfs/dev" "$rootfs/persist"
cp "$binary" "$rootfs/init"
chmod 0755 "$rootfs" "$rootfs/dev" "$rootfs/persist" "$rootfs/init"
chmod 1777 "$rootfs/persist"

rm -f "$image"
truncate -s 64M "$image"

# mke2fs must see a real character device at /dev/console and root-owned files.
# fakeroot supplies that view without root privileges.
E2FSPROGS_FAKE_TIME="${SOURCE_DATE_EPOCH:-0}" fakeroot sh -c '
    set -eu
    rootfs=$1
    image=$2
    mknod "$rootfs/dev/console" c 5 1
    chmod 600 "$rootfs/dev/console"
    mke2fs -q -F -t ext4 -b 4096 -I 256 -O ^has_journal \
        -U 11111111-2222-3333-4444-555555555555 \
        -E root_owner=0:0,hash_seed=11111111-2222-3333-4444-555555555555 \
        -d "$rootfs" "$image"
' sh "$rootfs" "$image"

echo "make-disk-image: built $image (ext4, virtio, Stage 6 #1)"
