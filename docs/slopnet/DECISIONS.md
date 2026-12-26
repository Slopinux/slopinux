# slopnet decisions

Decisions that apply only to slopnet. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-069 — Stage 9 parsers are written in C

- **Date:** 2026-12-04 · **Status:** decided by the owner.
- **Problem:** D-003 names networking as a place where Rust may fit better. slopnet
  parses three kinds of untrusted input: netlink replies (from the kernel), DNS
  replies and DHCP messages (from the network).
- **Options:** C with generated-input tests and UBSan trap builds, as for the shell
  parser and TZif files; Rust for the DNS and DHCP parsers, which would be the first
  Rust component on `main` and need Rust/C linking, a pinned toolchain and audit work.
- **Choice (owner):** C. Each parser reads through one bounds-checked cursor type
  that refuses to read past its end, has a generated-input test in `make check`
  run on a UBSan trap build, and hand-made malformed cases.
- **Why:** the parsers are small; the existing test discipline covers this class of
  code; a first Rust component is a larger decision than this stage needs.

## D-072 — slopnet configuration: one file per interface under /etc/slop/slopnet

- **Date:** 2026-12-05 · **Status:** implemented (Stage 9 #6). Changes the file
  named in ROADMAP.md Stage 9 item 6 and criterion 6.
- **Problem:** the roadmap named one file, `/etc/slopnet.conf`. The SSI conventions
  (ARCHITECTURE.md §6) put configuration under `/etc/slop/<component>/` in
  `key = value` lines. One flat file would also need sections to hold several
  interfaces, and `key = value` has no sections.
- **Choice:** one file per interface, `/etc/slop/slopnet/IFACE.conf`, with the keys
  `method`, `address`, `gateway` and `nameserver` (format in docs/slopnet/README.md). The file
  name gives the interface. `slopnet up` reads and checks every file before it
  changes anything. Run as root, it refuses files not owned by root or writable by
  others. Since D-074 the files are parsed by the shared configuration parser
  (`slopconfig.h`, D-049) with its syntax and limits; slopnet keeps its own keys,
  the ownership check and the refusal of symlinks. `slopnet dhcp` without an argument takes the one interface whose file
  says `method = dhcp`.
- **Also:** `slopbox sleep SECONDS` (whole seconds) was added. The DHCP QEMU test
  waits for the lease with it, because slopsh has no sleep builtin.

## D-073 — DHCP client and resolver design

- **Date:** 2026-12-05 · **Status:** implemented (Stage 9 #4 and #8).
- **Problem:** make a DHCPv4 client and a DNS resolver whose logic can be tested
  without a network, with the fewest moving parts.
- **Choices:**
  - The DHCP state machine (`slopnet/dhcp.c`) is pure. It gets the time in
    milliseconds and each received datagram. It returns what to send, apply or
    remove. The host test drives it with a simulated clock and server through
    every state change: backoff, offer selection, NAK, renewal, rebinding and
    expiry. `dhcp_io.c` alone touches sockets and netlink.
  - Messages go over an ordinary UDP socket on port 68, bound to the interface with
    `SO_BINDTODEVICE` and allowed to broadcast. Before an address exists, the kernel
    sends from 0.0.0.0. The client sets the broadcast flag, so the server's reply
    reaches the socket without a packet socket. A packet socket would mean building
    IP and UDP headers by hand. The cost: a server that ignores the broadcast flag
    is not supported.
  - Retransmission follows RFC 2131 §4.1 (4 s doubling to 64 s) without the
    optional random jitter. There is no ARP probe and no DECLINE. INIT-REBOOT is
    not used, so a restart begins with DISCOVER. These are listed as limits in
    docs/slopnet/README.md.
  - The resolver (in sloplibc since D-074) reads `/etc/hosts` first; any match there
    means DNS is not asked.
    Each UDP query uses its own connected socket and a random ID from `getrandom`,
    and the reply must repeat the question. The kernel then drops datagrams from
    other sources, and a spoofed reply must also guess the ID and port. UDP replies
    are at most 512 bytes (no EDNS); a truncated reply is repeated over TCP.
- **Why:** pure state machines and parsers are what the fuzz and unit tests can
  reach (D-069). What is left out is not needed on QEMU's network or a simple
  home network; it is listed so that it is not mistaken for support.

## D-084 — Follow-ups to the PR #67 re-review: resolver file owner, resolv.conf writer, host test guard

- **Date:** 2026-12-05 · **Status:** implemented (issues #84–#88).
- **Note on numbering:** D-075–D-083 are used by the open PR #90 (other issue fixes),
  so this record takes the next free number.
- **Problem:** the re-review of PR #67 left five non-blocking items. (#84) Host test
  cases that expect the kernel to refuse a network or module change were skipped only
  for uid 0, but a non-root user can hold `CAP_NET_ADMIN` or `CAP_SYS_MODULE`, and
  then the cases would change the host (AGENTS.md §7). (#85) The resolver refused a
  `resolv.conf` not owned by root or the caller (D-074), which fails every lookup on
  distributions where `/etc/resolv.conf` is a symlink to a resolver service's file;
  SPAM is meant to run there (SPAM.md §1). (#86) `slopnet` created
  `/etc/resolv.conf.slopnet` with `fopen`, so its mode came from the umask until a
  later `chmod`, and renamed it without `fsync`. (#87, #88) `slopresolv.h` did not say
  that the socket from `slop_tcp_connect` has no I/O time limit, and had an overlong
  comment line.
- **Checked first (#85):** systemd-resolved 262.2, started in a throwaway container
  of the dev image, wrote `/run/systemd/resolve/stub-resolv.conf` and `resolv.conf`
  as `systemd-resolve:systemd-resolve` (uid 973 there), mode 0644. The claim in the
  issue holds.
- **Choices:**
  - **Owner rule (supersedes that part of D-074).** Options: (1) accept any owner
    everywhere, (2) keep the rule and document it, (3) accept any owner only for
    the system's own files. Chosen: (3). `/etc/hosts` and `/etc/resolv.conf`, used
    when the caller gives no path (`NULL`), may have any owner: only root can put a
    file or a symlink there, so root chose the file and its owner. A file the caller
    names (`hosts_path`, `resolv_path`, `slopnet lookup -c/-H`, `check -c`) must
    still be owned by root or the effective user, because there nobody vouches for
    the path; `/tmp/x` could be another user's file. Both kinds are still refused
    when group or others can write them, and keep the type and size checks.
    `slopnet check` without `-c` now passes `NULL` instead of the path's text. (1)
    would have dropped a check that protects root from a planted file; (2) leaves
    SPAM unusable on those distributions.
  - **resolv.conf writer.** `slopnet/resolvfile.c` builds the text in a buffer,
    creates `PATH.slopnet` with `open(O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC |
    O_NOFOLLOW, 0644)`, sets the mode with `fchmod` (so a stricter umask does not
    hide the file from ordinary users), writes, `fsync`s, closes and renames. The
    file is never writable by group or others, not even before the rename. The
    directory is not synced: after a crash the old or the new file is there, both
    whole. The path is a parameter only so that the host suite can run the writer
    on a scratch file; `slopnet` always passes `/etc/resolv.conf`.
  - **Host test guard.** `scripts/tests/hostcaps.py` decides whether a
    "refused without privilege" case may run: not as root, and only if the needed
    capability's bit is clear in both `CapEff` and `CapAmb` of `/proc/self/status`
    (the ambient set is what a non-root child keeps across `exec`, which is how the
    tested binaries start). A missing, repeated or malformed field counts as held,
    and the shell suite treats any failure of the guard as "skip": an unknown state
    never runs a case that could change the host. `slopnet-test` asks for
    `net_admin`, `slopbox-test`'s `insmod` case for `sys_module`; a skipped case
    writes a SKIP line. `make hostcaps-test` tests the guard with made-up status
    texts.
  - **Documentation.** `slopresolv.h` and docs/slopnet/README.md say that `timeout_ms` bounds
    the connect only and how a caller bounds its reads and writes (`poll` plus
    `MSG_DONTWAIT`, or `SO_RCVTIMEO`/`SO_SNDTIMEO`); the overlong line is rewrapped.
- **Why:** the smallest changes that close each item without giving up a check that
  still protects something.
- **Consequences:** a caller that passes the text `/etc/resolv.conf` as a path gets
  the stricter rule; pass `NULL` for the system's file. sloplibc has no `struct
  timeval` yet, so a C caller of `SO_RCVTIMEO` declares the two `long` fields itself.
  The window between creating and renaming the temporary file cannot be observed
  from a QEMU guest script; the host suite covers it by killing the writer at its
  first write (file-size limit 0) and checking the mode of the file it leaves.

## D-086 — The system resolv.conf rule behind a symlink, and the resolv.conf writer's directory sync

- **Date:** 2026-12-06 · **Status:** implemented (issues #95, #96); QEMU and full
  host-suite results come from CI on the pull request (see Evidence).
- **Problem:** the review of PR #91 left two non-blocking items on D-084's code.
  (#95) The system's `/etc/resolv.conf` and `/etc/hosts` may have any owner
  (`LINES_OWNER_SYSTEM`), because only root can put a file or a symlink in `/etc`.
  That covers the entry in `/etc`, not where a symlink there leads: if root points it
  into a directory ordinary users can write, such as `/tmp`, and the target
  disappears (a temp cleaner, a reboot), any user can create a mode 0644 file of their
  own under that name, and the rule accepts it, so that user chooses the nameservers
  of every process, root's included. The QEMU test from #91 put its stub at
  `/tmp/stub-resolv.conf`, the risky layout rather than the real one. (#96)
  `slopnet/resolvfile.c` `fsync`ed the new file and renamed it over the old one but
  did not `fsync` the directory (D-084 said so), so a successful `slopnet up` or
  `slopnet dhcp` could still lose the new file to a power loss right after it
  returned, while the account database writer (`db_write_atomic` in `slopuser/db.c`)
  syncs the directory after its rename.
- **Checked first (#95):** D-084's evidence records the owner and mode of
  systemd-resolved's files but not of their directory. systemd-resolved 262.2 was
  started directly as root (not under systemd as PID 1) in a throwaway container of
  the dev image `slopinux-dev:issues`: `/run/systemd` was `root:root` 0755,
  `/run/systemd/resolve` `systemd-resolve:systemd-resolve` (uid 973) 0755, and
  `stub-resolv.conf` and `resolv.conf` in it `systemd-resolve` 0644. Its unit file
  agrees (`RuntimeDirectory=systemd/resolve`, `User=systemd-resolve`), and its
  tmpfiles entry links `/etc/resolv.conf` to `../run/systemd/resolve/stub-resolv.conf`.
  The real directory therefore belongs to the service account, not to root.
- **Options (#95):** (1) document the limit; (2) for the system's file, accept an
  owner other than root or the caller only when the directory holding the opened file
  is not writable by group or others; (3) move the QEMU stub into a directory that
  ordinary users cannot write, modelling systemd-resolved's layout.
- **Options (#96):** (1) `fsync` the directory after the rename and report a failure
  as a failed write; (2) keep it and document which writers need durability.
- **Choices:**
  - **#95: (1) and (3); (2) is not implemented.** `slopresolv.h` (and the comment at
    `LINES_OWNER_SYSTEM` in `sloplibc/src/lines.h`, docs/slopnet/README.md, ARCHITECTURE.md §9)
    states the limit: the system's file is trusted wherever root's entry in `/etc`
    leads; only the file at the end is checked, not the directories on the way, so
    root must never point `/etc/resolv.conf` or `/etc/hosts`, directly or through a
    chain of symlinks, at a path where any directory can be written by ordinary
    users, such as `/tmp`. ARCHITECTURE.md §9 also stops saying that both files must
    be owned by root or the caller, which D-084 had already changed. The QEMU test's
    stub moves to `/run/stub/resolve/stub-resolv.conf`: `/run/stub` is root's, mode
    0755 (for `/run/systemd`), `/run/stub/resolve` and the file belong to `slopfail`
    (uid 1001, for `systemd-resolve`), modes 0755 and 0644. Every earlier check stays
    (root and `sloptest` resolve through the symlink, both are refused the same file
    named with `-c`, a group-writable file is refused); new checks confirm the two
    directories' owners and modes as root and that `sloptest` cannot create a file in
    the stub's directory.
  - **Why not (2):** it is not sufficient on its own. If root's symlink leads to
    `/tmp/x/resolv.conf` and `/tmp/x` disappears, any user can recreate `/tmp/x` as
    their own mode 0755 directory with their own 0644 file in it: the directory holding
    the file is not writable by group or others, and the rule accepts it. (It does fail
    closed for a file directly in `/tmp`, the issue's example, but not one level
    deeper.) The same holds for a symlink on the way: a user who can recreate it can
    point it at a 0755 directory in their home. Requiring that directory to be owned
    by root would refuse the real layout, whose directory belongs to `systemd-resolve`.
    A sound check has to examine every directory on the resolved path, which means an
    `openat` walk that resolves the symlinks itself (checking a path obtained from the
    opened descriptor afterwards is a race), with a rule for sticky directories and
    for directories owned by the file's owner. That is a much larger piece of
    security-sensitive code in the resolver, for a configuration only root can create.
    It stays the recorded option if a real deployment needs it (e.g. SPAM on a
    distribution that links `/etc/resolv.conf` somewhere unusual).
  - **#96: (1).** After the rename `net_write_resolv_file` opens the directory that
    holds the file (`O_RDONLY | O_DIRECTORY | O_CLOEXEC`), `fsync`s and closes it, and
    returns a negative errno if any of the three fails. The directory is derived from
    the path by `net_resolv_dir` (slopnet.h) before anything changes, so it cannot fail
    after the rename: the part before the last slash, `/` for a file in the root, `.`
    for a name without a slash, `-ENAMETOOLONG` if it does not fit the buffer (never
    cut short). slopnet does not use slopuser's code. If only the directory sync fails,
    the new file is already in place for readers and the temporary name is gone; the
    writer then removes nothing (that name may already belong to another run) and the
    caller reports a failed write, which is true in the sense that the new file might
    not survive a crash. `slopnet up` prints `slopnet: write /etc/resolv.conf: ERROR`
    and exits 1 after its other steps; `slopnet dhcp` prints its error line and keeps
    the lease, as before for any write error.
- **Why:** both items cost little to close. For #95, the case that motivated D-084
  (systemd-resolved) is safe and the unsafe one needs root to create it, so a stated
  limit plus a test that models the real layout is proportionate; a partial directory
  check would look like protection without being one. For #96, one rule for the tree:
  a writer that renames a file into place also makes the rename durable.
- **Consequences:**
  - The two writers still differ in one point: `db_write_atomic` in `slopuser/db.c`
    ignores a failure to open or `fsync` the directory, while slopnet reports it.
    Not changed here.
  - A filesystem whose directories cannot be `fsync`ed would make `slopnet up` and
    `slopnet dhcp` report every `resolv.conf` write as failed. The Slopinux images'
    `/etc` (initramfs, ext4) and the host suite's tmpfs support it.
  - The `fsync` itself still cannot be observed by a test (as D-084 said for the file
    `fsync`); its failure can, and the host suite tests that.
  - The init mounts `/run` as tmpfs without a `mode=` option, so in the test guest it
    is presumably the kernel's tmpfs default, 1777 (sticky, world-writable); not
    checked on a booted guest in this work. The stub's directories are still safe
    there (others cannot write them, and the sticky bit stops other users from
    removing or replacing root's `/run/stub`), but a full-path check under option (2)
    would have to accept sticky directories or refuse this layout.
  - This supersedes D-084's sentence "The directory is not synced".
- **Evidence (2026-12-06):** on the arm64 Mac, in the emulated setup of D-070.
  - Built in the x86_64 dev container: `make -j6 all slopnet-parser-test
    slopnet-initramfs slopnet-dhcp-initramfs` exit 0 with `-Werror`; the ELF audit
    ran as part of it (`slopnet: audited`, `slopnet-parser-test: audited`). Both
    network initramfs archives contain the new guest scripts.
  - One run in the QEMU test guest as the unprivileged user `slop`: `make slopnet-unit`
    → `slopnet-parser-test: PASS (94 checks)` (85 before; the 9 new ones are the
    directory derivation: `/etc/resolv.conf`, `resolv.conf`, `/resolv.conf`,
    `a/b/resolv.conf`, `./resolv.conf`, `/etc//resolv.conf`, a name that just fits,
    one byte too long → `-ENAMETOOLONG`, nothing written then); and `slopnet-test`'s
    writer cases alone (`test_write_resolv`): 16 checks, 0 failures, including the
    two new ones, "a name without a directory is written in the current directory"
    and "a failed directory sync is reported, with the new file in place" (a mode
    0300 directory; it ran, not SKIP). That the second case fails with the old writer
    (which returned 0 after the rename) follows from the code; it was not run.
  - The guest scripts passed a POSIX `sh -n` syntax check on the host; slopsh itself
    did not run them locally.
  - Not run locally, by the owner's instruction to leave expensive checks to CI: the
    full `slopnet-test`, `resolv-host-test`, `make check`, `run-test-slopnet`,
    `run-test-slopnet-dhcp` and `make run-tests`. The pull request's CI run is the
    evidence for those (STATUS.md, Stage 9 checklist).

## D-187 — slopnet DHCP removes lease state and restores the configured resolver

- **Date:** 2026-12-17 · **Status:** implemented (issue #138, Stage 7 security audit
  finding 8/13).
- **Problem:** an expired or NAK-ed lease removed only its address and default route;
  its DHCP-provided nameservers stayed in `/etc/resolv.conf`, and stopping the `dhcp`
  unit with SIGTERM killed the client without any cleanup, leaving the address, route
  and nameservers in place. A later lease without option 6 also left the previous
  lease's nameservers because `apply()` skipped the resolver file. A hostile or
  transient DHCP server could therefore keep DNS pointed at its resolver and the
  default route at its gateway after the lease was gone; on a persistent root,
  `/etc/resolv.conf` also survived a reboot.
- **Options:** (1) install asynchronous SIGTERM/SIGINT handlers that set a flag and
  run the cleanup asynchronously; (2) block those signals and wait on a `signalfd`
  alongside the DHCP socket in the existing poll loop; (3) restore `/etc/resolv.conf`
  to an empty file or trust `slopnet up` to write it again. For restoration content,
  (a) an empty list or (b) the `nameserver` entries configured under
  `/etc/slop/slopnet`.
- **Choice:** (2) and (b). `slopnet dhcp` blocks SIGTERM and SIGINT, opens a
  `signalfd` and polls it with the DHCP socket; any exit after a lease removes the
  lease's default route and address and restores the resolver (signal exit returns 0).
  `remove_lease()` restores the resolver before its netlink requests so an interrupted
  cleanup cannot leave the lease's nameservers behind. A file-static `wrote_resolv`
  records whether this process replaced `/etc/resolv.conf`; a later lease without
  option 6 also restores it. `net_config_nameservers()` (with
  `net_config_nameservers_dir()` for host tests) reads the configured nameservers from
  `/etc/slop/slopnet`; if the configuration cannot be read during restoration, an empty
  list is written rather than keeping the lease's resolver. The DHCP test image adds
  `nameserver = 10.0.2.4` as its static configuration fallback while the DHCP lease
  provides `10.0.2.3`.
- **Why:** sloplibc has no asynchronous signal-handler interface (D-019), and cleanup
  in a handler would have to be async-signal-safe. Polling a `signalfd` runs the
  normal cleanup path synchronously. Restoring the configured nameservers preserves a
  static fallback in a DHCP interface's file instead of wiping it; an empty list is
  only the fallback when there is no readable configuration. Restoring the resolver
  before the netlink changes matters because SIGKILL can still stop the process during
  cleanup. DHCPv4 server authentication does not exist; this removes lease state, it
  does not authenticate the server.
- **Consequences:** SIGKILL, a crash or a power loss cannot run cleanup; the lease's
  address and route then remain until removed or rebooted, and a DHCP-written
  `/etc/resolv.conf` can remain on a persistent root. The `dhcp` service's normal stop
  is SIGTERM and cleans up. A configuration error printed while restoring also writes
  the empty list. Host `net_config_nameservers_dir()` is tested on scratch directories;
  the stop and resolver restoration are tested in the DHCP QEMU boot.
- **Evidence (2026-12-17, x86_64 Linux host, KVM, kernel
  `7.3.7-zen1-1-zen`):**
  - Before the fix, the guest checks only (with the DHCP image's static
    `nameserver = 10.0.2.4`) failed: `make -j4
    KERNEL=/lib/modules/7.3.7-zen1-1-zen/vmlinuz run-test-slopnet-dhcp` exited 2
    (`build/reports/qemu-test-20261217T172931Z-1404042.txt`; serial log
    `build/logs/qemu-test-20261217T172931Z-1404042.log`), with
    `[selftest] slopnet-selftest: FAIL: the DHCP address is removed when the client
    stops`, `FAIL: the DHCP default route is removed when the client stops`,
    `FAIL: the DHCP nameservers are removed when the client stops`,
    `FAIL: the configured nameserver is restored when the client stops` and
    `FAIL: 4 checks failed`.
  - After the fix, the same command exited 0: `QEMU boot (slopnet DHCP): PASS`
    (`build/reports/qemu-test-20261217T173131Z-1412856.txt`; serial log
    `build/logs/qemu-test-20261217T173131Z-1412856.log`) with `PASS: stop the DHCP
    client`, `PASS: the DHCP address is removed when the client stops`, `PASS: the
    DHCP default route is removed when the client stops`, `PASS: the DHCP nameservers
    are removed when the client stops`, `PASS: the configured nameserver is restored
    when the client stops` and `PASS`.
  - `make -j4 KERNEL=/lib/modules/7.3.7-zen1-1-zen/vmlinuz run-test-slopnet` PASS
    (static image regression; serial log
    `build/logs/qemu-test-20261217T173258Z-1426452.log`).
  - Host: `make -j4 slopnet-test slopnet-unit slopnet-fuzz` PASS: `slopnet-test` 162
    checks (report `build/reports/slopnet-20261217T173357Z-1431283.txt`; five new
    configured-nameserver checks), `slopnet-unit` 94 checks, `slopnet-fuzz` 24,000
    checks; `slopnet` and `slopnet-parser-test` passed the ELF audit;
    `make -j4 decisions-check decisions-check-test` PASS (9 checks); `make -j4
    analyze` PASS (257 C sources, 30 Rust crates).

## slopnet-001 — The network test images are the SDK's test image with slopnet's units

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](../DECENTRALIZATION.md), phase 4, D-258); the details are proposed for
  review.
- **Problem:** `run-test-slopnet` and `run-test-slopnet-dhcp` are the only tests of slopnet on a
  real interface. Their images were made by `make-slopinit-initramfs.sh`, which needs eleven
  programs of five other components. slopnet's own repository has none of them.
- **Choice:**
  1. `scripts/make-slopnet-initramfs.py` takes the SDK's test image (`slopinit`, `slopctl`,
     `sloplogd`, `slopsh`, `slopbox`), and puts slopnet, its units, the guest scripts and the
     network modules into it. The same rule makes the images here and in the new repository, so
     both suites move, with all their checks. The units and both guest accounts move too.
  2. The program that decides whether a host test may expect a refusal is now
     `scripts/hostcaps.py` and in the SDK, for `slopbox` and `slopnet`. Rules pass its path as
     `HOSTCAPS`. Its test stays in Slopinux/slopinux. `slopbox-test` fails if the program is
     missing; before, that skipped the `insmod` case.
  3. `tests/slopnet/boot.sl` has what root can do to `lo`, and the refusals. It needs no card.
  4. The first release is 0.1.0, and that number is only in `settings.mk`.
- **Alternatives:** leaving both suites in Slopinux/slopinux would mean that a change of slopnet
  is tested on a network only after its release. Adding the other programs to the SDK would give
  every component programs that only this image has, and does not use. A second image rule in
  `settings.mk`, as `spam` has for its modules, could become different from the one here.
- **Limits:**
  - The images no longer hold `getty`, `login`, `passwd`, `sloplog` and slopinit's test programs.
    No check used them. `run-test-slopnet-slopcc` still boots an image of
    `make-slopinit-initramfs.sh`.
  - In the new repository `slopinit`, `slopsh` and `slopbox` are those of the pinned SDK.
  - `make run-tests` there needs the modules of `KERNEL`, as it does here (D-071).
  - The rule for the network modules is also used by other images here. It moves to the top
    `Makefile` when `slopnet/` is removed.
