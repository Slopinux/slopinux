# slopnet tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make slopnet-test` (part of `make check`) — every `slopnet` subcommand's success,
  usage-error (exit 2) and failure (exit 1) paths on the host. Read-only commands run
  against the host's interfaces; commands that would change the network run only
  where the kernel refuses them, which the `hostcaps` guard below decides (not root
  and no `CAP_NET_ADMIN`; otherwise a SKIP line; AGENTS.md §7). The `lookup` command
  line runs against the scripted DNS server (`scripts/dnsserver.py`); `up -n`
  covers the shared parser's limits and diagnostics. The `resolv.conf` writer runs on
  a scratch file through `slopnet-parser-test write-resolv`: mode 0644 under umask
  000, 022, 077 and 777, a name without a directory, a stale or symlinked temporary
  file, error clean-up, a writer killed at its first write by a file-size limit of 0,
  whose temporary file must already have mode 0644 (D-084), and a directory sync that
  fails after the rename (a mode 0300 directory; SKIP if the suite can read it): the
  error is reported and the new file is in place (D-086). The configured nameservers
  that `slopnet dhcp` restores are read through `slopnet-parser-test config-nameservers`
  from scratch configuration directories: file and line order, IPv4 and IPv6, no files
  or no directory, a malformed address and more than three nameservers.
- `make slopnet-unit` (part of `make check`) — `slopnet-parser-test unit`, built with
  UBSan traps: hand-made netlink and DHCP messages, including malformed ones, and the
  DHCP client driven by a simulated clock and server through backoff, offer selection,
  NAK, renewal, rebinding and expiry; and the directory the `resolv.conf` writer
  syncs, derived from its path (no slash, `/`, too long for the buffer; D-086).
- `make slopnet-fuzz` (part of `make check`) — the same binary feeds 12,000
  seed-generated inputs to each of the netlink and DHCP parsers (the DHCP ones also to
  the client): mutated valid messages, random bytes, odd-aligned buffers and oversize
  inputs. Any trap or a 600-second timeout fails it.
- `make slopnet-initramfs-test` (part of `make check`) — builds network images from a small base
  with `scripts/make-slopnet-initramfs.py` and compares every file in them, with modules and with
  an empty `load-order`, as for drivers in the kernel. An overlay outside the repository or with a
  linked file or directory or a FIFO in it, and a `load-order` line that is not the plain name of
  a module that is there, must be refused with their name, and the old archive must stay.
- `make run-test-slopnet` — boots the SDK's test image with slopnet and its units
  (`scripts/make-slopnet-initramfs.py`, slopnet-001), a virtio card on
  QEMU user networking and a static configuration
  (`scripts/tests/slopnet-qemu-test.py`). The host side runs a TCP server and the
  scripted DNS server on 127.0.0.1, which the guest reaches as 10.0.2.2. The guest
  checks addresses and default routes (IPv4 and IPv6), `check`, ping to the gateway,
  a TCP connection to the host server, DNS over UDP and TCP, `/etc/hosts`, and
  deleting and re-adding a route, address and link state. A `usercheck` unit with
  `user = sloptest` repeats the DNS, `/etc/hosts` and TCP checks as uid 1000 and checks
  that the account cannot add an address (D-074). `/etc/resolv.conf` is then pointed
  at a mode 0644 file owned by a third account, in systemd-resolved's layout
  (`/run/stub` root's, `/run/stub/resolve` the third account's, both mode 0755;
  D-086): root and, through the `stubcheck` unit, `sloptest` resolve through it,
  `sloptest` cannot create a file in that directory, both are refused the same file
  when it is named with `-c`, and a group-writable one is refused (D-084). `slopnet up` under
  umask 000 and 077 must leave a root-owned mode 0644 `/etc/resolv.conf` and no
  temporary file. The host side checks that the guest
  really reached both servers. Needs the booting kernel's module tree (D-071).
- `make run-test-slopnet-dhcp` — the same image configured with `method = dhcp`:
  `slopnet dhcp` gets a lease from QEMU's built-in DHCP server; the guest checks the
  address, the `proto=dhcp` default route, the nameserver and the same gateway, TCP
  and DNS checks, as root and as `sloptest`, and the `resolv.conf` owner checks. The
  DHCP configuration also has a static `nameserver = 10.0.2.4` fallback. At the end
  the guest stops the `dhcp` unit with `slopctl stop dhcp` and checks that the lease
  address and default route are gone and that `/etc/resolv.conf` lists `10.0.2.4`
  instead of the lease's `10.0.2.3` (issue #138, D-187).
- `tests/slopnet/boot.sl`, in a booted Slopinux in QEMU without a driver for a network card
  (D-240) — what root can do to `lo`: up and down, addresses and routes added, listed, refused
  twice and deleted, `ping`, `slopnet up` from files in `/etc/slop/slopnet`, `/etc/resolv.conf`
  with mode 0644; a file with an error or that others control changes nothing; interfaces that
  do not exist, a closed port, `/etc/hosts` and no nameserver are refused or answered with the
  documented text. `make run-tests` runs it in slopnet's own repository. In
  `Slopinux/slopinux`, `make run-test-sdk` writes that repository and does the same, and
  `make split-test-slopnet` runs host suites and `make release` there (D-249).

## In slopnet's own repository

`make check` runs `slopnet-test`, `slopnet-unit`, `slopnet-fuzz`, `slopnet-initramfs-test`, GCC's
analyzer for every C source, a second build of `slopnet` and `slopnet-parser-test`, and the check that
`slopnet-parser-test` has UBSan traps and links the UBSan library. `make run-tests` boots
`run-test-slopnet`, `run-test-slopnet-dhcp` and `boot.sl`.

## Suites that stay in Slopinux/slopinux

They need other components or whole images. After the move they run with the pinned `slopnet`
package.

| Suite | Needs |
|---|---|
| `run-test-slopsh`, which checks the network of `make run`'s image; `run-network-test`, `kernel-module-test` | that image |
| `run-test-spam-http`, `run-test-spam-https` | `spam`; they move with it |
| `hostcaps-test` | nothing; it tests a program of the SDK |
| `resolv-unit`, `resolv-fuzz`, `resolv-host-test` | `sloplibc`, whose resolver they test |
| the Stage 10 and Live suites, `stage6-packages-test`, `locked-image-test`, `base-commands-test` | the images and packages |
| `slopnet-test-slopcc`, `slopnet-unit-slopcc`, `slopnet-fuzz-slopcc`, `run-test-slopnet-slopcc`, the `slopcc` builds and comparisons | `slopcc`; phase 3C of [DECENTRALIZATION.md](../DECENTRALIZATION.md) decides where they run |
