# slopnet reference

`slopnet` configures and checks the network (Stage 9). It is one static binary,
`/bin/slopnet`, with subcommands. It talks to the kernel over rtnetlink and uses no
external library. Sources: `slopnet/`; name resolution and TCP connections come from
sloplibc (`slopresolv.h`, see [sloplibc API](#sloplibc-api-slopresolvh)). Decisions:
D-068–D-074.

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

This opens a TCP connection with sloplibc's `slop_tcp_connect`, which tries every
address of HOST in order within the `-W` timeout (default 5 s, at most 60). It writes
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
command exits 1 and gives the reason, the fixed text of `slop_resolve_text`: `no such
name`, `no address of that family`, `the nameservers failed to answer` (an error reply
or a malformed one), `no reply from the nameservers`, `no nameservers configured` or
`local error: REASON` (for example a refused file). `ping` resolves HOST the same way
and uses the first address; `connect` tries them all.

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

While a lease is applied and has option 6 (DNS servers), the command replaces
`/etc/resolv.conf` with the lease's nameservers. On lease expiry, a NAK, or exit after
SIGTERM or SIGINT (including `slopctl stop dhcp`), it removes the lease's default route
and address; if this process had replaced `/etc/resolv.conf` with the lease's
nameservers, it restores the nameservers configured in `/etc/slop/slopnet` (an empty
list if there are none). The resolver is restored before the netlink requests, so an
interrupted cleanup cannot leave the lease's nameservers behind. A later lease without
option 6 also restores the configured nameservers if this process had written the
lease's. If the configuration cannot be read while restoring, an empty list is written
rather than keeping the lease's nameservers.

## Files

### `/etc/slop/slopnet/IFACE.conf`

There is one file per interface, in the shared `key = value` format of sloplibc's
configuration parser (`slopconfig.h`, D-049): whole-line `#` comments, the first `=`
splits key and value, a `#` after it is part of the value:

| Key | Value | Notes |
|---|---|---|
| `method` | `static` (default) or `dhcp` | `dhcp` takes no `address` or `gateway` |
| `address` | `ADDR/LEN`, IPv4 or IPv6 | repeatable (up to 8) |
| `gateway` | `ADDR` | at most one per address family; becomes the default route |
| `nameserver` | `ADDR` | repeatable; at most 3 in all files together |

Every file is read and checked before anything changes, so one bad line changes
nothing. The parser's limits apply (a line of at most 4,096 bytes, a file of at most
65,535, no NUL bytes, no empty key, no line without `=`), with `path:line:` messages.
slopnet also refuses a symbolic link and a file that is not a regular file. Run as
root, it refuses a file not owned by root or writable by group or others. Example (the QEMU test
image):

```
address = 10.0.2.15/24
gateway = 10.0.2.2
address = fec0::15/64
gateway = fec0::2
nameserver = 10.0.2.3
```

### `/etc/resolv.conf`

The resolver reads it for every caller, root or not, and refuses it (a local error)
unless it is a regular file of at most 64 KiB that group and others cannot write; it
never blocks on a FIFO in its place. The system's own file may have any owner: only
root can put a file or a symlink at `/etc/resolv.conf`, and on some distributions
root points it at a file that a resolver service writes under its own account
(systemd-resolved's `stub-resolv.conf` is owned by `systemd-resolve`). A file the
caller names (`lookup -c`, `check -c`, `resolv_path`) must also be owned by root or
the calling user (D-084). The system's file is trusted wherever root's symlinks
lead; the directories on the way are not checked. Root must therefore never point
`/etc/resolv.conf` or `/etc/hosts`, directly or through further symlinks, into a
directory that ordinary users can write, such as `/tmp`: once the target is gone
(a temp cleaner, a reboot), any user could create a mode 0644 file of their own
under that name and so choose the nameservers of every process, root's included.
systemd-resolved's `/run/systemd/resolve` (owned by `systemd-resolve`, mode 0755)
is safe (D-086). A missing file means no nameservers. `nameserver ADDR` (the first 3 are used) and `options timeout:N` (1–30 s, default 5)
and `attempts:N` (1–5, default 2) are read. `search`, `domain`, `sortlist` and other
options are ignored. `slopnet up` replaces the file with its configured nameservers.
`slopnet dhcp` replaces it with a lease's nameservers while the lease has option 6;
when the lease ends, the client stops, or a later lease has no nameservers, it
restores the nameservers from `/etc/slop/slopnet` (or an empty list) if it had replaced
the file. The writer creates `/etc/resolv.conf.slopnet` with mode 0644 whatever the
umask, write it, `fsync` it, rename it into place and `fsync` `/etc`, so a reader
never sees a half-written file, the file is never writable by group or others, a
crash does not leave an empty one, and once the file is written without an error
the rename is on disk too, so a crash right after does not bring back the old one
(as far as the disk honours `fsync`). If only that last directory `fsync` fails,
the error is reported although the new file is already in place (D-086).

### `/etc/hosts`

The format is `ADDR NAME [ALIAS...]` lines with `#` comments. Names match without
regard to ASCII case or a final dot. The same file checks as for resolv.conf apply
(any owner for `/etc/hosts` itself, root or the caller for a file named with
`lookup -H` or `hosts_path`); a line over 1,024 bytes is skipped.

## Behaviour

**Resolver** (sloplibc `slop_resolve`). Queries go over UDP to each nameserver in turn, for `attempts` rounds.
Each query has its own connected socket, a random 16-bit ID from `getrandom`, and the
`timeout` limit. A reply from another address or port is dropped by the kernel. A
reply is also ignored if its ID or question does not match. A truncated reply (TC)
is asked again over TCP. Replies are parsed as untrusted data, under these rules:

- compression pointers must point backwards;
- names are at most 255 bytes;
- CNAME chains are at most 8 long;
- at most 8 addresses are returned.

There are no search domains, no cache, no EDNS and no DNSSEC. Environment variables
are not read.

**DHCP client** (RFC 2131/2132). It moves through these states: INIT → SELECTING →
REQUESTING → BOUND → RENEWING (at T1) → REBINDING (at T2) → INIT when the lease ends.

- **Timers.** Retransmissions wait 4 s, doubling up to 64 s, with no random jitter.
  REQUEST gives up after 4 tries.
- **Renewing.** While renewing or rebinding, a request is repeated after half the time
  left, but at least 60 s.
- **NAK.** A NAK restarts the client after 4 s. The address is removed first if one
  was applied.
- **Stopping.** SIGTERM and SIGINT are blocked and read through a `signalfd` in the
  poll loop (sloplibc has no asynchronous handlers). Any exit after a lease removes
  its default route and address and restores the configured nameservers if it had
  replaced `/etc/resolv.conf`.
- **T1 and T2.** They default to 0.5 and 0.875 of the lease. The server's values are
  used only if they are in order.
- **Offers.** The first usable offer wins. An offer is refused if it has no server ID,
  no lease time, a zero-length prefix, or an address that is not usable unicast.
- **No subnet mask.** The address class decides the prefix.

Not supported: option overload, relays, INIT-REBOOT, DHCPINFORM, DECLINE (no
address-conflict probe), more than one router, DHCPv6 and IPv6 autoconfiguration
beyond the kernel's own.

## sloplibc API (`slopresolv.h`)

The resolver and the TCP connect live in sloplibc so that other programs, first of
all Stage 8's `spam` (Rust, through FFI), use the same code as `slopnet` (D-074).
Both are re-entrant: no static or global state, caller-supplied buffers, nothing
allocated, no environment variables read.

```c
enum slop_resolve_status slop_resolve(const struct slop_resolve_config *config,
        const char *name, int family, int timeout_ms, struct slop_addr *addrs,
        size_t max, struct slop_resolve_result *result,
        struct slop_resolve_buffer *buffer);
const char *slop_resolve_text(enum slop_resolve_status status);
int slop_resolv_conf_read(const char *path, struct slop_resolv_conf *conf);
int slop_tcp_connect(const struct slop_resolve_config *config, const char *host,
        unsigned int port, int timeout_ms, enum slop_resolve_status *status,
        struct slop_resolve_buffer *buffer);
int slop_tcp_connect_addrs(const struct slop_addr *addrs, size_t count,
        unsigned int port, int timeout_ms);
```

- `config` (may be NULL) names the hosts file, resolv.conf and DNS port; the
  defaults are `/etc/hosts`, `/etc/resolv.conf` and 53. A path given here is a file
  the caller names, even if it spells a default, and gets the stricter owner check.
- `family` is `AF_INET`, `AF_INET6` or `AF_UNSPEC` (both); at most `max` addresses
  are stored in `addrs`; `result` gets the count, the canonical name after CNAMEs and,
  for a local error, the errno. `buffer` (64 KiB) holds the largest TCP reply.
- `timeout_ms` bounds the whole lookup; 0 leaves only resolv.conf's `timeout` and
  `attempts`.
- The status is one of `FOUND`, `NO_NAME`, `NO_DATA`, `SERVER_FAILURE`, `NO_REPLY`,
  `NO_SERVERS`, `BAD_NAME` and `LOCAL_ERROR`, each with a fixed text.
- `slop_tcp_connect` resolves HOST (both families) and tries each address in order,
  each with an equal share of the time left, so one silent address cannot use it
  all. It returns a connected, blocking, close-on-exec socket descriptor that a later
  TLS layer can wrap, or a negative errno; `status` tells why a name did not resolve.
- `timeout_ms` bounds the connect only. The returned socket has no I/O time limit: a
  plain `read` or `write` can wait forever on a peer that stops answering. A caller
  that must not hang waits with `poll` before each read and write, and sends with
  `MSG_DONTWAIT`, because a blocking write of more than the socket buffer holds
  waits for the peer even after `poll` reported room:

  ```c
  /* Wait up to `ms` for `events` (POLLIN or POLLOUT). 0, -ETIMEDOUT or -errno. */
  static int wait_for(int fd, short events, int ms)
  {
      struct pollfd p = { .fd = fd, .events = events };
      int ready = poll(&p, 1, ms);

      return ready > 0 ? 0 : ready == 0 ? -ETIMEDOUT : -errno;
  }

  if (wait_for(fd, POLLIN, 10000) == 0)
      n = recv(fd, buf, sizeof buf, 0);         /* returns at once */
  if (wait_for(fd, POLLOUT, 10000) == 0)
      n = send(fd, buf, len, MSG_DONTWAIT | MSG_NOSIGNAL);  /* may send a part */
  ```

  The socket options `SO_RCVTIMEO` and `SO_SNDTIMEO` do the same in the kernel
  (`read` and `write` then fail with `EAGAIN` after the limit). sloplibc declares
  both names but no `struct timeval` for their value yet; a caller defines the two
  `long` fields (seconds, microseconds) itself until it does.

## Tests

- `make slopnet-test`: host suite for every subcommand's success, usage-error and
  failure paths, including the `lookup` command line against the scripted DNS server
  (`tests/sloplibc/dnsserver.py`), the `resolv.conf` writer on a scratch file and the
  configured nameservers that DHCP restores (`net_config_nameservers_dir`, through
  `slopnet-parser-test config-nameservers`). Commands that would change the network
  run only where the kernel refuses them (not root, no `CAP_NET_ADMIN`).
- `make slopnet-unit`: hand-made netlink and DHCP cases. These include malformed
  messages and the DHCP client run against a simulated clock and server.
- `make slopnet-fuzz`: 12,000 generated inputs per parser (netlink, DHCP). The test
  binary is built with UBSan traps.
- `make resolv-unit` / `resolv-fuzz`: sloplibc's DNS parser with hand-made replies
  and 12,000 generated ones, plus the API's argument handling, built with UBSan traps
  (`resolv-test`).
- `make resolv-host-test`: `slop_resolve` and `slop_tcp_connect` against the scripted
  DNS server and TCP servers on loopback, as an ordinary user (see
  [TESTING.md](../TESTING.md)).
- `make run-test-slopnet` and `make run-test-slopnet-dhcp`: QEMU boots with a virtio
  card on QEMU user networking, configured statically or by DHCP. Lookups and TCP
  connections run as root and again as the test account `sloptest` (uid 1000), also
  through a system `resolv.conf` that a third account owns, in a directory laid out
  like systemd-resolved's (`/run/stub/resolve`). The DHCP boot ends by stopping the
  `dhcp` unit and checking that the lease address and default route are gone and the
  configured static nameserver is restored. See [TESTING.md](../TESTING.md).

## Development boot

`make run` (and `make run-slopsh`) builds `build/run-initramfs.cpio`, containing
slopnet and the selected kernel's virtio PCI/network drivers (D-100). The `modules` oneshot
loads them, then `network` runs `slopnet up`, before the interactive root shell.
The configuration in `config/slop/run/etc/slop/slopnet/eth0.conf` sets IPv4
10.0.2.15/24, gateway 10.0.2.2 and nameserver 10.0.2.3. QEMU supplies NAT and a DNS
proxy with `-nic user,model=virtio-net-pci`. No inbound ports are forwarded.
Network failure is reported by the units; the shell remains available for diagnosis.

At the prompt, use `slopnet lookup www.kernel.org` and
`slopnet ping -c 3 www.kernel.org`. Ping accepts hostnames or IP addresses, not URLs.
`slopnet connect -W 5 www.kernel.org 443` tests the TCP connection only, without TLS.

[QEMU's networking documentation](https://www.qemu.org/docs/master/system/devices/net.html)
explains that internet ICMP echo needs permission to open ping sockets on the host.
On Linux, `/proc/sys/net/ipv4/ping_group_range` must include one of the QEMU user's
groups. A blocked ICMP path or a server refusing echo can prevent ping even when
DNS and TCP work. Slopinux's build and runner never change the host's sysctls.

The plain `slopsh-initramfs.cpio` remains kernel-independent for host image tests
and reproducibility checks. The default development image, like the network test
images, requires `/usr/lib/modules/RELEASE` (or `/lib/modules/RELEASE`) matching
`KERNEL`, and Python 3.14 when those modules use zstd compression.

The packager requests `virtio_pci` and `virtio_net` with their dependencies, skips
drivers listed in `modules.builtin`, and permits an empty load order when both are
built in. A content-based selection stamp refreshes the staged modules and images
when `KERNEL` changes, including a switch to an older-dated image or a new symlink
target. The stamp stays on the host and is never packaged. An unchanged selection
does not rebuild the archive. The stamp also fingerprints selected module sources
and modules.dep/modules.builtin, so in-place updates within the same release
refresh the archive even when file timestamps are preserved. Missing drivers are
build errors.
