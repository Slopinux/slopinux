#!/bin/sh
# Runs a command under QEMU's user-mode emulator with the instruction-counting plugin
# (scripts/qemu-insn-count.c; 14l, docs/slopcc/README.md §18) and reports how many
# guest instructions it executed. A build-time tool.
#
#   scripts/count-insns.sh [-o FILE] COMMAND [ARG...]
#
# COMMAND's standard input, output and error pass through and the script exits with
# its status. The count goes to FILE (the number and a new-line), or else to standard
# error as "count-insns: N instructions". QEMU_USER names the emulator (default
# qemu-x86_64) and is not passed on to the guest; QEMU_INSN_COUNT the plugin (default
# build/tools/qemu-insn-count.so), BUILD the directory for the emulator's log (default
# build). The count is
# deterministic for a deterministic program run the same way: the same arguments, a
# fixed environment (env -i; the shell running this script adds PWD, SHLVL and _) and
# the same files (slopcc runs 74 instructions more when its output file exists).
# Exit status 125: the emulator or the plugin failed, or gave no count. A program the
# emulator cannot start counts 0, with the emulator's status (1).

set -u
qemu=${QEMU_USER:-qemu-x86_64}
unset QEMU_USER
build=${BUILD:-build}
plugin=${QEMU_INSN_COUNT:-$build/tools/qemu-insn-count.so}
out=

usage() {
    echo "usage: count-insns.sh [-o FILE] COMMAND [ARG...]" >&2
    exit 125
}

if [ "${1:-}" = "-o" ]; then
    [ $# -ge 2 ] || usage
    out=$2
    shift 2
fi
[ $# -ge 1 ] || usage
[ -f "$plugin" ] || { echo "count-insns: no plugin at $plugin (make qemu-insn-count)" >&2; exit 125; }
case $plugin in
    /*) ;;
    *) plugin=$PWD/$plugin ;;
esac
mkdir -p "$build/tmp" || exit 125
log=$(mktemp "$build/tmp/count-insns.XXXXXX") || exit 125

"$qemu" -plugin "$plugin" -d plugin -D "$log" "$@"
rc=$?
count=$(sed -n 's/^insns: \([0-9][0-9]*\)$/\1/p' "$log")
lines=$(grep -c '^insns: ' "$log")
if [ "$lines" != 1 ] || [ -z "$count" ]; then
    echo "count-insns: no single count from the plugin (status $rc); log:" >&2
    sed 's/^/    /' "$log" >&2
    rm -f "$log"
    exit 125
fi
rm -f "$log"
if [ -n "$out" ]; then
    echo "$count" >"$out" || exit 125
else
    echo "count-insns: $count instructions" >&2
fi
exit "$rc"
