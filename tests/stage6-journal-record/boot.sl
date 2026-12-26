# Boot test of stage6-journal-record: root starts it in a booted Slopinux, where sloplogd runs
# (D-265). sloplogd writes what it accepts to its journal, where the service is directly before
# the message.
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

journal=/var/log/slop/journal.log

# The unit of sloplogd was started, but maybe its socket is not there yet.
tries=0
until said=$(stage6-journal-record journal-check "first message" 2>&1); do
    tries=$((tries + 1))
    [ "$tries" -lt 30 ] || fail "$said"
    sleep 1
done
[ "$said" = "recorded journal-check: first message" ] || fail "it says '$said'"
stage6-journal-record journal-check "second message"

tries=0
until grep -q -F "journal-checksecond message" "$journal"; do
    tries=$((tries + 1))
    [ "$tries" -lt 30 ] || fail "sloplogd did not write the second message"
    sleep 1
done
grep -q -F "journal-checkfirst message" "$journal" || fail "sloplogd did not write the first message"
