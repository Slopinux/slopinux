#!/bin/sh
# Build a reproducible newc initramfs with one file: /init.
#
# Usage: make-initramfs.sh <binary> <archive> <rootfs-workdir>
# The same file is scripts/make-initramfs.sh in the Slopinux repository and
# sdk/make-initramfs.sh in a component's. It runs in the directory above its own, and finds
# mkcpio.py beside itself.
# SOURCE_DATE_EPOCH (default 0) fixes every mtime before packing.
set -eu

tools=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(dirname -- "$tools")
cd "$root" || exit 1

if [ $# -ne 3 ]; then
    echo "usage: $0 BINARY ARCHIVE ROOTFS" >&2
    exit 2
fi

binary=$1
archive=$2
rootfs=$3
python=${PYTHON:-python3}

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
trap 'rm -f "$work"' 0

rm -rf "$rootfs"
mkdir -p "$rootfs"
cp "$binary" "$rootfs/init"
chmod 0755 "$rootfs" "$rootfs/init"
# mtimes are written by mkcpio from SOURCE_DATE_EPOCH; touch keeps the staging tree
# reproducible for humans and for the writer's own tests.
find "$rootfs" -exec touch -d "@${SOURCE_DATE_EPOCH:-0}" {} +

$python "$tools/mkcpio.py" "$rootfs" "$work"
mv "$work" "$archive"
trap - 0
