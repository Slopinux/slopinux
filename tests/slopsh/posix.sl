#!/bin/slopsh -eu
# slopsh-version: 1
# The POSIX features of Stage 5 #13, run in QEMU by slopinit-selftest
# (acceptance criterion 10). Prints one line; any failure ends the script.
set -o pipefail
readonly LABEL=posix
out=""
add() { out="$out$1|"; }

set -- one "two words" three
shift
add "$#:$1"
eval 'add "eval:$2"'
add "$(GREETING=prefix env | grep GREETING=)"
add "${unset_var:-default}:${#LABEL}"
: "${assigned:=set-once}"
add "$assigned"
file=/archive/name.tar.gz
add "${file##*/}:${file%%.*}"
add "$(( (6 * 7) % 40 + ${#out} * 0 ))"
add "$(HOME=/home/slop; printf '%s' ~/bin)"
command -v cd >/dev/null && add "command"
umask 027
add "$(umask)"
tmp=${TMPDIR:-/tmp}
printf 'first second rest of line\n' >"$tmp/slopsh-posix-read"
read -r first second rest <"$tmp/slopsh-posix-read"
add "$first+$rest"
while getopts ab: option -a -b value; do add "$option${OPTARG:-}"; done
. "$tmp/slopsh-posix-dot" 2>/dev/null || add "dot-missing"
printf 'add dot\n' >"$tmp/slopsh-posix-dot"
. "$tmp/slopsh-posix-dot"
case $- in *e*u*) add "set-eu" ;; esac
exec printf '%s\n' "$out"
