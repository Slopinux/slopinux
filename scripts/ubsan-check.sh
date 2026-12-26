#!/bin/sh
# Check that UBSan builds are what their names say.
#
# usage: ubsan-check.sh WORK FILE...
#
# Every FILE must contain trap instructions. A program, which is every FILE but NAME.a, must
# also have no symbol of a sanitizer runtime, and its linker map FILE.map must name a UBSan
# sloplibc and no library without UBSan. WORK is a directory for temporary files. Each problem
# is one line on stderr; the status is 1 if there is any.
#
# ubsan-trap-test.sh runs this for the programs of the Slopinux repository, and component.mk
# for those of a component in its own repository (D-249).
set -u

if [ $# -lt 2 ]; then
    echo "usage: $0 WORK FILE..." >&2
    exit 2
fi
work=$1
shift
mkdir -p "$work" || exit 1
failures=0

fail() {
    echo "$*" >&2
    failures=$((failures + 1))
}

# -fsanitize-trap=all must leave ud2 instructions and no call into a sanitizer runtime. The
# ELF audit already rejects unresolved and foreign symbols; this names the specific failure.
# The status of objdump and nm is checked, so a failure of theirs cannot pass as "nothing".
check_traps() {
    if ! objdump -d "$1" >"$work/objdump.txt"; then
        fail "objdump cannot disassemble $1"
    elif ! grep -q 'ud2' "$work/objdump.txt"; then
        fail "$1 contains no trap instructions; is it instrumented?"
    fi
}

check_program() {
    if ! nm "$1" >"$work/nm.txt"; then
        fail "nm cannot read $1"
    elif [ ! -s "$work/nm.txt" ]; then
        fail "nm listed no symbols for $1"
    elif grep -qi 'ubsan\|sanitizer' "$work/nm.txt"; then
        fail "$1 contains sanitizer runtime symbols"
    fi
    if [ ! -f "$1.map" ]; then
        fail "$1 has no linker map"
        return
    fi
    if ! grep -qE '^LOAD .*/libsloplibc-ubsan(-debug)?\.a$' "$1.map"; then
        fail "$1 was not linked against a UBSan sloplibc"
    fi
    if grep -qE '^LOAD .*/libsloplibc(-debug)?\.a$' "$1.map"; then
        fail "$1 was linked against an uninstrumented sloplibc"
    fi
    if grep -qE '^LOAD .*/libslopcrypto\.a$' "$1.map"; then
        fail "$1 was linked against an uninstrumented slopcrypto"
    fi
    if grep -qE '^LOAD .*/libslopauth\.a$' "$1.map"; then
        fail "$1 was linked against an uninstrumented slopauth"
    fi
}

for file; do
    if [ ! -f "$file" ]; then
        fail "$file is missing"
        continue
    fi
    check_traps "$file"
    case "$file" in
        *.a) ;;
        *) check_program "$file" ;;
    esac
done
[ "$failures" -eq 0 ]
