# Boot test of slopnet: the SDK's test image runs it as root in a booted Slopinux (D-240), without
# a driver for a network card. It has what the host suite may not do: root changes lo, its
# addresses and routes, and /etc/resolv.conf. run-test-slopnet tests a real interface.
set -eu

fail() {
    echo "boot.sl: $*"
    exit 1
}

contains() {
    case "$2" in
        *"$3"*) ;;
        *) fail "$1 does not say '$3': $2" ;;
    esac
}

# lacks TEXT ARGUMENT...: slopnet succeeds and does not say TEXT.
lacks() {
    text=$1
    shift
    said=$(slopnet "$@") || fail "slopnet $* fails: $said"
    case "$said" in
        *"$text"*) fail "slopnet $* still says '$text': $said" ;;
    esac
}

# refused STATUS TEXT ARGUMENT...: slopnet exits with STATUS and says TEXT.
refused() {
    want=$1
    text=$2
    shift 2
    status=0
    said=$(slopnet "$@" 2>&1) || status=$?
    [ "$status" -eq "$want" ] || fail "slopnet $*: status $status, not $want: $said"
    contains "slopnet $*" "$said" "$text"
}

# Nothing has configured the network yet.
contains link "$(slopnet link show lo)" "state=down"
lacks "inet 127.0.0.1/8" addr show lo
routes=$(slopnet route) || fail "slopnet route fails without routes"
[ -z "$routes" ] || fail "there are routes before slopnet up: $routes"
refused 1 " 0 received" ping -c 1 -W 1 127.0.0.1
refused 1 "result=problem missing=link,address,default-route,nameserver" check

# Without configuration files, up starts lo only and writes no resolv.conf.
slopnet up
contains link "$(slopnet link show lo)" "state=up"
contains addr "$(slopnet addr show lo)" "lo inet 127.0.0.1/8 scope=host"
[ ! -e /etc/resolv.conf ] || fail "up without nameservers wrote /etc/resolv.conf"
contains ping "$(slopnet ping -c 1 127.0.0.1)" "127.0.0.1: 1 sent, 1 received"
refused 1 "Connection refused" connect 127.0.0.1 9
slopnet link set lo down
refused 1 " 0 received" ping -c 1 -W 1 127.0.0.1
slopnet link set lo up

# Addresses and routes on lo.
slopnet addr add 10.9.0.1/24 dev lo
contains addr "$(slopnet addr show lo)" "lo inet 10.9.0.1/24 scope=global"
contains ping "$(slopnet ping -c 1 10.9.0.1)" "1 received"
refused 1 "File exists" addr add 10.9.0.1/24 dev lo
slopnet route add 192.0.2.0/24 dev lo metric 7
contains route "$(slopnet route)" "inet 192.0.2.0/24 dev=lo proto=static scope=link metric=7"
refused 1 "File exists" route add 192.0.2.0/24 dev lo metric 7
slopnet route del 192.0.2.0/24 dev lo metric 7
lacks 192.0.2.0 route
refused 1 "No such process" route del 192.0.2.0/24 dev lo metric 7
slopnet addr del 10.9.0.1/24 dev lo
lacks 10.9.0.1 addr show lo
refused 1 "Cannot assign requested address" addr del 10.9.0.1/24 dev lo

# The configuration files. One bad file, and nothing changes; root refuses files that others
# control.
conf=/etc/slop/slopnet
mkdir -p "$conf"
printf 'address = 10.9.1.1/24\nnameserver = 192.0.2.53\n' >"$conf/lo.conf"
printf 'address = 10.9.2.1\n' >"$conf/none0.conf"
refused 1 "$conf/none0.conf:1: 10.9.2.1: expected ADDRESS/LENGTH" up
lacks 10.9.1.1 addr show lo
[ ! -e /etc/resolv.conf ] || fail "up with a bad file wrote /etc/resolv.conf"
rm "$conf/none0.conf"
chmod 664 "$conf/lo.conf"
refused 1 "refusing a file not owned by root or writable by others" up
chmod 644 "$conf/lo.conf"
chown 1000:0 "$conf/lo.conf"
refused 1 "refusing a file not owned by root or writable by others" up
chown 0:0 "$conf/lo.conf"
plan=$(slopnet up -n)
[ "$plan" = "link lo up
link lo up
addr add 10.9.1.1/24 dev lo
nameserver 192.0.2.53" ] || fail "up -n prints another plan: $plan"
lacks 10.9.1.1 addr show lo
(umask 077; slopnet up)
slopnet up || fail "up does not accept what it has already configured"
contains addr "$(slopnet addr show lo)" "lo inet 10.9.1.1/24 scope=global"
contains resolv.conf "$(cat /etc/resolv.conf)" "nameserver 192.0.2.53"
contains resolv.conf "$(stat /etc/resolv.conf)" "Mode: (0644)"
refused 1 "nameservers=1 result=problem" check

# Interfaces that are not there, or not for DHCP.
printf 'method = dhcp\n' >"$conf/none0.conf"
refused 1 "none0: no such interface" up
refused 1 "none0: no such interface" dhcp
refused 1 "none0: no such interface" link set none0 up
refused 2 "usage: slopnet link" link set lo sideways
slopnet link set lo down
refused 1 " 0 received" ping -c 1 -W 1 127.0.0.1

# Names without a DNS server.
printf '127.0.0.1 here.test\n' >/etc/hosts
contains lookup "$(slopnet lookup here.test)" "here.test inet 127.0.0.1"
: >/etc/resolv.conf
refused 1 "no nameservers configured" lookup a.test
