#!/bin/sh
# Build the Stage 3 test initramfs: slopinit as /init, its tools, test services, units
# and a real /dev/console device node (the node is written by mkcpio, not created on
# the build host).
#
# Usage: make-slopinit-initramfs.sh <bin-dir> <config-dir> <archive> <rootfs-workdir>
#
# Optional, for the slopnet network image (Stage 9 #7):
#   SLOPINIT_EXTRA_BINS  space-separated names of further binaries in <bin-dir> for /bin
#   SLOPINIT_OVERLAY     space-separated directories whose files are copied over the
#                        root, in order (modes: 0755 for executable files, 0644 for
#                        the rest, 0755 directories)
#   SLOPINIT_KMODS       a directory from scripts/kernel-module.py: its *.ko files and
#                        load-order go to /lib/modules (D-071)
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
extra_bins=${SLOPINIT_EXTRA_BINS:-}
for file in $extra_bins; do
    case "$file" in
        */*|.*)
            echo "make-slopinit-initramfs: bad extra binary name: $file" >&2
            exit 2
            ;;
    esac
    if [ ! -f "$bin/$file" ]; then
        echo "make-slopinit-initramfs: missing binary: $bin/$file" >&2
        exit 2
    fi
done
overlays=${SLOPINIT_OVERLAY:-}
for overlay in $overlays; do
    overlay_abs=$(realpath -m "$overlay")
    case "$overlay_abs" in
        "$root"/?*) ;;
        *)
            echo "make-slopinit-initramfs: overlay must be inside $root: '$overlay'" >&2
            exit 2
            ;;
    esac
    if [ ! -d "$overlay" ]; then
        echo "make-slopinit-initramfs: missing overlay directory: $overlay" >&2
        exit 2
    fi
done
kmods=${SLOPINIT_KMODS:-}
if [ -n "$kmods" ] && [ ! -f "$kmods/load-order" ]; then
    echo "make-slopinit-initramfs: missing $kmods/load-order" >&2
    exit 2
fi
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
for file in $extra_bins; do
    cp "$bin/$file" "$rootfs/bin/$file"
    if [ "$file" = slopgfx ]; then
        ln -s slopgfx "$rootfs/bin/slopui"
    fi
done
# slopsh's own scripts, from its repository: in the tree with the sources, wherever this runs (D-287).
source=.
[ -f SOURCES ] || source=build/source
cp "$source/tests/slopsh/smoke.sl" "$rootfs/bin/slopsh-smoke"
cp "$source/tests/slopsh/posix.sl" "$rootfs/bin/slopsh-posix"
for command in base64 cat chmod chown clear cp cut date df dmesg echo env find grep head \
               hexdump id kill ln ls mkdir mount mv printf ps pwd readlink rm rmdir \
               seq sleep sort stat strings sync tail tee touch umount uname uniq wc whoami \
               xxd; do
    ln -s slopbox "$rootfs/bin/$command"
done
cp -a "$config/available" "$config/enabled" "$rootfs/etc/slop/services/"
# Stage 6 #4 identity fixtures: a root entry and an unprivileged test account with
# supplementary groups, plus a file only root may read.
cp tests/slopinit-selftest/passwd tests/slopinit-selftest/group "$rootfs/etc/"
cp tests/slopinit-selftest/root-only "$rootfs/etc/slop/root-only"
# Stage 6 #7 journal limits, shared with the Stage 6 #6 parser.
cp "$root/config/slop/sloplog.conf" "$rootfs/etc/slop/sloplog.conf"
# Optional overlays (space-separated directories inside the repository) supply extra
# /etc files and home directories; later ones win. Only directories and
# regular files are copied, with normalised modes; links and special files are refused.
for overlay in $overlays; do
    # Directories first, then files; links and special files are not allowed.
    (cd "$overlay" && find . -type d) | while IFS= read -r dir; do
        mkdir -p "$rootfs/$dir"
        chmod 0755 "$rootfs/$dir"
    done
    (cd "$overlay" && find . ! -type d) | while IFS= read -r file; do
        if [ ! -f "$overlay/$file" ] || [ -L "$overlay/$file" ]; then
            echo "make-slopinit-initramfs: overlay entry is not a regular file: $file" >&2
            exit 2
        fi
        cp "$overlay/$file" "$rootfs/$file"
        if [ -x "$overlay/$file" ]; then
            chmod 0755 "$rootfs/$file"
        else
            chmod 0644 "$rootfs/$file"
        fi
    done
done
if [ -n "$kmods" ]; then
    mkdir -p "$rootfs/lib/modules"
    chmod 0755 "$rootfs/lib" "$rootfs/lib/modules"
    while IFS= read -r module; do
        case "$module" in
            *.ko) ;;
            *)
                echo "make-slopinit-initramfs: bad load-order entry: $module" >&2
                exit 2
                ;;
        esac
        case "$module" in
            */*|.*)
                echo "make-slopinit-initramfs: bad load-order entry: $module" >&2
                exit 2
                ;;
        esac
        cp "$kmods/$module" "$rootfs/lib/modules/$module"
        chmod 0644 "$rootfs/lib/modules/$module"
    done <"$kmods/load-order"
    cp "$kmods/load-order" "$rootfs/lib/modules/load-order"
    chmod 0644 "$rootfs/lib/modules/load-order"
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
set -- --device dev/console:600:5:1
if [ -d "$rootfs/home" ]; then
    find "$rootfs/home" -type d -exec chmod 0755 {} +
    find "$rootfs/home" -type f -exec chmod 0644 {} +
    chmod 0755 "$rootfs/home"
    if [ ! -f "$rootfs/etc/passwd" ]; then
        echo "make-slopinit-initramfs: missing staged /etc/passwd for home directories" >&2
        exit 2
    fi
    for home in "$rootfs/home"/* "$rootfs/home"/.[!.]* "$rootfs/home"/..?*; do
        if [ ! -d "$home" ] || [ -L "$home" ]; then
            continue
        fi
        name=${home##*/}
        case "$name" in
            *:*)
                echo "make-slopinit-initramfs: invalid home directory name: '$name'" >&2
                exit 2
                ;;
        esac
        found=0
        owner_uid=
        owner_gid=
        while IFS=: read -r account password passwd_uid passwd_gid gecos homedir shell ||
              [ -n "$account" ]; do
            if [ "$account" = "$name" ]; then
                owner_uid=$passwd_uid
                owner_gid=$passwd_gid
                found=1
                break
            fi
        done < "$rootfs/etc/passwd"
        if [ "$found" -ne 1 ]; then
            echo "make-slopinit-initramfs: no passwd entry for home/$name" >&2
            exit 2
        fi
        chmod 0700 "$home"
        set -- "$@" --owner "home/$name:$owner_uid:$owner_gid"
    done
fi
chmod 0644 "$rootfs/etc/slop/services/available/"*.conf
chmod 0644 "$rootfs/etc/passwd" "$rootfs/etc/group"
chmod 0600 "$rootfs/etc/slop/root-only"
chmod 0644 "$rootfs/etc/slop/sloplog.conf"
find "$rootfs" -exec touch -h -d "@${SOURCE_DATE_EPOCH:-0}" {} +

$python "$root/scripts/mkcpio.py" "$rootfs" "$work" "$@"
mv "$work" "$archive"
trap - 0
