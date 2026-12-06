# Testing

Principle: nothing is assumed to work. A component state (AGENTS.md §5) only moves forward
when the tests for that state have actually been run and passed, and the result is recorded
in `docs/STATUS.md`. Test results are never invented, edited or summarised more favourably
than the real output.

## Test categories

| Category | What | Where it runs | Required from |
|---|---|---|---|
| **ELF / dependency audit** | Every runtime binary checked per ARCHITECTURE.md §4.1 | Host, part of `make` | Stage 0 |
| **Unit** | Single functions / modules (e.g. each sloplibc function, the shell parser) | Host (if harmless, AGENTS.md §7) and QEMU | Stage 1 |
| **Error-path** | Every failure branch reachable from input: bad args, missing files, `ENOMEM`, `EINTR`, short reads/writes, syscall failures | Host and QEMU | Stage 2 |
| **Integration** | Components together (Slopsh running Slopbox, slopinit starting services, SPAM + slopcrypto) | QEMU | Stage 3 |
| **System / boot** | Full image boots in QEMU, scripted session over serial console, checks output and exit status | QEMU | Stage 1 |
| **Regression** | One test per fixed bug, failing before the fix | Wherever the bug was | Always |
| **Static analysis** | Compiler warnings as errors; plus `-fanalyzer`, `clang --analyze`, `cppcheck` — whichever are available (see DEPENDENCIES.md) | Host | Stage 2 |
| **Memory safety** | Bounds/overflow tests; UBSan/ASan-style builds where possible without host runtimes (e.g. `-fsanitize=undefined -fsanitize-trap`), sloplibc malloc debug mode (canaries, poisoning) | Host and QEMU | Stage 2 |
| **Fuzz** | Parsers of external input: printf formats, TZif zone files (in `libc-test` since Stage 2), user/group/shadow database, shell parser, config parser, journal records, `.slpkg` archives, network replies (netlink, DNS, DHCP since Stage 9) | Host, as build-time harness, or inside the test suite | Stage 5 (shell), Stage 6 (identity/config/journal), Stage 8 (packages), Stage 9 (network) |
| **Crypto vectors** | Official test vectors (NIST, RFC) for every algorithm | Host and QEMU | Stage 6 (login KDF), Stage 8 (package signatures) |

Fuzzing and sanitizer harnesses are build-time tools and may use existing software; they must
never end up in a runtime image, and the ELF audit enforces that.

## Running tests

- `make check` — audit + unit + error-path tests that are safe on the host. It also runs
  GCC `-fanalyzer` over every C source (`scripts/analyze.sh`), runs the libc test suite a
  second time against the debug allocator (`libc-test-debug`), and runs the allocator
  debug-mode probes (`malloc-debug-run`: canary overwrite including alignment slack, double
  free, write after free, realloc after free). Both the suite and the allocator probes run
  again with sloplibc and the tests built with
  `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all` (D-017):
  `libc-test-ubsan`, `libc-test-ubsan-debug` and `malloc-debug-ubsan`. `ubsan-trap-run`
  proves the traps work: eight kinds of undefined behaviour, plus one overflow inside
  sloplibc's `abs`, must each end with SIGILL. It also requires traps in every UBSan
  library and every `build/bin/*-ubsan` binary, a UBSan library in every UBSan binary's
  linker map, no plain sloplibc/slopcrypto in those maps, and no sanitizer runtime symbol
  (D-056). The Stage 6 component UBSan builds join `make check` through
  `ubsan-components` and the host suites listed below. Stage 3 adds `slopinit-test-run` (unit parser including `console = interactive`,
  dependency order; Stage 6 #4 adds `user`/`group` parsing, `getpwnam`/`getgrnam`
  resolution, passwd-derived home and shell, missing/duplicate/malformed account errors
  and the group-without-user rule),
  `sloplog-test` (journal daemon/client on the host), `logfwd-test` (partial journal
  record drop count), `slopinit-initramfs-test` (entries, modes, symlinks,
  `/dev/console`) and `mkcpio-test` (the newc writer). Stage 6 #5b extends
  `sloplog-test` with a second ingest writer that must not displace PID 1's connection. Stage 4 adds `slopbox-test`
  (host success, usage and I/O-error checks for every command), `slopbox-guard-test`
  (rm path guard, kept as a unit test so a regression cannot delete the host root),
  `slopbox-ps-race-test` (a process that exits between opening and reading
  `/proc/PID/stat` is skipped; the race is created deterministically with its own child) and
  the QEMU slopbox checks inside `run-test-slopinit`, including a real tmpfs
  `mount`/`umount` pair and `dmesg`. `run-test-slopinit` also checks that `sloplog -f`
  follows a new service record. `run-test-slopinit-nolog` boots an image without the
  `sloplogd` binary: a `logger` unit retries the missing binary, a `console = no`
  oneshot overflows PID 1's 64 KiB journal queue, and the selftest checks that PID 1
  keeps serving the control socket and supervising, and that `sloplog` exits 1 with
  "cannot connect". `libc-test-fs` covers the `statfs`/`fstatfs`/`klogctl` wrappers.
  `scripts/tests/libc-test.sh` runs each case
  in a fresh directory under `build/` (the file and stdio tests create files there),
  feeds a fixed stdin, compares stdout byte for byte, checks that stderr is unbuffered and
  kills any run that exceeds 60 s. It also runs host-only modes for `exit`/`atexit` and
  `abort` (normal, blocked and ignored SIGABRT), with core dumps disabled. Inside
  `libc-test`, the tests that exhaust the heap run last (D-016).
- Stage 6 adds `tests/sloplibc/libc-test-userdb.c` (the `/etc/passwd`, `/etc/group` and
  `/etc/shadow` parsers on files under `build/`, never the host's `/etc`) and
  `libc-test-identity.c` (the identity, supplementary-group and terminal helpers).
  #2a and #2b are implemented in 2026-12-04 and run in all four host builds and the
  default/UBSan builds in QEMU. The userdb fuzz suite (#2c) and the shared-config parser
  fuzz suite (#6) are implemented in 2026-12-04; the journal-record fuzz suite (#7/#8) is
  `make journal-fuzz` (D-058). The
  PBKDF2/SHA-256/HMAC code from Stage 6 #5a is checked against NIST CAVP SHA-256 vectors
  (the FIPS 180-4 algorithm), RFC 4231 and RFC 7914 §11 PBKDF2-HMAC-SHA256 vectors (D-060); #5a is
  implemented in 2026-12-04. Stage 6 #4 adds `user`/`group` host parser tests and, in
  `run-test-slopinit`, a fixed test account and supplementary group in the initramfs
  plus a 0600 root-only file: a oneshot reports its uid/gid/groups and
  `HOME`/`USER`/`LOGNAME`/`SHELL`, proves it cannot read the file or `setuid(0)`, units
  naming a missing user or group are failed while PID 1 stays up, and a user in 256
  supplementary groups makes `initgroups` fail with `E2BIG`, failing only that unit
  before `exec` (D-050). Stage 6 #5b adds the console-login image and suite, the
  hash/lock host tests and the scratch-root `passwd` suite (D-048). Stage 6 #9 adds
  `run-test-stage6-system`, a two-boot suite on the real ext4 root (two users, a
  per-user service, passwd-backed `id`/`whoami`, a persistent journal record, and a
  login prompt with no shell before credentials); it joins `make run-tests` with the #1
  disk probe.
- Stage 6 #8 adds readiness, reload and `enable --now` coverage. On the host,
  `slopinit-test-run` (118 checks on 2026-12-05) parses `type = notify` and
  `ready_timeout` (default, explicit, duplicate, wrong-type and invalid values), checks
  `console = interactive` on notify, compares definitions field by field and exercises
  the pure reconciliation plan: new/newly enabled → start, disabled/removed → stop,
  changed running → restart, unchanged → untouched, changed stopped → definition only,
  dependent cascades, and `RELOAD NAME` for unchanged/start/restart/disabled/unknown.
  `libc-test-socket` checks `getsockopt(SO_PEERCRED)` on an accepted Unix connection.
  `run-test-slopinit` and its four variants additionally check: a notify unit that sends
  `READY=1` reaches running; a notify unit that never sends is killed after
  `ready_timeout` and failed; the readiness socket is mode 0600 owned by the unit's
  uid/gid and removed on stop; a readiness message from a process outside the unit's
  session is rejected; full reload starts/stops/restarts and lists actions while leaving
  unchanged units with their pid and stopping a removed running unit; `RELOAD NAME`
  rejects disabled and unknown names;
  a required unit that fails after starting stops and fails its dependent while PID 1
  keeps serving; and `slopctl enable --now` (both argument orders) enables and starts
  while an unknown name fails. The no-journal image keeps its own three-unit config and
  skips the normal-mode checks.
- Generated expected-value tables (`tests/sloplibc/*-cases.h`) hold data produced once
  from the host's glibc and cross-checked where a second oracle exists. Only the data is
  committed; each file's header says how it was made. The Stage 2 #8 maths table
  (`tests/sloplibc/math-trans-cases.h`) is the exception: its generator
  (`tests/sloplibc/gen/gen-math-transcendental.py`, standard-library Python only, fixed
  seed, deterministic) is kept and re-run by hand, because it is our own
  arbitrary-precision oracle (D-018). A result passes when it equals one of the two
  representable neighbours of the exact value (error below 1 ulp).
- `make math-consts-check` (part of `make check`) — re-runs
  `sloplibc/gen/gen-math-consts.py` and requires the committed
  `sloplibc/src/math-consts.c` to be identical (D-018).
- `make run-qemu-test` (part of `make check`, no boot) — the QEMU runner refuses a
  missing or unset `KERNEL` with a message naming `KERNEL=`, the bzImage version reader
  is unit-tested (D-010), and a fake-QEMU log with passing check lines but a final
  selftest FAIL must fail the run.
- `make run-test` — boots the image in QEMU and runs the system tests over serial. Every
  QEMU report records the kernel path and the version read from its header.
- `make run-test-libc` — boots `libc-test` as `/init` and runs the libc unit/error tests
  inside QEMU.
- `make run-test-libc-ubsan` — the same inside QEMU for the UBSan trap build.
- `make slopsh-test` (part of `make check`) — command-list syntax, word expansion,
  process and environment behavior, POSIX subset comparisons with the host's
  `/bin/sh`, malformed inputs, prompt recovery using a PTY, concurrent text pipes,
  ordered fd redirections and descriptor exhaustion during pipeline setup. PTY
  coverage also includes mid-line and multiline editing, terminal mode restoration,
  history recall, incremental search, persistent history permissions and eviction,
  command/path completion and the `TERM=dumb` fallback (D-040), along with syntax
  highlighting, explicit history-suggestion acceptance and editor configuration
  (including byte-identical script output and status with and without it, D-042).
  A separately audited host shell uses linker wrappers to inject script-close,
  backup-close and stderr-restoration failures. It is not in the boot image.
- `make slopsh-ubsan` — build and audit Slopsh and its fault-injection variant
  with `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all` and
  instrumented sloplibc. `make slopsh-test-ubsan` reruns the whole host suite
  against those binaries (part of `make check`).
- `make ubsan-components` (part of `make check` and `all`) — build and audit
  `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan`,
  `slopuser-ubsan`, `login-ubsan`, `passwd-ubsan` and the UBSan `slopuser-test` and
  `passwd-test` builds. Every component object is compiled with the UBSan trap flags,
  and every binary links the original `_start`, `libsloplibc-ubsan.a` and, where it uses
  crypto, `libslopcrypto-ubsan.a`. `ubsan-trap-run` scans every `build/bin/*-ubsan` for
  trap instructions, sanitizer-runtime symbols and the UBSan libraries, and rejects a
  link against a plain sloplibc/slopcrypto (D-056).
- `make slopuser-test-run` (part of `make check`) — add/delete users and groups,
  lock/unlock, PBKDF2 password set, duplicate names/UIDs/GIDs (including a second
  uid/gid 0), root/primary-gid/group-gid-0 deletion refusal, a held-`flock`
  contention case, exact 4 KiB and over-long database lines, and missing-user
  `passwd`/lock/unlock failures on a scratch `/etc` under `build/`. The test build's
  `SLOPUSER_TEST_FAIL_WRITE=N` hook fails the Nth database write with `ENOSPC` once,
  so the suite can check that add and delete restore every already-replaced file;
  the production binary must refuse a non-root caller with the exact diagnostic.
  Report in `build/reports/slopuser-*.txt`, rollback limits in D-051 (#3).
- `make slopuser-auth-test-run` (part of `make check`) — the D-045 hash format against
  fixed PBKDF2 vectors, malformed iteration/salt/digest fields, the `!`/`*` lock
  convention, a hash round trip with a maximum-length password and the CR/LF/over-long
  line reader. Report in `build/reports/slopuser-auth-*.txt` (#5b).
- `make passwd-test-run` (part of `make check`) — `passwd` on a scratch `/etc`: the
  production binary's setuid refusal, wrong and correct old passwords, old-password
  revocation after a change, cross-user refusal, root changing another account, a
  locked account, symlinked/hard-linked/writable/unreadable/corrupt shadow files, mode
  0600 and no temporary file, injected `setgroups`/`setgid`/`setuid` failures, and a
  change with stdout, stderr or both closed that must not write into the lock file
  (D-059).
  Report in `build/reports/passwd-*.txt` (#5b).
- `make slopuser-test-ubsan-run` and `make passwd-test-ubsan-run` (part of
  `make check`) — the same scratch-root suites with the UBSan `slopuser-test`/`passwd-test`
  builds and the UBSan production `slopuser`/`passwd` refusal paths (D-056).
- `make slopbox-test-ubsan` (part of `make check`) — the 208-check Slopbox host suite
  against `slopbox-ubsan`, invoked through a symlink named `slopbox` because the
  dispatcher uses `argv[0]`.
- `make sloplog-test-ubsan` (part of `make check`) — the 47-check journal host suite
  against `sloplogd-ubsan` (`SLOPLOG_LOGD` in `scripts/tests/sloplog-test.py`).
- `make login-initramfs-test` (part of `make check`) — checks the console-login
  archive's passwd/group/shadow entries, mode 0600 shadow, 4755 `passwd`, getty unit
  symlinks, the test home directory and fixed metadata. Report in
  `build/reports/login-initramfs-*.txt` (#5b).
- `make rust-test-run` (part of `make check`) — Stage 8 #1 (D-065): runs the Rust test
  program `rust-test` (sloplibc's Rust interface over the C sloplibc) on the host: its
  eight checks (vector growth, formatting, boxes, 64- and 4096-byte aligned allocation
  and growth, a failed `try_reserve`, `errno` from a failed write, 128-bit arithmetic),
  arguments as raw bytes, a panic, an arithmetic overflow and a failed allocation each
  ending with SIGABRT and one report line at the exact source position, exit 1 when
  standard output is closed, a usage error, and no host path (repository or Rust
  sysroot) inside the binary. Report in `build/reports/rust-test-*.txt`.
- `make spam-unit-run` (part of `make check`) — Stage 8 #3 (D-067): 543 hand-made
  checks of SPAM's JSON, TOML-subset, version and constraint parsers: valid documents
  (including the specification's `package.toml`), every malformed case with its exact
  error kind, line and column, depth limits at the limit, one past it and 100,000 deep,
  the writer's exact compact and pretty output and round trips, version order over
  SemVer, generic and mixed sequences, and constraints with matching and non-matching
  versions. `make run-test-spam-unit` (part of `run-tests`) runs the same program as
  `/init` in QEMU.
- `make spam-fuzz-run` (part of `make check`) — Stage 8 criterion 3 for these parsers:
  12,000 generated inputs each for JSON, TOML, versions and constraints (seed `0x5a3`,
  half grammar-built, half mutated), failing on a crash, panic or timeout, a JSON
  value whose compact or pretty output does not parse back to it, a non-deterministic
  TOML parse, a version order that is not antisymmetric, transitive or consistent with
  equality, `>=`/`<` constraints that disagree with the order, and a pre-release
  (SemVer `-pre` or generic `~`) that matches `*`. On 2026-12-05 it
  also ran 20 seeds x 200,000 inputs per parser with no failure, and a deliberately
  broken JSON writer made it fail.
- `make clippy` (part of `make analyze`) — Clippy on every Rust crate with warnings as
  errors and `clippy::undocumented_unsafe_blocks`; `analyze.sh` fails if a crate root
  (`#![no_std]`) exists that no Clippy target covers.
- `make elf-audit-test` (part of `make check`) — the audit's self-tests, including the
  Rust cases and check 7 (ARCHITECTURE.md §4.1).
- `make slopcrypto-test-run` (part of `make check`) — SHA-256, HMAC-SHA256 and
  PBKDF2-HMAC-SHA256 vectors (FIPS 180-4 SHA-256, RFC 4231 HMAC including the official
  case 4 message, RFC 7914 §11 PBKDF2-HMAC-SHA256 c=1 and c=80000 with dkLen=64, hashlib-computed
  PBKDF2 with c=1/2/4096 and the empty-salt path), the embedded-NUL and error paths,
  `slop_wipe`, `getrandom` and constant-time comparison, in the normal
  and UBSan-trap builds; both binaries pass the ELF audit. Report in
  `build/reports/slopcrypto-*.txt` (D-045). Stage 8 #2 (D-066) adds SHA-512 (the FIPS
  180-4 examples and nine padding-boundary lengths computed with hashlib) and Ed25519:
  the five RFC 8032 §7.1 vectors (extracted from the RFC text by
  `tests/slopcrypto/gen/extract-rfc8032.py`), 64 keys and signatures made by OpenSSL
  (`gen-ed25519-cases.py`, both generated headers committed), changed messages,
  signatures and keys, S + L, S = L and S = 2^256 - 1, non-canonical, off-curve and
  small-order public keys and R values, a forgery under the identity key, a NULL empty
  message and 16 random round trips. Disabling the S range check and the small-order
  key check makes the suite fail (checked 2026-12-05).
- `make slopsh-fuzz` (part of `make check`) — feed 12,288 seed-generated inputs
  to the UBSan build's `-n` syntax-only stdin path. Byte and token sequences,
  valid and deliberately incomplete grammar, and truncated and mutated
  commands exercise the lexer and parser without running the input. The test
  requires at least 10,000 distinct inputs and enforces 2 seconds per input
  and 90 seconds overall. The report lists the seed, counts and run time;
  failures include the case number and literal input bytes (D-041).
- `make userdb-fuzz` (part of `make check`) — generates 10,000 deterministic identity
  database files (seed `0x6A10`) and feeds every file to the passwd, group and shadow
  parsers through a host-only `libc-test` mode. It runs the debug, UBSan-trap and
  default builds under a 90-second limit per build, requires every generated regular file to be enumerated and the full count reported,
  and writes a report. The corpus mixes valid and malformed fields, CRLF, NUL bytes,
  comments, 4 KiB boundaries, 256/257-member groups and random tails (#2c, D-047).
- `make slopnet-test` (part of `make check`) — every `slopnet` subcommand's success,
  usage-error (exit 2) and failure (exit 1) paths on the host. Read-only commands run
  against the host's interfaces; commands that would change the network run only
  where the kernel refuses them, which the `hostcaps` guard below decides (not root
  and no `CAP_NET_ADMIN`; otherwise a SKIP line; AGENTS.md §7). The `lookup` command
  line runs against the scripted DNS server (`tests/sloplibc/dnsserver.py`); `up -n`
  covers the shared parser's limits and diagnostics. The `resolv.conf` writer runs on
  a scratch file through `slopnet-parser-test write-resolv`: mode 0644 under umask
  000, 022, 077 and 777, a stale or symlinked temporary file, error clean-up, and a
  writer killed at its first write by a file-size limit of 0, whose temporary file
  must already have mode 0644 (D-084).
- `make hostcaps-test` (part of `make check`) — unit tests of
  `scripts/tests/hostcaps.py`, the guard for host cases that expect `EPERM` from the
  kernel (`slopnet-test`'s permission checks, `slopbox-test`'s `insmod` check). It
  reads `CapEff` and `CapAmb` from `/proc/self/status`. The tests feed it made-up
  status texts: each of the 64 bits alone in either set, the other sets, root, and
  missing, repeated or malformed fields, which count as "held" so that an unknown
  state skips the case (D-084).
- `make slopnet-unit` (part of `make check`) — `slopnet-parser-test unit`, built with
  UBSan traps: hand-made netlink and DHCP messages, including malformed ones, and the
  DHCP client driven by a simulated clock and server through backoff, offer selection,
  NAK, renewal, rebinding and expiry.
- `make slopnet-fuzz` (part of `make check`) — the same binary feeds 12,000
  seed-generated inputs to each of the netlink and DHCP parsers (the DHCP ones also to
  the client): mutated valid messages, random bytes, odd-aligned buffers and oversize
  inputs. Any trap or a 600-second timeout fails it.
- `make resolv-unit` / `resolv-fuzz` (part of `make check`) — `resolv-test`, built
  with UBSan traps against the UBSan sloplibc: hand-made DNS names, queries and
  replies (malformed ones included), the `slopresolv.h` argument checks and status
  texts, then 12,000 generated DNS replies the same way as `slopnet-fuzz` (D-074).
- `make resolv-host-test` (part of `make check`) — `tests/sloplibc/resolv_test.py`
  drives `resolv-test lookup` and `resolv-test connect`, which call `slop_resolve` and
  `slop_tcp_connect`, against the scripted DNS server on 127.0.0.1 and 127.0.0.2 and
  TCP servers on loopback, as an ordinary user: answers, CNAME chains, NXDOMAIN,
  SERVFAIL, wrong ID, source or question (ignored), compression loops, timeouts with
  retry to the next server, TC completed over TCP, `/etc/hosts` first, the overall
  time limit, refused group- or world-writable, FIFO, directory and over-64 KiB files
  (a named file with a foreign owner only when run as root; the system's own file
  with a foreign owner is tested in QEMU, D-084), and TCP connections by address, hosts
  name and DNS name, falling through to the next address, refused, timed out, and a
  silent first address limited to its share of the time. Report in
  `build/reports/resolv-host-test-*.txt`.
- `make config-fuzz` (part of `make check`) — generates 10,000 deterministic
  configuration inputs (seed `0x6C0F`) and parses every file through a host-only
  `libc-test` mode (`slop-config-fuzz DIR`) in the debug, UBSan-trap and default builds,
  each under a 90-second limit. The corpus mixes valid `key = value` entries, comments,
  blanks, CRLF, missing `=`, empty keys, NUL bytes, quoted and inline-`#` values, 4 KiB
  line boundaries, random bytes and one over-large file. The same `libc-test` suite has
  the parser's syntax, limit, `file:line`, callback-stop and buffer-mode unit tests;
  `slopinit-test-run` covers the migration (`file:line` unit diagnostics, CRLF). Report
  in `build/reports/config-fuzz-*.txt` (#6, D-049).
- `make journal-fuzz` (part of `make check`) — generates 10,000 deterministic journal
  record files (seed `0x6A11`) with valid CRC-correct records, bad magic/length/field
  ranges/checksums, truncations, random bytes and concatenations, and feeds every file to
  `journal_decode` in the debug, UBSan-trap and default builds under a 90-second limit
  each. The harness advances by the decoded length so multi-record files are scanned like
  `journal_walk`; it requires every file and at least the same number of valid records in
  all three builds, and fails on a crash, trap or timeout. Report in
  `build/reports/journal-fuzz-*.txt` (D-058).
- `make slopsh-bench` — optional host benchmark: startup, one Slopbox command,
  a 1,000-line script, a 4.25 MB text pipeline and RSS from `/proc/PID/smaps_rollup`.
- `make run-test-slopinit` — boot slopinit and run the end-to-end service, journal,
  orphan, stop-timeout, oneshot start-timeout, busy-output drain, per-service identity
  (uid/gid/groups, passwd environment, root-only file denied, no root regain, missing
  user/group units fail) and poweroff checks, plus the Slopsh `-c`, kernel shebang and
  text pipeline tests against real Slopbox commands.
- `make run-test-slopinit-reboot` / `-sigterm` / `-sigint` — the same boot with a
  `slopctl reboot`, SIGTERM poweroff or SIGINT reboot ending. In the SIGTERM boot the
  selftest first leaves PID 1 waiting for `notify-hang` (`ready_timeout = 3600`), so the
  poweroff must interrupt a start wait (D-061); `scripts/run-qemu.sh`
  accepts `EXPECT=poweroff|reboot` and records it in the report.
- `make run-test-slopinit-nolog` — the slopinit boot without the `sloplogd` binary
  (see above).
- `make run-test-slopsh` — launches `make run` and types into its serial console
  (`scripts/tests/slopsh-console-test.py`). It checks the prompt, history recall,
  multiline input, a redirected pipeline, a sorted glob, a function with an
  expanding here-document, Ctrl-C at the prompt and during `cat`, an INT trap,
  background jobs with `jobs` and `fg`, Ctrl-Z and `fg`, and `slopctl status`.
  `slopctl poweroff` must end the VM cleanly without a kernel panic (D-043).
- `make run-test-slopnet` — boots the slopinit image with slopnet, a virtio card on
  QEMU user networking and a static configuration
  (`scripts/tests/slopnet-qemu-test.py`). The host side runs a TCP server and the
  scripted DNS server on 127.0.0.1, which the guest reaches as 10.0.2.2. The guest
  checks addresses and default routes (IPv4 and IPv6), `check`, ping to the gateway,
  a TCP connection to the host server, DNS over UDP and TCP, `/etc/hosts`, and
  deleting and re-adding a route, address and link state. A `usercheck` unit with
  `user = sloptest` repeats the DNS, `/etc/hosts` and TCP checks as uid 1000 and checks
  that the account cannot add an address (D-074). `/etc/resolv.conf` is then pointed
  at a mode 0644 file owned by a third account: root and, through the `stubcheck`
  unit, `sloptest` resolve through it, both are refused the same file when it is
  named with `-c`, and a group-writable one is refused (D-084). `slopnet up` under
  umask 000 and 077 must leave a root-owned mode 0644 `/etc/resolv.conf` and no
  temporary file. The host side checks that the guest
  really reached both servers. Needs the booting kernel's module tree (D-071).
- `make run-test-slopnet-dhcp` — the same image configured with `method = dhcp`:
  `slopnet dhcp` gets a lease from QEMU's built-in DHCP server; the guest checks the
  address, the `proto=dhcp` default route, the nameserver and the same gateway, TCP
  and DNS checks, as root and as `sloptest`, and the `resolv.conf` owner checks.
- `make run-test-login` — launches `make run-login` and drives the Stage 6 #5b console
  (`scripts/tests/login-console-test.py`): unknown user, wrong password, the two-second
  failure delay, no password echo, a locked account, the successful session's environment
  and passwd-backed `id`/`whoami`, `pwd`, terminal, setuid `passwd` with cross-user and
  wrong-old-password refusals, a password change, logout back to the login prompt,
  old/new password verification, root login, the `login` failure records in `sloplog`,
  and a clean poweroff (D-048).
- `make run-test-slopinit-ubsan` (part of `run-tests`) — the slopinit self-test image
  rebuilt with `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan` and
  `slopsh-ubsan`; it must print the normal 144-check `slopinit-selftest: PASS` banner,
  power off and show no kernel panic or UBSan trap (D-056).
- `make run-test-login-ubsan` (part of `run-tests`) — the console-login image with
  `login-ubsan`, `passwd-ubsan`, `slopbox-ubsan`, `slopsh-ubsan`, `slopinit-ubsan` and
  `sloplogd-ubsan`; all 35 login/passwd checks must pass. The UBSan PBKDF2 work is slower,
  so the stage6 UBSan suite uses 60 s for a failed login and 90 s for a login prompt; the
  normal suite keeps 15 s/30 s.
- `make run-test-stage6-system-ubsan` (part of `run-tests`) — the two-boot ext4 root
  rebuilt with the UBSan binaries; the same 33 checks must pass across both boots
  (D-056).
- `make run-test-stage6-disk` (part of `run-tests`) — builds the Stage 6 #1 ext4 image
  with a fixed UUID and hash seed, boots it twice on virtio with `root=/dev/vda`, and
  requires the marker written in boot 1 to be read back in boot 2 with no kernel panic
  (D-046). `repro-check` compares the image and probe byte for byte.
- `make stage6-root-image` (built by `run-test-stage6-system` and `repro-check`) — builds
  the real 256 MiB Stage 6 ext4 root: slopinit, slopuser, getty/login, sloplogd,
  Slopbox/Slopsh, the root/alice fixtures from `config/slop/stage6-overlay`, the
  `services-stage6` units and the test-only `stage6-journal-record` writer. It uses a
  fixed UUID/hash seed, mode/ownership fixes inside fakeroot and `SOURCE_DATE_EPOCH=0`;
  two clean builds are byte-identical.
- `make run-test-stage6-system` (part of `run-tests`) — copies the root image, boots it
  twice on virtio (`root=/dev/vda`) and drives the serial console
  (`scripts/tests/stage6-system-test.py`). Boot 1 logs in as root, creates bob with
  `slopuser`, sets his password through a pipe and writes a managed `stage6boot` record.
  Boot 2 checks that the console is a login prompt (a typed command is a user name and
  fails), logs in as bob (created in boot 1) and alice (baked in) with passwd-backed
  `id`/`whoami`, reads the per-user service's alice identity, logs in as root, returns
  the boot-1 record with `sloplog -u stage6boot` and the service record with
  `sloplog -u userdemo`, and powers off. It requires QEMU exit 0 and no `Kernel panic`
  on both boots; the report records the base image SHA-256, checks, failures and both
  serial logs (D-054).
- `make run-test-rust` (part of `run-tests`) — boots `rust-test` as `/init`: it runs its
  eight checks as PID 1, prints `rust-test: PASS (8 checks)` on `ttyS0` and powers off
  through `slop_reboot`.
- `make run-tests` — runs every QEMU suite (the twenty listed here: `run-test`,
  `run-test-libc`, `run-test-libc-ubsan`, the five slopinit suites, `run-test-slopsh`,
  `run-test-login`, the two slopnet suites, `run-test-stage6-disk`,
  `run-test-stage6-system`, `run-test-rust`, `run-test-spam-unit`, `run-test-spam-core` and the three UBSan
  images); it fails if any suite fails.
- Every test run writes a report to `build/reports/` (what ran, pass/fail, log paths).
- Tests that are slow or need QEMU are marked so they can be selected separately; they are not
  skipped silently. A skipped test is reported as SKIPPED with the reason.

- Stage 8 #4 adds `make spam-codec-run` (audited no_std probe against Python's
  zlib/gzip, including stored/fixed/dynamic and multi-block DEFLATE, optional gzip
  headers, checksums and output limits) and `make spam-package-run` (independent
  JSON/gzip/SHA-256 layout checks, every-byte tampering through extraction with no
  disk changes, exact modes under umask 000/077, existing/symlink destination
  refusal). Both join `make check`, and their binaries join `repro-check` and
  Clippy. `spam-unit` now also checks signed malformed archives, unsafe symlinks,
  traversal, types, permissions, bounds and actual extraction, on the host in its
  scratch directory and as PID 1 in QEMU. `spam-fuzz` includes gzip/DEFLATE and
  signed/unsigned `.slpkg` inputs (12,000 each by default); signed mutations reach
  the index and decompressor rather than only testing signature rejection.
  The exhaustive signature cases take about 82 s under TCG on the native host;
  `run-test-spam-unit` therefore uses `SPAM_UNIT_TIMEOUT=180` by default, separate
  from other suites' `TIMEOUT`. Override it explicitly to select another budget.
  Never execute these extraction probes directly in an arbitrary host directory;
  use the runners, which confine their writes to `build/test/`.

- Stage 8 #5 adds `make spam-core-run` (part of `make check`). It runs the real
  CLI only under its BUILD scratch directory: local install/update/remove,
  manifests/ownership, reasons/protection, independent roots, dry-run, executable
  launch, tampering, malformed state, unsafe keys/locks/paths, nonblocking FIFOs,
  dirty/user-data preservation, merged symlink attacks, and a real EFBIG write
  failure. A separate audited `spam-fault` program injects errors and SIGKILL at
  14 fresh-install and 9 remove/reason checkpoints; after every cut, `check` must
  accept a complete old/new state and a normal retry must recover safely. The
  baseline is rebuilt fresh and the suite asserts all store-creation checkpoints
  were reached. A deliberately broken isolated build that published a generation
  before writing its database was rejected by the fault matrix. Production does not read the test fault environment variables.
  The versioned database and argument parsers join `spam-fuzz` (12,000 inputs each).
  Ancestor regressions retain refusal of group/other-writable paths above private
  state leaves, including a non-root caller's own sticky directory (D-088).
- `make run-test-spam-core` boots a QEMU-only PID 1 selftest that creates a test
  home/key/package, drops CLI children to uid/gid 1000, installs a signed package,
  executes an installed original ELF, checks queries, reasons, protection, dry-run,
  tampering and removal, refuses system scope, and asserts no system package state
  exists. It joins all earlier suites in `make run-tests` (20 suites total) and uses
  a 180-second budget. The CLI, fixture, fault and selftest binaries plus their
  initramfs join the ELF audits, Clippy and two-clean-build comparisons. The host
  never runs the PID 1 selftest or changes account IDs; that happens only in QEMU.
  The QEMU suite also recreates PR #100's foreign uid-1001, mode-0755 workspace
  ancestor above a uid-1000 private leaf: state and key reads must be refused,
  no state may be created, and ordinary installs on a trusted path must succeed.

- Stage 8 #6 extends `spam-unit` with dependency grammar, constraints, virtual
  providers, conflicts/cycles, graph closure and a separate exhaustive oracle.
  `spam-fuzz` has a ninth 12,000-input family: dependency metadata/requirements
  and small resolver catalogues checked against direct numeric constraints.
  Database fuzzing includes v1/v2 migration and argument fuzzing covers the new
  commands/options. `spam-core-run` additionally exercises recursive installs,
  candidate trust (including unused archives), version preference/replacement,
  graph queries, optional persistence, protected/explicit autoremove reachability,
  v1 migration and dirty-state refusal. Its additional fault matrices have 24
  dependency-install and 9 autoremove checkpoints, errors and SIGKILL at each,
  requiring complete old/new state and safe retry. The ordinary-user core QEMU
  image also tests recursive install, deps/rdeps/graph, removal refusal, retained
  dependency verification, and dry-run/real autoremove.

- Stage 8 #7 (D-090) adds `versions-cases` to `spam-unit` (alias tables, the
  default-version policy and pins, `NAME@SPEC`, record lookup) and format-3
  database cases, including the defined refusal of formats 1 and 2. `spam-fuzz`
  has three more 12,000-input families: `NAME@SPEC` arguments, alias selection
  against a brute-force oracle with its own order key, and the multi-version
  resolver against a subset-enumeration oracle; database inputs converted to an
  old format must never be accepted. `spam-core-run` runs
  `scripts/tests/spam-versions-test.py`: versions side by side, aliases on disk and
  executed through alias paths, `use`/`current`/`versions`/`pin`/`unpin` with
  success, usage-error and failure cases in human and JSON output, dry runs,
  file-conflict refusal of a default switch, alias tampering, old databases and
  fault matrices (error and SIGKILL) at all 15 checkpoints of installing a second
  version and all 10 of `use`, `pin` and removing one of two versions. Every
  earlier generation-publishing matrix gained the `aliases-written` checkpoint
  (install 15, dependency install 25, autoremove/remove/reason 10). The core QEMU
  image installs two versions of an original ELF as uid/gid 1000, runs both
  through alias paths, switches with `use`, pins and removes both.; it also checks
  that a pinned only version cannot be removed. The PR #106 review added
  regression cases for removing a pinned only version (unit, CLI and QEMU),
  refused mutations on a missing state creating nothing, normalised displayed
  paths with `--root DIR//state/`, `autoremove` of a default with the reported
  default change, `use`/`pin` refused by an unsafe new merged link graph, alias
  directory mode tampering, and exact remove/reason checkpoint counts (10 each).
  Local results: `spam-unit` 3,041 checks, `spam-core` 2,548 commands,
  `run-test-spam-core` 64 checks.
- Stage 8 #8 (D-093) adds `scope-cases` to `spam-unit` (scope selection by uid
  and flags, profile names, state/profile/`~/.local/bin` paths, link planning:
  add, remove, unchanged, foreign, tampered, repair; the link record; the
  pre-profile layout refused as `unsupported-layout`). `spam-fuzz` has three more
  12,000-input families: profile names and HOME-derived paths against an
  independent rule, link planning against a set-based oracle that also applies
  the plan to a model directory, and the link record parser; the argument family
  gained `profile`/`--profile`/`--yes` tokens and the invariants "never `--user`
  with `--system`" and "every accepted `--profile` value is valid".
  `spam-core-run` runs `scripts/tests/spam-profiles-test.py` (HOME always under
  `build/test/spam-core`): the new layout, the old layout refused with no change,
  every `profile` subcommand and the new flags with success, usage errors and
  failures in human and JSON output, dry runs, two profiles with different
  versions, defaults, pins, reasons and dependency graphs (criterion 6), decision
  8 (another profile's package never satisfies a requirement), the scope-wide
  lock, `profile remove` with and without `--yes`, `~/.local/bin` links created,
  relinked on a default switch, removed, foreign files refusing installs with no
  change and never deleted, tampered links, `check` repairs, and fault matrices
  with an error and a self-SIGKILL at every checkpoint of installing into a named
  profile (15), an install adding a link (19), a remove deleting a link (14),
  `profile create` (6) and `profile remove` (4). The tests that encoded the old
  layout use `STATE/profiles/default/...` now; `list --profile other` and
  `--system` as a user changed deliberately from usage errors to `not-found` and
  `permission` (exit 1). The core QEMU image also runs the system scope as root
  (`--system` and no flag, modes of `/var/lib/spam`, decision-10 refusals,
  `--user` refused for root, a named system profile) and as uid/gid 1000 runs the
  system program through `login`'s `PATH`, is refused `--system`, cannot write
  system state, installs its own copy that shadows the system one in
  `~/.local/bin`, and changes nothing under `/var/lib/spam`.
  `slopuser-auth-test` checks `auth_login_path`; `run-test-login` checks the
  session's `PATH`. As uid 0 (CI's root job) every host `spam` invocation must name
  its own `--root` (the runner fails otherwise), `spam-core` fails if
  `/var/lib/spam` changed, and the HOME user-state cases are reported as SKIP with
  the reason (root without a flag is the system scope; `--user` is refused for
  root, D-093 question J); the QEMU image covers them as uid 1000.

## Continuous integration

`.github/workflows/ci.yml` (D-085) runs `make check` and `make run-tests` as two
parallel jobs on every pull request and every push to `main`, on GitHub's x86_64
Linux runners, in an Arch Linux container pinned to one Arch Linux Archive snapshot
(the versions in DEPENDENCIES.md). The suites run as an ordinary user (a root job is
proposed in #93), and `make run-tests` uses `TIMEOUT=120` until CI's QEMU uses KVM.
The repository is copied beneath `/home/slop/slopinux` before building (D-088),
so both state and signing keys have trusted directory ancestors. A real-CLI
empty-state probe checks this before the longer suites; numeric ownership and
modes of the original workspace ancestors remain in the setup log.
Each run uploads
`build/reports/` and `build/logs/` as an artifact named `check-reports` or
`run-tests-reports`.

- A green run is evidence for the commit it ran on, like a local run, and STATUS.md may
  cite it by its run URL. Read the reports for SKIP lines before claiming a test ran.
- A red run is a failing test (AGENTS.md §5): find the cause, do not re-run until it
  passes. A failure that only happens in CI is still a failure; record it in STATUS.md
  if it is not fixed in the same PR.
- CI does not replace running the tests you touched before pushing (AGENTS.md §2); it
  catches what you did not run and the merged result.

## Quality gates

| To reach state | Required evidence |
|---|---|
| COMPILED | Builds with `-Werror` and passes the ELF audit |
| UNIT-TESTED | Unit + error-path tests pass; static analysis has no open findings (or each is recorded in STATUS.md) |
| INTEGRATION-TESTED | Integration tests with its real neighbours pass in QEMU |
| SYSTEM-TESTED | Exercised in a booted image by the system test suite |
| STABLE | SYSTEM-TESTED, fuzzed if it parses external input, no open known issues, unchanged through at least one later stage |

A failing test is never deleted or weakened to pass a gate. If a test is wrong, fix it in its
own commit explaining why.
