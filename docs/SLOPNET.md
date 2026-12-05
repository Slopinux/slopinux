# slopnet reference

`slopnet` configures and checks the network (Stage 9). It is one static binary,
`/bin/slopnet`, with subcommands. It talks to the kernel over rtnetlink and uses no
external library. Sources: `slopnet/`. Decisions: D-050–D-055.

Every subcommand exits **0** on success, **1** on failure (the reason goes to stderr as
`slopnet: ...`) and **2** on a usage error (the usage line goes to stderr).
`slopnet`, `slopnet --help` and an unknown command list the subcommands.

## Commands and output formats

Output is one record per line, `key=value` fields after fixed leading words, so scripts
can match it with fixed strings (slopbox `grep -F`).

### `slopnet link [show [IFACE]]` / `slopnet link set IFACE up|down`

```
NAME index=N state=up|down carrier=yes|no mtu=N mac=XX:XX:XX:XX:XX:XX flags=F,F,...
```

An interface without a hardware address prints `mac=none`.

### `slopnet addr [show [IFACE]]` / `slopnet addr add|del ADDR/LEN dev IFACE`

```
IFACE inet|inet6 ADDR/LEN scope=global|link|host|site|N
```

### `slopnet route [show]` / `slopnet route add|del DEST [via GATEWAY] [dev IFACE] [metric N]`

```
inet|inet6 DEST [via=GATEWAY] dev=IFACE proto=P scope=S [src=ADDR] [metric=N]
```

Only unicast routes of the main table are listed. `DEST` is `default` or
`ADDR/LEN`. `proto` is `kernel`, `boot`, `static`, `dhcp`, `ra` or a number. Routes
added with `route add` have `proto=static`. `slopnet up` routes also have
`proto=static`. Routes from `slopnet dhcp` have `proto=dhcp`.

### `slopnet up [-n] [-d DIR]`

This command applies the boot configuration (see below). It brings `lo` up, then each
configured interface with its addresses and default routes, and writes
`/etc/resolv.conf` if any nameserver is configured. An address or route that already
exists counts as done, so running it twice is harmless. It prints nothing on success.
`-n` checks the files and prints the plan instead of applying it:

```
link lo up
link IFACE up
addr add ADDR/LEN dev IFACE
route add default via GATEWAY dev IFACE
dhcp IFACE
nameserver ADDR
```

`-d DIR` reads another directory instead of `/etc/slop/slopnet`. The directory is used
by tests.

### `slopnet ping [-c COUNT] [-W SECONDS] HOST`

This sends ICMP or ICMPv6 echo requests, one per second (COUNT defaults to 3, at most
1000). It waits up to `-W` seconds (default 2, at most 60) for each reply.

```
reply from ADDR: seq=N time=T.TTT ms
no reply from ADDR: seq=N
ADDR: S sent, R received
```

It uses an unprivileged ping socket when `net.ipv4.ping_group_range` allows it.
Otherwise it uses a raw socket, which needs CAP_NET_RAW. It exits 0 if any reply
arrived and 1 if none did.

### `slopnet connect [-W SECONDS] HOST PORT`

This opens a TCP connection, with a `-W` timeout (default 5 s, at most 60). It writes
`slopnet: connected to ADDR port PORT` to stderr. Then it copies what the server sends
to stdout until end of stream, 4 KiB, or no data for the timeout. It exits 0 if the
connection was made.

### `slopnet lookup [-4|-6] [-c RESOLV_CONF] [-H HOSTS] [-p PORT] NAME`

```
NAME cname CANONICAL        (only when DNS followed a CNAME)
NAME inet ADDR
NAME inet6 ADDR
```

A numeric NAME is printed back unchanged. The hosts file is searched first. If it has
any address for NAME, DNS is not asked. Addresses from DNS are listed IPv4 first. A
NAME that is not a valid host name is a usage error (exit 2). If nothing is found the
command exits 1 and gives the reason: no such name, no address of that family, the
nameservers failed, no reply, a malformed reply, or no nameservers. `ping` and
`connect` resolve HOST the same way, using the first address.

### `slopnet check [-c RESOLV_CONF]`

```
links=UP/ALL addresses=N default=FAMILIES nameservers=N result=ok|problem [missing=WHAT,...]
```

- `UP/ALL` counts interfaces other than `lo`. UP counts those that are up with a
  carrier.
- `addresses` counts global and site-scope addresses.
- `default` is `inet`, `inet6`, `inet,inet6` or `none`.
- `nameservers` is the number of servers in resolv.conf.
- `missing=` names each count that is zero: `link`, `address`, `default-route` or
  `nameserver`.

The command exits 0 for `ok` and 1 for `problem`.

### `slopnet dhcp [IFACE]`

This command keeps an IPv4 lease on IFACE. IFACE defaults to the one interface whose
file says `method = dhcp`. It runs until it is stopped: the image runs it as a
`simple` service with `restart = always`. It prints one line per change:

```
slopnet dhcp: IFACE: bound ADDR/LEN [via ROUTER] lease SECONDS|infinite
slopnet dhcp: IFACE: lease of ADDR ended; address removed
```

## Files

### `/etc/slop/slopnet/IFACE.conf`

There is one file per interface, in the SSI `key = value` format with `#` comments:

| Key | Value | Notes |
|---|---|---|
| `method` | `static` (default) or `dhcp` | `dhcp` takes no `address` or `gateway` |
| `address` | `ADDR/LEN`, IPv4 or IPv6 | repeatable (up to 8) |
| `gateway` | `ADDR` | at most one per address family; becomes the default route |
| `nameserver` | `ADDR` | repeatable; at most 3 in all files together |

Every file is read and checked before anything changes, so one bad line changes
nothing. slopnet refuses a symbolic link, a file that is not a regular file, a file
larger than 8 KiB and a file containing a NUL byte. Run as root, it also refuses a
file not owned by root or writable by group or others. Example (the QEMU test
image):

```
address = 10.0.2.15/24
gateway = 10.0.2.2
address = fec0::15/64
gateway = fec0::2
nameserver = 10.0.2.3
```

### `/etc/resolv.conf`

`nameserver ADDR` (the first 3 are used) and `options timeout:N` (1–30 s, default 5)
and `attempts:N` (1–5, default 2) are read. `search`, `domain`, `sortlist` and other
options are ignored. `slopnet up` and `slopnet dhcp` replace the file with their
nameservers. They write `/etc/resolv.conf.slopnet` (mode 0644) and rename it into
place, so a reader never sees a half-written file.

### `/etc/hosts`

The format is `ADDR NAME [ALIAS...]` lines with `#` comments. Names match without
regard to ASCII case or a final dot.

## Behaviour

**Resolver.** Queries go over UDP to each nameserver in turn, for `attempts` rounds.
Each query has its own connected socket, a random 16-bit ID from `getrandom`, and the
`timeout` limit. A reply from another address or port is dropped by the kernel. A
reply is also ignored if its ID or question does not match. A truncated reply (TC)
is asked again over TCP. Replies are parsed as untrusted data, under these rules:

- compression pointers must point backwards;
- names are at most 255 bytes;
- CNAME chains are at most 8 long;
- at most 8 addresses are returned.

There are no search domains, no cache, no EDNS and no DNSSEC.

**DHCP client** (RFC 2131/2132). It moves through these states: INIT → SELECTING →
REQUESTING → BOUND → RENEWING (at T1) → REBINDING (at T2) → INIT when the lease ends.

- **Timers.** Retransmissions wait 4 s, doubling up to 64 s, with no random jitter.
  REQUEST gives up after 4 tries.
- **Renewing.** While renewing or rebinding, a request is repeated after half the time
  left, but at least 60 s.
- **NAK.** A NAK restarts the client after 4 s. The address is removed first if one
  was applied.
- **T1 and T2.** They default to 0.5 and 0.875 of the lease. The server's values are
  used only if they are in order.
- **Offers.** The first usable offer wins. An offer is refused if it has no server ID,
  no lease time, a zero-length prefix, or an address that is not usable unicast.
- **No subnet mask.** The address class decides the prefix.

Not supported: option overload, relays, INIT-REBOOT, DHCPINFORM, DECLINE (no
address-conflict probe), more than one router, DHCPv6 and IPv6 autoconfiguration
beyond the kernel's own.

## Tests

- `make slopnet-test`: host suite for every subcommand's success, usage-error and
  failure paths. Lookups run against a scripted DNS server on loopback
  (`tests/slopnet/dnsserver.py`).
- `make slopnet-unit`: hand-made DNS, netlink and DHCP cases. These include malformed
  replies and the DHCP client run against a simulated clock and server.
- `make slopnet-fuzz`: 12,000 generated inputs per parser. The test binary is built
  with UBSan traps.
- `make run-test-slopnet` and `make run-test-slopnet-dhcp`: QEMU boots with a virtio
  card on QEMU user networking, configured statically or by DHCP. See
  [TESTING.md](TESTING.md).
