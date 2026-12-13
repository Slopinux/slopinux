#!/bin/sh
# Run one make target of the slopcc build (Stage 8 #14i, D-145, docs/slopcc/README.md
# §15) the way the owners' decision on "built with slopcc alone" asks (D-095 item 24,
# batch 8 answer 292.a): in an empty environment whose PATH holds only the non-compiler
# build tools, so that any call of gcc, cc, cpp, as, ld or ar (or a prefixed name) fails,
# with every command make runs recorded for tests/slopcc/slopcc_build_check.py.
#
# Usage: slopcc-build.sh DIR TARGET [VARIABLE=VALUE ...]
#   DIR     the slopcc build's own directory, an absolute path below build/; it is
#           removed and made again, so that the record covers the whole build
#   TARGET  the make target to build there
# Made in DIR: toolbin/ (symbolic links to the tools of TOOLS, the PATH of the build)
# and commands.rec (every command, NUL-terminated, in the order make ran them).
set -u

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root" || exit 1

# The only programs the build may find by name: the shell, make, Python (the ELF audit),
# readelf (used by the audit), the file utilities the recipes and build-step.sh use,
# find and sort (the Makefile's own $(shell ...) calls at parse time), and grep and tr
# (scripts/check-no-test-hooks.sh, run on the account tools as the GCC build does; 14j).
TOOLS="sh make python3 readelf mkdir rm touch sed dirname find sort grep tr"

if [ "$#" -lt 2 ]; then
    echo "usage: $0 DIR TARGET [VARIABLE=VALUE ...]" >&2
    exit 2
fi
dir=$1
target=$2
shift 2

case "$dir" in
    "$root"/build/?*) ;;
    *)
        echo "slopcc-build: DIR must be an absolute path below $root/build, got '$dir'" >&2
        exit 2
        ;;
esac
case "$dir" in
    *..*|*/./*|*/.)
        echo "slopcc-build: DIR must not contain '.' or '..' components: '$dir'" >&2
        exit 2
        ;;
esac

rm -rf "$dir" || exit 1
mkdir -p "$dir/toolbin" || exit 1
for tool in $TOOLS; do
    path=$(command -v "$tool") || {
        echo "slopcc-build: build tool '$tool' not found" >&2
        exit 1
    }
    case "$path" in
        /*) ;;
        *)
            echo "slopcc-build: '$tool' is not a program ($path)" >&2
            exit 1
            ;;
    esac
    ln -s "$path" "$dir/toolbin/$tool" || exit 1
done
: >"$dir/commands.rec" || exit 1

make_path=$(command -v make) || exit 1
exec env -i PATH="$dir/toolbin" HOME="$dir" LC_ALL=C \
    SLOPCC_BUILD_RECORD="$dir/commands.rec" \
    "$make_path" --no-print-directory -f "$root/Makefile" \
    SHELL="$root/scripts/slopcc-record.sh" "$@" "$target"
