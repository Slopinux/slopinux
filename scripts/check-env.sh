#!/bin/sh
# Verify that the build host provides the tools Slopinux needs (ROADMAP Stage 0 #3).
#
# Checks only presence: every tool that the current stage requires must be on PATH.
# A missing required tool is named and the script exits non-zero. Optional tools are
# reported with their status but never fail the check. Versions are printed so that
# docs/DEPENDENCIES.md can record real values (Stage 0 #2).
#
# Usage: scripts/check-env.sh [--no-optional]
#
# CC and PYTHON are honored so that `make check CC=… PYTHON=…` checks the same tools
# the build and tests will use.

set -u

CC=${CC:-gcc}
PYTHON=${PYTHON:-python3}
show_optional=1
for arg in "$@"; do
    case "$arg" in
        --no-optional) show_optional=0 ;;
        -h|--help)
            echo "usage: $0 [--no-optional]"
            exit 0
            ;;
        *)
            echo "$0: unknown argument: $arg" >&2
            exit 2
            ;;
    esac
done

missing=""
found=0

version_of() {
    # Print the first line of --version for tools that support it and do not hang.
    case "$1" in
        ld) ld --version 2>/dev/null | head -n 1 ;;
        *)  "$1" --version 2>/dev/null | head -n 1 ;;
    esac
}

report() {
    # report <command> <required: yes|no> <note>
    cmd="$1"; required="$2"; note="$3"
    path=$(command -v "$cmd" 2>/dev/null)
    if [ -n "$path" ]; then
        printf '  %-22s %s\n' "$cmd" "$(version_of "$cmd")"
        found=$((found + 1))
        return 0
    fi
    if [ "$required" = yes ]; then
        printf '  %-22s MISSING%s\n' "$cmd" "${note:+ ($note)}" >&2
        missing="$missing $cmd"
        return 1
    fi
    printf '  %-22s not found%s\n' "$cmd" "${note:+ ($note)}"
    return 1
}

check_static_libc() {
    # The audit self-test builds a known-bad static host binary, which needs libc.a.
    libc_a=$("$CC" -static -print-file-name=libc.a 2>/dev/null)
    if [ -n "$libc_a" ] && [ "$libc_a" != "libc.a" ] && [ -f "$libc_a" ]; then
        printf '  %-22s %s\n' "static libc.a" "$libc_a"
        found=$((found + 1))
        return 0
    fi
    printf '  %-22s MISSING (needed by the audit self-test)\n' "static libc.a" >&2
    missing="$missing static-libc.a"
    return 1
}

echo "Slopinux build environment check (host: $(uname -srm))"
echo
echo "Required:"
report "$CC"    yes "C compiler"      || true
report ld       yes "linker"          || true
report make     yes "build driver"    || true
report "$PYTHON" yes "build scripts"  || true
report readelf  yes "ELF audit"       || true
report objdump  yes "ELF audit"       || true
report nm       yes "ELF audit"       || true
report git      yes "version control" || true
check_static_libc                     || true

if [ "$show_optional" = 1 ]; then
    echo
    echo "Optional (needed from a later stage or for debugging):"
    report qemu-system-x86_64 no "Stage 1 boot tests"   || true
    report cpio    no "Stage 1 initramfs"               || true
    report rustc   no "first Rust component"            || true
    report cargo   no "first Rust component"            || true
    report gdb     no "debugging"                       || true
    report strace  no "debugging"                       || true
    report cppcheck no "static analysis"                || true
fi

echo
if [ -n "$missing" ]; then
    echo "check-env: FAIL - missing required tool(s):$missing" >&2
    exit 1
fi

echo "check-env: OK ($found tools found)"
exit 0
