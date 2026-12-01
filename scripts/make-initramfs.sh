#!/bin/sh
# Build a reproducible newc initramfs with one file: /init.
#
# Usage: make-initramfs.sh <binary> <archive> <rootfs-workdir>
# SOURCE_DATE_EPOCH (default 0) fixes every mtime before packing.
set -eu

if [ $# -ne 3 ]; then
    echo "usage: $0 BINARY ARCHIVE ROOTFS" >&2
    exit 2
fi

binary=$1
archive=$2
rootfs=$3

rm -rf "$rootfs"
mkdir -p "$rootfs"
cp "$binary" "$rootfs/init"
find "$rootfs" -exec touch -d "@${SOURCE_DATE_EPOCH:-0}" {} +

tmp="$archive.tmp"
trap 'rm -f "$tmp"' EXIT
(cd "$rootfs" && find . -print0 | LC_ALL=C sort -z | \
    cpio --null -o --format=newc --owner=0:0 --reproducible --quiet) >"$tmp"
mv "$tmp" "$archive"
trap - EXIT
