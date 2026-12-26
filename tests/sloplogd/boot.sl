# Boot test of sloplogd: in a booted Slopinux slopinit starts it as the service `logger` and sends it
# what services print (D-240). It has what the host suite cannot do: the real places and root. In the
# journal the name of a service is directly before its message.
set -eu

journal=/var/log/slop/journal.log

fail() {
    echo "boot.sl: $*"
    exit 1
}

mode() {
    stat "$1" | grep -F "Mode: ($2)" >/dev/null || fail "$1: $(stat "$1")"
}

# This script is the service `test`: slopinit sends sloplogd what it prints.
recorded() {
    tries=0
    until grep -q -F "test$1" "$journal"; do
        tries=$((tries + 1))
        [ "$tries" -lt 30 ] || fail "'$1' is not in the journal"
        sleep 1
    done
}

echo "the first line"
recorded "the first line"
mode /var/log/slop 0700
mode "$journal" 0600
mode /run/slop/log.sock 0600
mode /run/slop/logq.sock 0600
mode /dev/log 0666

slopctl restart logger
echo "after a restart"
recorded "after a restart"

# What a power cut may leave: a record that was not written to its end.
slopctl stop logger
printf 'SLOPJNL1torn' >>"$journal"
slopctl start logger
echo "after a torn record"
recorded "after a torn record"
if grep -q -F SLOPJNL1torn "$journal"; then
    fail "the torn record is still there"
fi
recorded "the first line"
