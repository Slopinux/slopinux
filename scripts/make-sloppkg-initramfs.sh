#!/bin/sh
# Build the Stage 8 #7 sloppkg test initramfs: slopinit as /init, slopsh, slopbox,
# slopctl and sloppkg, one unit running tests/sloppkg/qemu-test.sl, the test key as the
# only trusted key, three file:// repositories and two broken packages. Packages and
# indexes are made by the Python reference tools (scripts/slpkg.py), which give the same
# bytes as `sloppkg build`/`sloppkg index` (tested by make sloppkg-test), because the
# build host may not be able to run the static binaries (D-052).
#
# Usage: make-sloppkg-initramfs.sh <bin-dir> <archive> <work-dir>
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

if [ $# -ne 3 ]; then
    echo "usage: $0 BIN_DIR ARCHIVE WORK_DIR" >&2
    exit 2
fi
bin=$1
archive=$2
work_dir=$3
python=${PYTHON:-python3}

build_dir=$(realpath -m "$root/build")
work_dir=$(realpath -m "$work_dir")
case "$work_dir" in
    "$build_dir"/?*) ;;
    *)
        echo "make-sloppkg-initramfs: work dir must be under $build_dir: '$work_dir'" >&2
        exit 2
        ;;
esac
for file in slopinit slopctl slopbox slopsh sloppkg slophello; do
    if [ ! -f "$bin/$file" ]; then
        echo "make-sloppkg-initramfs: missing binary: $bin/$file" >&2
        exit 2
    fi
done

rootfs=$work_dir/rootfs
stage=$work_dir/stage
keys=$work_dir/keys
tmp="$archive.tmp.$$"
trap 'rm -f "$tmp"' 0
rm -rf "$work_dir"
mkdir -p "$rootfs/bin" "$rootfs/etc/slop/services" "$rootfs/etc/slop/pkg/keys" \
    "$rootfs/proc" "$rootfs/sys" "$rootfs/dev" "$rootfs/run" "$rootfs/tmp" \
    "$rootfs/srv/repo1" "$rootfs/srv/repo2" "$rootfs/srv/repo3" "$rootfs/pkgs" "$stage" \
    "$keys"

cp "$bin/slopinit" "$rootfs/init"
for file in slopctl slopbox slopsh sloppkg; do
    cp "$bin/$file" "$rootfs/bin/$file"
done
cp tests/sloppkg/qemu-test.sl "$rootfs/bin/sloppkg-qemu-test"
for command in cat chmod cp echo grep ls mkdir printf rm; do
    ln -s slopbox "$rootfs/bin/$command"
done
cp -a config/slop/services-pkg/available config/slop/services-pkg/enabled \
    "$rootfs/etc/slop/services/"
cp tests/sloppkg/keys/test.pub "$rootfs/etc/slop/pkg/keys/test.pub"
cp tests/sloppkg/keys/test.sec "$keys/test.sec"
chmod 0600 "$keys/test.sec"
# /etc exists before any package, so removal must keep it.
printf 'repo = main file:///srv/repo1\n' >"$rootfs/etc/slop/pkg/repos.conf"

# Staging trees: modes are set explicitly so the packages do not depend on the umask.
mkstage() {
    dir=$stage/$1
    mkdir -p "$dir"
}
mkstage hellodata
mkdir -p "$stage/hellodata/opt/hello/share"
printf 'greeting from hellodata\n' >"$stage/hellodata/opt/hello/share/greeting"
for version in 1.0 2.0; do
    dir=$stage/hello-$version
    mkdir -p "$dir/opt/hello/bin" "$dir/etc"
    cp "$bin/slophello" "$dir/opt/hello/bin/hello"
    printf 'greeting = hello %s\n' "${version%%.*}" >"$dir/etc/hello.conf"
done
mkdir -p "$stage/hello-2.0/opt/hello/share"
printf 'new in 2.0\n' >"$stage/hello-2.0/opt/hello/share/news"
mkstage extra
printf 'extra\n' >"$stage/extra/extra-file"
find "$stage" -type d -exec chmod 0755 {} +
find "$stage" -type f -exec chmod 0644 {} +
chmod 0755 "$stage/hello-1.0/opt/hello/bin/hello" "$stage/hello-2.0/opt/hello/bin/hello"

printf 'name = hellodata\nversion = 1.0\narch = noarch\nsummary = Data for hello\n' \
    >"$work_dir/hellodata.spec"
for version in 1.0 2.0; do
    printf 'name = hello\nversion = %s\narch = x86_64\nsummary = Prints the boot banner\ndepends = hellodata >= 1.0\nconfig = etc/hello.conf\n' \
        "$version" >"$work_dir/hello-$version.spec"
done
printf 'name = extra\nversion = 1.0\narch = noarch\nsummary = Extra test package\n' \
    >"$work_dir/extra.spec"

slpkg() {
    $python -I scripts/slpkg.py "$@"
}
slpkg build -k "$keys/test.sec" -o "$work_dir/hellodata-1.0.slpkg" "$work_dir/hellodata.spec" \
    "$stage/hellodata"
slpkg build -k "$keys/test.sec" -o "$work_dir/hello-1.0.slpkg" "$work_dir/hello-1.0.spec" \
    "$stage/hello-1.0"
slpkg build -k "$keys/test.sec" -o "$work_dir/hello-2.0.slpkg" "$work_dir/hello-2.0.spec" \
    "$stage/hello-2.0"
slpkg build -k "$keys/test.sec" -o "$work_dir/extra-1.0.slpkg" "$work_dir/extra.spec" \
    "$stage/extra"

cp "$work_dir/hellodata-1.0.slpkg" "$work_dir/hello-1.0.slpkg" "$rootfs/srv/repo1/"
slpkg index -k "$keys/test.sec" -s 2 -o "$rootfs/srv/repo1/index.slpidx" "$rootfs/srv/repo1"
cp "$work_dir/hellodata-1.0.slpkg" "$work_dir/hello-1.0.slpkg" "$work_dir/hello-2.0.slpkg" \
    "$rootfs/srv/repo2/"
slpkg index -k "$keys/test.sec" -s 3 -o "$rootfs/srv/repo2/index.slpidx" "$rootfs/srv/repo2"
cp "$rootfs/srv/repo2/"*.slpkg "$rootfs/srv/repo3/"
slpkg index -k "$keys/test.sec" -s 4 -o "$rootfs/srv/repo3/index.slpidx" "$rootfs/srv/repo3"

# Broken inputs: one flipped bit in the index text, the last payload byte of a package,
# and an all-zero signature.
$python -I - "$rootfs/srv/repo3/index.slpidx" "$work_dir/extra-1.0.slpkg" \
    "$rootfs/pkgs/tampered.slpkg" "$rootfs/pkgs/unsigned.slpkg" <<'PY'
import sys
index, extra, tampered, unsigned = sys.argv[1:]
data = bytearray(open(index, "rb").read())
data[120] ^= 1
open(index, "wb").write(data)
data = bytearray(open(extra, "rb").read())
damaged = bytearray(data)
damaged[-1] ^= 1
open(tampered, "wb").write(damaged)
data[44:108] = bytes(64)
open(unsigned, "wb").write(data)
PY

find "$rootfs" -type d -exec chmod 0755 {} +
find "$rootfs" -type f -exec chmod 0644 {} +
chmod 1777 "$rootfs/tmp"
chmod 0755 "$rootfs/init" "$rootfs/bin/"*
find "$rootfs" -exec touch -h -d "@${SOURCE_DATE_EPOCH:-0}" {} +
$python "$root/scripts/mkcpio.py" "$rootfs" "$tmp" --device dev/console:600:5:1
mv "$tmp" "$archive"
trap - 0
