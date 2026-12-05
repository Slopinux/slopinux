#!/bin/sh
# Verify that the build host provides the tools Slopinux needs (ROADMAP Stage 0 #3).
#
# Checks presence, plus the static C runtime files that the audit self-test needs.
# Every tool that the current stage requires must be available. A missing required tool
# is named and the script exits non-zero. Optional tools are reported with their status
# but never fail the check. Versions are printed so that docs/DEPENDENCIES.md can record
# real values (Stage 0 #2).
#
# Usage: scripts/check-env.sh [--no-optional]
#
# CC and PYTHON are honored (including arguments such as CC="ccache gcc") so that
# `make check CC=… PYTHON=…` checks the same tools the build and tests will use.

set -u

CC=${CC-gcc}
PYTHON=${PYTHON-python3}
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
    # $1 is a command line and is deliberately word-split: CC may be "ccache gcc".
    case "$1" in
        mke2fs|mke2fs\ *) mke2fs -V 2>&1 | head -n 1 ;;
        # shellcheck disable=SC2086
        *) $1 --version 2>/dev/null | head -n 1 ;;
    esac
}

report() {
    # report <command line> <required: yes|no> <note>
    cmdline="$1"; required="$2"; note="$3"
    cmd=${cmdline%%[[:space:]]*}
    path=$(command -v "$cmd" 2>/dev/null)
    if [ -n "$path" ]; then
        printf '  %-22s %s\n' "$cmdline" "$(version_of "$cmdline")"
        found=$((found + 1))
        return 0
    fi
    if [ "$required" = yes ]; then
        printf '  %-22s MISSING%s\n' "$cmdline" "${note:+ ($note)}" >&2
        missing="$missing $cmdline"
        return 1
    fi
    printf '  %-22s not found%s\n' "$cmdline" "${note:+ ($note)}"
    return 1
}

check_static_file() {
    # The audit self-test builds a known-bad static host binary, which needs the host
    # static runtime files.
    file=$1
    path=$($CC -static -print-file-name="$file" 2>/dev/null)
    if [ -n "$path" ] && [ "$path" != "$file" ] && [ -f "$path" ]; then
        printf '  %-22s %s\n' "static $file" "$path"
        found=$((found + 1))
        return 0
    fi
    printf '  %-22s MISSING (needed by the audit self-test)\n' "static $file" >&2
    missing="$missing static-$file"
    return 1
}

check_group() {
    # check_group <label> <utility>...
    label=$1
    shift
    group_missing=""
    for util in "$@"; do
        command -v "$util" >/dev/null 2>&1 || group_missing="$group_missing $util"
    done
    if [ -z "$group_missing" ]; then
        printf '  %-22s %s\n' "$label" "ok"
        found=$((found + 1))
        return 0
    fi
    printf '  %-22s MISSING:%s\n' "$label" "$group_missing" >&2
    missing="$missing$group_missing"
    return 1
}

echo "Slopinux build environment check (host: $(uname -srm))"
echo
echo "Required:"
report "$CC"    yes "C compiler"      || true
report ld       yes "linker"          || true
report ar       yes "static archives" || true
report make     yes "build driver"    || true
report "$PYTHON" yes "build scripts"  || true
report readelf  yes "ELF audit"       || true
report objdump  yes "ELF audit"       || true
report nm       yes "ELF audit"       || true
report git      yes "version control" || true
report qemu-system-x86_64 yes "Stage 1 boot tests" || true
report cpio     yes "analyze-test tree copy"       || true
report mke2fs   yes "Stage 6 disk images"          || true
report fakeroot yes "Stage 6 /dev/console in disk images" || true
check_group "shell utilities" env grep timeout find sort cmp sed tee date cp chmod head realpath truncate awk mknod mkfifo sha256sum || true
check_static_file crt1.o              || true
check_static_file libgcc.a            || true
check_static_file libc.a              || true

if [ "$show_optional" = 1 ]; then
    echo
    echo "Optional (needed from a later stage or for debugging):"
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
