# Boot test of slopinit: this build is PID 1 of a booted Slopinux, and this script its service `test`
# (D-240). The units below are written here; slopctl, slopsh and slopbox are the SDK's.
set -eu

units=/etc/slop/services/available

fail() {
    echo "boot.sl: $*"
    exit 1
}

# Wait until the file has the lines.
has() {
    tries=0
    until [ "$(cat "$1" 2>/dev/null)" = "$2" ]; do
        tries=$((tries + 1))
        [ "$tries" -lt 30 ] || fail "$1 has '$(cat "$1" 2>&1)' and not '$2'"
        sleep 1
    done
}

# Wait until the unit has the state.
state() {
    tries=0
    until slopctl status "$1" | grep -q -F "state=$2"; do
        tries=$((tries + 1))
        [ "$tries" -lt 30 ] || fail "$1 is not $2: $(slopctl status "$1")"
        sleep 1
    done
}

[ "$(cat /proc/1/comm)" = init ] || fail "PID 1 is $(cat /proc/1/comm)"
for place in /proc /sys /dev /run /tmp; do
    grep -q -F " $place " /proc/mounts || fail "$place is not mounted"
done

cat >"$units/now-unit.conf" <<'END'
description = Disabled service for the slopctl enable --now test
exec = /bin/sleep
arg = 3600
type = simple
restart = no
stop_timeout = 1
console = no
END
cat >"$units/ready.conf" <<'END'
description = Says that it is ready
exec = /bin/slopinit-control-test
arg = ready
type = notify
ready_timeout = 20
restart = no
stop_timeout = 1
END
cat >"$units/silent.conf" <<'END'
description = Never says that it is ready
exec = /bin/sleep
arg = 3600
type = notify
ready_timeout = 1
restart = no
stop_timeout = 1
END
cat >"$units/again.conf" <<'END'
description = Fails, and is started again
exec = /bin/slopsh
arg = /tmp/again.sl
type = simple
restart = on-failure
restart_delay = 1
END
cat >"$units/first.conf" <<'END'
description = What the next one needs
exec = /bin/slopsh
arg = /tmp/first.sl
type = oneshot
restart = no
END
cat >"$units/second.conf" <<'END'
description = Needs the one before
exec = /bin/slopsh
arg = /tmp/second.sl
type = oneshot
restart = no
requires = first
after = first
END
echo 'echo run >>/tmp/again; [ "$(grep -c run /tmp/again)" -ge 3 ]' >/tmp/again.sl
echo 'echo first >>/tmp/order' >/tmp/first.sl
echo 'echo second >>/tmp/order' >/tmp/second.sl
slopctl reload >/tmp/reload || fail "reload: $(cat /tmp/reload)"

slopinit-control-test || fail "a kept request"

slopctl start ready
state ready running
if slopctl start silent; then
    fail "a unit that never says that it is ready was started"
fi
state silent failed

slopctl start again || true
has /tmp/again "run
run
run"
state again exited

slopctl start second
has /tmp/order "first
second"

# What slopinit starts gets its signals: sleep ends with SIGTERM.
slopctl start now-unit
pid=$(slopctl status now-unit | grep -F pid= | cut -d = -f 2)
[ -d "/proc/$pid" ] || fail "now-unit has no process $pid"
slopctl stop now-unit
state now-unit stopped
[ ! -d "/proc/$pid" ] || fail "the process $pid of now-unit is still there"
