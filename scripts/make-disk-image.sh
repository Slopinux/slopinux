#!/bin/sh
# Build an ext4 root image for Stage 6.
#
# Usage:
#   make-disk-image.sh [--probe] <probe-binary> <image> <rootfs-workdir>
#   make-disk-image.sh --tree <prepared-tree> <image> <rootfs-workdir>
#
# Probe mode is the Stage 6 #1 persistence test: the image contains /init (the probe),
# an empty /persist and a real /dev/console (5:1). Tree mode copies a prepared root
# tree (the real Stage 6 system image) and fixes ownership and modes: root owns the
# filesystem, the test user home directories keep their UIDs/GIDs, and passwd is 4755.
# The device node and ownership are created inside fakeroot, so the build needs no
# root; mke2fs copies that metadata into the image. UUID, hash seed and mtimes are
# fixed, so two builds are byte-identical (D-046).
#
# The tree image is a real root and gets the ext4 journal, so an unclean power-off is
# repaired by the kernel's journal replay at mount (Slopinux has no fsck), and
# errors=remount-ro as its default error behaviour. The probe image powers off cleanly
# after a sync and keeps no journal (D-080). The journal superblock takes the fixed
# filesystem UUID and E2FSPROGS_FAKE_TIME, so the journaled image stays reproducible.
set -eu

# A direct invocation must produce the same image as the Makefile target.
SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-0}
export SOURCE_DATE_EPOCH

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

mode=probe
if [ "${1:-}" = "--tree" ]; then
    mode=tree
    shift
fi
if [ "${1:-}" = "--probe" ]; then
    shift
fi
if [ $# -ne 3 ]; then
    echo "usage: $0 [--probe] BINARY IMAGE ROOTFS" >&2
    echo "       $0 --tree TREE IMAGE ROOTFS" >&2
    exit 2
fi

source_path=$1
image=$2
rootfs=$3
image_size=${IMAGE_SIZE:-64M}

case "$rootfs" in
    ""|"/"|"."|"..")
        echo "make-disk-image: refusing unsafe rootfs path: '$rootfs'" >&2
        exit 2
        ;;
esac

build_dir=$(realpath -m "$root/build")
image_abs=$(realpath -m "$image")
rootfs_abs=$(realpath -m "$rootfs")
source_abs=$(realpath -m "$source_path")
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
source_path=$source_abs

if [ "$mode" = probe ]; then
    if [ ! -f "$source_path" ]; then
        echo "make-disk-image: missing binary: $source_path" >&2
        exit 2
    fi
else
    # A link leads to a place in the image, never to one of this computer.
    if [ ! -d "$source_path" ] || { [ ! -L "$source_path/init" ] && [ ! -f "$source_path/init" ]; }; then
        echo "make-disk-image: tree needs an /init: $source_path" >&2
        exit 2
    fi
fi

tools="mke2fs fakeroot truncate"
if [ "$mode" = tree ]; then
    tools="$tools debugfs"
fi
for tool in $tools; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "make-disk-image: missing tool: $tool" >&2
        exit 2
    fi
done

rm -rf "$rootfs"
mkdir -p "$rootfs"
if [ "$mode" = probe ]; then
    mkdir -p "$rootfs/dev" "$rootfs/persist"
    cp "$source_path" "$rootfs/init"
    chmod 0755 "$rootfs" "$rootfs/dev" "$rootfs/persist" "$rootfs/init"
    chmod 1777 "$rootfs/persist"
else
    cp -a "$source_path"/. "$rootfs"/
    chmod 0755 "$rootfs"
    if [ ! -L "$rootfs/init" ]; then
        chmod 0755 "$rootfs/init"
    fi
    if [ -f "$rootfs/bin/passwd" ] && [ ! -L "$rootfs/bin/passwd" ]; then
        chmod 4755 "$rootfs/bin/passwd"
    fi
    if [ -e "$rootfs/etc/shadow" ]; then
        chmod 0600 "$rootfs/etc/shadow"
    fi
fi

# Fixed mtimes and modes; ownership is applied inside fakeroot below.
find "$rootfs" -exec touch -h -d "@${SOURCE_DATE_EPOCH}" {} +

if [ "$mode" = probe ]; then
    fs_options="-O ^has_journal"
else
    fs_options="-O has_journal -e remount-ro"
fi

rm -f "$image"
truncate -s "$image_size" "$image"

# mke2fs must see a real /dev/console and root-owned files. fakeroot supplies that
# view without root privileges. The test overlay uses fixed UIDs 1000 (alice) and
# 1001 (locked); a user created at boot gets its own home later.
E2FSPROGS_FAKE_TIME="${SOURCE_DATE_EPOCH}" fakeroot sh -c '
    set -eu
    rootfs=$1
    image=$2
    fs_options=$3
    mkdir -p "$rootfs/dev"
    if [ ! -e "$rootfs/dev/console" ]; then
        mknod "$rootfs/dev/console" c 5 1
    fi
    chmod 600 "$rootfs/dev/console"
    chown -R 0:0 "$rootfs"
    if [ -d "$rootfs/home/alice" ]; then
        chown -R 1000:1000 "$rootfs/home/alice"
    fi
    if [ -d "$rootfs/home/locked" ]; then
        chown -R 1001:1001 "$rootfs/home/locked"
    fi
    if [ -f "$rootfs/bin/passwd" ] && [ ! -L "$rootfs/bin/passwd" ]; then
        chmod 4755 "$rootfs/bin/passwd"
    fi
    # shellcheck disable=SC2086
    mke2fs -q -F -t ext4 -b 4096 -I 256 $fs_options \
        -U 11111111-2222-3333-4444-555555555555 \
        -E root_owner=0:0,hash_seed=11111111-2222-3333-4444-555555555555 \
        -d "$rootfs" "$image"
' sh "$rootfs" "$image" "$fs_options"

# A privileged reader refuses an /etc/shadow that is not root-owned or grants its
# group or others any access, which would lock every login (D-076). Check what the
# image really holds, not what the tree was meant to hold.
if [ "$mode" = tree ] && [ -e "$rootfs/etc/shadow" ]; then
    shadow_stat=$(debugfs -R "stat /etc/shadow" "$image" 2>/dev/null) || shadow_stat=""
    shadow_mode=$(printf '%s\n' "$shadow_stat" |
        sed -n 's/.*Type: regular .*Mode: *\([0-7]*\).*/\1/p' | head -n 1)
    shadow_owner=$(printf '%s\n' "$shadow_stat" |
        sed -n 's/^User: *\([0-9]*\) *Group: *\([0-9]*\).*/\1:\2/p' | head -n 1)
    case "$shadow_mode" in
        ""|*[!0-7]*) shadow_ok=no ;;
        *) if [ $((0$shadow_mode & 077)) -eq 0 ]; then shadow_ok=yes; else shadow_ok=no; fi
           ;;
    esac
    if [ "$shadow_ok" != yes ] || [ "$shadow_owner" != "0:0" ]; then
        echo "make-disk-image: /etc/shadow in $image has mode '${shadow_mode:-?}' and owner '${shadow_owner:-?}'; it must be root:root with no group or other access (D-076)" >&2
        rm -f "$image"
        exit 1
    fi
fi

echo "make-disk-image: built $image (ext4, virtio, Stage 6, $mode mode)"
