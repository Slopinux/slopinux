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
  `/dev/console`), `mkcpio-test` (the newc writer) and `initramfs-deps-test` (a `make -n`
  against an empty build directory proves every `$(BIN)` initramfs rule builds each
  binary `make-slopinit-initramfs.sh` packs; `gfx-initramfs` once missed `getty`,
  `login` and `passwd`). Stage 6 #5b extends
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
  A lookup that finds nothing must leave `errno` unchanged (0 and a preset `EBADF`)
  in all five lookups, and a missing file must be `ENOENT` (D-075).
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
- The account-database issues #61 and #62 add `run-test-userdb-recovery` (part of
  `run-tests`), five boots of a copy of the Stage 6 root image: root-owned files that
  are group-writable, hard-linked or not owned by root (passwd) or group-readable or
  hard-linked (shadow) are refused by `login` and by a reload of the `user = alice` unit,
  each with its reason in the journal or on the console, and by `slopuser check`; a
  truncated `/etc/passwd` line is reported as `FILE:LINE` by `slopuser check`, refused by
  `slopuser add`, named by slopinit at the next boot where root cannot log in; after
  that boot's power cut, a `slop.rescue` boot replays the ext4 journal, gives a root
  shell, the file is repaired with `grep -v`/`chmod`/`mv`, two background jobs are
  left running (one ignores SIGTERM and SIGHUP), and when the shell exits slopinit must
  log that it stops them, that it sent SIGKILL, and that both ended; the boot then
  continues to a working login, neither job's `/proc` entry exists, and the journal
  holds login's `FILE:LINE` record (D-077); a final normal boot logs in root and alice,
  and `kill -TERM 1` in a rescue shell powers off without starting units. Each boot
  has the per-boot deadline of D-081 (210 s), and the suite prints `qemu-timing:` lines
  for every boot and PBKDF2 step. On the host the libc suite covers POSIX
  not-found `errno`, the trust rules (in a child that opts in with
  `slop_userdb_require_trusted`, and as root in `run-test-libc`), `slop_userdb_error`,
  the validator and the file check; `slopuser-test` covers `slopuser check` and refused
  writes of a damaged database.
- Stage 6 #8 adds readiness, reload and `enable --now` coverage. On the host,
  `slopinit-test-run` (162 checks on 2026-12-10) parses `type = notify` and
  `ready_timeout` (default, explicit, duplicate, wrong-type and invalid values), checks
  `console = interactive` on notify, parses the display workstream's `tty` key
  (`tty1`/`tty63`/`ttyS0` valid; `tty0`, `tty64`, `ttyS4`, `ttyS00`, empty, duplicate
  and `tty` without `console = interactive` rejected; a changed tty is a definition
  change; two enabled interactive units with the same explicit tty are rejected while
  a disabled duplicate or two different ttys are allowed, D-124), compares definitions
  field by field and exercises
  the pure reconciliation plan: new/newly enabled → start, disabled/removed → stop,
  changed running → restart, unchanged → untouched, changed stopped → definition only,
  dependent cascades, and `RELOAD NAME` for unchanged/start/restart/disabled/unknown.
  Since #59 it also drives the required-unit recursion of `supervise_start_unit_with`
  through a fake start function (nothing forks): a `requires` loop whose cycle flags
  are clear and a self-requiring unit fail without starting anything, and a chain of
  64 required units (the table limit) starts deepest first. A unit the depth limit
  fails takes its running dependents down, even when they sit after a loop in the
  table, and a failure cascade crosses a `requires` loop and still fails a diamond of
  dependents once each (D-079). Since #60 it checks
  `slop_write_all`, which slopctl and sloplog use to send requests: a reader child
  stops and continues the writer mid-`write()` (a real short write, shown first with a
  single `write()`), and the helper still delivers 1 MiB intact; a reader that exits
  part way yields `EPIPE`, not a stale `errno`.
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
  selftest FAIL must fail the run. A fake `qemu-system-x86_64` that records its
  arguments checks the accelerator choice with `QEMU_KVM_DEVICE` pointed at stand-ins
  (`/dev/null` as a usable device; a missing path, a regular file and, where the host
  has one, a character device without access as unusable): `-accel kvm` or
  `-accel tcg` as expected, `QEMU_ACCEL=tcg|kvm` forcing, a refused `QEMU_ACCEL=kvm`
  without a usable device and a refused unknown value (QEMU not started), the choice
  in the report and in run mode's output, no `-cpu`, and otherwise identical QEMU
  arguments for both accelerators (D-081). The fake QEMU also answers the KVM start
  probe (`-machine none -accel kvm`): it must run exactly once when KVM is a candidate
  and never otherwise, and a usable device whose probe fails must give `-accel tcg`
  with QEMU's error in the report and run-mode line, or a refusal under
  `QEMU_ACCEL=kvm`. The case with a character device the user cannot read and write
  is skipped where no such device exists, and always as root (`SKIP: … (running as
  root)`), because root's access checks succeed on every device.
- `make console-image-test` (part of `make check`, no boot) — runs `run-test-login`,
  `run-test-login-ubsan`, `run-test-slopsh`, `run-test-vga` and `run-test-vga-shell`
  through their real make
  targets and harnesses with a fake `qemu-system-x86_64` that records its arguments:
  QEMU must get each suite's own image as `-initrd` (the UBSan login suite the UBSan
  image, which must differ from the normal one; the VGA suites the dual-console and
  the VGA shell image),
  and each report must record that image as booted and pass the harness's own
  booted-image check. Added after the PR #101 review found
  that `run-test-login-ubsan` had always booted the normal image; it fails against the
  previous wiring (D-081).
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
  `SLOPUSER_TEST_FAIL_WRITE=N` hook fails the Nth staged write with `ENOSPC` once,
  so the suite can check that a failed add or delete changes nothing and leaves no
  file; the production binary must refuse a non-root caller with the exact diagnostic,
  and both test builds must refuse to run without `--root DIR` rather than read the
  host's `/etc` (the `slopuser-test` and `passwd-test` suites check this).
  Since D-083 it also checks the 10 s lock wait limit (`SLOPUSER_TEST_LOCK_WAIT`),
  that `slopuser passwd` prompts before locking, the removal of stale temporary files
  (exact names, regular files only), SIGTERM deferred until a change is complete, and
  `add`/`del` killed at every step (`SLOPUSER_TEST_KILL_AT=staged:FILE|renamed:FILE`):
  the files parse, the account is absent or complete, `check` reports the interrupted
  edit and the next edit or `slopuser repair` finishes or discards it, saying which
  (files published, or only an already-complete change's record removed). After the
  PR #90 review: a directory fsync that fails right after the intent record's rename
  (`SLOPUSER_TEST_FAIL_SYNC=.slopuser.intent`) leaves a committed change that `repair`
  really applies (before the fix the staged files were discarded and `repair` reported
  a change that was never applied); one that fails after staging
  (`SLOPUSER_TEST_FAIL_SYNC=staged`) changes nothing and leaves nothing; and the usage
  text explains exit status 143. Report in `build/reports/slopuser-*.txt` (#3).
- `make slopuser-auth-test-run` (part of `make check`) — the D-045 hash format against
  fixed PBKDF2 vectors, malformed iteration/salt/digest fields, the `!`/`*` lock
  convention, a hash round trip with a maximum-length password and the CR/LF/over-long
  line reader; the output buffers wiped after failed reads and hashes, and an `objdump`
  check that every function holding a password or derived key in `login`, `passwd`,
  `slopuser` and their UBSan builds still calls `slop_wipe` (D-082); and
  `scripts/check-no-test-hooks.sh`, which the audit of those six binaries runs, passing
  on them and failing on `slopuser-test`, `passwd-test` and their UBSan builds (D-083).
  Report in `build/reports/slopuser-auth-*.txt` (#5b).
- `make passwd-test-run` (part of `make check`) — `passwd` on a scratch `/etc`: the
  production binary's setuid refusal, wrong and correct old passwords, old-password
  revocation after a change, cross-user refusal, root changing another account, a
  locked account, symlinked/hard-linked/writable/unreadable/corrupt shadow files, mode
  0600 and no temporary file, injected `setgroups`/`setgid`/`setuid` failures, and a
  change with stdout, stderr or both closed that must not write into the lock file
  (D-059), and a missing user or uid reported as "does not exist", not as an `errno`
  text (D-075); that no prompt holds the lock, the lock wait limit, the stored hash
  re-checked under the lock, the two-second delay after a wrong old password (measured
  against a right one), stale-temporary-file removal and SIGTERM deferral, and a
  `passwd` stopped while it holds the lock (`SLOPUSER_TEST_STOP_AT=staged:shadow`):
  another change gives up after the lock wait and writes nothing, the caller kills it
  and the next change removes its staged file, or continues it and the change
  completes (D-083). The shadow-ownership check needs a group other than the test
  user's primary one: a supplementary group, or root; without one the suite fails and
  says so, and `make check-env` (the first step of `make check`) already fails for such
  a user and says how to add a group. CI's test user has the supplementary group
  `slopextra` for this (D-083).
  Report in `build/reports/passwd-*.txt` (#5b).
- `make slopuser-test-ubsan-run` and `make passwd-test-ubsan-run` (part of
  `make check`) — the same scratch-root suites with the UBSan `slopuser-test`/`passwd-test`
  builds and the UBSan production `slopuser`/`passwd` refusal paths (D-056).
- `make slopbox-test-ubsan` (part of `make check`) — the 208-check Slopbox host suite
  against `slopbox-ubsan`, invoked through a symlink named `slopbox` because the
  dispatcher uses `argv[0]`.
- `make sloplog-test-ubsan` (part of `make check`) — the 56-check journal host suite
  against `sloplogd-ubsan` (`SLOPLOG_LOGD` in `scripts/tests/sloplog-test.py`) and
  the UBSan build of the rate-limiter unit test `ratelimit-test-ubsan`
  (`SLOPLOG_RATELIMIT_TEST`). `make sloplog-test` runs the regular `ratelimit-test`:
  more than 64 `/dev/log` uids, slot reclaim and LRU eviction with an explicit clock,
  because the unprivileged suite cannot send foreign `SCM_CREDENTIALS` (#69).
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
- `make spam-unit-run` (part of `make check`) — Stage 8 #3 (D-067): 578 hand-made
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
  key check makes the suite fail (checked 2026-12-05). Stage 8 #13 (D-094) adds
  `slopcrypto-test-tls.c`: SHA-384 (FIPS 180-4 examples), HKDF-SHA256 (RFC 5869
  A.1–A.3), ChaCha20/Poly1305/AEAD (RFC 8439 2.1.1–2.8.2 and A.1–A.5), AES-128 (FIPS
  197 A.1, B, C.1), AES-128-GCM (GCM specification cases 1–4 with intermediate
  values) and X25519 (RFC 7748 5.2 including 1,000 iterations, and 6.1); OpenSSL and
  hashlib cross-checks generated by `gen-tls-cases.py` (`tls-cases.h`, committed);
  every single-bit change of an AEAD tag, ciphertext, AAD, nonce and key rejected with
  a zeroed output; small-order X25519 values refused; streaming against one-shot at
  every split point, seal/open round trips over 0–300 bytes, counter and length
  limits. `slopcrypto-test.sh` also checks the disassembly of the X25519 ladder, the
  AES S-box and the GHASH multiplication for conditional branches. Stage 8 #13 part 2
  (D-110) adds `slopcrypto-test-pubkey*.c`: the bignum core against Python integers
  (1–64 limbs), the P-256/P-384 constants and group law, P-256 ECDH (RFC 5903 8.1, and
  8.2 for P-384 through the internal multiplication), ECDSA (RFC 6979 A.2.5/A.2.6) and
  RSA PKCS#1 v1.5/PSS, with OpenSSL and model cross-checks (`pubkey-cases.h` from
  `gen-pubkey-cases.py`; RFC values from `extract-rfc-pubkey.py`). Every negative case
  is checked for its reason (internal result codes) and its public errno, and every RSA
  row was checked against `openssl pkeyutl -verify` when generated (counted exceptions
  only where the owners' rules are stricter). Single-bit changes: every bit of the RFC
  5903 peer key, of one 2,048-bit RSA signature, message and modulus per padding, and,
  for the RFC 6979 "sample" cases, every bit of the first, middle and last byte of r, of
  s and of the key plus every bit of the message. Not covered any more: the other bytes
  of r, s and the key (about 1,400 full verifications, half of the suite's time). That
  is enough because each position class is exercised (the first, middle and last limb
  of r and s, prefix, X and Y of the key) and the arithmetic does not depend on which
  bit of a limb changes; RSA keeps the full sweep. The owners' answers of D-110 are each
  pinned on both sides ("D-110 answer N" in `-rsa.c` and `-ecdsa.c`), including the
  test-only 1,024-bit RSA entry (`rsa-test-entry.o`, `rsa.c` compiled with
  `-DSLOPCRYPTO_RSA_TEST_ENTRY` into the test binaries only). The branch table covers the
  secret-dependent ECDH path from its two roots `slop_p256_public_key`/`slop_p256_ecdh`
  down and fails if a function reachable from a root (derived from the objects' calls
  and relocations) is missing; ECDSA and RSA verification (public data) are not in it.
  `slopcrypto-test.sh` also fails if `libslopcrypto.a` or `libslopcrypto-ubsan.a`
  contains the test-only RSA entry.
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
  000, 022, 077 and 777, a name without a directory, a stale or symlinked temporary
  file, error clean-up, a writer killed at its first write by a file-size limit of 0,
  whose temporary file must already have mode 0644 (D-084), and a directory sync that
  fails after the rename (a mode 0300 directory; SKIP if the suite can read it): the
  error is reported and the new file is in place (D-086).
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
  NAK, renewal, rebinding and expiry; and the directory the `resolv.conf` writer
  syncs, derived from its path (no slash, `/`, too long for the buffer; D-086).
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
  `slopctl poweroff` must end the VM cleanly without a kernel panic (D-043). The first
  check is that QEMU got the requested image (from run-qemu.sh's `run: booting` line);
  the report records the requested and the booted image.
- `make run-test-slopnet` — boots the slopinit image with slopnet, a virtio card on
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
  and DNS checks, as root and as `sloptest`, and the `resolv.conf` owner checks.
- `make slopgfx-test-run` (part of `make check`) — host tests for `slopgfx`'s colour
  parser and packing (XRGB and 16-bit channels), full-surface fill, clipped
  rectangles, Bresenham lines, P6 PPM decoding (comments, `maxval` scaling, truncation,
  trailing bytes, pixel/file limits, non-P6), RGB blit clipping, the original 5x7 font
  (table invariants, descender baseline, `?` fallback, inked metrics, exact pixels,
  scale, newlines, clipping and no wrap past the unsigned int maximum), the `--hold`
  wait (deadline, a held signal, and a clock that fails at the start or during the
  hold, #151) and 10,000 mutated seed buffers in normal and UBSan builds (80 checks). The same run
  also covers `sloplibc`'s `mmap`/`munmap` (anonymous and file mappings, `EINVAL` and
  `EBADF` paths) and `ioctl_int` (`EBADF`, `ENOTTY` for a regular file) in all four
  libc builds.
- `make run-test-gfx` (part of `run-tests`) — boots `gfx-initramfs` through its real
  target `make run-gfx` with `QEMU_DISPLAY=none` and QMP
  (`scripts/tests/gfx-test.py`). The image loads the booting kernel's `bochs.ko` from
  the D-071 module set; the test checks `/dev/fb0` and `/dev/dri/card0`, runs
  `slopgfx info` (1280x800, 32 bpp, stride 5120), paints the screen red with
  `slopgfx clear ff0000 --hold 3` while the VT is in `KD_GRAPHICS`, captures a QMP
  screendump and requires three sampled pixels to be red; then it loads the centered
  `/etc/slop/test.ppm` with `slopgfx image --hold 2`, captures a second screenshot and
  checks its red, green and yellow pixels, runs `slopgfx mode` and requires `mode text`;
  it requires `slopgfx text --hold 2` to be refused and `slopgfx text -- --x` to draw a
  17x7 box; then it draws `SLOP GFX` at scale 2 in green with `slopgfx text --hold 2`,
  captures a third screenshot and checks the centered 94x14 box, its S/G/X glyph
  pixels and the X's right edge on the box's last column; a
  final background `clear --hold 30` interrupted by SIGINT must restore text and report
  exit 130 before powering off. It passes 38 checks; the local KVM/TCG timings are
  recorded in STATUS.md (D-125–D-128). No window is needed.
- `make run-test-vga` (part of `run-tests`) — the display workstream's dual-console
  image (`config/slop/services-vga-login`: a getty on `ttyS0` and one on `tty1`),
  started through its real target `make run-vga-login` with `QEMU_DISPLAY=none`, a QMP
  socket and `console=tty0` in addition to the serial console
  (`scripts/tests/vga-console-test.py`). It checks the requested and booted image, logs
  in as root over serial, reads `/dev/vcs1` and finds the `tty1` login prompt, takes a
  QMP `screendump` PPM and requires non-black pixels, logs in as alice on tty1 with QMP
  `send-key`, runs `id` (uid 1000) and `slopbox echo vgaok` there, reads the output back
  through `/dev/vcs1`, powers off on serial and requires QEMU exit 0 with no kernel
  panic. It needs no window. The first KVM run on 2026-12-10 took 13.37 s and the TCG
  run 21.81 s against the 240 s deadline, both passing 11 checks (D-123, D-124).
- `make run-test-vga-shell` (part of `run-tests`) — the `make run-vga` image
  (`config/slop/services-vga`: Slopsh pinned to `tty1`, no serial shell), started
  through `make run-vga` with `QEMU_DISPLAY=none` and a QMP socket by the same script
  (`RUN_TARGET=run-vga`). Commands are typed on `tty1` with QMP `send-key` and redirect
  their output to `/dev/ttyS0`: a marker typed as `vga\ok`, `readlink /proc/self/fd/0`
  (must be `/dev/tty1`), then `tty2` is allocated, the foreground VT is switched to it
  with Ctrl-Alt-F2 (the shell reports `/sys/class/tty/tty0/active` = `tty2`), the
  shell exits, and after Ctrl-Alt-F1 a second marker must answer from the restarted
  shell; it powers off from `tty1`. Without `tty = tty1` in the unit (the old
  `/dev/tty0` behaviour) three of its checks fail. 8 checks, 44.18 s under KVM against
  the 180 s deadline on 2026-12-10 (D-124).
- `make run-test-login` — launches `make run-login` and drives the Stage 6 #5b console
  (`scripts/tests/login-console-test.py`): unknown user, wrong password, the two-second
  failure delay, no password echo, a locked account, the successful session's environment
  and passwd-backed `id`/`whoami`, `pwd`, terminal, setuid `passwd` with cross-user and
  wrong-old-password refusals, a password change, logout back to the login prompt,
  old/new password verification, root login, `/etc/shadow` read as root (every hash,
  the fixtures and the one `passwd` just wrote, carries `$pbkdf2-sha256$600000$`; the
  shipped count, D-045), a wrong old password refused only after at least 1.8 s and,
  after alice's `passwd`, `/etc/shadow` root:root, mode 0600, one link, with no
  temporary file or intent record left in `/etc` (D-083), the `login` failure records
  in `sloplog`, and a clean poweroff (D-048). The report records the accelerator, the
  deadlines and the time of each PBKDF2 step (D-081), and the requested and booted
  image; the first check is that they are the same file (46 checks).
- `make run-test-slopinit-ubsan` (part of `run-tests`) — the slopinit self-test image
  rebuilt with `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan` and
  `slopsh-ubsan`; it must print the normal 144-check `slopinit-selftest: PASS` banner,
  power off and show no kernel panic or UBSan trap (D-056).
- `make run-test-login-ubsan` (part of `run-tests`) — the console-login image with
  `login-ubsan`, `passwd-ubsan`, `slopbox-ubsan`, `slopsh-ubsan`, `slopinit-ubsan` and
  `sloplogd-ubsan`, booted through its own target `make run-login-ubsan`
  (`RUN_TARGET`); all 46 login/passwd checks must pass, including that QEMU got the
  UBSan image. Both UBSan console suites get 70 s per PBKDF2 step instead of 25 s (see
  "QEMU accelerator and deadlines"). Until 2026-12-06 this suite started `make
  run-login`, whose recipe sets the normal image itself, so it booted the normal login
  image (found by the PR #101 review; D-056 correction).
- `make run-test-stage6-system-ubsan` (part of `run-tests`) — the two-boot ext4 root
  rebuilt with the UBSan binaries; the same 46 checks must pass across both boots
  (D-056).
- `make run-test-stage6-disk` (part of `run-tests`) — builds the Stage 6 #1 ext4 image
  (no journal: it only writes one marker and syncs before a clean power-off) with a
  fixed UUID and hash seed, boots it twice on virtio with `root=/dev/vda`, and
  requires the marker written in boot 1 to be read back in boot 2 with no kernel panic
  (D-046). `repro-check` compares the image and probe byte for byte.
- `make stage6-root-image` (built by `run-test-stage6-system` and `repro-check`) — builds
  the real 256 MiB Stage 6 ext4 root, with the ext4 journal and `errors=remount-ro`
  (D-080): slopinit, slopuser, getty/login, sloplogd,
  Slopbox/Slopsh, the root/alice fixtures from `config/slop/stage6-overlay`, the
  `services-stage6` units and the test-only `stage6-journal-record` and
  `stage6-crash-writer` programs. It uses a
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
  `sloplog -u userdemo`, and powers off. Boot 1 also reads `/etc/shadow` after
  `slopuser passwd bob`: root, alice and bob must all carry `$pbkdf2-sha256$600000$`.
  In boot 2 bob changes his own password with the setuid `passwd`, and root then finds
  `/etc/shadow` root:root, mode 0600, one link, with no temporary file or intent record
  in `/etc` (D-083). It requires QEMU exit 0 and no `Kernel panic`
  on both boots; the report records the base image SHA-256, checks, failures and both
  serial logs (D-054).
- `make run-test-stage6-crash` (part of `run-tests`) — unclean power-off on the real
  root (`scripts/tests/stage6-crash-test.py`, D-080). It reads the image's ext4
  superblock (journal present, error behaviour `remount-ro`), copies the image and boots
  the copy four times. Each boot must reach the login prompt; root logs in and `dmesg`
  must show `/dev/vda` mounted read-write, after a kill also `recovery complete` (the
  journal replay), and no ext4 error, "unchecked fs", "fs with errors", read-only
  remount or root-mount failure line; `/` must be writable, `stage6-crash-writer verify`
  must accept every earlier cycle's log and state file and find at least the number of
  records the writer had acknowledged before the kill, and `sloplogd` must accept a
  record that `sloplog` returns. Boots 1-3 then start `stage6-crash-writer write`
  (64-byte records, fsync every 16, a temporary state file renamed into place and the
  directory fsynced, then a `durable N` line) and SIGKILL QEMU at a fixed pattern:
  after 1, 4 and 12 `durable` lines plus 0, 0.5 and 1.5 s. The writer must still be
  running at the kill. Boot 4 also logs in as alice and must power off cleanly. The
  exact cut point varies with timing; what the suite does does not. The same scenario
  against an image built without the journal is recorded in D-080.
- `make run-test-rust` (part of `run-tests`) — boots `rust-test` as `/init`: it runs its
  eight checks as PID 1, prints `rust-test: PASS (8 checks)` on `ttyS0` and powers off
  through `slop_reboot`.
- `make run-tests` — runs every QEMU suite (thirty: `run-test`,
  `run-test-libc`, `run-test-libc-ubsan`, the five slopinit suites, `run-test-slopsh`,
  `run-test-vga`, `run-test-vga-shell`, `run-test-gfx`, `run-test-login`, the two
  slopnet suites, `run-test-stage6-disk`,
  `run-test-stage6-system`, `run-test-stage6-crash`, `run-test-userdb-recovery`,
  `run-test-rust`, `run-test-spam-unit`, `run-test-spam-core`,
  `run-test-spam-sandbox`, `run-test-spam-build`, `run-test-spam-repo`,
  `run-test-spam-http`, `run-test-spam-publish` and the three UBSan images); it fails
  if any suite fails.
- Every test run writes a report to `build/reports/` (what ran, pass/fail, log paths).

### QEMU accelerator and deadlines (D-081)

- Every QEMU invocation (`scripts/run-qemu.sh` in run and test mode, and the suites
  that start QEMU themselves: `disk-persistence-test.sh`, `stage6-system-test.py`,
  `stage6-crash-test.py` and `userdb-recovery-test.py`) takes its accelerator from `scripts/qemu-accel.sh`: `kvm` when
  `/dev/kvm` is a character device the current user can read and write and a probe QEMU
  (`-machine none -accel kvm`, which runs nothing) starts KVM, `tcg` otherwise, passed
  as `-accel kvm|tcg`. QEMU is never asked to fall back by itself, so a host without KVM
  gets no KVM warning in the serial log. `QEMU_ACCEL=tcg` forces TCG (to reproduce the
  slow path on a KVM host); `QEMU_ACCEL=kvm` forces KVM and fails the run if the device
  is not usable or KVM does not start. Every report has an `accelerator:` line (the console
  suites read it from run mode's `run: accelerator:` line); `make check-env` prints the
  choice for information. Each suite prints, and records in its report, one line per
  QEMU boot, console-suite run and PBKDF2 step:
  `qemu-timing: accel=kvm|tcg duration=<s>s deadline=<s>s <suite label>[, <what>]`
  (`boot N`, `whole run`, `step <name>`), so `grep -h qemu-timing: build/reports/*.txt`
  or the same grep over a CI log shows the accelerator and every margin. No suite
  passes `-cpu`: QEMU's default x86_64 model is the
  same under both accelerators, and the images are built for the x86-64 baseline, so no
  test depends on a CPU feature. The KVM branch first ran for real in CI on
  2026-12-06 (measurements C below): `check-env` printed `kvm (/dev/kvm is usable and
  QEMU starts KVM)`, the first successful probe, and every boot of `make run-tests` ran
  with `-accel kvm`.
- Deadlines are failure detectors, so they are set from measurements, not guessed:
  **a deadline is 4x the slowest measured TCG time of what it bounds, rounded up**
  (to 30 s and at least 60 s for a whole run or boot, to 5 s for one PBKDF2 step).
  Every recorded TCG run counts, on every host (so far the emulated arm64 Mac of D-070
  and GitHub's x86_64 runners), not only the latest, and the slowest governs: a
  deadline must hold on all of them. No host is the slowest for everything: the Mac
  was slower for most suites, but one x86_64 runner (set F) was 2.5-3x slower than the
  Mac for UBSan code. Shared runners vary from run to run: between two TCG runs of the
  same binaries (sets D and F) normal code took 1.1-1.75x longer and UBSan code up to
  2.7x, so one run is not enough to trust a margin. A `qemu-timing:` line measures one boot, run or
  step directly. Where a host has only a total over several boots (sets A and B below
  for the two-boot and crash suites), a boot is taken as that total times the largest
  share that boot has in any per-boot TCG measurement (set D: boot 2 of the two-boot
  suite 67 %, 65 % in its UBSan build; boot 4 of the crash suite 33 %). The even split
  used before set D existed underestimated the later boots. To re-derive a value, run
  the suite under TCG (`QEMU_ACCEL=tcg` on a KVM host, or a manual CI run with
  `qemu_accel=tcg`), take the largest `duration=` of its `qemu-timing:` lines of that
  kind, multiply by 4 and round up, and compare with the other hosts' values; KVM
  timings show the margin in CI but do not set deadlines.
  `TIMEOUT=N` (command line or environment) overrides every suite's run/boot deadline;
  without it each suite uses its own value from the Makefile (`qemu_timeout`).
  `LOGIN_TIMEOUT` and `FAILED_LOGIN_TIMEOUT` override the per-step deadlines of the
  console suites, also in the UBSan rules.
- Measurements A, 2026-12-05, taken on PR #90's branch (which first carried this
  change), TCG on an arm64 Mac (QEMU 11.1.4 in an x86_64 container under Rosetta, a
  shared machine with another VM running). PBKDF2 steps, seconds from sending the
  password line to the result, range over two runs of each normal suite and three of
  each UBSan suite (normal / UBSan): successful login 4.2-5.2 / 4.2-6.6; failed login
  (to the `Login incorrect` line, which `login` prints before its fixed 2 s delay, so
  the delay is not included) 4.4-6.1 / 4.4-9.6; `passwd` wrong old password
  2.4-3.0 / 2.4-3.6; `passwd` old-password check 2.4-2.8 / 2.4-3.4; `passwd` new hash
  and write 3.2 / 3.0-4.0; `slopuser passwd` in the root image 2.6-3.0 / 5.2-5.8.
  Whole runs: `run-test` 11, `run-test-libc` 12, `run-test-libc-ubsan` 14,
  `run-test-slopinit-nolog` 13, `run-test-rust` 9, `run-test-spam-unit` 10,
  `run-test-stage6-disk` 20 (two boots), `run-test-slopinit` 28, `-reboot` 29,
  `-sigterm` 27, `-sigint` 25, `-ubsan` 27, `run-test-slopsh` 25, `run-test-login` 84,
  `run-test-login-ubsan` 128 (the normal login image, see below), `run-test-stage6-system`
  66 and `-ubsan` 73 (two boots),
  `run-test-stage6-crash` 351 for four boots on a busy machine (71-77 when idle),
  `run-test-userdb-recovery` 105-108 for five boots (two runs; the slowest boot, boot 1
  with six PBKDF2 logins, 44.7-46.3 s; refused logins 2.4-6.6 s). The suite times
  its refused logins two ways: the five `echo PW | /bin/login root` runs from the root
  shell up to `login`'s exit status, so after its 2 s delay, and boot 2's refusal at the
  getty prompt up to the `Login incorrect` line, so before it. Two more runs on
  2026-12-06 on the account-database branch, same setup: boot 1 43.6-45.9 s, refusals
  from the shell 4.3-4.6 s (with the delay), at the getty prompt 2.4-2.9 s (without).
  Correction (2026-12-06, PR #101 review): until then `run-test-login-ubsan` booted the
  normal login image. Its 128 s is the normal image under the UBSan suite's step
  deadlines on a busier machine, and the "UBSan" step ranges above mix that suite
  (normal image) with the UBSan two-boot suite (real UBSan binaries); which run gave
  the 9.6 s maximum was not recorded. Sets E, F and G have the first real numbers.
- Measurements B, x86_64 TCG on GitHub's runners: the six `make run-tests` CI jobs
  before this change (QEMU had no `-accel` and ran under TCG, `TIMEOUT=120`): runs
  47584222800 and 47584160699 on `main`, 47581240349 (PR #91), 47593420448,
  47590064953 and 47613751542 (other open PRs). Whole runs only, from the job log's
  timestamp of the PASS line minus the second-resolution start stamp in the report or
  log name (about ±1 s), minimum-maximum: `run-test` 2-5, `run-test-libc` 4-7,
  `-libc-ubsan` 4-7, `run-test-slopinit` 15-18, `-reboot` 14-18, `-sigterm` 15-18,
  `-sigint` 14-18, `-nolog` 3-5, `-ubsan` 16-21, `run-test-slopsh` 15-18,
  `run-test-login` 40-61, `run-test-login-ubsan` 42-61 (normal image),
  `run-test-slopnet` 7-9,
  `-dhcp` 6-9, `run-test-stage6-disk` 5-10 (two boots), `run-test-rust` 3-4,
  `run-test-spam-unit` 3-5, `run-test-stage6-system` 29-46 and `-ubsan` 40-102 (two
  boots; the 102 s run came from the slowest runner of the six, which also took
  about 1.4x the others' median in the login suites). Those reports had no per-step or
  per-boot times, so set B has no PBKDF2 step numbers, and its two-boot totals are split
  by the shares measured in set D.
  `run-test-stage6-crash` was not on those branches. (Two Stage 8 PRs not on `main`
  took 71-73 s in `run-test-spam-unit`; its deadline is now 180 s,
  `SPAM_UNIT_TIMEOUT`.)
- Measurements C, x86_64 **KVM** on GitHub's runners, 2026-12-06: the two CI runs of
  this change, runs 47644461746 (head `6391f76`, tested as the merge `f50dc6f` into `main` `e8c8dc4`) and 47646208347 (head `e7b6584`, the same tree with signed-off commits, tested as the merge `00ee8db`). Both jobs passed in both runs (`make check` printed
  `check: PASS`; `make run-tests` passed all twenty suites) with the deadlines exactly
  as committed and no `TIMEOUT` override; all 51 `qemu-timing:` lines of each run say
  `accel=kvm` (a plain `grep qemu-timing:` over the job log also finds the workflow's
  own comment twice). Jobs: `make check` 8 min 27 s and 8 min 18 s, `make run-tests` 4 min
  30 s and 4 min 23 s. Largest duration of the two runs / deadline, in seconds: `run-test`
  1/60, `run-test-libc` 1/60, `-libc-ubsan` 2/60, `run-test-slopinit` 12/120, `-reboot`
  13/120, `-sigterm` 12/120, `-sigint` 12/120, `-nolog` 1/60, `-ubsan` 12/120,
  `run-test-slopsh` 13.4/120 (whole run), `run-test-login` 19.4/360 (whole run),
  `run-test-login-ubsan` 19.2/540 (whole run; normal image), `run-test-slopnet` 5/60,
  `-dhcp` 4/60,
  `run-test-stage6-disk` 1 and 1/60 (per boot), `run-test-stage6-system` 4.8 and
  8.8/150 (boots 1 and 2), `-ubsan` 5.6 and 11.0/210, `run-test-stage6-crash` 2.9,
  3.6, 4.8 and 5.5/360 (boots 1-4), `run-test-rust` 1/60, `run-test-spam-unit` 1/60.
  The largest share of a deadline is 11 % (`run-test-slopsh`, 13.4 of 120 s). PBKDF2
  steps: 0.4-0.6 s against 25 s in the normal images (15 steps per run), 0.4-1.2 s
  against 40 s in the 40 s-deadline suites (10 steps per run: 0.4-0.6 s in the
  "UBSan" console login, which booted the normal image; 0.8-1.2 s in the two-boot
  suite, the only real UBSan steps). `run-qemu.sh` and the disk suite count whole
  seconds, and the Python suites poll the console every 0.2 s, so short times are
  coarse. These are KVM times: they show CI's margin, but the rule is defined on TCG
  times (set D).
- Measurements D, x86_64 **TCG** with per-boot and per-step times, 2026-12-06: manual
  CI run 47648592442 on the fork `diffiii/slopinux` (`workflow_dispatch` with
  `qemu_accel=tcg`, head `8360c0e`), GitHub's `ubuntu-24.04` runner in the CI container
  of D-085. Both jobs passed (`make check` 10 min 58 s, `check: PASS`; `make run-tests`
  7 min 14 s, all twenty suites) with the deadlines as committed and no `TIMEOUT`
  override; all 51 `qemu-timing:` lines say `accel=tcg`. Duration / deadline, in
  seconds: `run-test` 3/60, `run-test-libc` 4/60, `-libc-ubsan` 5/60,
  `run-test-slopinit` 15/120, `-reboot` 15/120, `-sigterm` 15/120, `-sigint` 14/120,
  `-nolog` 3/60, `-ubsan` 17/120, `run-test-slopsh` 15.6/120 (whole run),
  `run-test-login` 44.4/360 (whole run), `run-test-login-ubsan` 44.4/540 (whole run;
  normal image),
  `run-test-slopnet` 7/60, `-dhcp` 6/60, `run-test-stage6-disk` 3 and 3/60 (per boot),
  `run-test-stage6-system` 10.8 and 22.2/150 (boots 1 and 2), `-ubsan` 16.0 and
  29.8/210, `run-test-stage6-crash` 7.9, 8.6, 10.0 and 13.3/360 (boots 1-4; records
  kept 384, 1,952 and 5,312), `run-test-rust` 3/60, `run-test-spam-unit` 3/60. The
  largest share of a deadline is 15 % (two-boot boot 2, 22.2 of 150 s). PBKDF2 steps:
  1.6-3.2 s against 25 s in the normal images (15 steps: 3.2 s for every login, 1.6-1.8
  s for the `passwd`/`slopuser passwd` steps), 1.6-5.2 s against 40 s (10 steps:
  1.6-3.2 s in the "UBSan" console login, which booted the normal image; 5.2 s for each
  of the four real UBSan steps in the two-boot suite). The same resolution limits as in
  set C apply.
- Measurements E, the first run of the real UBSan console-login image, 2026-12-06:
  `make run-test-login-ubsan TIMEOUT=300` after the fix (commit `4d2176f`), TCG on the
  arm64 Mac of D-070 (dev container, another agent's QEMU VM running at the same time):
  PASS, 40 checks, booted `login-ubsan-initramfs.cpio`, no UBSan trap or kernel panic
  in the serial log. Whole run 75.8 s; PBKDF2 steps 5.25-5.68 s (failed logins 5.27
  and 5.45, successful login 5.25, `passwd` 5.26, 5.28 and 5.68). The same run on the
  account-database branch (merge `f01c12e`, with that branch's `login` and `passwd`:
  wipes, passwords read before the lock, the wrong-old-password delay, trusted reads),
  same setup, 2026-12-06: PASS, 46 checks, booted `login-ubsan-initramfs.cpio`, no UBSan
  trap or kernel panic; whole run 78.3 s; PBKDF2 steps 5.24-5.67 s, and 7.29 s for
  `passwd`'s wrong old password, which is timed to `authentication failure`, printed
  after that branch's 2 s delay.
- Measurements F, x86_64 **TCG**, second manual CI run, 2026-12-06: run 47652664524 on
  the fork (`qemu_accel=tcg`, head `4e8e9e2`, the first x86_64 run of the real UBSan
  console-login image), GitHub's `ubuntu-24.04` runner in the CI container. Both jobs
  passed with the deadlines as committed then (`make check` 10 min 39 s with
  `console-image-test: PASS (4 cases)` and `check: PASS`; `make run-tests` 11 min 27 s,
  all twenty suites); all 51 `qemu-timing:` lines say `accel=tcg`. Duration / deadline
  then, in seconds: `run-test` 5/60, `run-test-libc` 6/60, `-libc-ubsan` 7/60,
  `run-test-slopinit` 18/120, `-reboot` 18/120, `-sigterm` 18/120, `-sigint` 18/120,
  `-nolog` 5/60, `-ubsan` 21/120, `run-test-slopsh` 17.2/120, `run-test-login`
  61.3/360, **`run-test-login-ubsan` 160.6/540** (whole runs), `run-test-slopnet` 11/60,
  `-dhcp` 8/60, `run-test-stage6-disk` 5 and 4/60, `run-test-stage6-system` 15.2 and
  30.6/180, `-ubsan` 35.7 and 66.3/270, `run-test-stage6-crash` 10.9, 12.2, 13.4 and
  18.5/480, `run-test-rust` 5/60, `run-test-spam-unit` 4/60. PBKDF2 steps: normal
  images 2.6-5.0 s against 25 s (15 steps); **UBSan images 13.8-17.2 s against 40 s**
  (10 steps: the console login 13.8-17.2 s, its slowest the unknown-user failed login;
  the two-boot suite 13.8-14.0 s). The largest share of a deadline is 43 % (17.2 of 40
  s).
- Spread between the two x86_64 TCG runs D and F (same runner image, same binaries
  apart from the console harnesses): `make run-tests` 7 min 14 s → 11 min 27 s (1.58x);
  normal boots and runs 1.1-1.67x (`run-test-slopinit` 15 → 18 s, `run-test-login`
  44.4 → 61.3 s, two-boot boot 2 22.2 → 30.6 s, crash boot 4 13.3 → 18.5 s); normal
  PBKDF2 steps 1.5-1.75x (3.2 → 4.8-5.0 s, 1.6 → 2.6-2.8 s); UBSan code up to 2.7x
  (two-boot UBSan steps 5.2 → 13.8-14.0 s, its boot 2 29.8 → 66.3 s; slopinit-UBSan
  17 → 21 s). The job logs do not record the runner's CPU model, so the cause is not
  established.
- Measurements G, x86_64 **KVM**, CI run 47652671170 on `Slopinux/slopinux` (head
  `4e8e9e2`, tested as the merge `55c7562`), 2026-12-06: both jobs passed (`make check`
  11 min 15 s with `console-image-test: PASS (4 cases)`; `make run-tests` 4 min 13 s);
  all 51 `qemu-timing:` lines `accel=kvm`. The real UBSan console login: PBKDF2 steps
  0.8-1.0 s against 40 s, whole run 23.2 s against 540 s; the two-boot UBSan steps 0.8
  s, its boots 5.2 and 10.4 s; every other suite as in set C (largest share 11 %,
  `run-test-slopsh` 13.4 of 120 s).
- Measurements H, x86_64 **KVM** with the raised deadlines, CI run 47656035045 (2026-12-06, head `7c4cbfe`, tested as the merge `699af73` into `main` `04db648`): all three
  jobs passed (`make check`, `make run-tests`, `make check (root)`); all 51
  `qemu-timing:` lines `accel=kvm`. The UBSan console login: PBKDF2 steps 0.8-1.0 s
  against `deadline=70s`, whole run 23.2 s against `deadline=660s`; the two-boot
  suite's boots 4.4 and 8.6 s against 180 s, its UBSan build's 6.8 and 10.2 s against
  270 s, the crash suite's 2.7-5.3 s against 480 s; largest share of any deadline 11 %
  (`run-test-slopsh`, 13.4 of 120 s).
- Measurements I, x86_64 **TCG**, manual CI run 47654474178 on the fork
  `diffiii/slopinux` (`workflow_dispatch`, `qemu_accel=tcg`, head `b9dc8db` of the
  account-database branch), 2026-12-06: both jobs passed with the deadlines committed
  there (UBSan step 40 s, UBSan console-login run 540 s); 65 `qemu-timing:` lines, all
  `accel=tcg`. `run-test-userdb-recovery` (first x86_64 TCG run): PASS, 86 checks;
  boots 43.74, 15.02, 15.51, 16.11 and 4.86 s against 210 s; successful login 2.80 s
  against 25 s; refused logins 2.80 s (getty, without the delay) and 4.81-5.01 s (from
  the shell, with it) against 30 s. `run-test-login-ubsan` with the account-database
  `login`/`passwd`: PASS, 46 checks; PBKDF2 steps 13.62-14.02 s and 15.82 s for the
  wrong old password (with the 2 s delay) against 40 s; whole run 158.58 s against
  540 s.
- Deadlines, by the rule over every recorded TCG run, sets A, B, D, E, F and I
  (governing measurement → value; KVM sets C and G do not count):
  - 60 s, the Makefile's default `TIMEOUT`: `run-test`, both libc suites,
    `-slopinit-nolog`, `run-test-rust`, `run-test-spam-unit`, both slopnet suites and
    each `run-test-stage6-disk` boot. Slowest: A 14 s (`-libc-ubsan`; F at most 11 s,
    `run-test-slopnet`), and A's 20 s for both disk boots, 11 s a boot by F's 56 %
    share → 60. Holds.
  - 180 s `run-test-spam-sandbox` (Stage 8 #11 part 1, D-112): with the maintainer's
    drain checks the suite has 217 checks and took 44 s under TCG on the Mac
    (2026-12-11), 4 x 44 = 176 → 180, unchanged (with the owner's answers 205 checks
    took 40-41 s, 4 x 41 = 164; the 173-check version took 37-39 s,
    4 x 39 = 156 → 180; the 154-check version took
    29-30 s, the first 91-check one 12-14 s, and 4 s under KVM in CI). No x86_64 TCG
    measurement yet.
  - 60 s `run-test-spam-build` (Stage 8 #11 parts 3 and 4, D-133, D-139): with the
    build dependencies (60 checks) it took 15 s under TCG on the Mac (2026-12-12),
    4 x 15 = 60, unchanged (the 30-check part 3 version took 13-14 s). No x86_64 TCG
    measurement yet.
  - 120 s: `run-test-slopinit` and its four variants, `run-test-slopsh`. A 29 s → 120
    (F alone: 21 s → 90). Holds.
  - 360 s `run-test-login`: A 84 s → 360 (F 61.3 s → 270). Holds.
  - 660 s `run-test-login-ubsan` (was 540 s, set from A's 128 s, which was the normal
    image): the real image's slowest run is F's 160.6 s (E 75.8 s), 4 x 160.6 = 642 →
    660.
  - Per PBKDF2 step, 25 s in normal images: A 6.1 s and F 5.0 s both → 25. Holds (F at
    20 %).
  - Per PBKDF2 step, 70 s in UBSan images (was 40 s): the slowest real UBSan step is
    F's 17.2 s (console login; the two-boot suite 14.0 s; E 5.7 s; D 5.2 s), 4 x 17.2 =
    68.9 → 70. This confirms the PR #90 review's worry: the 40 s, lowered from 60/90 s
    on emulated numbers that turned out to include the normal image, did not hold on a
    slow x86_64 runner by the rule's margin (17.2 s was 43 % of it).
  - Per boot, `run-test-stage6-system`: A 66 s for two boots x 67 % = 44.4 s → 180
    (F 30.6 s → 150; D 22.2 s → 90). 180 s since the previous change; the earlier
    150 s came from A's even split (33 s a boot) and was too short by the rule.
  - Per boot, `run-test-stage6-system-ubsan`: F 66.3 s → 270 (4 x 66.3 = 265), and B
    102 s x 65 % = 66.4 s → 270 (A 73 s x 65 % → 210). Holds narrowly; the earlier
    210 s came from B's even split (51 s a boot).
  - Per boot, `run-test-stage6-crash`: A 351 s for four boots on a busy machine x 34 %
    (F's boot-4 share) = 118 s → 480 (F 18.5 s → 90). Holds; the earlier 360 s came
    from A's even split (88 s a boot).
  - Per boot, `run-test-userdb-recovery` (five boots of the normal Stage 6 root image,
    no UBSan binaries): slowest boot A 46.3 s on the Mac (boot 1 with six PBKDF2
    logins; 43.6-45.9 s in the two runs of 2026-12-06) and I 43.7 s on x86_64 → 210.
    Holds. Its step deadlines: 25 s for a successful login (this suite: A 2.4 s, I
    2.8 s; the normal-image login step of the console suites, A 6.1 s, sets the shared
    25 s), 30 s for a refused one (A 6.6 s, I 5.0 s, for a refusal timed up to `login`'s
    exit and so including its 2 s delay, see set A) → 30. Hold.
  - Account-database branch, UBSan console login: its `passwd` waits 2 s after a wrong
    old password before printing `authentication failure`, and the suite times that
    step to that line, so the step is about 2 s longer than #101's. Slowest: I's
    15.82 s on x86_64 (E 7.29 s on the Mac) → 4 x 15.82 = 63.3 → 65, within 70 s. The
    whole run: I 158.6 s → 660 (4 x 158.6 = 634.3, rounded up to 30 s), equal to the
    deadline. Both hold.
  - 60 s `run-test-spam-repo` (Stage 8 #9 part 2, D-114, one boot): the Mac under TCG
    in the dev container with other agents' VMs running, 10 s and 11 s (2026-12-07)
    → 4 x 11 = 44 → 60, the minimum. No x86_64 TCG run yet; a slower one raises it by
    the rule. (Observed in the same session: `run-test-spam-unit`, whose 180 s comes
    from `SPAM_UNIT_TIMEOUT`, took 141 s under TCG on the busy Mac; the cases this
    item adds take under a second of that, see STATUS.md.)
  - 120 s `run-test-spam-publish` (Stage 8 #9 part 3, D-116, one boot): the Mac under
    TCG in the dev container, 14, 15 and 23 s (2026-12-07, the last with other agents'
    VMs running) → 4 x 23 = 92 → 120. No x86_64 TCG run yet; a slower one raises it
    by the rule.
  - 60 s `run-test-spam-http` (Stage 8 #10 part 2, D-118, one boot; the repository is
    made and served by the host before the boot, outside the deadline): the Mac under
    TCG in the dev container, 11 s (2026-12-07) → 4 x 11 = 44 → 60, the minimum. No
    x86_64 TCG run yet; a slower one raises it by the rule.
  - On a KVM host every suite is faster; the deadlines only bound how long a hang takes
    to be reported.
- PBKDF2 keeps the shipped 600,000 iterations in every test image: the measurements
  above show the suites run in minutes with it, so no image uses a lower count.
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
  change and never deleted, `check` repairs, and fault matrices
  with an error and a self-SIGKILL at every checkpoint of installing into a named
  profile (17, two `alias-tree-written`), an install adding a link (24, five), a
  remove deleting a link (18, four), each count and its alias count asserted,
  `profile create` (6) and `profile remove` (5). PR #110 review additions
  (module-level functions in `spam-profiles-test.py`): a deterministic
  remove/install interleaving (`concurrent_profile_remove`: the fault CLI's
  `SPAM_TEST_HOLD=LABEL` holds `profile remove` at `checked` or an install at
  `locked` while the other process runs), a first install refused with no state
  created, released links (D-093 a), adopted links and a missing, truncated,
  unsorted and hand-edited `links.json` (b), a symlinked, group/other-writable or
  (as root) foreign `~/.local/bin` and a symlinked `~/.local` (c), and a matrix
  where, after an error or SIGKILL at every link checkpoint, the user creates a
  file with the pending name or an unrelated name (item 2). The re-review added
  `linked_bin_shapes`: the reviewer's `bin -> sbin` shape (install links and runs
  `~/.local/bin/mytool`, `check` clean, repairs and adopts it, removing the layout
  package unlinks it, a foreign entry refuses a new install), `bin -> usr/bin`, a
  chain `bin -> a -> sbin`, a link to a directory inside `bin/` (no names), a `bin/`
  link to a file elsewhere (linked), and a link that dangles only while another
  version is the default (unlinked by `use`, linked again); `scope-cases` checks
  the same derivation on constructed databases, plus `bin -> .`, a file or missing
  target for `bin`, and escaping, looping and through-a-file links refused with the
  tree. The tests that encoded the old
  layout use `STATE/profiles/default/...` now; `list --profile other` and
  `--system` as a user changed deliberately from usage errors to `not-found` and
  `permission` (exit 1). The core QEMU image also runs the system scope as root
  (`--system` and no flag, modes of `/var/lib/spam`, decision-10 refusals including
  a group-writable directory, a named system profile, root's own `--user` scope
  under its `HOME`) and as uid/gid 1000 runs the system program through `login`'s
  `PATH`, runs every read-only query against the system scope (also while root
  holds the lock with a pending pointer, and after root installs) while every
  change is refused, cannot write system state, installs its own copy that
  shadows the system one in `~/.local/bin`, and changes nothing under
  `/var/lib/spam`; setuid-root and setgid-root copies of `spam` refuse to run; a
  `~/.local/bin` owned by another user and a `HOME` inside another user's home
  are refused with nothing created.
  `slopuser-auth-test` checks `auth_login_path`; `run-test-login` checks the
  session's `PATH` (in the console initramfs alice's home belongs to uid 0, so her
  `PATH` has no `~/.local/bin`, D-093 answer d). As uid 0 (CI's root job) every
  host `spam` invocation must name its own `--root` or use `--user` (root's own
  user scope under the test `HOME`, D-093 answer J; the runner fails otherwise),
  and `spam-core` fails if `/var/lib/spam` changed (compared by lstat metadata,
  so a non-root run beside a real, root-owned `/var/lib/spam` works).
- The D-090 amendment (2026-12-06, PR #106 review: each exact alias is a tree of
  its version's files plus its dependency closure) adds `alias-cases` to
  `spam-unit` (closure with no dependencies, a chain, a diamond, a virtual
  provider, several installed versions of a dependency and a package in several
  closures; tree contents and partial links; refusal of a file conflict, of
  disagreeing directory modes, of a file above another member's path, of an
  escaping, looping or dangling link, and both bounds at and above their limit).
  `spam-fuzz` has a thirteenth 12,000-input family: generated package sets with
  dependencies and several versions planned by `aliases::layout` against a
  separately written brute-force oracle (closure, paths and owners of every tree,
  where every link resolves, which alias is refused for which reason).
  `spam-core-run` runs `scripts/tests/spam-alias-test.py`: the reviewer's
  reproduction (`engine` provides `lib/engine`; `launch` depends on it and
  provides `bin/launch -> ../lib/engine`) executed through `current/tree`, every
  alias, a non-default `launch` version and two `engine` versions reached by the
  edge each `launch` version names; the new refusals with no change on disk;
  tampering (missing, extra, changed link text, changed mode) at several depths
  inside alias trees refusing `check`, `verify` and mutations; `check` failing on
  a link that does not resolve in its expected alias tree; and fault matrices
  with an error and a self-SIGKILL at every checkpoint of installing a package
  with its dependency (22, two alias trees), installing a second version (18,
  three), `use` (13, three) and removing one of two versions (12, two). The
  existing matrices now count one `alias-tree-written` per exact alias: install
  17, remove 10, reason 11, dependency install 28, autoremove 11, and in the
  versions suite 17, 12, 12 and 11. The core QEMU image runs the reviewer's shape
  as uid/gid 1000 through every alias with two versions of each package.
  With Stage 8 #8 (D-093) the alias suite runs twice, in the `default` profile and
  in a named profile (`STATE/profiles/NAME/...`, the same counts: 22, 18, 13, 12);
  as uid 0 its explicit `--root` follows the system rules, so the exact alias
  directories are checked as 0755. The profiles suite checks that a retired
  profile keeps its alias trees. In QEMU root installs the reviewer's shape into
  the system scope: the exact alias directories are root-owned 0755 and link into
  `/var/lib/spam/store/`, and uid 1000 runs `bin/launch` through every alias and
  runs `verify`, `versions` and `check --system` read-only with nothing changed.

- Stage 8 #10 part 1 (D-092, HTTP client library). `spam-unit` adds URL parsing and
  RFC 3986 joins, exact request bytes, the response parser over valid and malformed
  inputs (each with its `ParseError`, parsed whole and byte by byte with identical
  results), the head/field/interim/chunk-line/trailer bounds at and one past each
  limit, and `Content-Range`. `spam-fuzz` adds two 12,000-input families: URLs
  (round trip, no injected CR/LF/space in the request) and HTTP responses (whole,
  bytewise and randomly split inputs must agree; unmutated generated responses must
  yield exactly the framed body; oversized heads end in `HeadTooLarge`).
  `make spam-http-run` (part of `make check`) runs the audited `spam-http-test`
  program against `tests/spam/httpfixture.py`, a Python standard-library server on
  127.0.0.1 with scripted responses: plain, chunked and close-delimited downloads,
  the size bound exactly and one byte over (nothing kept), wrong `Content-Length`,
  truncated chunked bodies, malformed chunks, oversized headers, `Content-Length`
  with `chunked`, stalled/silent/dripping servers (idle and total limits), 5 and 6
  redirects in all `Location` forms, loops, `https://` and missing `Location`, 404
  and 500 then a second mirror, all mirrors failing, resume after a cut connection
  on the next mirror (206), resume of a partial file, a 200 answer to `Range`, a
  bad `Content-Range`, 416 for complete and too-long files, 8 downloads 3 at a time
  and 3 one at a time (the server's observed peak must equal the limit), a hosts-file
  name with its `Host` field, invalid concurrency, and no descriptor left open after
  any run. It needs only loopback, no root and no network; time limits are 0.5–2 s.
  Report in `build/reports/spam-http-*.txt`. Isolated mutants that ignore the size
  bound or accept `Content-Length` with `chunked` make it (and `spam-unit`) fail.
  After PR #111's review it also covers: jobs with a known size and SHA-256 (correct
  plain and chunked files; a wrong prefix resumed by an honest mirror, caught and
  refetched from zero by a third; a wrong file under `Content-Length: size+1`; a
  wrong complete file answered with `416`; a wrong file outright; every mirror
  wrong, ending with an empty sink; a verified `200` restart; a write-only sink
  refused); a server flooding 1-byte chunks (the total limit fires); a lookup
  against a silent nameserver (bounded by the total limit); an unsafe hosts file (one
  final local error); the progress event after a rollback; close-delimited,
  chunked, over-long and wrong-total 206 answers and `bytes N-L/*`;
  `Content-Encoding`; a 206 without `Range`; `Range` carried over a redirect; a
  redirect to another port; a connect time-out and the per-address share (a
  listener with a full accept queue on 127.0.0.3); an IPv6 literal on `::1`;
  concurrency 16; 16 and 17 mirrors; 4,097 jobs; a shared and a non-regular sink;
  the descriptor count during a run. A case the machine cannot provide (no `::1`, or
  SYNs to a full accept queue not dropped) prints a SKIP line with the reason. It
  also passes as root (CI's `make check (root)`). A hang of the test program ends
  as a failure line after 60 s. The `spam-unit` and `spam-fuzz` runners allow
  300 s and 2,400 s (with PR #109's repository cases and families); the scripts
  give the emulated timings these are derived from.
  After the maintainer's review of PR #111: `spam-unit` checks `Content-Range`
  values at the 64-bit edges (`bytes N-18446744073709551615/*` refused, ...614
  accepted); the HTTP response fuzz family puts edge values (0, 1, 2^63-1, 2^63,
  2^64-2, 2^64-1, 2^64, 20+ digits, long leading zeros; the same in hex for chunk
  sizes) into `Content-Length`, chunk sizes and a generated `Content-Range`, which
  it checks against a 128-bit oracle; the loopback suite sends those ranges,
  `Content-Length: 18446744073709551615` and maximal chunk sizes through the real
  downloader (which must end the attempt with an error, not abort), and refuses
  two jobs writing one file through one path opened twice, a hard link, a `dup`,
  and a first and third job, leaving every file's old content untouched.

### Build sandbox suites (Stage 8 #11 part 1, D-112)

- `make spam-sandbox-run` (part of `make check`; `scripts/tests/spam-sandbox-test.sh`,
  program `spam-sandbox-test`) prepares `build/test/spam-sandbox` (`bin/` with copies of
  slopsh, Slopbox with command links and `sandbox-probe`, `src/`, `build/`, a secret)
  and runs: named specification cases (every refusal reason of `sandbox_spec::check`,
  neighbours that must pass such as `/srcx` next to `/src` and `/procx`, unique stable
  step codes); 12,000 generated specifications, each a valid one with every field
  replaced by a generated value with probability 1/12, compared with an independent
  oracle written over component vectors (accept/reject must agree; between 20 % and
  80 % must be accepted), and 12,000 generated paths against the same oracle. As root
  it checks that `run` returns `Root` and that the script did not run, and prints SKIP
  for the ordinary-user runs. As an ordinary user it first runs one real sandbox; if
  the host refuses user namespaces (`UserNamespaces`), covers part of `/proc` (a
  container: `proc` setup EPERM) or cannot verify isolation, every real case prints
  SKIP with that reason and none counts as passed. Otherwise: output, exit status,
  exact environment, writes outside the build area (`/`, `/bin`, an input, `/tmp`,
  `/proc/self/root`, `..`, the host path of the secret), reading the secret, a down
  loopback only and ENETUNREACH, no capabilities, mount EPERM, nested user namespace
  ENOSPC, no leaked descriptor, the time limit, and no sandbox process left after a
  double fork. The report lists every SKIP line.
  Whether the real runs are skipped is decided once, before any sandbox runs, by an
  independent probe of the host (`restricted_host`): `unshare(0)` failing with EPERM
  (a system-call filter), `user.max_user_namespaces` or
  `kernel.unprivileged_userns_clone` set to 0, or mounts covering parts of `/proc` (a
  container). The real cases are skipped only when such a restriction is detected
  and the first run fails exactly as it makes it fail (`UserNamespaces`, or `proc`
  EPERM for a covered `/proc`); every other failure is a FAIL, and each SKIP line
  names the detected restriction and the first run's result. Checked in the test VM:
  normally 0 skips; with `user.max_user_namespaces=0` 8 SKIPs naming that sysctl; as
  root the uid-0 refusal and 1 SKIP. Refusals that need no namespace run everywhere,
  also in CI's container: a directory, `O_PATH` or read-only output, a 0755 build
  area, a symbolic link in a host path, the base `/bin` rule on the suite's own `bin/`
  (refused at "." for an ordinary user, who owns it; accepted as root, whose copy of
  regular files and local links it is); and the mapping of setgroups/uid_map/gid_map
  EPERM/EACCES to `UserNamespaces` (and of nothing else) is checked as a table. The
  generated specifications also name a base `/bin` index (sometimes out of range);
  3,848 of 12,000 are accepted.
  Pure-code tables (second review round): the mountinfo parser of the overlap check
  (`sandbox_mounts`: the proc(5) example line with `\040`, optional fields, twelve
  malformed lines refused, a path over 4,096 bytes, over 64 fields, one malformed line
  refusing the whole text, a duplicate mount id, text over 1 MiB, `mnt_id` from
  fdinfo, the in-filesystem path of a directory below a bind of a subdirectory,
  `/aliasx` not below `/alias`, nesting both ways) and `sandbox::conclude`, which turns
  the init's reports and the wait result into the run's result (the script's status
  counts even when the wait failed with ECHILD; a setup failure wins, then an output
  failure, then the time limit, then a lost wait).
- `make run-test-spam-sandbox` (part of `make run-tests`) boots
  `spam-sandbox-selftest` as PID 1 with the real `/bin/slopsh`, Slopbox and
  `sandbox-probe` (`scripts/make-spam-sandbox-initramfs.py`). It first runs a build
  while `/tmp` does not exist (setup must stop at `stage-root`, the script must not
  run), then moves the root onto a tmpfs as an installed system has it, mounts
  `/proc`, `/dev` and `/tmp`, brings the host's loopback up, starts a process of the
  user outside, and runs every check as uid/gid 1000 through `spam::sandbox::run`,
  each a named PASS/FAIL line: output and exit status; exact environment; `/dev` and
  `/` contents; no `/sys`; host name; only the sandbox's processes in `/proc`; only
  descriptors 0-2, stdin `/dev/null`, with an inheritable secret descriptor open in
  the caller; writes to `/`, `/bin`, `/tmp`, the home directory, an input, through
  `..`, `/proc/self/root`, `/proc/1/root`, a host-planted and a script-planted
  symlink, `/dev`, and nothing appearing outside; hard link to an input (EXDEV),
  mknod, remount and umount refused; the secret unreadable directly and through
  `/proc/self/root` and `/proc/1/root`; inputs read-only (EROFS also on a directory
  the user owns); only a down loopback, ENETUNREACH outside and on the loopback,
  no new network namespace; not root, no capabilities, set-user-ID and set-group-ID
  root binaries gain nothing, mount/chroot/setuid/setgid/sethostname refused, no
  nested user namespace; the outside process invisible to `kill` and surviving
  `kill(-1, SIGKILL)` inside; nothing left after `&` and a double fork; a script
  ignoring every signal ended at a 3 s limit; the file-size limit; and the refusals
  and injected failures, none of which runs the script: uid 0, a terminal as output,
  a non-dumpable caller, an input with a submount (`bind` EINVAL), a symlink in an
  input path (`Unsafe`, before any namespace exists), a build area the user does not
  own (`Unsafe`), a missing program (`exec` ENOENT), and user namespaces disabled with
  `max_user_namespaces=0` (`UserNamespaces`). Deadline 180 s (rule above).
- Mutation evidence (2026-12-07, isolated copies outside the repository, never
  committed): without `CLONE_NEWNET` the suite fails the loopback and connection
  checks; without the capability drop it fails the capability check; with inputs not
  remounted read-only it fails the five user-owned-input checks (it first passed,
  which exposed that the read-only checks only used a root-owned input; the
  user-owned input was added). The PR #121 review round's mutants are listed below.
- PR #121 review round (2026-12-07): the suite grew to 154 checks. Each finding has a
  check that fails against the previous library (`4db9e2f`/`1440a94` plus only the
  new enum variants the checks name): a directory, `O_PATH`, read-only or terminal
  output refused, and the reviewer's directory-output script writes and reads
  nothing; the script's stdout is the sandbox's pipe (the caller's earlier output
  cannot be read back, its file keeps content and mode 0600); a pipe as output works;
  a 0755 build area refused; a set-user-ID file the script leaves in a mode-0700
  area is unreachable for another user (and its bit pinned as hostile data); the
  script starts with no ignored or blocked signal although the caller ignores and
  blocks several; a caller ignoring SIGCHLD is refused before the script runs; inputs
  below another user's or a group-writable directory refused, below root's sticky
  `/tmp` accepted; an input that is, or contains, the build area under another path
  (host bind mounts) refused at `overlap`; a symbolic link in a host path refused
  before any namespace exists. Properties that had no check of their own: mount
  flags of `/bin`, an input, the build area, `/` and `/proc/sys`; a device node in an
  input cannot be opened (`nodev`); securebits; separate ipc, uts, net, mnt, pid and
  user namespaces (and, pinned as a residual, the host's cgroup namespace); no
  controlling terminal although the caller has one; no sandbox process survives the
  caller's SIGKILL, SIGTERM or SIGINT; RLIMIT_CORE 0; the CPU, open-files,
  address-space and process limits enforced (the process limit counts only the
  sandbox's processes: 8 forks with 20 more processes of the user outside);
  supplementary group 0, differing IDs, a build area on a read-only mount and a host
  `/dev/null` that is not a character device refused; a Unix socket in an input
  reachable (pinned residual) and the host's abstract sockets unreachable.
  Mutants of the fixed library, each failing at least one check: without `nosuid` on the binds (mount flags; and the `/tmp` input, whose host mount
  locks `nosuid`), without `nodev` (mount flags, the device node in an input), without
  `no_new_privs` (capability check), without `PR_SET_PDEATHSIG` (no process may
  survive the caller: all three signals), without `setsid` (controlling terminal),
  without the IPC namespace (namespace links), with `/proc/sys` writable (mount
  flags), without securebits, without the signal reset (signal state), without the
  relay pipe (the three output-file checks), without the host-path rule (other
  user's and group-writable ancestors, the symbolic link), without the overlap check
  (both alias cases). Twelve mutants, twelve caught.
- Second PR #121 review round (2026-12-07): the suite grew to 173 checks. Against the
  previous library (`76865f2` plus only an unused `Error::Output` variant so the
  checks compile) these failed and now pass: a script under a 100,000-byte file-size
  limit writing 200,000 bytes to stdout delivers the whole log (the limit binds the
  script, not the init that writes the log); the caller's own `RLIMIT_FSIZE`, a full
  64 KiB tmpfs and a pipe whose reader has gone each end the run with
  `Output(EFBIG|ENOSPC|EPIPE)` (before: `Exited(0)` with the log silently cut) and
  leave no sandbox process; a non-blocking pipe read 3 s late receives every byte;
  40 orphans 50 ms apart under a process limit of 20 are reaped while a blocking pipe
  is stalled for 3 s (before: 25 forks failed); an output opened with access mode 3
  is refused (`Unsafe`); an open-files limit of 4 runs the script with one descriptor
  to spare (before: `Setup { relay, EMFILE }`; 3 is refused by the specification
  check, host suite); an input that is a bind of a subdirectory of the build area, and
  a build area that is a bind of a subdirectory of an input, are refused at `overlap`
  (before: both ran). Added without a failing "before" because the property already
  held: the script cannot list or open `/proc/1/fd` (the init's descriptors, the
  caller's output among them); the caller-death checks now first see the script
  running (`/proc/N/cmdline`) before killing the caller (positive control). Mutants
  (same method): the specification's limits back on the init (file-size log and
  open-files 4 checks), no limits on the script (the six limit checks and open-files
  4), output write errors ignored (the three `Output` checks), writing without waiting
  for `POLLOUT` (the stalled-orphans check), that plus EAGAIN treated as fatal (the
  late non-blocking pipe and the stalled orphans), access mode 3 accepted, the init
  left dumpable (its environment and its descriptors readable), the mountinfo check
  removed (both nested-bind cases), both overlap checks removed (all four alias
  cases), and again the relay removed and `PR_SET_PDEATHSIG` removed: all caught. In
  the host suite (run in the test VM): a failed wait overriding the reported status,
  escapes not decoded, the mount-point prefix not compared, malformed lines skipped,
  the 1 MiB bound removed: all caught. Two survive, both equivalent here: the ".."
  lineage overlap check removed (the mountinfo check refuses the same cases on tmpfs;
  the lineage check stays for trees mountinfo cannot see, such as btrfs subvolumes
  reached through ".."), and EAGAIN treated as fatal while writes still wait for
  `POLLOUT` (a pipe that polls writable takes a 4,096-byte write).
- Owner's answers (2026-12-07, D-112): the suite grew to 205 checks; every run now
  names the image's real `/bin` as the base `/bin`. Fixed build ID: against the
  library before it (`f24dce5` plus only the two constants) 8 checks fail and now pass:
  real, effective and saved uid and gid are 7000 (`sandbox-probe: ids 1000 1000 1000 /
  1000 1000 1000` before); `Uid:`/`Gid:` in `/proc/self/status` and `/proc/1/status`
  show only 7000; `setuid`/`setgid` to the caller's 1000 fail with EINVAL (before:
  succeeded); a file the script creates is 7000:7000 inside (`1000:1000` before) and
  1000:1000 on the host; the caller's own input file shows as 7000; the pinned
  residual that `uid_map`/`gid_map` read `7000 1000 1`. Root's and another user's
  files show as 65534 (held before too). Base `/bin` rule: against the library before
  it (`32b249f` plus only the new field, error variant and an accept-everything
  `check_base_bin`) 14 checks fail (`got Ok(Exited(0)), want Err(BaseBin { ... })`)
  and now pass: an entry the user owns, a group-writable and an other-writable entry,
  a hard link to the user's file, a symbolic link with an absolute target, one leading
  out with "..", a dangling one, a subdirectory, a FIFO, a root-owned sticky `/bin`
  writable by everyone, a `/bin` the user owns, the first offending entry in byte
  order named, a command replaced by a user's file between runs (and accepted again
  once restored), and no refused run started the script. A group-writable `/bin` is
  refused by the host-path rule already (checked). The cost is printed: 0.16 ms per
  check on the image's `/bin` (15 entries) and 0.46-0.52 ms on a `/bin` shaped like
  the real image's (43 entries), under TCG. Mutants: the caller's IDs mapped instead
  of 7000 (the 8 build-ID checks), the `/bin` check removed (all 14), any symbolic
  link target accepted (the three link checks and "no refused run"): all caught.
- Not testable as an ordinary user in QEMU, so covered otherwise: a security module
  refusing the ID-map writes (no AppArmor/SELinux in the images; the mapping is a
  table check in the host suite); the caller dying in the short window between the
  clone and `PR_SET_PDEATHSIG` (the lifeline pipe; not reproducible on demand); a
  system-call filter (the CI container, recorded in STATUS.md). Set-ID files cannot
  show an effect inside even without `nosuid` and `no_new_privs`, because only the
  build ID is mapped; those two are checked directly (mount flags, the
  `no_new_privs` flag). Not tested at all (no such filesystem in the images): the
  overlap check on btrfs subvolumes, FUSE or network filesystems and the refusal of
  overlayfs (D-112 residuals); a caller's SIGCHLD handler reaping the init (sloplibc's
  `sigaction` installs no handlers; `conclude`'s ECHILD case is a table check); the
  child's re-check that the base `/bin` it opened is the one the caller checked (a
  rename at the right moment cannot be produced on demand).
- The new sloplibc calls (`unshare`, `slop_clone`, `pivot_root`, `chroot`,
  `sethostname`, `prctl`, `capget`, `capset`, `getrlimit`, `setrlimit`,
  `close_range`, `O_PATH`) are covered by `tests/sloplibc/libc-test-sandbox.c` in all
  four libc builds on the host (harmless paths only: invalid arguments, missing paths,
  namespace changes inside a child) and in the QEMU images as root (a private mount
  namespace, tmpfs, `MS_MOVE`, `chroot`, `pivot_root` and `umount2` in a child).
  Failure lines print the returned value and errno (or the failed step of a child).
- Containers: Docker's default seccomp profile refuses `unshare` with EPERM for every
  flag set, `unshare(0)` included, although the kernel returns 0 for no flags without
  any check (kernel/fork.c, `ksys_unshare`); PR #121's first CI run failed on this. So a
  host run that sees `unshare(0)` fail with EPERM skips exactly the three `unshare`
  checks and records the reason in `libc-test-skips` in its working directory;
  `scripts/tests/libc-test.sh` prints each distinct reason once as `libc-test: SKIP:`
  and lists it under `skipped:` in its report (stdout stays byte-identical). Any other
  result of `unshare(0)` is checked as before, and as PID 1 (QEMU) EPERM is a FAIL, so
  `run-test-libc` and `run-test-libc-ubsan` always run the three checks. The other new
  calls behave the same in a container: `slop_clone` with namespace flags fails
  (EPERM, accepted as "refused"), `pivot_root` EPERM (accepted), `chroot` and
  `sethostname` get the kernel's own answers, `prctl`, `capget`/`capset`,
  `setrlimit` and `close_range` are not filtered. `libc-test slop-sandbox` (host only)
  runs just these cases. Locally under Rosetta `close_range` is ENOSYS (not
  implemented by the translator, also with seccomp disabled), so those checks fail
  there; use the test VM.

### Source archives and patches (Stage 8 #11 part 2, D-129)

- `spam-unit` (also `run-test-spam-unit` in QEMU) adds 216 checks (`tests/spam/
  tar-cases.rs`, `patch-cases.rs`): hand-made archives built by the test-only writer
  `tests/spam/tar-fixture.rs` (every header, pax, long-name, path, type, mode, link,
  duplicate, parent and framing refusal with its `tar::Error`; a valid archive with
  every accepted form), pax records (each `tar_pax::Error`) and patches (each
  `patch::ErrorKind` with its line; exact, offset, fuzz, CR LF, no-newline, creation
  and deletion applied in memory). No filesystem access; about 0.8 s more under
  emulation (3,654 → 3,870 checks).
- `spam-fuzz` adds four 12,000-input families. `tests/spam/archive-fuzz.rs`: tar
  archives (generated valid ones must parse to exactly the generated entries;
  wild ones with hostile names, kinds and modes; half mutated, half of those by
  header edits with the checksum fixed; accepted archives must satisfy the D-096
  invariants, have every parent as a directory entry and only links that the
  reference resolver of `link-fuzz.rs` resolves inside the tree), pax records
  (records written back parse to the same records) and patches (an LCS diff writer
  with 0–3 context lines, creations, deletions and `\ No newline` markers;
  unmutated patches must apply to exactly the new text). `tests/spam/link-fuzz.rs`
  (`links`): the shared link check of packages, alias trees and archives
  (`database::check_links`) against the previous implementation, kept as a
  test-only reference, on random trees near every bound (40 links, 8,192 steps, 128
  levels, 4,096 bytes; cycles, escapes, files used as directories, malformed
  targets); both must agree on refusal and on the first dangling link. The tar
  families' oracle is still structural for everything else the reader checks
  (names, types, modes, hard links): those rules are pinned by the hand-made
  `spam-unit` cases.
- `make spam-archive-run` (part of `make check`; `scripts/tests/spam-archive-test.py`,
  program `spam-archive`, scratch `build/test/spam-archive`): archives written by
  Python's `tarfile` (GNU, pax, ustar; plain and gzip) unpacked and compared entry by
  entry (types, permission bits, bytes, link targets, the fixed time, a 0700 root,
  umask 000 and 077); hostile archives each refused with their error and nothing
  created; 150 random multi-file `difflib` patches applied exactly; refused patches
  leave every entry's kind, permission bits, bytes or link target and modification
  time as they were, with no temporary file (access times are not compared: reading
  a target may update them). Link validation of a worst-case archive at every limit
  (4,096 entries, paths near 4,095 bytes, five chained 4 KiB `a/../` links and 4,075
  links to them, or to a short target; `spam-archive check`) must finish within 60 s:
  7.1 s in the emulated container, more than 56 minutes before D-129's fix. The
  unwritable-directory staging cases (a changed file and a deleted one) print one
  `SKIP` where directory permissions are not enforced (root, or Docker Desktop's
  shared folders on macOS; with `BUILD` on the container's own `/tmp` they run); the
  file-size-limit staging case always runs. About 25 s in the emulated development
  container (739 checks, 743 where permissions are enforced). Report in
  `build/reports/spam-archive-*.txt`.

### Recipes, `spam build` and `spam package` (Stage 8 #11 part 3, D-133)

- `spam-unit` (also `run-test-spam-unit` in QEMU) adds the `recipe` cases
  (`tests/spam/recipe-cases.rs`): valid recipes with one and several sources, every
  refusal of `Recipe::parse` with its exact error (tables, keys, sources, URLs,
  `https://`, file names, checksums, duplicates, patches, script, options, metadata,
  dependencies, architecture), every limit at and over its bound (16/17 sources,
  64/65 patches, 64/65 options, option names of 64/65 bytes, 64 KiB), `--option`
  parsing, the built metadata and that every input of the cache key changes it
  (3,954 checks).
- `spam-fuzz` adds three families (`tests/spam/recipe-fuzz.rs`): generated and
  mutated recipes (deterministic parsing; an accepted recipe obeys every bound and
  rule by independent oracles; its built metadata is valid package metadata that
  carries the target and options back and is itself refused as a recipe; its cache
  key changes with the target and every option), `--option` arguments (accepted
  exactly when an independent oracle accepts; values survive the metadata's
  quoting) and recipe file names (`valid_file_name` and `compression` against
  oracles; never `.`, `..`, empty, over 255 bytes or a path).
- `make spam-build-run` (part of `make check`; `scripts/tests/spam-build-test.py`,
  programs `spam` and `spam-build-fixture`, scratch `build/test/spam-build`):
  `spam-build-fixture` is the real `spam` command with a stand-in for the sandbox
  that never executes anything: it reports the script name, time limit, environment
  and the visible inputs, and follows a `fake-install` file in each unpacked source
  (create files, directories and links in `$DESTDIR`, log text, exit, signal, time
  out). Checked: usage errors; every refusal of a recipe, option, source (wrong
  SHA-256 local and downloaded, 404, nothing listening), patch (missing, wrong
  order), archive (two top directories, the same top directory twice, an escaping
  link, mislabelled compression), key (format, size, group-readable, symbolic link)
  and output (already there), each with its message, with nothing run, nothing
  written to the output directory and no build directory left; `http://` sources
  from a loopback server; patch order; the fixed environment; byte-identical builds;
  the cache (reused, `--no-cache` neither reads nor writes, every input of the key;
  a damaged entry, another build's validly signed entry with other metadata, a
  symbolic link, a hard link and a directory at the entry's name each refused with
  its exact message and code, nothing removed, `--no-cache` building past it; the
  swapped entry with the same metadata but other patches pinned as accepted, a
  known limit of D-133 B9); plain messages for refused archives, gzip data and
  patches and for an unreadable recipe directory or `package.toml`; the key file changed while the build is held (refused before signing,
  nothing written); hostile `$DESTDIR` contents planted while the build is
  held at its `build-run` checkpoint (hard link, FIFO, socket, set-group-ID,
  non-UTF-8 and control-character names, names with a terminal escape sequence
  shown escaped with no ESC or BEL byte on standard error (also in `payload/` and
  in `package.toml` keys), unreadable directory and file, `destdir`
  replaced by a link, 4,097 entries, 129 levels); removal of a 400-level tree with
  unreadable, read-only and non-UTF-8 directories; `--install` (also with
  `--profile`), recorded as built locally in the stored package; `spam package`
  and its refusals; an injected error and a kill at every checkpoint of a build with
  `--install` (the package and cache entry are absent or complete, no temporary
  file after an error, `spam check` passes, all or nothing installed); as root,
  that `build` and `package` are refused, and that `spam build` run as an ordinary
  user whose group, or a supplementary group, is 0 is refused before anything is
  read or written (the other cases need an ordinary user). Under Docker Desktop on macOS run it with `BUILD` on the container's own
  storage: the shared folder reports symbolic links as mode 0755, which makes the
  installed package fail `spam check`'s comparison (Linux symbolic links are always
  0777). Metadata with the `[local-build]` table over 65,536 bytes is refused
  before anything runs; exactly 65,536 bytes builds. 865 checks as an ordinary
  user (2026-12-12) and 11 as root, about 5 s each in the
  emulated container. Report in
  `build/reports/spam-build-*.txt`.
- `make run-test-spam-build` (part of `make run-tests`) boots `spam-build-selftest`
  as PID 1 (`scripts/make-spam-build-initramfs.py`: the real `spam`, slopsh,
  Slopbox and `sandbox-probe` in `/bin`, three recipes in `/fixtures`), moves the
  root onto a tmpfs and runs `/bin/spam` as uid 1000 with its default state
  directory: a real build through the sandbox with a patch and an option, installed
  with `--install`; the script's probes show it could not write `/recipe`, `/bin` or
  `/`, read the signing key, connect or become uid 0 (the network: PID 1 brings
  the host's loopback up, where a connection to port 9 gets ECONNREFUSED; inside
  the same connection must get ENETUNREACH); the log holds no key; two
  `--no-cache` builds and two cache hits are byte-identical; refused: a set-user-ID
  file in `$DESTDIR`, a script past `--time-limit 2` (stopped before its 30 s sleep),
  `spam build` as root and a system with `max_user_namespaces` 0; no build directory
  is left. 32 checks since the PR #171 review (30 checks, 14 s under TCG on the
  Mac before it, 2026-12-12); deadline 60 s.

### Build dependencies from repositories (Stage 8 #11 part 4, D-139)

- `spam-unit` `recipe` cases add the cache key over build dependencies: a set of
  digests in any order gives one key; a changed, added, removed or one-bit-different
  digest changes it; no dependencies keeps D-133's key. Two expected keys were
  computed independently (Python's `hashlib` over the documented encoding)
  (5,677 checks with the merged repository stack).
- The `recipe` fuzz family also checks, for every accepted recipe, the cache key
  over a random set of up to 7 digests: shuffled gives the same key; one flipped
  bit, a dropped or an added digest gives another.
- `make spam-build-run` now also needs `spam-core-fixture` (it crafts one archive
  that `spam package` would refuse). Dependency packages are made with the real
  `spam package`, repositories with the real `key generate`, `repo create` and `repo
  publish`, and added with `repo add` (local directories, and the same repository
  behind the suite's loopback HTTP server). Checked: the declared dependency and its
  runtime dependency are shown from their store objects, kept in the package cache,
  read by the stand-in (`depcopy`), listed in the answer, and no profile is created;
  a cache hit fetches nothing; a newer dependency version rebuilds and the same set
  again is cached; a constraint picks its version; an installed version neither
  counts nor changes (the generation stays), and `verify`, `check`, `remove`,
  `autoremove` and `install` work with the build's store objects; HTTP repositories;
  the first repository listing a name wins; 62 shown, 63 refused; refused with
  nothing unpacked, nothing run and nothing written: no repository, a removed
  repository, an unknown name, invalid syntax and constraints, no matching version,
  a recipe naming itself, a dependency that needs the package being built (also
  when a repository lists that name, with or without a version requirement, and not
  looked up: a later repository with unknown names does not block it), a package
  listed only as pre-releases (a plain dependency refused with a message saying
  why; a constraint that allows it builds; `install NAME` installs it), two
  versions of one name, another architecture, an unavailable repository (also with
  a cache entry), a later repository with unknown names only for names it could
  list, an archive that differs from its signed entry, another validly signed
  archive of the same name, version and length in its place (only the signed
  SHA-256 tells it apart), a dependency with a file its owner cannot read (the
  install permission rules), a modified store object (the message names it and the
  package; after it is removed the next build unpacks it again; a name with an
  escape sequence planted there reaches no terminal); another package's `provides`
  never stands in for the package being built (`needsapp` requires `app` or
  `app@>=2.0`, `appfork` provides `app@2.0`: refused, naming `needsapp`), and a
  `provides` entry without a version cannot be packaged; a
  dangling link in a dependency is unpacked as a link and never followed (and a link
  above the package root cannot be packaged); the scope lock refuses a second build
  and an install while a build holds it, and is released afterwards; an injected
  error and a kill at every checkpoint of a build with dependencies from an HTTP
  repository (the package is absent or complete, every published store object is
  complete, then `check`, `list`, `verify`, `install`, `autoremove`, `check` and the
  same build pass and give the same package). 2,176 checks as uid 1000 and 11 as
  root, about 35 s in the emulated container; 2,272 as uid 1000 with part 3's
  review fixes merged and the maintainer's review of this part (2026-12-12; the
  root branch was not rerun).
- `make run-test-spam-build` adds the recipe `deps` and, as uid 1000 inside the VM,
  `spam package` of a dependency (`greeter`) and of its runtime dependency
  (`greetlib`), `key generate` (four roles), `repo create`, `repo publish`, `repo
  add` and `build --install` of a recipe that declares only `greeter`: the script
  read `/deps/greeter/share/greeter/data` and `/deps/greetlib/share/greetlib/data`,
  ran `/deps/greeter/bin/greet` with slopsh, saw exactly `greeter` and `greetlib` in
  `/deps`, and could not create, overwrite, chmod or unlink anything in
  `/deps/greeter`, create or overwrite anything in `/deps/greetlib`, create
  `/deps/planted` or read SPAM's repository list; both are unpacked in the store,
  absent from `spam list`, and `check` and `verify` pass. 60 checks in all, 15 s
  under TCG on the Mac (2026-12-12); 62 with part 3's network check merged (not
  booted locally).

- Stage 8 #9 part 1 (repository metadata library, D-091) adds to `spam-unit` named
  cases for every role document, envelopes and thresholds, each criterion 9 result,
  hash bootstrap, persisted partial progress followed by a replay (also after a
  reload), equal-version timestamps, fast-forward recovery on key removal only, root
  walks (expired intermediates, the 1,024-root bound), selection and the local
  transport (FIFO, hard link, symlink, bounds). `spam-fuzz` gains four 12,000-input
  repository families: role documents, serialised trusted states (including partial
  progress), a multi-update workflow oracle (generated root chains with key
  additions/removals and thresholds above 1, duplicate/corrupt/unknown signers,
  three releases with equal and lower versions, a failure injected after any step,
  replays and reloads, update times at every expiry and `issued` boundary; the oracle
  follows TUF's numbered client steps and must match the result and the exact
  persisted state after every call), a selection oracle of the owner's rules
  (which also asserts that no selection holds two entries of one version), a
  targets-architecture family (several entries per version, `any`, overlapping and
  disjoint sets, build-metadata twins, skipped entries; the reader must accept
  exactly what a pairwise reading of the rule allows);
  plus single-bit mutation of every byte of every signed role file, and of snapshot
  and targets again with the listings above re-signed.

  Runner limits (hang guards, derived from measurements on the documented local
  setup, arm64 Mac, test VM under QEMU TCG with other agents' VMs sharing Docker's
  CPUs, same VM job, 2026-12-06): `spam-fuzz 0x5a3 12000` took 992 s with these
  families and 538 s for the families before the review fixes (the new oracle signs
  and verifies far more per input; run directly under Rosetta it is the other way
  round, 95-106 s against 198 s, because the old families' cache dominated there),
  so `spam-fuzz-test.sh` allows 2,400 s
  (`SPAM_FUZZ_TIMEOUT` overrides); `spam-unit` took 98 s (71 s before, already above
  the former 60 s), so `spam-unit-test.sh` allows 300 s (`SPAM_UNIT_HOST_TIMEOUT`
  overrides). The repository fuzz families now keep no cache across scenarios:
  sloplibc's first-fit allocator slows down as long-lived blocks accumulate, and a
  cache over all scenarios made the run superlinear (2,000 inputs: 1,114 s before,
  19 s after, same results).
  Child references (PR #109 review, TUF 5.4.3.2/5.5.5) have named cases for an
  update interrupted after accepting a timestamp or a snapshot (child missing,
  unreadable, failing its hash, failing its signature threshold), the state saved
  and reloaded, then a replay naming the older snapshot or targets (refused); a
  newer reference (accepted); the same reference again (accepted, child fetched
  again); the same version naming another file (refused); an expired retained
  parent (still refuses); a root adding a timestamp key (still refuses) or removing
  it (recovery reset, accepted). The multi-update fuzz oracle models the rule from
  the specification over the scenario parameters, releases reuse files of any
  earlier release, and an interruption is injected after the timestamp or snapshot
  step in one update of three; that oracle failed the unfixed library at scenario
  1,314.
  The architecture rule (PR #109 re-review) has named cases for both orders of
  `any` against a concrete architecture, `any` twice, the first and third of three
  entries overlapping, `any` with others inside one entry, an architecture twice in
  one entry, build-metadata twins, disjoint variants that stay accepted, a skipped
  recipe twin, the writer and `repo_sign::sign` refusing, 256-entry documents and
  the check itself over 16,384 entries within 1,000 ms (18 ms under Rosetta; a
  correct but pairwise check took 9,055 ms). A whole 16,384-entry document is not
  parsed in the unit suite: sloplibc's allocator walks every heap block on each
  allocation, so building and parsing a targets document is quadratic in its
  entries (1,024 entries parse in 8.5 s and 2,048 in 38 s under Rosetta), whatever
  the overlap check does (STATUS.md, *Known issues*).

- Stage 8 #9 part 2 (repository commands, D-114) adds to `spam-unit`
  `repo-config-cases`: the repository list format (valid, every field malformed,
  duplicates, 16/17 repositories, the 64 KiB bound, truncation, trailing data), every
  result code reading back to its error and malformed codes refused, repository URLs
  (http/https refused as not available yet, relative, dotted, control characters,
  the 4,095-byte bound), root digests, discovery over several repositories (first
  wins, architecture, `any`, installed packages satisfying a requirement, an
  unavailable repository that listed the name or whose names are unknown, one that
  did not list it, recipe-only names, optional dependencies, capabilities never
  looked up, invalid requirements, the 512-candidate bound) and the on-disk list,
  state and cache files (an injected failure before the commit, `.tmp-` removal by
  `check`, damaged or foreign-mode files, symlinks, a tampered or longer cached
  archive refused and left in place). `spam-fuzz` gains three 12,000-input families:
  repository lists (generated, mutated, truncated and edited; an accepted list must
  keep every invariant and re-encode to the same list), result codes (an accepted
  code must be canonical) and repository command lines (`--root-sha256` only with
  `repo add` and valid, a refused URL never accepted, no `--profile`/`--dry-run`).
  `spam-core` runs `scripts/tests/spam-repo-test.py` (repositories written by the
  test-only `spam-repo-fixture` from test seeds): every repository command's
  success, usage-error and failure cases; the user scope with `~/.local/bin` and a
  named profile; every acceptance criterion 9 case through the commands (tampered
  package, package signed by an unnamed key, tampered metadata with the accepted
  timestamp and snapshot persisted and a later replay refused, expired metadata at
  add, at update and at install without update, a wrong clock, an older snapshot,
  an unknown key, a key rotation, a revoked key, a root rotation without the old
  threshold), each with nothing installed or changed when it must fail; selection
  across repositories (first wins, architecture, `any`, an unavailable repository
  blocking only its names, unknown names blocking every name, recipes); error and
  self-SIGKILL at every checkpoint of `repo add` (6), `repo remove` (5), `repo
  update` (6) and install from a repository (24, with two `cache-written`), each
  followed by `check` (no `.tmp-` left) and a retry; and the scope lock held at a
  checkpoint (`SPAM_TEST_HOLD`) in both orders: install against `repo update`,
  `repo remove` and another install, `repo update` against install, update and
  remove, `repo remove` against install, and lockless `repo list`/`search` during a
  held update. `make run-test-spam-repo` (part of `run-tests`) boots a PID 1
  selftest: root writes a signed repository with `repo_sign`; uid 1000 with no root
  runs `repo add`, `update`, `search`, `info`, installs `hello@1` with its
  dependency by name, runs it through `~/.local/bin`, installs 2.0.0 beside it,
  switches, runs the other version through its alias, removes both and
  autoremoves, and the whole filesystem outside `/home/guest` (except the console
  device's timestamps) is unchanged; root then uses the same repository in the
  system scope (modes checked), uid 1000 runs the program through the system profile,
  reads `repo list`, `search` and `info` with `--system` and is refused `repo add`,
  `repo remove`, `repo update` and `install` there with `/var/lib/spam` unchanged.
  Review round 1 adds to `repo-config-cases` the claimed-name rule (an installed
  package or a later repository providing a name a repository lists), an installed
  version counted toward the bound, and missing, symlinked and hash-mismatched state
  files; and to `spam-core` `scripts/tests/spam-repo-rules-test.py`, every case
  through the real `spam` binary: the `provides` rule on seven routes (requested
  name, dependency, a provider in a later repository, in the same repository, an
  installed provider, a version constraint, a local `--with` archive unchanged);
  dependency-level selection (`dep_first_wins`, `dep_unavailable`); a package
  whose own metadata differs from its targets entry in each of nine fields; the
  cache (a different archive from the same publisher with identical metadata
  under the cached name refused and left, then a correct one used); damaged states
  (missing, symlinked, replaced by the repository's own older state, garbage) for
  `repo list`, `search`, install of an earlier and a later repository's name,
  `repo update`, `check` and `repo remove`, and `.tmp-` entries (a plain file
  removed and reported under "removed interrupted writes", a symlink and a
  directory reported and left); the 512-candidate bound at 513 entries, 512 plus
  an installed version and 511 plus one; control, format, bidirectional and
  separator characters in names, descriptions and errors, human and `--json`; the
  remove-then-add rollback (open question B, current behaviour pinned); and a
  format 3 database written by the previous release (`tests/spam/data/`) read by
  `list`, `info` and `check`, then upgraded to format 4 by an install from a
  repository. Each new rule has a mutant that the case kills (claimed rule off, an
  installed provider stopping the lookup, the bound ignoring installed versions,
  the state SHA-256 unchecked, controls-only escaping, no manifest comparison, the
  cache trusting any archive of the publisher, dependencies taken from the last
  repository, an unavailable repository skipped for dependencies). After PR #109's
  architecture rule, `arch_variants` installs `hello 1.0.0` published for three
  disjoint architectures with a dependency published for two, and checks that only
  the x86_64 archives are fetched and cached.
  Round 2 (PR #124, 2026-12-07) adds, each committed before its change and failing
  on the previous head: `version_discovery` (maintainer finding P2: an unavailable
  repository holding a dependency only of a version that cannot be chosen, for an
  exact version, a series, the newest pick and one level down, each with and
  without `--dry-run`, must not block; the chosen version's own dependency and an
  admitted dependency version still block; `info` unaffected); the owners'
  answers of 2026-12-07 through the CLI: `cache_rules` (another archive, a longer
  and a shorter file in the cache are deleted and fetched again, a dry run changes
  nothing, the repository's copy failing too is the ordinary refusal with the
  cached file gone, unsafe entries still refused and left), `readd` (remove keeps
  the state; a replayed older release is refused at the add; a newer one resumes;
  another root fingerprint starts fresh and keeps the retained state; a retained
  state that cannot be used fails `check` and makes the add start fresh with a
  note), `state_cleanup` (one state file after each successful update, two after
  a failed update that saved progress, a foreign symbolic link never removed, one
  kept after remove) and `owner_answers` (local archives never consult
  repositories, release preferred over pre-release, remove and add again after a
  damaged state). The repository matrices gain `repo add of a removed repository`
  (7 checkpoints) and `repo update` becomes 7 (`repo-state-removed`); after every
  injected error or kill and the retry, the state files are a superset of what the
  list names, and after one more successful update exactly those. Unit cases cover
  discovery from a chosen version (another version's dependency, one level down,
  a later admitting requirement, a cycle back to the requested name), list format
  2 (`retained`; format 1 still read; every collision refused), retained state
  loading, `remove_unnamed` and the cache's `Lookup`; the list fuzz family also
  generates retained states, colliding ones and format 1 files. Rounds 3 and 4
  (2026-12-11), each failing on the previous head: `exact_selection` and
  `version_first` (a malformed dependency or `provides` string in the entry of a
  version that is not chosen refuses nothing, for an exact version, a series and a
  bare NAME, with and without `--dry-run`; the chosen version's own malformed entry
  still refuses) and `forget` (`repo remove --forget` of a remembered and of a
  configured repository, a re-add after a restored old release, `not-found`, usage
  errors); the matrices gain `repo remove --forget of a removed repository` (6
  checkpoints), and the command-line fuzz family generates `--forget`. Mutants, each
  killed: discovery following every version; a stale cached file not deleted;
  never resuming; a retained state found by name alone; no cleanup; cleanup of
  named states; cleanup of foreign entries; a damaged state retained; cleanup after
  a failed update.

- Stage 8 #9 part 3 (repository publishing, D-116) adds to `spam-unit`
  `publish-cases` (with `publish-fixture.rs`, shared with `spam-fuzz`): the date
  format (known values both ways, 23 malformed forms, leap years, the year-9999
  bound), both key file formats (round trips, uppercase, missing LF, wrong header or
  length, raw bytes refused, public and private never mistaken for each other), the
  pending plan (round trips, 15 malformed forms), 9 valid and 37 invalid publisher
  command lines (each also through `cli::validate_arguments`), the release model
  (rotate-key's one-key change, renewals, threshold or two-role changes refused,
  shared keys, clashes including `any`), key files on disk (generate's modes and
  exclusive creation, an existing `FILE.pub`, group-readable, symbolic-link, short,
  public-as-private, inside a repository, inside a SPAM state directory, a directory
  others can write, the repository a command writes, and no key byte in any error),
  flows checked by the client workflow (create, publish two archives, duplicates,
  keys that sign nothing, a wrong fingerprint, timestamp renewal, an expiry in the
  past, a targets rotation followed by old and new clients, a root rotation that
  stays pending with the new key alone and completes with the old key, the first
  fingerprint after two rotations), thresholds met by holders who sign separately
  (1 of 2 reported, clients unaffected, other commands refused, snapshot only after
  targets is complete, a holder signing twice refused, the commit) and hostile
  directories (tampered targets, an unreferenced newer targets file, a forged next
  root, a symbolic link for `repository.json`, a pending targets file signed by no
  targets key). `spam-fuzz` gains four 12,000-input families (dates must read back
  canonically; accepted key files must be canonical and a public key never reads
  as private; accepted plans must re-encode and stay closed; accepted publisher
  command lines must keep every per-command rule) and a sequence oracle: COUNT/4
  publisher operations (publish of a new name or of an architecture variant of a
  published one, renewals of random roles, rotations of random roles; a variant the
  targets architecture rule forbids must be refused with the code an independent
  oracle predicts, before any checkpoint), six per freshly created repository, each with an injected failure at a
  random checkpoint in 60 % of the operations; after each, a client that keeps its
  trusted state across the sequence must accept the repository and see exactly the
  old or the new release (packages and root keys), `spam repo sign` with no options
  must finish the release or refuse with `usage`, and no `pending/` may remain. The
  quarter count keeps the run near its previous length: one operation costs about
  0.04 s under Rosetta (file I/O and up to a dozen signatures). The fuzz runner now
  runs the program in `BUILD/test/spam-fuzz`.
  `spam-core` runs `scripts/tests/spam-publish-test.py` through the real binary:
  `key generate` (modes, never replacing, relative paths, refusals in a fake
  repository, a fake state directory, a world-writable directory and through a
  symbolic link, usage errors); 17 usage errors and 6 operational refusals that
  change nothing; create, publish of a program and its dependency, a client that
  adds the repository by fingerprint, installs by name and runs the program
  (criterion 7's local half with no fixture writing metadata), duplicates,
  archives not signed by the given key, unsafe signing keys, an upgrade; holders
  signing separately (`incomplete` with "1 of 2", pending refusals, the status
  shown by `repo sign`, completion); acceptance criterion 9 built only with the
  commands and checked by the client commands: a tampered archive (`untrusted`), a
  tampered targets file (refused by a new client and by the publisher), expired
  metadata (a timestamp dated 3 s ahead, refused after 4 s, install `unavailable`,
  repaired by `repo sign`), an older `repository.json` (rollback), metadata signed by
  unknown keys (another repository's `repository.json`), a targets key rotation
  (root 2, clients follow, the old key signs nothing) and its revocation (targets
  signed with the removed key in a copy that still trusts it, copied in: refused),
  a root rotation that stays pending with the new key alone, whose half-signed root
  file put in place is refused (`root-rotation`), completed with the old key, and a
  client added with the first fingerprint walking to root 3; the repository lock
  held at `pending-written` and `timestamp-written` (`busy`, a client reads
  meanwhile); error and self-SIGKILL at every checkpoint of `publish` (7),
  `sign` of three roles (6), `rotate-key` of the snapshot key (6) and `create` (7),
  each followed by a client update (old or new release accepted), `repo sign`
  (finishes or `usage`), no `pending/` left, the publish visible after a retry, and
  a further command that removes every leftover; and finally a search of every
  publisher command's output for each private key in hex and raw.
  `make run-test-spam-publish` (part of `run-tests`) boots a PID 1 selftest in which
  root only prepares two homes and three signed archives; uid 1000 generates keys,
  creates a repository in its home, publishes a program and its dependency, rotates
  the targets key and publishes a second version; uid 1001 adds the repository by
  fingerprint, installs, runs the program, updates through the rotation and upgrades;
  then expired metadata, an older `repository.json`, a tampered targets file, a
  tampered archive and unknown keys are each refused, and nothing outside the homes
  and /srv changes (45 checks). Its deadline is 120 s by D-081's rule (slowest Mac TCG
  run 23 s, see the deadline list). Eleven single-change mutants
  aimed at the security properties are each caught by named cases (STATUS.md).
  Review round 2 (D-116) adds: `tampered_plans` (a pending timestamp, snapshot and
  targets rotation whose plan is cut to root alone with its other files removed:
  refused by the plan-shape check, no root 2, a fresh client still adds and an
  existing client still updates), `pending_changes` (`repository.json` replaced under
  a pending release; a pending targets file that expires before the last holder
  signs: refused with code `expired` naming targets, nothing in place),
  `lost_keys` (for timestamp, snapshot and targets: no root key refused with
  nothing written; with the root and new keys root 2 commits; an existing client
  updates across it, a fresh client adds the repository, and metadata signed later
  with the lost key is refused by both), `answered` (the owners' answers kept as
  built: one key per role, giving up a release by removing `pending/`, versions +1,
  and the seed container's fixed capacity) and each of the six group/other bits on
  a private key file. The sequence oracle adds lost-key rotations (root without its
  old key must stay pending), edits of a pending release left by an interruption
  just after `pending-written` (plan roles, base, a removed file, a flipped byte;
  `repo sign` must commit an acceptable release, refuse, or keep waiting) and a
  fresh client after every step. The host suite adds a failed `key generate` under
  a zero file-size limit (no file left, retry works), a targets key replaced
  without the lost key through the CLI (install afterwards, a fresh client, a
  release signed in a copy with the lost key refused) and `--signing-key` from
  `/dev/stdin` or `-` refused.
  Review round 3 adds two interaction cases. `lost_key_references` (spam-unit, for
  timestamp, snapshot and targets): before a lost-key rotation one client is
  interrupted after accepting the new timestamp and another after the new snapshot;
  the rotation stops at `timestamp-written` (new `repository.json`, no root 2); in
  that moment the existing, both interrupted and a fresh client are refused with a
  signature error of the rotated role (never a rollback) and persist what they
  accepted; after `repo sign` finishes, each continues from its persisted state to
  root 2 with both releases, and its version floors are reset exactly when a
  timestamp or snapshot key was removed. `retained` (host suite): a client removes
  the repository and adds it again, resuming its retained state, across a release,
  a targets key rotation and a lost timestamp key rotation (each `resumed`, no
  warning, update ok, the new package seen); the resumed state refuses an older
  `repository.json` (rollback); during a lost snapshot key rotation held at
  `timestamp-written` the update and the re-add are refused cleanly, and once the
  rotation finishes the retained state resumes at root 4.
  Review round 4 adds `expired_after_publication` (spam-unit: lost-key rotations of
  timestamp, snapshot and targets stopped at `pending-written`, `timestamp-written`
  and `root-written`, plus one seamless rotation, then expired and resumed: the
  untouched release is still given up; a published one is put in place, clients see
  an expired repository, and after the renewal an existing and a fresh client are
  accepted), `expired_resume` (host suite: the same stopped at `timestamp-written` by
  an error and by SIGKILL) and `exhausted_versions` (spam-unit: targets, snapshot or
  timestamp at version 2^64−1; renewals that do not advance it work, the others and
  `publish` fail `invalid` with nothing changed). Its follow-up adds stops at
  `targets-written` and `snapshot-written` (the message names the versioned files;
  removing them with `pending/` makes the rotation work again), a root rotation
  stopped at `root-written` (put in place, renewed, a fresh client accepted) and
  `expired_base_renewal` (running exactly the suggested renewal commits).

- Stage 8 #10 part 2 (D-118, HTTP repositories in the commands). `spam-unit`
  (`http-repo-cases`): repository URL rules (stored forms, 16 refusals, the 4,095-byte
  bound), `https://` refused naming the HTTPS item, publisher directories still
  local-only, mirror rules (order, normalisation, local and `https://` mirrors,
  duplicates, 8 and 9), list format 1 unchanged for local-only lists and format 2 with
  `mirrors` and the reserved `"ca":null` (16 refused edits, a CA file refused by name,
  the 64 KiB bound), every network result code reading back, the classification of
  failed downloads (404/410 on any server is "missing", the last attempt otherwise)
  and their messages naming every server, archive sources (URL then mirrors in order,
  absolute URLs alone, `https://` unsupported), the progress renderer against exact
  bytes (cut to the width less one column, escaped names, a one-column terminal), an
  unreachable server, and signature-before-parse (a badly signed, malformed
  `repository.json` is a signature error). The existing `repo-config-cases` changed in
  two checks that encoded the old refusal: `http://` is now accepted, and "format 2 is
  refused" became "format 3 is refused"; their error lists gained the network codes.
  `spam-fuzz` adds a COUNT/24-scenario family: a forked child serves a repository on
  127.0.0.1 with a scripted behaviour per file (the file, chunked, close-delimited,
  404/410/403/500, truncated, a shorter close-delimited body, a flipped byte, extra
  bytes, a redirect, a loop, `https://`, garbage, no answer, a huge length); a
  bootstrap or update through the real HTTP transport must give the same trusted
  state and result (a transfer failure may differ only in detail) as the in-memory
  local transport given exactly the bytes each behaviour delivers. The list and
  command-line families now generate `http://` URLs, mirrors, format 2 and
  `--mirror`. `make spam-http-repo-run` (part of `make check`) runs
  `scripts/tests/spam-http-repo-test.py`: the real `spam` (and the test-only
  `spam-fault` for short time limits, `SPAM_TEST_HTTP_LIMITS`) against
  `RepoServer` in `tests/spam/httpfixture.py`, a standard-library server on
  127.0.0.1 that serves repository directories and misbehaves on request. Cases:
  add/list/search/info/install/run/two versions/use/remove over HTTP with the TUF
  request order checked; read-only commands and a cached install send no request,
  then work with the server stopped; download failures name the server; the user
  scope through HOME; progress on a pseudo-terminal of 40 columns (lines cut, both
  archives shown) and none on a pipe or with `--json` (standard output identical);
  ten misbehaving answers to `repository.json` (500, 404, 403, a loop, `https://`,
  truncation, a reset, a long `Content-Length`, gzip, an endless body cut within
  15 s), 5 redirects followed and 6 refused, close-delimited/chunked/short
  snapshot answers, a drip and a silent server under 1.5/4 s limits, seven
  misbehaving archive answers with nothing changed anywhere in the test directory,
  an archive signed by a key the metadata does not name kept out of an existing
  cache; mirrors (a dead primary, a wrong archive and a wrong targets file on one
  mirror, resume with `Range` on the next, a wrong range, an ignored range, every
  mirror wrong); stale mirrors (never used after a fresh one, a rollback when first,
  a freeze until expiry); 10 archives with at most 5 and more than 1 at once, one
  failure failing all; selection across an HTTP and a local repository in both
  orders; Stage 8 #9's criterion 9, selection and architecture-variant cases with
  every repository given by URL; error and SIGKILL at each of the 28 checkpoints of
  an install over HTTP (`download-started`/`download-finished` twice each). The
  existing `spam-repo-test.py` changed in one place: its usage case no longer expects
  `http://` to be refused (it would now contact the host); `https://` still is.
  `make run-test-spam-http` (part of `run-tests`) is criterion 7's HTTP half:
  `scripts/tests/spam-http-qemu-test.py` makes a repository with the publisher
  commands, serves it on 127.0.0.1 and boots a PID 1 selftest that loads the virtio
  network modules, configures eth0 with slopnet and reaches the server as 10.0.2.2
  over QEMU user networking (as `run-test-slopnet` does: a listener on loopback for
  the duration of the run, no internet); an ordinary user adds the repository by URL
  and fingerprint, updates, installs a program with its dependency, runs it, installs
  a second version, switches, removes both, with nothing outside the home changed;
  with eth0 down repo list, search, info, check and an install from the cache work
  and a download fails; then root uses the system scope (39 checks). Its deadline,
  60 s, is D-081's minimum: the Mac under TCG took 11 s (2026-12-07). Twelve
  single-change mutants aimed at the security properties are each caught by a named
  test (STATUS.md).

- Stage 8 #10 part 2, review of PR #129 and the owners' answers of 2026-12-07
  (D-118). The download library suite (`make spam-http-run`) changed in five checks
  of PR #111 that encoded the old resume rules, each now pinning D-118's rule: a cut
  file with a known SHA-256 still continues with `Range` on the next mirror, an
  unpinned one starts there from zero (and a cut on the last mirror keeps that
  mirror's own bytes); a continued file that does not match makes that same mirror
  fetch it again from zero (the wrong-prefix case now succeeds on the second
  mirror, the 416 case on the first), only once (`wrong-range` fixture kind), and a
  200 answer to `Range` is not retried. New: `--stop-after-failure` (one and two at
  a time: no job starts after a failure, the running one finishes, queued sinks
  untouched; a control without the option) and `--job-limit` (a stalled then a
  dripping mirror, each within its own limits, end in `job-timeout` at the job's
  1.5 s, the third mirror never asked); `0x7f.1`, `2130706433` and
  `127.000.000.001` are looked up in DNS (the silent nameserver receives the query)
  and nothing connects to 127.0.0.1. `spam-unit` adds the URL forms (escaped
  unreserved characters and dot segments refused, `%2f` kept upper-cased, RFC 5952
  IPv6, IPv4-mapped and zone ids refused, number-like names kept as names), the
  next-server table (15 classes), the per-file limit's arithmetic and the
  test-only concurrency's clamp; two checks that encoded refused rules changed
  (archives at a full URL are now refused in both kinds of repository; a download
  never started is `ECANCELED`). `spam-fuzz`'s HTTP transport family now runs
  COUNT/16 scenarios (750 by default; the count, how many had 2 to 4 servers and
  how many were accepted are printed) on 1 to 4 forked servers, each with its own
  release (stale, fresh, rotated) and its own behaviour per file (adding junk then
  a closed connection, silence at most once per scenario under 1.5 s limits, and
  empty servers), honest answers honouring `Range`, through `repo_cli::update_over`
  and the pinned bootstrap, against an in-memory model that states the rules
  separately (which server's copy each file comes from, how failures are classed,
  which failures start a pass on the next server). The host suite adds
  `scripts/tests/spam-http-repo-servers.py` (loaded by `spam-http-repo-test.py`):
  a junk prefix and two honest releases of `repository.json` with a cut, and a junk
  archive prefix continued by the last server; no download after a failed archive
  for 1, 2 and 5 at a time with the failing archive first, in the middle and last
  (requests counted exactly by the server, duration bounded; the test-only
  `SPAM_TEST_CONCURRENCY`); 2 × 70 MiB of signed lengths refused before any
  request; no stale 404 detail, the 1,024-version probe bound, each server's own
  reason; each next-server row (rollback, expired, signature, malformed: next
  server; transport, missing, binding: the update ends) and a rotation with a stale
  mirror; the next root (main URL's 404 final, 503 asks the mirror) and the freeze
  bound (503 + 404, 503 + 503, expiry); the pinned root on a later server, after an
  endless body, and on none; the per-file limit (three servers dripping within every
  per-attempt limit, with redirects, end at 11 s); full archive URLs (`location`;
  no request from a local repository); `repo set-mirrors` (validation, state kept,
  error and SIGKILL at its 5 checkpoints); and the "as built" answers by name
  (`lock`, `redirects-not-remembered`, `dry-run-downloads`, `proxies-ignored`,
  `sequential-update`, `redirect-to-private`, `no-metadata-progress`). The
  existing host-suite cases changed where they encoded answered questions (the
  mirrors are not asked for the next root; a stale first mirror now moves on; at
  most 10 archive requests after a failure); the timestamp misbehaviour cases also
  assert the trusted versions. The libc test of `memfd_create` deliberately has no
  container skip: Docker's default seccomp profile allows the call, and a failure
  there would be a real signal (the project's rule: skip only on positive
  detection). After merging #126 with #124's round 2 (2026-12-07): `spam-unit`'s
  list cases check format 2 (#124's `retained`) for local-only lists and format 3
  for lists with an HTTP repository (retained states kept, without mirrors), format
  1 and 2 with an `http://` URL refused, format 3 without one refused, format 4
  unknown; the host suite checks that `repo set-mirrors` keeps `retained` and works
  without touching a state that does not load, that a repository removed and added
  again resumes its state and takes only the newly given mirrors (this test found a
  merge bug: `repo add`'s pre-write size check still counted the retained entry,
  so every resumed add failed as "damaged"; fixed in the merge), and that a stale
  cached archive is left by a dry run and deleted and fetched again over HTTP by an
  install (a 503 then fails it with nothing installed). The per-file limit's
  host-suite test (`root_limits`) also drives the root files asked of one server
  at a time and a timestamp fetched again in each pass: limits 1/1/6 s, so 10 s
  over 3 servers; a root file dripped and cut after 5.5 s on each server (at
  `repo add` and for the next root), and three servers each delivering a stale
  timestamp in 4.5 s (the `dripall` fixture kind); each must end within 12.5 s.

- Stage 8 #10 part 2, the owners' batch 7 of 2026-12-11 (D-118 decisions 14–19).
  `make spam-http-run`: `spam-http-test.py`'s `deadline_cases` (from the second
  and third review rounds: an always-readable socket, a lookup, a lookup after a
  redirect, bytes in time, one read past the deadline, a silent server and a mixed
  batch with per-job limits, through the `--repo-batch` and `--limit` options of
  `spam-http-test`) gained "lookup cut at another file's limit" (192.b): a file
  with a 1.5 s limit beside another file's lookup at a silent name server ends at
  1.5 s with `job-timeout`, not when the server closes (5.8 s before the fix), and
  the other file's lookup fails as unanswered. `spam-unit`: two-server fetches with
  the main address unreachable name only the main address (170.b); the list
  format (175.b): every list is format 2 with `mirrors` and `ca`, #124's format 2
  without them reads as no mirrors and is written back with them, mixed entries and
  `http://` in old-shape entries refused, format 1 read, format 3 refused as
  unsupported; `repo-config-cases`' `http://` field case now edits an old-shape
  list. `spam-fuzz`: the HTTP transport model states 170.b on its own (the main
  address's failure that is no answer ends the fetch); the list family checks that
  no accepted list has a format other than 1 or 2. Host suite
  (`spam-http-repo-servers.py`): `main_down()` (the main URL stopped, 503 for
  `repository.json` and for a listed file, silent: the update fails, the mirror is
  not asked; a 404 and a wrong copy ask the mirror; `repo add` with the main URL
  stopped adds nothing; archives at install still come from the mirror);
  `root_lookup()`'s freeze case now expects the update to fail; `own_servers()`
  (171.b: `repo add` and the update succeed, `search`/`info` show the package,
  install fails `unsupported` with no request). Cases that stopped the main URL only
  to reach the mirrors now let it answer instead (a 404, a junk `repository.json`,
  a root file over its bound): `splice()`, `next_server()` with its rotation case,
  `root_lookup()`, `root_limits()`, `set_mirrors()` and `mirrors()` in
  `spam-http-repo-test.py`, whose primary-down rollback case now expects the
  update to fail.

- After merging the base with #124's `repo remove --forget` (2026-12-11):
  `forget_http()` in `spam-http-repo-servers.py` forgets a configured HTTP
  repository with a mirror next to a local one (the list keeps only the local
  entry and its state file, no server is asked, a new `repo add` starts fresh with
  only its own mirror) and then a remembered one (its retained state and file
  go). `deadline_cases`' "one read past the deadline" again reaches its scenario
  under 192.b: another file of 32 MiB with a known SHA-256 (fixture kind
  `held/N/MS`, its last byte after MS) completes in the same loop pass after the
  deadline, so a file kept for one more pass would end only after that file's
  hash; the check compares the two finish times.

## Continuous integration

`.github/workflows/ci.yml` (D-085, D-087) runs three parallel jobs on every pull
request and every push to `main`, on GitHub's x86_64 Linux runners, in an Arch Linux
container pinned to one Arch Linux Archive snapshot (the versions in DEPENDENCIES.md):

| Job | Runs | As | Artifact |
|---|---|---|---|
| `make check` | `make -j all`, then `make check` | ordinary user `slop` (with the supplementary group `slopextra`, D-083) | `check-reports` |
| `make run-tests` | `make -j all`, then `make run-tests` with `QEMU_ACCEL=kvm` | ordinary user `slop` (with `slopextra`) | `run-tests-reports` |
| `make check (root)` | `make -j all`, then `make check` | root, Docker's default capabilities | `check-root-reports` |

The ordinary-user jobs run as on a developer host: root-only checks report SKIP. The
root job runs those root-only branches (D-087) and in turn reports SKIP for the checks
that only hold for an ordinary user (a mode-0 file is readable by root; the cases that
expect the kernel to refuse a network or module change are never tried as root,
`scripts/tests/hostcaps.py`). It is safe only because the container is thrown away:
do not run `make check` as root on a developer host (AGENTS.md §7). `make run-tests`
is not repeated as root because the QEMU suites already run as root inside the guest.
In `make run-tests`, a boot fails instead of falling back to TCG when KVM does not
start, and each suite keeps its own deadline (D-081); `grep qemu-timing:` over the job
log lists the accelerator and every margin. A manual run can choose TCG instead, which
is how x86_64 TCG times are measured for the deadline rule (sets D and F above came
from such runs): `gh workflow run ci.yml --ref BRANCH -f qemu_accel=tcg` (pushes and
pull requests always use KVM; the input changes only the `make run-tests` job).
Each job first copies the repository to a directory below its test user's home,
`/home/slop/slopinux` or `/root/slopinux`, owned by that user (D-088), and builds and
tests there, so SPAM's state and signing keys have trusted directory ancestors (the
runner's `/__w` workspace belongs to another uid). A real-CLI empty-state probe checks
this before the longer suites; numeric ownership and modes of the original workspace
ancestors and of the copy's ancestors remain in the setup log. Each job uploads that
copy's `build/reports/` and `build/logs/` as its artifact.

- A green run is evidence for the commit it ran on, like a local run, and STATUS.md may
  cite it by its run URL. Read the reports for SKIP lines before claiming a test ran;
  a check skipped in one job may run in the other (`check-reports` and
  `check-root-reports` together cover both users).
- A red run is a failing test (AGENTS.md §5): find the cause, do not re-run until it
  passes. A failure that only happens in CI is still a failure; record it in STATUS.md
  if it is not fixed in the same PR.
- CI does not replace running the tests you touched before pushing (AGENTS.md §2); it
  catches what you did not run and the merged result.

## Quality gates

PR #99 prompt regressions in `tests/slopsh/test_slopsh.py` run in both shell
builds through `make check`, including CI's ordinary-user and isolated root jobs.
Expected privilege marks use the effective UID. Long directory and literal UTF-8
prompts on 20-, 80- and 240-column PTYs must leave editing space, keep all cursor
addresses within the real width, and support insertion and horizontal scrolling
with the correct executed argument. Tiny 1-, 11- and 12-column terminals are
also exercised. The long-prompt regression failed four cases before the fix.

| To reach state | Required evidence |
|---|---|
| COMPILED | Builds with `-Werror` and passes the ELF audit |
| UNIT-TESTED | Unit + error-path tests pass; static analysis has no open findings (or each is recorded in STATUS.md) |
| INTEGRATION-TESTED | Integration tests with its real neighbours pass in QEMU |
| SYSTEM-TESTED | Exercised in a booted image by the system test suite |
| STABLE | SYSTEM-TESTED, fuzzed if it parses external input, no open known issues, unchanged through at least one later stage |

A failing test is never deleted or weakened to pass a gate. If a test is wrong, fix it in its
own commit explaining why.

### Development network regression

`make run-network-test` uses a fake QEMU to check that both `make run` and its
`run-slopsh` alias pass the requested image and `-nic user,model=virtio-net-pci`,
without port forwarding. It is part of `make check`, requires no kernel modules,
and failed on the previous runner/image wiring.
`console-image-test` selects the plain shell archive explicitly so this host check
still needs no kernel module tree or real guest.

`make run-test-slopsh`, part of `make run-tests`, boots the actual development
network image and checks `slopnet check` and a gateway echo at the interactive
prompt before the shell acceptance session. It needs no internet.
`make run-test-slopsh RUN_INTERNET_TEST=1` additionally checks live DNS, ICMP echo
and TCP port 443 at `www.kernel.org`. The live test is opt-in because it depends
on host internet access, ping socket permissions and the remote service.

### Rust minimum version

`make rust-version-test` (part of `make check`) drives the real environment check
with scratch Rust/Clippy executables and rlib files. It checks acceptance of stable
Rust 1.96.0 and newer, numeric version ordering (including 1.100.0), rejection of
older, malformed and prerelease versions, and rejection of mismatched Clippy.
The real compiler, its rlibs and the resulting binaries still pass the ordinary
build, Clippy, dependency audit and reproducibility checks (D-099).

### Kernel selection and network drivers (PR #113, D-100)

`make kernel-module-test`, part of `make check`, builds and extracts the real
network-enabled development archive with synthetic kernel headers and ELF module
fixtures under `build/`. It checks switching A → older B → A, keeping an unchanged
archive unchanged, changing a kernel symlink target, fully built-in drivers (even
without modules.dep), mixed built-in/modular drivers, modular PCI transport and
its dependencies, missing drivers and dependency cycles. Obsolete staged modules
must disappear when switching to a built-in configuration. Replacing selected
direct/transitive modules or editing modules.dep/modules.builtin within the same
release, even with preserved mtimes, must refresh the archive. No synthetic module
is loaded on the host or booted in a guest, and the test needs no installed kernel
or module tree. Actual boot/network behavior still runs in the standard QEMU suites.
