#!/bin/sh
# Exercise both incremental transitions, comparing each payload against the
# slophello recipe compiled with the tools and library in the prepared package, and with
# slophello of the slopcc build, which has another set of rules.
set -eu
build=$1
# PYTHON may include options. Split once without globbing or evaluating shell code.
set -f
set -- ${PYTHON:-python3}
packages=$build/slopcc-packages/packages
cc=$packages/slopcc/payload
work=$(mktemp -d "$build/recipe-check.XXXXXX")
trap 'rm -rf "$work"' EXIT

for opt in "" -O1 ""; do
    make --no-print-directory BUILD="$build" SLOPB_OPT="$opt" slopcc-packages
    "$cc/bin/slopcc" -c -I"$cc/include" -o "$work/slophello.o" slophello/slophello.c
    "$cc/bin/slopld" -static -Map="$work/hello.map" -o "$work/slophello" "$work/slophello.o" \
        "$cc/lib/start.o" "$cc/lib/libsloplibc.a"
    "$@" scripts/elf-audit.py --map "$work/hello.map" "$work/slophello"
    cmp "$work/slophello" "$packages/slophello/payload/bin/slophello" || {
        echo "slopcc-packages: recipe mismatch after SLOPB_OPT=$opt" >&2
        exit 1
    }
    cmp "$build/slop/bin/slophello" "$packages/slophello/payload/bin/slophello" || {
        echo "slopcc-packages: slophello is not the slopcc build's" >&2
        exit 1
    }
done
echo "slopcc-packages: PASS (recipe matches default, -O1, default)"
