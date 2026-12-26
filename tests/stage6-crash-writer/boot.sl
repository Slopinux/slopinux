# Boot test of stage6-crash-writer: in a booted Slopinux root starts it, kills it while it writes
# and checks what it left (D-265). The root filesystem here is in memory, so this is no power cut.
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

stage6-crash-writer write /tmp/crash boot >/tmp/said &
writer=$!
tries=0
until grep -q -F "crash-writer: boot durable 160" /tmp/said; do
    tries=$((tries + 1))
    [ "$tries" -lt 30 ] || fail "it does not write: $(head -n 5 /tmp/said)"
    sleep 1
done
kill -9 "$writer" || fail "it ended by itself: $(tail -n 5 /tmp/said)"
wait "$writer" || true
said=$(stage6-crash-writer verify /tmp/crash boot) || fail "$said"

# A log that lost everything must be noticed.
: >/tmp/crash/boot.log
if said=$(stage6-crash-writer verify /tmp/crash boot); then
    fail "an empty log passes: $said"
fi
case "$said" in
    *"FAIL: state "*) ;;
    *) fail "an empty log: $said" ;;
esac
