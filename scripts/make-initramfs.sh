#!/bin/sh
# Build a reproducible newc initramfs with one file: /init.
#
# Usage: make-initramfs.sh <binary> <archive> <rootfs-workdir>
# SOURCE_DATE_EPOCH (default 0) fixes every mtime before packing.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

if [ $# -ne 3 ]; then
    echo "usage: $0 BINARY ARCHIVE ROOTFS" >&2
    exit 2
fi

binary=$1
archive=$2
rootfs=$3

case "$rootfs" in
    ""|"/"|"."|"..")
        echo "make-initramfs: refusing unsafe rootfs path: '$rootfs'" >&2
        exit 2
        ;;
esac

# The rootfs is removed recursively; require it strictly below this repository's build/
# directory. build/ itself (also spelled build/., build/x/.. and so on) is refused:
# removing it would wipe every build output.
build_dir=$(realpath -m "$root/build")
rootfs_abs=$(realpath -m "$rootfs")
case "$rootfs_abs" in
    "$build_dir"/?*) ;;
    *)
        echo "make-initramfs: rootfs must be under $build_dir: '$rootfs'" >&2
        exit 2
        ;;
esac
rootfs=$rootfs_abs

if [ ! -f "$binary" ]; then
    echo "make-initramfs: binary not found: $binary" >&2
    exit 2
fi

work="$archive.tmp.$$"
list="$work.list"
sorted="$work.sorted"
trap 'rm -rf "$work" "$list" "$sorted"' 0

rm -rf "$rootfs"
mkdir -p "$rootfs"
cp "$binary" "$rootfs/init"
chmod 0755 "$rootfs" "$rootfs/init"
find "$rootfs" -exec touch -d "@${SOURCE_DATE_EPOCH:-0}" {} +

# Check every stage: a failing find or sort must not leave a valid-looking archive.
(cd "$rootfs" && find . -print0) >"$list"
LC_ALL=C sort -z "$list" >"$sorted"
(cd "$rootfs" && cpio --null -o --format=newc --owner=0:0 --reproducible --quiet) \
    <"$sorted" >"$work"
mv "$work" "$archive"
trap - 0
rm -f "$list" "$sorted"
