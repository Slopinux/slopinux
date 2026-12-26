# Boot test of slopctl: root controls the services of a booted Slopinux, where the SDK's slopinit is
# PID 1 and this script its service `test` (D-240).
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

# The unit's line in slopctl list, without the process and the description.
unit() {
    slopctl list | grep -F "$1	" | cut -f 1-3
}

is() {
    [ "$(unit example)" = "example	$1	$2" ] || fail "'$(unit example)' and not $1, $2"
}

unit test | grep -q -F running || fail "this service does not run: $(slopctl list)"
cat >/etc/slop/services/available/example.conf <<'END'
description = A service for this test
exec = /bin/sleep
arg = 3600
type = simple
restart = no
stop_timeout = 1
END
slopctl reload >/tmp/reload
is stopped disabled

slopctl start example
is running disabled
pid=$(slopctl status example | grep -F pid= | cut -d = -f 2)
[ "$(cat "/proc/$pid/comm")" = sleep ] || fail "the process $pid is $(cat "/proc/$pid/comm")"
slopctl restart example
[ "$(slopctl status example | grep -F pid=)" != "pid=$pid" ] || fail "restart keeps the process $pid"
slopctl enable example
is running enabled
[ "$(slopctl reload example)" = "example	unchanged" ] || fail "reload example"
slopctl stop example
is stopped enabled
slopctl disable example
is stopped disabled
slopctl enable --now example
is running enabled

status=0
said=$(slopctl start no-such-service 2>&1) || status=$?
[ "$status $said" = "1 slopctl: unknown service" ] || fail "an unknown service: $status '$said'"
# boot-test-result ends the boot with slopctl poweroff.
