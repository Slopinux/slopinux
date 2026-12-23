# Boot test of slopsh: the SDK's test image runs it as root in a booted Slopinux (D-240). The
# host suite tests the language; this has what needs the real system: a script that the kernel
# starts, root's permissions, /etc/passwd, devices, and signals between processes.
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

# same WHAT GOT EXPECTED
same() {
    [ "$2" = "$3" ] || fail "$1: '$2' instead of '$3'"
}

same "root's home from /etc/passwd" ~root /root
same "the user" "$(id -u)" 0
mkdir -p /tmp/work
cd /tmp/work
same "cd" "$PWD" /tmp/work

# The kernel reads the #! line, and only exported variables reach the script.
cat >script <<'END'
#!/bin/slopsh -eu
# slopsh-version: 1
printf '%s|%s|%s|' "$#" "$1" "${hidden:-unset}"
case $- in *e*u*) printf 'eu|' ;; esac
printf '%s' "$SHOWN"
exit 19
END
chmod 755 script
hidden=1
export SHOWN=yes
status=0
output=$(./script "two words") || status=$?
same "a script with #!" "$status:$output" "19:1|two words|unset|eu|yes"
status=0
/etc/passwd 2>/dev/null || status=$?
same "a file that is not executable" "$status" 126

# Programs found in PATH, joined by pipes and files.
printf 'one\ntwo\n' | grep -F two >out
printf 'three\n' >>out
same "pipe and append" "$(cat <out)" "two
three"
same "glob" "$(printf '%s|' /bin/sl*box /dev/con*le)" "/bin/slopbox|/dev/console|"
where=here
same "here-document" "$(cat <<END
$where $((6 * 7))
END
)" "here 42"

# Root may read and write a file without permissions, but not run it.
umask 077
printf x >closed
same "umask" "$(stat closed | grep -c 0600)" 1
chmod 0 closed
[ -r closed ] && [ -w closed ] || fail "root cannot read or write a mode 0 file"
[ ! -x closed ] || fail "a mode 0 file is executable"
[ -c /dev/console ] && [ ! -b /dev/console ] || fail "/dev/console is no character device"

# Signals and jobs.
sleep 1000 &
kill -TERM $!
status=0
wait $! || status=$?
same "a terminated job" "$status" 143
got=
trap 'got=usr1' USR1
kill -USR1 $$
same "a trap" "$got" usr1
same "the EXIT trap" "$(slopsh -c 'trap "printf bye" EXIT; exit 0')" bye
same "exec" "$(slopsh -c 'exec printf replaced; printf no')" replaced
