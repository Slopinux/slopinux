# slopnet status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopnet

- **State:** SYSTEM-TESTED
- **Implemented:** `slopnet link`/`addr`/`route` over rtnetlink (IPv4 and IPv6), `up` (boot configuration from `/etc/slop/slopnet/IFACE.conf`, D-072), `ping` (ICMP/ICMPv6, ping or raw socket), `connect` (TCP over every address, sloplibc `slop_tcp_connect`), `lookup` (sloplibc `slop_resolve`: `/etc/hosts`, then DNS A/AAAA over UDP with retries and TCP fallback, D-073, D-074), `check`, `dhcp` (DHCPv4 client: select, request, renew, rebind, expiry, NAK, stop/exit cleanup removes its route, address and resolver and restores configured nameservers; D-073, D-187); bounds-checked cursor parsers for netlink and DHCP (the cursor and the DNS parser are in sloplibc, D-069, D-074); interface files parsed by the shared configuration parser (D-049); `network` and `dhcp` units in the test images; reference in [docs/slopnet/README.md](../slopnet/README.md)
- **Missing:** IPv6 autoconfiguration of our own, DHCPv6, search domains, EDNS, DNSSEC, DHCP INIT-REBOOT/DECLINE/relays, firewall, network-listening services (out of Stage 9 scope)
- **Builds:** ok 2026-12-17 (ELF audit; `analyze` PASS)
- **Tests:** 2026-12-05 after merging `main` (Stage 8 #1), emulated setup of D-070: `slopnet-test` 136 host checks (every subcommand's success, usage-error and failure paths, the `lookup` command line against a scripted DNS server, the shared parser's limits); `slopnet-unit` 85 hand-made netlink/DHCP cases including the DHCP client on a simulated clock, with UBSan traps; `slopnet-fuzz` 12,000 inputs per parser (24,000 checks; 6,562 netlink and 3,862 DHCP inputs rejected, no trap or timeout); the resolver's own suites `resolv-unit` (115 checks), `resolv-fuzz` (12,000 DNS replies, 4,367 malformed) and `resolv-host-test` (72 checks, as an ordinary user); QEMU `run-test-slopnet` 59 guest checks and `run-test-slopnet-dhcp` 28, each including 9 run as `sloptest` (uid 1000): DNS and `/etc/hosts` lookups, two TCP connections, and a refused `addr add`; the host side saw 6 and 4 TCP connections and 13 DNS queries over UDP and TCP; both PASS; 2026-12-05 after the fixes for #84–#88 (D-084): `slopnet-test` 150 checks (with the `resolv.conf` writer cases and the capability guard), `hostcaps-test` 164, `run-test-slopnet` 84 and `run-test-slopnet-dhcp` 47 guest checks (with the `resolv.conf` owner and umask checks), all PASS; 2026-12-06 after #95/#96 (D-086): `slopnet-unit` 94 checks PASS (9 new: the directory the writer syncs) and `slopnet-test`'s writer cases alone 16 PASS (2 new: a name without a directory; a failed directory sync is reported with the new file in place), the QEMU stub moved to `/run/stub/resolve` (not run locally; CI); 2026-12-17 issue #138 (D-187): `slopnet-test` 162 checks, `slopnet-unit` 94 checks and `slopnet-fuzz` 24,000 checks PASS, `run-test-slopnet-dhcp` PASS including stopping `dhcp` and restoring the configured nameserver, `run-test-slopnet` PASS, under KVM with kernel 7.3.7-zen1-1-zen; 2026-12-23 (slopnet-001), KVM, kernel 7.3.9-zen1-1-zen: `slopnet-test` 162, `slopnet-unit` 94 and `slopnet-fuzz` 24,000 checks, `run-test-slopnet` 90 and `run-test-slopnet-dhcp` 58 guest checks PASS, here and in slopnet's own repository, where `boot.sl` and `make release` pass too
- **Known problems:** the network images need the booting kernel's modules (D-071); SIGKILL or a crash leaves DHCP lease state behind (D-187)

## Known issues

- The slopnet network images contain the booting kernel's `virtio_net`, `failover`
  and `net_failover` modules (D-071), so they are built only by `make run-tests`, not
  by `make check`, and are reproducible only for one kernel. There is no module
  autoloading.
- slopnet limits (docs/slopnet/README.md): no search domains, cache, EDNS or DNSSEC; the DHCP
  client uses no jitter, no ARP probe or DECLINE, no INIT-REBOOT, no option overload
  or relays, takes the first router only, and needs a server that honours the
  broadcast flag; no DHCPv6 or IPv6 autoconfiguration of our own. Commands that
  change the network are tested only in QEMU; on the host only their refusal paths
  are checked, and only when the user is not root and holds no `CAP_NET_ADMIN`
  (`scripts/hostcaps.py`, D-084; AGENTS.md §7). sloplibc has no `struct timeval`,
  so a C caller of `SO_RCVTIMEO`/`SO_SNDTIMEO` declares it itself (docs/slopnet/README.md shows
  `poll` instead).
- The `slopnet dhcp` QEMU test runs against QEMU's built-in DHCP server only; renewal,
  rebinding, NAK and expiry are covered by the simulated-clock host test, not by a
  real server. The DHCP boot checks that stopping the client removes its lease and
  restores the configured resolver (D-187); SIGKILL or a crash still leaves lease
  state behind because they cannot be caught.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component),
   slopnet-001). The files are ready; the first release there is 0.1.1, because 0.1.0 was made here.
2. Stage 7 for the limits listed above.
