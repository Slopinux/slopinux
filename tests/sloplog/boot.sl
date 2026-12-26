# Boot test of sloplog: root reads the journal of a booted Slopinux, where sloplogd runs as the service
# `logger` and this script as the service `test`, whose lines slopinit sends to it (D-240).
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

# Wait until the command's output has the text.
shows() {
    text=$1
    shift
    tries=0
    until "$@" 2>&1 | grep -q -F "$text"; do
        tries=$((tries + 1))
        [ "$tries" -lt 30 ] || fail "$* does not show '$text': $("$@" 2>&1)"
        sleep 1
    done
}

echo "the first line"
shows "]: the first line" sloplog -u test
[ -z "$(sloplog -u no-such-service)" ] || fail "a service without records: $(sloplog -u no-such-service)"
[ -z "$(sloplog -i test)" ] || fail "a service is no ident"

sloplog -u test -f >/tmp/follow &
follower=$!
shows "the first line" cat /tmp/follow
echo "a new line"
shows "]: a new line" cat /tmp/follow
kill "$follower"
[ "$(sloplog -u test -n 1 | grep -c -F "a new line")" = 1 ] || fail "the last record: $(sloplog -n 1)"

slopctl stop logger
status=0
said=$(sloplog 2>&1) || status=$?
[ "$status" = 1 ] || fail "without sloplogd the status is $status"
case "$said" in
    "sloplog: cannot connect to /run/slop/logq.sock"*) ;;
    *) fail "without sloplogd it says '$said'" ;;
esac
slopctl start logger
shows "the first line" sloplog -u test
