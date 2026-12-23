#!/bin/sh
# Build the initramfs for run-test-slopbox-find-race: the find race helper as /init
# and slopbox at /bin/slopbox (issue #134).
#
# Usage: slopbox-find-race-test.sh <build-dir> <archive>
# MKCPIO is mkcpio.py where it is not in scripts/, as in slopbox's own repository.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root" || exit 1

if [ $# -ne 2 ]; then
    echo "usage: $0 BUILD ARCHIVE" >&2
    exit 2
fi

build=$1
archive=$2
python=${PYTHON:-python3}
case "$build" in
    /*) ;;
    *) build="$root/$build" ;;
esac
case "$archive" in
    /*) ;;
    *) archive="$root/$archive" ;;
esac

helper=$build/bin/slopbox-find-race-test
box=$build/bin/slopbox
rootfs=$build/rootfs-slopbox-find-race
for file in "$helper" "$box"; do
    if [ ! -f "$file" ]; then
        echo "slopbox-find-race-test: missing binary: $file" >&2
        exit 2
    fi
done

case "$rootfs" in
    ""|"/"|"."|"..")
        echo "slopbox-find-race-test: refusing unsafe rootfs path: '$rootfs'" >&2
        exit 2
        ;;
esac
build_dir=$(realpath -m "$root/build")
rootfs_abs=$(realpath -m "$rootfs")
case "$rootfs_abs" in
    "$build_dir"/?*) ;;
    *)
        echo "slopbox-find-race-test: rootfs must be under $build_dir: '$rootfs'" >&2
        exit 2
        ;;
esac
rootfs=$rootfs_abs

work="$archive.tmp.$$"
trap 'rm -f "$work"' 0

rm -rf "$rootfs"
mkdir -p "$rootfs/bin"
cp "$helper" "$rootfs/init"
cp "$box" "$rootfs/bin/slopbox"
chmod 0755 "$rootfs" "$rootfs/bin" "$rootfs/init" "$rootfs/bin/slopbox"
find "$rootfs" -exec touch -d "@${SOURCE_DATE_EPOCH:-0}" {} +

$python "${MKCPIO:-scripts/mkcpio.py}" "$rootfs" "$work"
mv "$work" "$archive"
trap - 0
