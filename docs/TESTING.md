# Testing

Principle: nothing is assumed to work. A component state (AGENTS.md §5) only moves forward
when the tests for that state have actually been run and passed, and the result is recorded
in `docs/STATUS.md`. Test results are never invented, edited or summarised more favourably
than the real output.

The D-102 security regressions include an expired account with a correct password
in both console-login suites. `sloplog-test` also verifies that hostile controls,
literal backslashes, UTF-8 bytes and embedded newlines remain intact in the stored
record but are escaped/indented in the client output. Its two rendering assertions
fail against the original client. D-188 adds the permanent console-session
compatibility test to `login-console-test.py`: in alice's session it starts a
same-session background job and a detached `setsid` descendant that ignore SIGHUP
and keep their inherited descriptors plus an extra `/dev/tty` descriptor; after
normal logout and after SIGKILL of a replacement session leader it checks from the
new session that the old descriptors are revoked (EOF/EIO), unprivileged console
reopens are refused, the new session has a working controlling terminal and PID 1
still logs on the console after the new getty's `vhangup`. The test passes with
both the patched and pre-D-102 supervisor on kernel 7.3.7-zen1-1-zen, so it is
compatibility/defense-in-depth evidence, not a failed-before/passed-after exploit
regression. `slopinit/supervise.c` documents the same qualification in the
`vhangup` comment; D-188 reviews initial-open, reopen and fallback failure paths.

The D-103 QEMU regressions check `/run` ownership/mode, statfs capacity against
10% of the guest's MemTotal, and an EACCES result from an unprivileged service's
exclusive file creation attempt. The mode test is already on main; the new cap is checked separately. Capacity is checked without allocating enough data to fill the guest.

## Test categories

| Category | What | Where it runs | Required from |
|---|---|---|---|
| **ELF / dependency audit** | Every runtime binary checked per ARCHITECTURE.md §4.1 | Host, part of `make` | Stage 0 |
| **Unit** | Single functions / modules (e.g. each sloplibc function, the shell parser) | Host (if harmless, AGENTS.md §7) and QEMU | Stage 1 |
| **Error-path** | Every failure branch reachable from input: bad args, missing files, `ENOMEM`, `EINTR`, short reads/writes, syscall failures | Host and QEMU | Stage 2 |
| **Integration** | Components together (slopsh running slopbox, slopinit starting services, SPAM + slopcrypto) | QEMU | Stage 3 |
| **System / boot** | Full image boots in QEMU, scripted session over serial console, checks output and exit status | QEMU | Stage 1 |
| **Regression** | One test per fixed bug, failing before the fix | Wherever the bug was | Always |
| **Static analysis** | Compiler warnings as errors; plus `-fanalyzer`, `clang --analyze`, `cppcheck` — whichever are available (see DEPENDENCIES.md) | Host | Stage 2 |
| **Memory safety** | Bounds/overflow tests; UBSan/ASan-style builds where possible without host runtimes (e.g. `-fsanitize=undefined -fsanitize-trap`), sloplibc malloc debug mode (canaries, poisoning) | Host and QEMU | Stage 2 |
| **Fuzz** | Parsers of external input: printf formats, TZif zone files (in `libc-test` since Stage 2), user/group/shadow database, shell parser, config parser, journal records, `.slpkg` archives, network replies (netlink, DNS, DHCP since Stage 9), X.509 certificates, trust-anchor files and host names (Stage 8 #13) | Host, as build-time harness, or inside the test suite | Stage 5 (shell), Stage 6 (identity/config/journal), Stage 8 (packages), Stage 9 (network) |
| **Crypto vectors** | Official test vectors (NIST, RFC) for every algorithm | Host and QEMU | Stage 6 (login KDF), Stage 8 (package signatures) |

Fuzzing and sanitizer harnesses are build-time tools and may use existing software; they must
never end up in a runtime image, and the ELF audit enforces that.

## Running tests

- `make slopboot-pin-test` (in `stage10-test` and `check`) uses local Git
  repositories to exercise the Make target with the pinned loader, a loader
  one commit behind, missing metadata and explicit override cases. It needs
  neither the real submodule nor firmware tools.
- Stage 10 media require `git submodule update --init -- slopboot`. `make slopboot`
  builds and audits the EFI image; `make -C slopboot firmware-test` exercises
  eight failure paths in OVMF. `run-test-live` checks the SlopBoot title,
  automatic start and USB keyboard selection of verbose mode against
  `/proc/cmdline`. `run-test-stage10` checks SlopBoot output on every
  installer and installed-disk boot.

- `make run-test-live` boots the Live ISO six times through OVMF. Optical
  boots cover the timeout and `G`; a 1 GiB USB stick with xHCI keyboard
  and PS/2 disabled covers `T`, `V` and `G` with and without a USB mouse.
  `T` must start loading within four seconds of the countdown. Graphical
  cases check terminal pixels, run `id -u` inside the PTY, exit with Esc
  (optical) or F2 (USB) and check the result (65534) from tty1. Without a
  mouse, tty1 must return automatically with the missing-mouse diagnostic
  in `/run/live-desktop-started/error`. The test retries manually and
  hotplugs a USB mouse one second after launching Slopgfx. QMP
  sends commands to tty1, captures the screen and checks the response
  via serial redirection. Each boot samples `/proc/mounts` between serial
  markers, requires one root of type rootfs, ramfs or tmpfs and rejects
  every `/dev/` source. After poweroff, SHA-256 must match the pre-boot
  value for the ext4 sentinel and, on USB, the entire writable stick.
  This snapshot cannot detect earlier transient read-only mounts.
  Default `TIMEOUT`: 180 s.

- `make stage10-test` (in `check`) audits the installer and first-boot ELF
  binaries and checks the partition table, staged file modes under different
  source and builder umasks, and slopbox links against the Stage 6 list.
  It also replays Live mount tables and tests detection of a USB tail write.
  `make run-test-stage10` is a
  separate media gate requiring the optional UEFI tools (D-228). It boots
  OVMF without `-kernel`, rejects wrong-sized and nonempty disks, cancels
  an install, installs to a blank disk and compares every byte with the
  generated image. QMP measures reads on the target alone from the confirmation
  prompt to guest poweroff, excluding the initial blank scan. At least 321 MiB
  must reach virtio. Three disk-only boots check resuming provisioning after
  mismatched passwords, both logins and a persistent marker. `TIMEOUT`
  bounds each boot (default 180 s).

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
  record drop count and per-service loss attribution), `slopinit-initramfs-test`
  (entries, modes, symlinks,
  `/dev/console`), `mkcpio-test` (the newc writer) and `initramfs-deps-test` (a `make -n`
  against an empty build directory proves every `$(BIN)` initramfs rule builds each
  binary `make-slopinit-initramfs.sh` packs; `gfx-initramfs` once missed `getty`,
  `login` and `passwd`), and `object-deps-test` (make's database and a dry run prove the
  Makefile reads the `.d` file of every C and assembly object, so a header change
  rebuilds it; 11 objects were once missing). Stage 6 #5b extends
  `sloplog-test` with a second ingest writer that must not displace PID 1's connection. Stage 4 adds `slopbox-test`
  (host success, usage and I/O-error checks, including immediate and deferred
  stdout failures against `/dev/full` with exactly one diagnostic), `slopbox-guard-test`
  (rm path guard, kept as a unit test so a regression cannot delete the host root),
  `slopbox-ps-race-test` (a process that exits between opening and reading
  `/proc/PID/stat` is skipped; the race is created deterministically with its own child),
  `slopbox-find-race-test` (a victim tree with long-named directories is renamed away and
  linked to a protected tree after find starts; find must not print the protected-only
  name; issue #134) and
  the QEMU slopbox checks inside `run-test-slopinit`, including a real tmpfs
  `mount`/`umount` pair and `dmesg`. `run-test-slopinit` also checks that `sloplog -f`
  follows a new service record and kills `sloplogd` mid-run: before PID 1 restarts the
  daemon (the test logger unit has `restart_delay = 2`), the `outage` oneshot writes a
  record and 80 KiB that overflows PID 1's 64 KiB forwarding queue; after the automatic
  restart the selftest requires the queued record and the dropped-bytes note in the
  restarted journal and a new daemon pid (#163).
  `run-test-slopinit-nolog` boots an image without the
  `sloplogd` binary: a `logger` unit retries the missing binary, a `console = no`
  oneshot exceeds its share of PID 1's 64 KiB journal queue. `sloplog-test`
  sends a uid-1000 flood before and after 80 quiet root records through the
  forwarder, requiring all 80 in the journal and a loss note naming the noisy
  service in either order. The flood fixture limits each pressure flush to
  one byte during enqueue, then restores normal sends. `logfwd-test` checks
  both orders with a fast reader too. `sloplog-test` also sends a single service's >16 KiB burst
  through `supervise_read` (200 lines) and `supervise_close_output` (400 lines)
  with a live daemon, requiring every line and no loss note. `logfwd-test` also
  checks one bounded connection attempt for an offline burst and one retry on an
  explicit flush; `run-test-slopinit` checks that the restarted daemon receives the
  named loss note (`outage=`). The no-logger
  selftest checks that PID 1
  keeps serving the control socket and supervising, and that `sloplog` exits 1 with
  "cannot connect". `libc-test-fs` covers the `statfs`/`fstatfs`/`klogctl` wrappers.
  D-159: `libc-test-time.c` starts a worker between tokenizer calls and checks
  the creator's UTC, local calendar and abbreviation after a zone reload. With
  fixed TZ, both threads check winter and summer round trips while one reloads
  the same TZif file 64 times. Environment writes happen before worker start.
  `make thread-fault-test` (part of `libc-test-run`, host only) exercises a
  FIFO zone path under a timeout, injects a clone failure followed by a TLS
  unmap failure, and inspects shadow bytes immediately before free on growth,
  replacement, short read followed by error and worker exit. The wrappers
  are linked only into this audited test executable.
  D-160: `libc-test-env.c` keeps a shared lookup across removal, replacement,
  worker exit and (in QEMU) fork. `libc-test-time.c` changes only TZDIR to
  check cache invalidation. The Rust worker writes alternating values while
  the parent validates complete C strings through the FFI.
  D-162: two threads emit 2048 ordered `fprintf` records while flushing all
  streams and opening/closing another file. A FIFO reader stays blocked
  across flush-all and (in KVM) fork. The child checks the error indicator,
  clears it and closes its stream; the parent reader still receives its byte.
  Run these before deliberate heap exhaustion so worker stacks can be mapped.
  D-165/166: check interrupted and restarted blocking reads, alternate-stack
  sender/mask delivery and (in QEMU) a worker guard fault's exact address.
  Exercise short scatter reads, an RLIMIT_FSIZE short vector write, offsets
  over 4 GiB, unchanged cursor, symlink loops, re-exec via PATH with a pipe
  and status 37, numeric and passive lookups, and guest-only `/etc/hosts`.
  `scripts/tests/libc-test.sh` runs each case
  in a fresh directory under `build/` (the file and stdio tests create files there),
  feeds a fixed stdin, compares stdout byte for byte, checks that stderr is unbuffered and
  kills a hung run at its build's limit (D-191): 60 s for the default and UBSan builds,
  360 s for `libc-test-debug` and 870 s for `libc-test-ubsan-debug`, derived by D-081's
  rule from the slow D-070 host's measured times (default 1-3 s, UBSan 1-2 s, debug
  79-86 s, UBSan-debug 213-216 s). `RUN_TIMEOUT=N` (command line or environment)
  overrides every run; the script logs each build's limit. `slopcc-libc-test` runs the
  same script on the slopcc build (D-145) with limits by the same rule:

  | Build | Tag | Slowest run on the D-070 host | Limit per run |
  |---|---|---|---|
  | `libc-test` | `normal` | 3 s | 60 s |
  | `libc-test-debug` | `debug` | 86 s | 360 s |
  | `libc-test-ubsan` | `ubsan` | 2 s | 60 s |
  | `libc-test-ubsan-debug` | `ubsan-debug` | 216 s | 870 s |
  | slopcc's `libc-test` | `slopcc` | 29.3 s | 120 s |
  | slopcc's `libc-test-debug` | `slopcc-debug` | 666.7 s | 2,670 s |
  | slopcc's `libc-test-ubsan` (D-150) | `slopcc-ubsan` | 23.5 s | 120 s |
  | slopcc's `libc-test-ubsan-debug` (D-150) | `slopcc-ubsan-debug` | 488.7 s | 1,980 s |

  `libc-test-ubsan-slopcc` and `slopcc-ubsan-libc` pass the last two tags; the latter also
  bounds each whole run of the script, on GCC's and slopcc's UBSan builds, by 5,190 s (1,292
  s measured there).

  `make libc-test-limits` (`scripts/tests/libc-test-limits.sh`, part of `make check`) pins
  the table: with a stand-in for `timeout` that only records its limit, every run of every
  tag must get the tag's limit, with `RUN_TIMEOUT=77` 77 s, the log must name it, and
  `RUN_TIMEOUT` values that are not positive integers must be refused.
  `make libc-test-parallel` runs two real suites in the same build directory.
  FIFOs hold the second between the two writes of its expected output while
  the first compares its own file. The stdin paths must differ too. The first
  suite uses a repository-relative binary path to cover relative `BUILD`
  overrides when the runner enters a scratch directory.
  `libc-test.sh` also runs host-only modes for `exit`/`atexit` and
  `abort` (normal, blocked and ignored SIGABRT), with core dumps disabled. Inside
  `libc-test`, the tests that exhaust the heap run last (D-016).
- `make malloc-test-run` (`scripts/tests/malloc-test.sh`, D-121) tests the allocator's
  cost and correctness by counting work, never by timing it. `malloc.c` (the allocator;
  until 2026-12-07 `stdlib.c`) is compiled a fifth way, with `-DSLOP_MALLOC_TEST=1`, for
  each of the four library variants and linked ahead of that library into
  `malloc-test`, `malloc-test-debug`, `malloc-test-ubsan`, `malloc-test-ubsan-debug`
  (sources `tests/sloplibc/malloc-test.c` and `malloc-test-probe.c`) and the Rust
  `malloc-scale-rust`. That build counts every block header, list entry and
  class-bitmap word the allocator examines (`slop_malloc_test_visits`), the most any
  single outermost call examined (`slop_malloc_test_call_max`; a `realloc` that calls
  `malloc` and `free` inside counts once), and every freed byte the debug build
  re-checks; it can refuse `brk(2)` above a set heap size and has a checker that walks
  the whole heap and every free list (boundary tags, no adjacent free blocks in the
  default build, each free block on exactly one list of its class, links both ways, the
  class bitmap). The script first checks with `nm` that none of the four libraries
  contains these symbols. Then:
  - a per-call maximum: in the default build no single call may examine more than 64
    (D-121's bound is 24 for `malloc`, 59 for `realloc`). Every workload checks it after
    every one of its calls and stops at the first call over it; the Rust test and the
    default and UBSan differential traces report their maximum and the script checks
    it;
  - seven workloads (`fifo`, `lifo`, `random`: small blocks freed in order, reverse and
    shuffled; `vector`: SPAM's metadata pattern, a realloc-doubled vector with strings,
    records and temporary lines; `steady`: 1,024 live blocks of mixed sizes replaced at
    random; `frag`: every second block freed, then larger requests; `large`: 1–4 MiB
    blocks among small ones) at 4,000 and 64,000, with total visits growing at most 1.5
    times as fast as calls; four adversarial workloads at 1,000, 4,000 and 16,000
    (`scan`: the PR #128 review's sequence that made one call scan a whole class;
    `straddle` and `creep`: bounded live sets aimed at the rule that passes over deeper
    own-class blocks; `ladder`: one block grown by 16 bytes per `realloc` between
    short-lived blocks). The heap must stay within 5/4 (`steady`), 3/2 (the other six)
    or 2 times (adversarial) of D-013's on the same trace (reference sizes in the
    script), and for `straddle` and `creep` within D-121's bounded-live-set limit;
  - `malloc-scale-rust` builds 1,024, 2,048, 16,384 and 131,072 package-metadata-like
    entries through Rust's global allocator: at most 128 visits per entry, growing at
    most 1.5 times as fast as the entries, and the per-call maximum;
  - probes in the default and UBSan builds, each with its own 20 s limit and no core
    file: an invalid free, a double free and `calloc` shapes (`calloc(n, m)`, the
    overflow boundary on both sides, a recycled block with non-zero link bytes) must
    stay silent; `realloc` of a pointer that is not a block must fail with EINVAL;
    `realloc` of a freed block, overwrites of a size, a previous size or a list link,
    forged sizes that keep the magic (taken by an exact fit or a near-exact fit without
    a split: `nosplit-exact`, `nosplit-near`; merged by `realloc`; reaching the end of
    the arena; on the last block before the heap grows) must end in
    `sloplibc: heap corruption detected` with status 134, sizes just past the arena with
    "block header overwritten" and boundary-tag disagreements with "boundary tags do not
    match". Characterisation probes record outcomes without a fixed expectation:
    overflows of 1, 8, 16, 17 and 32 bytes of zeros or 'A's into a live or a free block
    and writes after free over the links must end in 0 or 134; the consistent forger
    (`forge-large`) and the forger who knows heap addresses (`uaf-forge`) may obtain an
    overlapping block, but only inside the arena (never exit 7), D-121's residual;
  - `malloc-test tail unlimited|pinned` in all four builds (the PR #128 review's free
    last block): the heap ends in a free block of 1,264 bytes, eight free blocks of
    1,024 bytes of the same class come before it on that class's list and no larger
    free block exists; a request for 1,104 bytes must get the last block without
    growing the heap, with the break unrestricted and with it pinned at the heap end,
    and in the default and UBSan builds that call must stay within the per-call maximum;
  - every workload once in the UBSan build and, except `scan`, in both debug builds
    (contents and consistency; the debug builds never merge free blocks and re-check
    every freed byte per call, so they have no per-call limit);
  - differential traces of `malloc`/`calloc(n, m)`/`posix_memalign`/`realloc`/`free`
    (sizes 1 byte to 4 MiB, alignments 8 to 4096 mixed with sizes, up to 256 live
    blocks, with and without an 8 MiB heap limit) against a model of every live block:
    alignment, inside the arena, no overlap, contents kept across `realloc` and
    untouched by a failed one, `calloc` zeroed, `malloc(0)`, `realloc(NULL, n)`,
    `realloc(p, 0)`, `posix_memalign` failure leaving `errno` and the output unchanged
    and returning ENOMEM, ENOMEM only when no free block that must fit exists (any
    block of a class above the request's, or of its own class when all of that class
    fits: D-121 lets a fitting own-class block beyond the 8 probes be passed over) and
    the heap cannot grow by the request plus one header and one page, and the heap
    checker every 512 calls. About 1.08 million calls in the default build, 360,000 in
    its UBSan build and 72,000 in each debug build.
- `make malloc-debug-run` also writes to the first and to the last byte of a freed
  payload (`uaf-first`, `uaf-last`); each must be detected at the next call.
- Stage 6 adds `tests/sloplibc/libc-test-userdb.c` (the `/etc/passwd`, `/etc/group` and
  `/etc/shadow` parsers on files under `build/`, never the host's `/etc`) and
  `libc-test-identity.c` (the identity, supplementary-group and terminal helpers).
  A lookup that finds nothing must leave `errno` unchanged (0 and a preset `EBADF`)
  in all five lookups, and a missing file must be `ENOENT` (D-075).
  D-161 checks that a second reader leaves all three creator records, the group
  member list and the diagnostic intact. The unprivileged trust-switch case
  checks enforcement in a worker. Under the 32 MiB host limit, 40 sequential
  workers per database each load a 1 MiB malformed passwd, group and shadow file
  to exercise cleanup of all three thread-local buffers on failure (#237).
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
  supplementary groups makes the checked group-list lookup fail with `E2BIG`, failing
  only that unit before `exec` (D-050). Stage 6 #5b adds the console-login image and suite, the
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
  `slopinit-test-run` (208 checks on 2026-12-17) parses `type = notify` and
  `ready_timeout` (default, explicit, duplicate, wrong-type and invalid values), checks
  `console = interactive` on notify, parses the display workstream's `tty` key
  (`tty1`/`tty63`/`ttyS0` valid; `tty0`, `tty64`, `ttyS4`, `ttyS00`, empty, duplicate
  and `tty` without `console = interactive` rejected; a changed tty is a definition
  change; two enabled interactive units with the same explicit tty are rejected while
  a disabled duplicate or two different ttys are allowed, D-124), compares definitions
  field by field (including user/group names, uid/gid, home, shell and supplementary
  groups), and checks the reload group-snapshot reconciliation: a running unit with a
  valid list keeps it when the new lookup fails for a reason other than `E2BIG` (the
  named pass is restricted to that unit, the callback receives the `FILE:LINE` reason,
  and both full and named plans are unchanged), while `E2BIG`, a changed user or gid
  and a stopped unit keep the failure and still plan a restart. The guest changes only
  a membership, verifies the replacement's `Groups:` after exec, reorders the group
  lines and checks the pid and sorted groups are kept, and writes a malformed unrelated
  group line to check a no-group unit keeps its pid and group list, logs the reason,
  and restarts with the kept snapshot after repair. The host also exercises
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
  rejects disabled and unknown names; identity reload changes restart a running unit
  with the resolved uid/gid/home/shell and supplementary groups while reordering the
  group lines leaves it unchanged, and a malformed unrelated group line keeps a running
  unit's pid and logs the lookup reason;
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
  selftest FAIL must fail the run. `UNEXPECTED_PATTERN` (a fixed string) must make a
  fake log fail even when its banner and poweroff are valid, while the other fake
  runs record zero unexpected lines (used by the slopinit suites to reject any
  `slopinit: umount ` shutdown failure, #161). A fake `qemu-system-x86_64` that records its
  arguments checks the accelerator choice with `QEMU_KVM_DEVICE` pointed at stand-ins
  (`/dev/null` as a usable device; a missing path, a regular file and, where the host
  has one, a character device without access as unusable): `-accel kvm` or
  `-accel tcg` as expected, `QEMU_ACCEL=tcg|kvm` forcing, a refused `QEMU_ACCEL=kvm`
  without a usable device and a refused unknown value (QEMU not started), the choice
  in the report and in run mode's output, no `-cpu`, and otherwise identical QEMU
  arguments for both accelerators (D-081). Since #280, `QEMU_SMP=N` passes
  `-smp N` and records `smp: N` in the report; zero and non-numeric values are
  refused before QEMU starts, and the libc and Rust make targets set `QEMU_SMP=2`.
  The fake QEMU also answers the KVM start
  probe (`-machine none -accel kvm`): it must run exactly once when KVM is a candidate
  and never otherwise, and a usable device whose probe fails must give `-accel tcg`
  with QEMU's error in the report and run-mode line, or a refusal under
  `QEMU_ACCEL=kvm`. The case with a character device the user cannot read and write
  is skipped where no such device exists, and always as root (`SKIP: … (running as
  root)`), because root's access checks succeed on every device.
- `make console-image-test` (part of `make check`, no boot) — runs `run-test-login`,
  `run-test-login-ubsan`, `run-test-login-termios`, `run-test-slopsh`, `run-test-vga`
  and `run-test-vga-shell` through their real make
  targets and harnesses with a fake `qemu-system-x86_64` that records its arguments:
  QEMU must get each suite's own image as `-initrd` (the UBSan login suite the UBSan
  image, which must differ from the normal one; the termios suite the login-survivor
  image; the VGA suites the dual-console and the VGA shell image),
  and each report must record that image as booted and pass the harness's own
  booted-image check. Added after the PR #101 review found
  that `run-test-login-ubsan` had always booted the normal image; it fails against the
  previous wiring (D-081).
  Three more cases run the login, slopsh and VGA suites together under
  `make -j3 -Otarget` with a fake QEMU that stays alive: each harness must see the
  console while QEMU runs (D-189).
- `make run-test` — boots the image in QEMU and runs the system tests over serial. Every
  QEMU report records the kernel path and the version read from its header.
- `make run-test-libc` — boots `libc-test` as `/init` and runs the libc unit/error tests
  inside QEMU with `QEMU_SMP=2`, so the thread, fork and clone stress tests run on
  two CPUs.
- `make run-test-libc-ubsan` — the same inside QEMU for the UBSan trap build, also
  with `QEMU_SMP=2`.
- `make run-test-libc-slopcc`, `make run-test-libc-slopcc-debug` (Stage 8 #14i, D-145)
  — the same inside QEMU for the libc-test built by slopcc, slopas, sloparc and slopld
  (`make slopcc-libc`), default and debug allocator, also with `QEMU_SMP=2`.
- `make run-test-slopcc`, `make run-test-slopinit-slopcc`, `make run-test-login-slopcc`,
  `make run-test-slopnet-slopcc`, `make run-test-stage6-system-slopcc` (part of `make
  run-tests`; Stage 8 #14j, D-149) — `run-test`, `run-test-slopinit`, `run-test-login`,
  `run-test-slopnet` and `run-test-stage6-system` on images made by the same scripts from
  the slopcc-built programs in `build/slop/bin`. They run after
  every default-build suite of `make run-tests` (D-149 choice 11), so a slopcc failure
  cannot hide a GCC result.
- `make run-test-libc-ubsan-slopcc`, `make run-test-slopinit-ubsan-slopcc`,
  `make run-test-login-ubsan-slopcc`, `make run-test-stage6-system-ubsan-slopcc` (part
  of `make run-tests`; Stage 8 #14k, D-150 choice 17) — the GCC
  build's UBSan QEMU suites, with deadlines of their own ("QEMU accelerator and deadlines"
  below), on images made by the same scripts
  from the slopcc build's UBSan programs (`build/slop-bin-ubsan/`).
- `make run-test-slopcc-package` (part of `make run-tests`, its last suite; Stage 8 #14n,
  D-219, docs/slopcc/README.md §20) — `spam-build-selftest` as PID 1, on an image that
  holds what `make slopcc-packages` made. As uid 1000, with the real sandbox and a local
  test repository: `spam build` builds slopcc from source with the starting package, the
  result is published, and a second recipe builds `slophello` with it, which is installed
  and run. Every entry of both packages must be the ordinary build's, byte for byte, and
  a changed byte in each of the six required files must be found. The published starting
  tools end with one zero byte more than stage 2's, so a recipe that copies them fails;
  one that does is built too and must be told apart. 49 checks. It has no
  default-build twin (`NO_TWIN` in `run-test-images-test.py`).
- `make slopcc-packages-test` (part of `make check`; issue #402,
  `tests/slopcc/slopcc_packages_test.py`) — builds a synthetic prepared tree with
  `scripts/make-slopcc-packages.py`, requires `--verify` to accept it, plants 12 defects
  (missing and changed payloads/headers/recipes, an unexpected path, wrong
  executable/data/directory modes, missing or tampered `SHA256SUMS` entries and a
  missing `SHA256SUMS`), requires verification to fail naming the path and to pass after
  restoration, and runs `make slopcc-packages` on synthetic trees with the stamp rule
  suppressed for missing and changed payloads, an unexpected path and a wrong mode. 34
  checks.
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
- `make slopsh-ubsan` — build and audit slopsh and its fault-injection variant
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
  text explains exit status 143. It also checks that a successful `slopuser passwd`
  resets the target's `/etc/.slopuser.attempts` record and that malformed attempt
  state refuses the change untouched (D-194). A refused shadow edit and
  SIGKILL at `staged:shadow` must preserve both shadow and the attempt file.
  Report in
  `build/reports/slopuser-*.txt` (#3).
- `make slopuser-auth-test-run` (part of `make check`) — the D-045 hash format against
  fixed PBKDF2 vectors, malformed iteration/salt/digest fields, the `!`/`*` lock
  convention, a hash round trip with a maximum-length password and the CR/LF/over-long
  line reader; the output buffers wiped after failed reads and hashes, and an `objdump`
  check that every function holding a password or derived key in `login`, `passwd`,
  `slopuser`, `slopgfx` and their UBSan builds still calls `slop_wipe` (D-082).
  It checks `login_verify` in both login paths, `main` on console read failure
  and both wipes in the graphical `prompt`. The suite also checks
  `scripts/check-no-test-hooks.sh` on the six regular and UBSan account tools, passing
  on them and failing on `slopuser-test`, `passwd-test` and their UBSan builds (D-083).
  The shared attempt-policy section (D-194) covers the cooldown
  schedule, failed/parallel pending-lock serialization with fork and poll, success
  reset, the 15-minute expiry boundary, future-timestamp liveness, stale temporary
  cleanup and malformed/mode/symlink/hard-link/oversize/lock tampering.
  The check itself is tested on small crafted files: clean (status 0), with hooks (1),
  missing or unreadable (2), names that start with `-` and contain a space, and a file
  named exactly `-` (with hooks: 1; clean while standard input carries hooks: 0); and
  it must fail closed with status 2, never printing "no test-only hooks", when `grep`,
  `sort` or `tr` is missing from `PATH` or exits with status 2 (twelve cases). The
  unreadable case is skipped, with a SKIP line counted in the report, only when
  `chmod 000` leaves the file readable (root, or a filesystem that does not enforce
  modes such as the Docker Desktop bind mount).
  Report in `build/reports/slopuser-auth-*.txt` (#5b).
- `make passwd-test-run` (part of `make check`) — `passwd` on a scratch `/etc`: the
  shadow aging boundary (#440) uses `SLOPUSER_TEST_AGING_DAY` in `passwd-test`
  only. The same entry must be refused unchanged on its inactivity deadline
  (day 20001) and renew successfully on day 20000, moving the deadline by one
  day. Checks and writes use this clock; attempt policy and delays do not.
  The suite also covers the
  production binary's setuid refusal, wrong and correct old passwords, old-password
  revocation after a change, cross-user refusal, root changing another account, a
  locked account, symlinked/hard-linked/writable/unreadable/corrupt shadow files, mode
  0600 and no temporary file, injected `setgroups`/`setgid`/`setuid` failures, and a
  change with stdout, stderr or both closed that must not write into the lock file
  (D-059), and a missing user or uid reported as "does not exist", not as an `errno`
  text (D-075); that no prompt holds the lock, the lock wait limit, the stored hash
  re-checked under the lock, another edit commits while a changed-hash or attempt-reset
  diagnostic is blocked on a full stderr pipe, the two-second delay after a wrong old password (measured
  against a right one), stale-temporary-file removal and SIGTERM deferral, and the
  test-only stops of scratch `passwd` at each transaction stage (issue #119, D-083): at
  the first prompt (no lock, another edit succeeds, SIGCONT completes, SIGKILL leaves
  the hash and no temp), at `SLOPUSER_TEST_STOP_AT=staged:shadow` (lock held, another
  change times out and writes nothing, the staged file is 0600 and holds no plaintext
  password, SIGKILL leaves the old hash and staged file for the next edit to remove,
  SIGCONT completes), and at `SLOPUSER_TEST_STOP_AT=renamed:shadow` (new hash active,
  no temp, another change times out, SIGKILL keeps the new hash, SIGCONT completes).
  D-194 checks ignored terminal signals while stopped just after charging,
  a root reset of another account after resume, and charge retention after
  SIGKILL following verification. Killing root `passwd` at `staged:shadow`
  must preserve both the old hash and the account's cooldown.
  Six parallel wrong attempts are bounded to
  one recorded failure after a seeded count of four. Only this burst freezes
  policy time (`SLOPUSER_TEST_ATTEMPT_TIME` in the passwd test build) and
  allows one `PASSWD_TEST_STEP_LIMIT` for the pending lock: a slopcc hash can
  outlast the 30 s cooldown. Real-time cases cover cooldown refusal of a correct
  password with unchanged state, the 30 s/60 s expiry boundaries, success reset,
  15-minute reset, root reset, and symlink/malformed/mode/hard-link/oversize/lock
  tampering with unchanged shadow and state. The shadow-ownership check needs a group
  other than the test user's primary one: a supplementary group, or root; without one
  the suite fails and says so, and `make check-env` (the first step of `make check`)
  already fails for such a user and says how to add a group. CI's test user has the
  supplementary group `slopextra` for this (D-083).
  Report in `build/reports/passwd-*.txt` (#5b).
- `make slopuser-test-ubsan-run` and `make passwd-test-ubsan-run` (part of
  `make check`) — the same scratch-root suites with the UBSan `slopuser-test`/`passwd-test`
  builds and the UBSan production `slopuser`/`passwd` refusal paths (D-056).
- `make slopbox-test-ubsan` (part of `make check`) — the slopbox host suite
  against `slopbox-ubsan`, invoked through a symlink named `slopbox` because the
  dispatcher uses `argv[0]`. Since D-198 it also covers the formats, options, binary
  data and write failures of `strings`, `xxd`, `hexdump`, `base64`, `tee`, `cut`,
  `seq` and `uniq`. Check that `xxd` preserves stdin through a hard link,
  offset-only records emit no padding, and `tee` copies all 32 KiB to both
  files after stdout loses its reader. Both builds copy 8 KiB under a 1 KiB file-size limit
  with SIGXFSZ ignored, checking that `cp -p` reports the write error, leaves
  no new destination and keeps an existing destination's inode (#435).
  `make run-test-slopbox-find-race` (part of `make run-tests`)
  boots `scripts/tests/slopbox-find-race-test.sh`'s initramfs with
  `slopbox-find-race-test` as PID 1 and `slopbox` at `/bin/slopbox`; it also runs the
  issue #134 swapped-directory race in the guest.
- `make slopfetch-test` (part of `make check`) — 47 host checks for the second
  test program: `--help`, `--version`, an unknown option, plain/color output, a
  pipe defaulting to no color, pseudo-terminal default color, `NO_COLOR=1`,
  empty `NO_COLOR`, `--no-logo`, the last color flag, every field label, the
  original logo, a known store count from `SLOPFETCH_SPAM_STORE` (three SHA-256
  names with 63/65-character, uppercase-hex and non-hex negatives), an absent
  store as `n/a`, `SLOPFETCH_OS_RELEASE` whitespace trimming and empty
  `PRETTY_NAME` fallback, non-ASCII bytes sanitized, bounded line lengths,
  control bytes from the environment sanitized and no escape byte in plain
  output. The binary is static and passes the ELF audit; the ad hoc live-repo
  QEMU install is recorded in STATUS.md and is not a committed suite.
- `make sloplog-test-ubsan` (part of `make check`) — the 58-check journal host suite
  against `sloplogd-ubsan` (`SLOPLOG_LOGD` in `scripts/tests/sloplog-test.py`) and
  the UBSan build of the rate-limiter unit test `ratelimit-test-ubsan`
  (`SLOPLOG_RATELIMIT_TEST`). `make sloplog-test` runs the regular `ratelimit-test`:
  more than 64 `/dev/log` uids, slot reclaim and LRU eviction with an explicit clock,
  because the unprivileged suite cannot send foreign `SCM_CREDENTIALS` (#69). Since
  D-147 it also starts the daemon with a nested journal directory that does not
  exist and checks `/var`/`/var/log`-style parents are created 0755 and the journal
  directory 0700 despite the daemon's `umask(077)`, and that a pre-existing 0700
  parent keeps its mode.
- `make login-initramfs-test` (part of `make check`) — checks the console-login
  archive's passwd/group/shadow entries, mode 0600 shadow, 4755 `passwd`, getty unit
  symlinks, the test home directory modes and owners (0700 under 0755 `/home`,
  `.profile` 0644 owned 0:0) and fixed metadata. Report in
  `build/reports/login-initramfs-*.txt` (#5b, issue #140).
- `make rust-test-run` (part of `make check`) — Stage 8 #1 (D-065): runs the Rust test
  program `rust-test` (sloplibc's Rust interface over the C sloplibc) on the host: its
  sixteen checks (Unix vector pipe and stream lookup, public pthread cleanup, concurrent environment, key destructor, initial-thread TLS, Rust worker, C/Rust ABI,
  guarded mapping, vector growth, formatting, boxes,
  64- and 4096-byte aligned allocation
  and growth, a failed `try_reserve`, `errno` from a failed write, 128-bit arithmetic),
  arguments as raw bytes, a panic, an arithmetic overflow and a failed allocation each
  ending with SIGABRT and one report line at the exact source position, exit 1 when
  standard output is closed, a usage error, and no host path (repository or Rust
  sysroot) inside the binary. Report in `build/reports/rust-test-*.txt`.
  The ABI check links `tests/sloplibc/rust-abi.c` only into this test program.
  `tests/rust/abi.rs` compares sizes, alignments, field offsets and memory
  constants with the C compiler's values, including `Sha256Ctx` (Rust allocates
  it and C slopcrypto writes into it, #229). Keep both lists in the same order;
  both `Pollfd` declarations are tested. This catches layout drift, not signedness
  or changes to function signatures.
  For D-154/D-155, `rust-test` accesses a C `_Thread_local` byte through both a
  pointer and a C read and exchanges `errno` in both directions. `libc-test`
  mixes a three-byte initializer aligned to 8192 with a zeroed array and rejects
  invalid startup metadata. A synthetic load-only header tests the no-TLS path.
  A child installs fresh TLS, checks the error slot starts at zero, provokes
  `EBADF` and checks the previous slot and `strerror` buffer in the same address
  space. The child then exits. This tests separate contexts, not concurrency.
  D-156 adds a real worker: `libc-test` synchronizes two live threads, checks
  distinct TIDs, stack bounds, initialized TLS, independent errors and callback
  results. It repeats start/join 64 times (160 under the host's 32 MiB address
  limit), tests exhaustion in a child, and only in QEMU faults a child process
  on the worker stack guard. `rust-test` runs a Rust callback that provokes
  `EBADF` and returns a token without changing the creator's errno.
  D-157: the creator and worker each start a `Vec`, rendezvous and grow it to
  4096 elements with different contents. `libc-test` checks 6144 increments
  under contention, three concurrent allocator users, aligned blocks, realloc
  contents and a cross-thread free. In QEMU it also forks during the allocation
  workload and allocates in the child.
  D-158: `libc-test` checks exhaustion, per-thread isolation, deletion and reuse
  across threads, clearing before destruction, visibility of a key without
  a destructor during other callbacks and the four-pass limit on
  re-registration. `rust-test` transfers a `Box` to a key and checks that its
  destructor runs once before join returns; the parent sees no binding.
  D-163/164: `rust-test` calls `pthread_create` and `pthread_join` directly,
  checks handle/attribute layouts and runs 64 workers whose registered TLS
  destructors drop Rust vectors before join. This exercises the ABI from
  `no_std`, not upstream `thread_local!`. In each libc guest, 65 batches of
  four joinable workers alternate return and explicit exit. Check TLS/key
  ordering, stale IDs, two competing joiners, fork isolation, failed creation,
  and 161 detached workers. The detached stress also runs under the 32 MiB
  host limit. Separate host modes verify 32 registrations from four workers,
  initial TLS before `atexit`, and termination after `pthread_exit` in main.
  Issue #280 adds the stress gaps: `tests/sloplibc/libc-test-fork.c` keeps heap,
  pthread-key and timezone workers using their APIs while the main thread
  alternates `fork()` and `slop_clone(0)` 32 times; every child uses the same
  APIs, and a child that hangs is killed after 20 s. The shared-heap test repeats
  its child with `slop_clone(0)`. The zone-worker test synchronizes a reload
  worker with the creator's conversions and yields periodically, so removing the
  zone lock fails on one CPU as well as several. The environment test links
  libc-test with `-Wl,--wrap=free` and watches the exact retired entry: a fork
  child must free another thread's retired entry, and the parent keeps it until
  that worker exits. The thread test compares both the VMA count and total mapped
  bytes from `/proc/self/maps` (mounting `/proc` as PID 1 in QEMU) before and
  after the reuse loop, and adds a failed-start child where `RLIMIT_NPROC=0`
  makes clone fail after the stack and TLS mappings exist; both mappings are gone
  and the handle is reusable. `libc-test` also checks a table of synthetic
  program headers for `slop_tls_prepare` rejection cases, the startup exit 127
  and stderr diagnostic on malformed metadata, the same under the limited
  address-space run, execvp (EACCES across later misses, ENOEXEC without a shell,
  empty PATH entries and the default `/bin:/usr/bin` PATH), and
  `pthread_getattr_np` returning EOPNOTSUPP for the initial thread.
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
- `make slopcc-test`, `make slopcc-diff`, `make slopcc-fuzz` (all part of `make check`;
  Stage 8 #14a, docs/slopcc/README.md §6) — the slopcc preprocessor. `slopcc-test` runs every
  `tests/slopcc/cases/*.c.in` and `*.S` (assembly source, D-214) through `slopcc -E` and its UBSan trap build
  `slopcc-ubsan` against exact expected output (`.out`), the standard's expected
  tokens (`.tok`, the C17 6.10.3.3/6.10.3.4/6.10.3.5/6.10.9 examples) or exact
  diagnostics with exit status 1 (`.err`), reads the output of every accepted case
  back (its `-E` output preprocessed again must give the same tokens), compares the lines
  of every accepted `*.S` case with `$(CC) -E -P`, checks that the
  `-E` output of the `trigraph-splice` and `trigraph-file-name` cases (the latter has every
  trigraph a line splice can leave in a `#line` file name and `__FILE__`) preprocessed again
  by slopcc and by `$(CC) -E` with the build's `CFLAGS` keeps every literal's value and the
  `#line` file names, and adds
  generated cases: usage errors (status 2), `-o`, phase 1-2 bytes (NUL, lone CR, CR
  LF, backslash-new-line and backslash at end of file), the limits (16 MiB file,
  `#include` depth 64, 4096 `#include`s, `#if` depth 256, 256 macro parameters,
  argument nesting 256, expression depth 256, runaway expansion against the 256 MiB
  arena, 20 errors; the expansion limit is tested in `slopcc-fuzz`, and the
  replacement-list overflow guard cannot be reached, docs/slopcc/README.md §4) and a FIFO and a
  directory as include files. docs/slopcc/README.md §6 maps every paragraph of C17 6.10 to its
  cases. `slopcc-diff` takes its runs from the real build: `make -n -B` (a dry run) of
  every ELF-audit stamp gives the compile command of every C and `.S` object of every audited
  binary; each source is preprocessed by `$(CC) -E` with that command's options and
  by `slopcc -E` with its `-I`/`-D`/`-U` options, and the token sequences must be
  equal (white space and line markers ignored); a `.S` file must also give the same object,
  byte for byte, after `slopcc -E -P` as without it. It fails if a C or `.S` source of a
  component is compiled by no audited binary (five listed exceptions), or if there are fewer
  runs than `MIN_RUNS`. `slopcc-fuzz` runs `slopcc-pp-fuzz` (UBSan traps, preprocessor
  in-process): interface checks (nesting limit of the push functions, the expansion
  limit with a 1 GiB arena), the sources unchanged without error, then 12,000
  generated inputs (token soup, splices that leave a trigraph in a literal, runaway
  expansions, deep nesting, mutated sources; half of the token soup is assembly source)
  under an 8 MiB arena. For each input it checks that `pp_write_text()` fails exactly
  when errors were reported, that every diagnostic is `FILE:LINE: error: ...` and
  their number equals the error count, a 30 s per-input budget, that the `-E` output
  reads back as the same tokens (all accepted token soup, every 4th accepted mutated
  source), that every 97th input gives the same result again, and for every 40th
  input that the real `slopcc` binary gives the same output, status and
  diagnostics. A crash is a UBSan trap; a hang fails by `timeout 600`. On the arm64 Mac
  of D-070 the slopcc suites run in the x86-64 `slopinux-dev:latest` dev container
  (Docker's emulation runs slopcc; all of them ran there on 2026-12-12) or in the test
  VM, with the same results. C files that
  are test data (cases, parser and code-generator inputs) are named `NAME.c.in`, never
  `NAME.c`: `make analyze` compiles every `*.c` as a program source, and `slopcc-test`
  fails on a `*.c` under `tests/slopcc/cases/`.
- `make slopcc-parse-test`, `make slopcc-parse`, `make slopcc-parse-fuzz` (all part of
  `make check`; Stage 8 #14b, docs/slopcc/README.md §5-§6) — the slopcc parser.
  `slopcc-parse-test` runs every `tests/slopcc/parse/*.c.in` through
  `slopcc --dump-tree` and `slopcc-ubsan` against the exact tree (`.tree`, status 0) or
  diagnostics (`.err`, status 1), every malformed translation unit of
  `tests/slopcc/parse/malformed.cases` against its exact diagnostics (status 1, no
  output), and generated cases: the parse mode's command line (a `.S` file is refused, D-214), `-o`, and every parser
  limit (nesting of expressions, statements, declarators, parameter lists,
  initializers and struct definitions; expression and type tree depth; parameters,
  arguments, members, enumerators; a translation unit over the 256 MiB arena); 38
  recursive constructs each 200,000 levels deep (one located "nested too deeply"
  error, no crash); `else if` chains, `case` labels and labels 100,000 long (accepted,
  flat in the tree); the tree-depth boundary (accepted at 1024, refused at 1025) for
  every kind of tree; 200,000-item `_Alignas` and attribute lists in linear time.
  Before any binary runs it reads the call graph of the parser's sources and fails if
  a cycle of calls does not pass through a counted nesting level (docs/slopcc/README.md §5,
  Limits).
  `slopcc-parse` parses every C source of every component and test program with the
  `-I`/`-D`/`-U` options of its real compile command (the runs of `slopcc-diff` without the
  assembly sources, plus the four C sources no audited binary compiles, with their own
  options); every run must exit 0 without diagnostics, no "not supported yet" diagnostic is
  allowed, and the run count has the floor `MIN_RUNS` + 4, less the assembly runs left out.
  GCC is the oracle for the declarations: the type slopcc read for every file-scope
  declaration and typedef and every member of a file-scope tagged struct or union is written
  back as C and checked with `_Static_assert(__builtin_types_compatible_p(__typeof__(NAME)
  *, CTYPE *))` on the preprocessed source, so qualifiers and array element types are
  compared too;
  anonymous structs are reached through their typedef or parent (at least
  `MIN_ORACLE` checks; every declaration the oracle cannot check is counted by class
  and printed). `slopcc-parse-fuzz` runs `slopcc-parse-fuzz` (UBSan traps,
  preprocessor and parser in-process): the C sources unchanged without error, then
  12,000 generated inputs (grammar-directed random programs, a quarter of them damaged;
  C token soup with deep nesting; mutated sources) under a 64 MiB arena, checking that
  `cc_parse()` fails exactly when errors were reported, an accepted input dumps, every
  diagnostic is `FILE:LINE: error: ...` and their number equals the error count, a
  30 s per-input budget, and that every 97th input gives the same tree and diagnostics
  again; a hang fails by `timeout 900`. A quarter of the inputs are well-formed
  standard C programs (typedef names hidden in inner blocks, every statement kind,
  labels, expressions) that slopcc must accept, parser and (from 14c) semantic
  analysis both; every fourth of them is saved and
  `tests/slopcc/fuzz_gcc_check.py` requires `gcc -std=c17 -pedantic-errors
  -fsyntax-only` to accept it too (at least 500), so a wrong acceptance is found.
- `make slopcc-sema-test`, `make slopcc-sema`, `make slopcc-sema-diff`, `make
  slopcc-sema-fuzz` (all part of `make check`; Stage 8 #14c, D-113, docs/slopcc/README.md §6
  and §9) — slopcc's semantic analysis. `slopcc-sema-test` runs every
  `tests/slopcc/sema/*.c.in` through `slopcc --dump-types` and `slopcc-ubsan` against the
  exact analysed tree (`.types`), every case of `sema/constraints.cases` against its exact
  diagnostics (status 1), and generated cases: command line (a `.S` file is refused), `-o`, the 1024-level
  aggregate nesting limit, size overflows, and every input-controlled sequence the
  analysis walks with 200,000 items (cases, case and label runs, `else if` arms,
  labels and gotos, typedef chains, redeclarations, statements, tentative definitions,
  initializer elements; 50,000 overriding initializers in scattered order) or at the
  parser's lower limit (16,384 enumerators and members, 1024 parameters). `slopcc-sema` analyses every C source of every
  component and test program with its build's options (the `slopcc-diff` runs without
  those of `.S` files, plus the four C sources of `NOT_BUILT`), requiring no diagnostic and no node typed `<error>` or
  `<none>` in the dump (a listed exception would have to give exactly its listed
  diagnostics; there is none); GCC (`tests/slopcc/oracle.py`)
  checks on the preprocessed sources the layout of every file-scope struct and union
  (sizes, alignments, offsets, bit-field positions read from an object file with
  `objcopy`/`readelf`), every enumerator, every enum's compatible type, every
  file-scope declaration's type and the value of every `sizeof`, `_Alignof` and
  `offsetof` of a type name file scope can name (at least 5,400 checks), the same for
  the case files, and every program of
  `sema/wrong.cases` must be rejected by `gcc -std=c17 -pedantic-errors` and by slopcc on
  the given line, every program of `sema/valid.cases` (mostly regression cases of wrong
  rejections) accepted by both, and every program of `sema/gcc-differences.cases` (where
  slopcc differs from GCC by the owner's decisions of 2026-12-07, D-095 items 20-22)
  given slopcc's stated verdict and the opposite one by GCC. `slopcc-sema-diff` generates (fixed seed) 3,000
  expressions, 3,000 integer constant expressions, 600 structs and unions, 1,500
  combinations of function declarator forms (prototypes, `()`, old-style definitions,
  calls and function pointers) and 1,200 static objects of nested struct, union, array
  and bit-field types with initializers that override one another (designators into
  what braced lists, strings or scalars initialized, braced lists and strings over
  designated members, other union members, brace elision, positional items after
  array designators whose index expressions analyse compound literals nested up to 100
  levels). Each object's bytes,
  computed from slopcc's flattened initializer, must equal the bytes GCC puts in its
  object file. GCC must also agree on which lines are rejected
  (except the two named classes the owner decided against GCC, counted: a prototype
  pointer to a function defined without one, a `...` prototype after an old-style
  definition), on
  every type (`__builtin_types_compatible_p`), every constant value and every
  undefined evaluation (each compiled on its own and rejected by GCC with overflow and
  shift warnings as errors), and on every layout item that file scope can name; what it
  does not compare is counted in its output: values GCC gives a bit-field type of its
  own (docs/slopcc/README.md §9) and layout items of anonymous tags no file-scope name reaches.
  `slopcc-sema-fuzz` runs `slopcc-sema-fuzz` (UBSan traps; preprocessor, parser,
  analysis and dump in-process): the C sources unchanged without error, then 12,000
  generated inputs (two thirds type-directed random programs, every other one with a
  deliberately ill-typed choice in about one place in twelve; one third mutated sources)
  under a 64 MiB arena, with the checks of `slopcc-parse-fuzz`; a hang fails by
  `timeout 900`. Every fourth type-directed program is saved with slopcc's verdict, and
  `tests/slopcc/sema_fuzz_gcc_check.py` requires `gcc -std=c17 -pedantic-errors` to give
  the same verdict (at least 2,000 programs), except where slopcc is strict by the
  owner's decision (a bit-field of another integer type, an evaluated out-of-range
  floating conversion in a constant expression, a static initializer that 6.6 does not
  make constant but GCC folds), where the owner decided against GCC (D-095 items 20 and
  22) or GCC is stricter than C17 (an integer constant expression with an out-of-range
  conversion, or an undefined shift under a unary operator, in an operand that is not
  evaluated); those are counted by class in its
  output.
- `make slopcc-run-test`, `make slopcc-codegen-test`, `make slopcc-codegen-fuzz`, `make
  slopcc-codegen-sources` (all part of `make check`; Stage 8 #14d, D-140,
  docs/slopcc/README.md §10) — slopcc's code generator for integer and pointer code.
  `slopcc-run-test` builds every program of `tests/slopcc/run/` twice, by `slopcc -S`
  (slopcc-ubsan must give the same text) with GNU `as`, and by GCC with the project's
  CFLAGS, links both against sloplibc and passes both through the ELF audit; both must
  print exactly `NAME.out` and exit with the status its first line states. Every child runs
  with core-size limit 0, and a program that does not end in 120 s is reported as timed out,
  not with a status (`tests/slopcc/childrun.py`; a self-test, `test_run_selftest.py`, checks
  both). `abi.c.in`
  calls and is called by `abi.gcc.c.in`, always compiled by GCC: 1 to 12 arguments of
  every integer and pointer type, extension of narrow arguments and return values,
  callee-saved registers, and the stack alignment at calls, read directly by functions
  written in assembly (Rosetta 2 does not fault on a misaligned `movaps`). slopcc
  compiles with `RUNTEST_SLOPCC` defined, so a program can check a result where
  slopcc's documented behaviour differs from GCC's against each compiler's own rule.
  `slopcc-codegen-test` checks the IR dump cases (`tests/slopcc/codegen/ir-*.c.in`
  against the hand-checked `.ir`; their `-S` output must assemble), every refusal of
  `refused.cases` with its exact diagnostics (with `-S` and `--dump-ir`; a refusal
  creates no output file and leaves an existing one alone), the driver (default output
  name and directory, `-o`, `-o -`, the output equal to the input by any
  name, a `.S` file refused, unwritable output, a symbolic link, a write error part way through under
  `RLIMIT_FSIZE`), `-c` (D-145 choice 2: the object equal to slopas's of the `-S` output,
  the slopas of slopcc's own directory through a symbolic link, `PATH` and a relative name
  with another slopas in reach, a missing, not executable, failing, killed and silent
  slopas, each leaving an existing output as it was and no new file, `SIGCHLD` ignored, the
  refusals), the frame limit (found before anything reaches a pipe), the agent's
  observable choices of D-140 ("choices"), the assembly of thread-local and atomic objects (D-200) and deterministic output, on both builds. `slopcc-codegen-fuzz` generates 10,000 programs (seed 14,
  `FUZZ_PROGRAMS`, `FUZZ_SEED`, `FUZZ_JOBS`) free of undefined behaviour by construction,
  100 per translation unit, builds them with slopcc and slopcc-ubsan (same text) and
  with GCC `-O2`, and requires the same output. `slopcc-codegen-sources` compiles every
  run of the `slopcc-diff` set but the `.S` files, and the four C sources of `NOT_BUILT`,
  with `slopcc -S` and its real options: each must compile
  (same text from both builds, accepted by GNU `as`, and `slopcc -c` giving byte for byte
  the object slopas makes of it) or be refused with "not supported
  yet" only; the refusals are counted by reason. Since 14e (D-143, docs/slopcc/README.md
  §13) the run tests include `float`, `floatabi` (with `floatabi.gcc.c.in`: floating
  arguments and results in both directions), `floatinit` and `libcfloat` (sloplibc's
  `printf-float.c` and `difftime` compiled by slopcc in the slopcc build),
  `slopcc-codegen-test` the `ir-float` case and an assembly check of `%al` before calls
  without a prototype, and the fuzzer floating code, kept sound under Annex F: floating
  values reach the output only through a hash of their bits in which every NaN counts
  as one value (zeros keep their sign), a division by zero and an out-of-range
  conversion to an integer type are guarded against, `signbit` is asked only of
  values that are not NaNs, and GCC runs with `-frounding-math` (without it GCC 16.2.1
  turns `0.0 - x` and `0.0 + -x` into `-x`, which gives the wrong zero; D-143 choice 13;
  `float` checks these forms with the sign stated in the test). When slopcc and GCC `-O2` differ, the unit is
  built again by GCC `-O0` with the undefined-behaviour sanitizer trapping: if it agrees
  with slopcc in every line and every differing program is in the fuzzer's table of
  known GCC `-O2` disagreements (empty since 2026-12-19), the unit passes and they are
  printed; any other disagreement fails it (D-143 choice 12). A self-test (`tests/slopcc/codegen_fuzz_selftest.py`, run first)
  checks that rule with scripted results, and that a timed-out generated program fails
  its unit with the three-value result and a `FAIL` line naming the programs and seed
  (issue #383).
- `make slopcc-float-consts` (part of `make check`; Stage 8 #14e, D-143,
  docs/slopcc/README.md §13) — slopcc's exact floating constant expressions against
  GCC's. `tests/slopcc/float_consts.py` generates 100 translation units (`FLOAT_UNITS`,
  seed 14 or `FLOAT_SEED`) of static `float`, `double` and `long double` objects —
  halfway points between adjacent values written exactly in decimal and just beside
  them (in the first unit also halfway points padded past the 12,000 digits slopcc
  keeps), random decimal and hexadecimal constants of every range, constant expressions
  of every operator, conversion and floating builtin — compiles them with `slopcc -S` and
  GNU `as` and with `gcc -c`, and requires every object's bytes to be equal.
- `make slopcc-abi-matrix` and `make slopcc-libc-math` (both part of `make check`;
  Stage 8 #14f, D-144, docs/slopcc/README.md §14). `slopcc-abi-matrix`
  (`tests/slopcc/abi_matrix.py`) generates two translation units of calls covering
  every argument and result class of the System V x86-64 ABI, by value and through
  `...` (every scalar type and 164 structures and unions chosen to reach each
  classification rule, among them INTEGER merged with X87 and X87UP and packed
  structures nested in other types, alone, after the integer and the vector registers are used up,
  and in random signatures of up to 16 arguments), each signature called in both
  directions, every argument and result member checked at run time (of a union, the
  member that covers every byte but a `long double`'s padding); the pair is linked
  with A by slopcc and B by GCC, the reverse, both by GCC and both by slopcc, and every
  build must run every call without a mismatch. `slopcc-libc-math`
  (`tests/slopcc/libc_math.py`, 14e's second acceptance test) compiles sloplibc's
  maths and number formatting (`sloplibc/src/math*.c`, `intmath.c`, `printf.c`,
  `printf-float.c`) with slopcc into a copy of `libsloplibc.a`, links libc-test
  against it (once with libc-test's own objects from GCC, once with its float, math,
  mtrans and printf parts also compiled by slopcc) and requires the default run of
  `scripts/tests/libc-test.sh` to pass (status 0, no standard error, the exact
  standard output). `slopcc-codegen-test` refuses a narrow register operand used as
  an `__asm__` address register (the owners' decision of 2026-12-13) and checks the
  accepted neighbours. The run tests gain `int128` (with `switch` on `__int128` and a
  zero divisor faulting in a child process), `gnubuiltins` (with every constant copy
  size from 0 to 17 at odd alignments), `variadic`, `structval` and `asm`, and
  `slopcc-codegen-fuzz` an ABI section per program (structures by value, variadic
  calls, `__int128`). For the thread features (D-200) the run tests gain `atomics` (every
  `__atomic_*` builtin, width and accepted order, then four contending threads, two of them
  in GCC's code), `threadabi` (thread-local and atomic objects in calls, builtins and
  `__asm__`, and `__asm__` outside functions) and `trap`; `slopcc-codegen-test` the exact
  instruction of every builtin, width and order; and the fuzzer an atomic section per
  program. A missing `lock` before `cmpxchg` shows only in the instruction check when the
  x86-64 code is emulated. Locally on the arm64 Mac,
  libc-test (also the plain GCC build) crashes under Rosetta; under `qemu-x86_64` the
  slopcc builds give exactly the GCC build's output.
- `make slopas-test`, `make slopas-diff`, `make slopas-fuzz` (all part of `make check`;
  Stage 8 #14g, D-142, docs/slopcc/README.md §11) — the assembler `slopas`.
  `slopas-test` runs, on `slopas` and `slopas-ubsan`, the instructions of
  `tests/slopcc/as/encode.txt` against their exact bytes (written from the Intel and AMD
  manuals), the whole objects of `tests/slopcc/as/obj/*.s` against hand-checked dumps,
  the diagnostics of `tests/slopcc/as/err/*.s` with exact text and line, every row of
  the instruction table with the bytes and `.note.gnu.property` bits GNU `as` gave once
  (`tests/slopcc/as/rows.txt`, written by `tests/slopcc/slopas_rows_gen.py` after a
  table change), generated limit cases, bounds on the time of relaxing chains of
  jumps and of switching among many sections (as ratios of two runs), inputs inside
  the limits that must not reach the memory limit, operands with a 60,000-byte name,
  lines of any length up to the 64 MiB input limit (long names compared with GNU's
  object, 1 MiB lines of every kind, one line that is the whole input),
  the option parser and the output file rules (`-o` naming the input, what a failed
  run leaves, modes under three umasks); `SLOPAS_TEST_GAS=1` also checks every
  encoding and object against GNU `as`. The output of code generator branches (14l) that are not merged
  yet is checked by hand: every assembly their suites write (an `AS` wrapper keeps
  a copy) through slopas and GNU `as`, refused lines blanked and retried so that one
  refusal does not hide the next (docs/slopcc/README.md §11, handoff). `slopas-diff` assembles `gcc -S` of every compile command of
  the build (the runs of `slopcc-diff`) and sloplibc's `.S` files (through
  `slopcc -E -P`) with GNU `as` and with `slopas` and compares the objects
  (`tests/slopcc/as_elf.py`: headers, sections, contents, symbols and relocations in
  order; not file offsets and string-table layout); the code generator's run-test
  programs (`tests/slopcc/run/`, through `slopcc -S`) are included. `slopas-fuzz` compares 10,000
  grammar-directed programs built from the instruction table with GNU `as` (every table
  row and addressing form must be used), then runs `slopas-fuzz` (UBSan traps, slopas
  in-process, 64 MiB arena) on 12,000 generated, mutated and garbage inputs: success
  exactly when no error was reported, a well-formed ELF object, every diagnostic
  located, their number equal to the error count, 20 s per input, a repeat every 97th
  input and every 40th through the real binary; a hang fails by `timeout`.
- `make slopld-test`, `make slopld-diff`, `make sloparc-test`, `make slopld-fuzz` (all
  part of `make check`; Stage 8 #14h, D-141, docs/slopcc/README.md §12) — the static
  linker `slopld` and the archiver `sloparc`. `slopld-test` runs the hand-written cases
  of `tests/slopcc/ld/*.cases` (objects from GNU `as` and `$(CC)`, C test data named
  `NAME.c.in`) against exact expected results (diagnostics, or headers, symbols, values
  and the whole map), checks every successful link with the ELF audit, the psABI
  relocation model and a second link, runs the linked programs that only compute and
  exit next to the same link made by GNU ld (a case's result must not depend on an
  address, since the two layouts differ; without running, GNU ld must also have linked
  the same archive members and defined the same global symbols, and the same `PT_TLS` and
  thread-local offsets; a GNU-linked program
  that cannot run here, under Rosetta one whose writable segment holds only `.bss`, is
  a counted `SKIP` naming the case, and only CI compares that run; as root the
  unreadable-input case is a counted `SKIP` for both tools, 846 checks and 2 skipped
  instead of 848), and adds generated malformed objects and
  archives (`tests/slopcc/elfwrite.py`), command-line, file and limit cases (among them
  output or map naming an input or each other, a write failing under a file-size limit,
  and a time bound on archive rescans); all on
  `slopld` and `slopld-ubsan`, which must agree byte for byte. `slopld-diff` links every
  C program of the build (from `make -n -B` of every audit stamp, at least `MIN_LINKS`)
  with GNU ld and with slopld: both audited, the same archive members, input sections and
  symbols, every byte checked against the relocation model for each output's layout,
  and harmless programs run from both binaries with the same output and status (under
  Rosetta a GNU-linked binary with a `.bss`-only segment does not start and is a counted
  `SKIP` line naming the run; only CI compares it). `sloparc-test` makes the build's archives again with sloparc and
  requires the bytes of `ar rcsD`, reads hand-made archives back with `ar t`, `nm -s`,
  GNU ld and slopld, checks determinism and every diagnostic, on `sloparc` and
  `sloparc-ubsan`. `slopld-fuzz` runs `build/bin/slopld-fuzz` (UBSan traps, slopld's and
  sloparc's code in-process): an interface check that `ar_parse` reads nothing past the
  size it is given, then 12,000 generated, damaged, mutated-seed and garbage
  objects and archives, no crash, trap or hang (`timeout 900`), success exactly without
  errors, every accepted output a well-formed static executable, archives read back;
  `tests/slopcc/ld_fuzz_check.py` checks 400 saved accepted links with the relocation
  model, `readelf` and the ELF audit (the seed is fixed: the same 400 links every run, a
  regression corpus).
- `make slopcc-libc`, `make slopcc-build-check-test`, `make slopcc-libc-test`,
  `make slopcc-libc-compare`, `make slopcc-libc-compare-test` (all part of `make check`;
  Stage 8 #14i, D-145, docs/slopcc/README.md §15) — sloplibc and libc-test built by
  slopcc's tools alone. `slopcc-libc` has `scripts/slopcc-build.py` run
  `scripts/slopcc-libc.mk` (`slopcc -S` or `slopcc -E -P`, `slopas`, `sloparc`,
  `slopld`) into `build/slop/` with `env -i`, a `PATH` of `mkdir` and the four tools
  only, every command recorded by `SHELL=scripts/slopcc-record.sh`; it then fails if
  a file below the source directories (`SLOPB_SOURCE_DIRS`) or a tool changed during
  the build, if that `PATH` finds a compiler,
  preprocessor, assembler, linker or archiver name (D-145 choice 5), if a recorded
  command is not one of six fixed forms (read as shell words, no shell syntax, outputs
  below `build/slop/`, inputs made by earlier commands), or if any file below
  `build/slop/` differs from what the driver's own replay of the recorded commands
  makes in a fresh directory, from a copy of the source directories alone, so that a
  read anywhere else fails (an extra or missing file fails too); the ELF audit of
  the two programs runs outside. Every later use first runs `slopcc-build.py verify`
  against the hashes in `build/slop/.built`. `slopcc-build-check-test`
  (`tests/slopcc/slopcc_build_check_test.py`) runs 52 small builds of
  `tests/slopcc/buildcheck/` through the same driver, each in a source tree of its own
  below `build/` (the fixtures are `NAME.c.in` and `s.S.in`, copied there as `.c` and
  `.S`): the honest ones must pass, every
  attempt to beat the check (among them each of PR #212's review) must fail with the
  message meant for it, and each test checks the attempt really ran.
  `slopcc_libc_target_test.py` (in the same target's recipe, issue #389) runs the real
  `make slopcc-libc` target against a stand-in build with current stamps: a missing
  `libsloplibc.a` and a changed `bin/libc-test` must fail, and restoring them must let
  the target succeed and leave a tree `slopcc-build.py verify` accepts.
  `slopcc-libc-test` runs `scripts/tests/libc-test.sh` with `LIBC_TEST_SUITES` naming
  the two slopcc-built programs (every run the GCC builds get).
  `slopcc-libc-compare` (`tests/slopcc/libc_compare.py`) assembles slopcc's assembly of
  every object again with GNU `as` (`as_elf.py`'s structural comparison with slopas's
  object) and compares each object with the GCC build's: global symbols and their
  kinds, undefined symbols (the one `memset` call GCC adds is listed in `GCC_CALLS`), the
  sizes of global and block-scope static objects, thread-local ones included,
  file-scope statics by section kind and size, the initial contents of named objects
  (`.bss` as zeros, over both sides' names) with relocation targets resolved,
  local functions each accounted for; the archives' members and per-member indexes;
  the programs' linked members and global symbols (README §15 lists what is not
  compared and why). `slopcc-libc-compare-test` (`tests/slopcc/libc_compare_test.py`)
  runs it on 23 pairs of small builds of `tests/slopcc/libccompare/NAME.c.in` with one
  difference each and requires a FAIL naming it (and no traceback).
  `slopcc-libc-repro` (`scripts/tests/slopcc-repro-test.sh`) builds the slopcc build
  twice from clean directories and compares `start.o`, both libraries, both programs
  and both initramfs images byte for byte; it is apart from `repro-check` and these
  targets are the last of `make check`, so that a failure of the slopcc build stops no
  default-build target (D-145 choice 13). Since Stage 8 #14n (D-219) it also compares the
  `SHA256SUMS` of two `slopcc-packages`. The `slopld` form takes `--wrap=NAME`
  (a C identifier) between `-Map=FILE.map` and `-o` only; 12 of the 48 cases cover it.
  Since Stage 8 #14j (D-149, docs/slopcc/README.md §17) the same build, check,
  comparison and `slopcc-libc-repro` cover every other C component and the components'
  C test programs, but not `malloc-debug`, `malloc-test`, `sandbox-probe`, the C parts of
  the Rust tests and the four tools, which GCC alone builds (D-149 choice 15;
  `slopsh-fault-test` with the `--wrap` form; `slopcc-libc-repro` also the five slopcc
  component images, so it needs `fakeroot`; rules in
  `scripts/slopcc-libc.mk`; the ELF audits and, for `slopuser`, `login` and `passwd`,
  `scripts/check-no-test-hooks.sh` run outside the restricted build, D-149 choice 7).
  14j's negative cases: `slopcc-build-check-test` has 56 with 14i's 52 (a GCC object linked into a
  program, a link naming a GCC-made archive, a GCC archive and a GCC-linked program
  copied into the tree), `slopcc-libc-compare-test` 37 with 14i's 23 (a test program
  copied into `bin/`; one for each of the comparison's named GCC `-O2` lists, built from
  `tests/slopcc/libccompare/o2.c.in`: an effect outside its list must fail; and 8 for
  `FOLDED_GLOBAL`, whose statics only in slopcc's object the initial-contents check
  leaves out and counts apart, D-149 choice 8: a listed static passes, counted apart,
  and must fail as an unlisted one on GCC's side only, in another object, of another
  section kind or size, on both sides, on GCC's side only or missing). Since the merge
  of 14i's source directories, `SLOPB_SOURCE_DIRS` names every directory the components'
  recorded commands read (D-149 choice 10).
  Since Stage 8 #14k (D-150 choices 12-20) the build also makes the UBSan builds, and:
  the `-S` form takes `UBSAN_FLAGS` directly after `-S` and writes below
  `build/slop/obj/ubsan/` exactly when it does, also with the replay from the copy of
  the source directories (`ubsan-read-outside`: a UBSan compile reading a header
  outside them fails; `slopcc-build-check-test` 71 cases);
  the comparison requires a `ud2` in slopcc's assembly of every UBSan object whose GCC
  build has one and the same linked objects (map `LOAD` lines) in every program
  (`slopcc-libc-compare-test` 43 cases: a UBSan pair that passes, an object compiled
  without the flags, a program linking the plain object, and `FOLDED_GLOBAL`'s entries
  copied to the UBSan twin of their object: listed passes, another section kind or size
  fails); `slopcc-libc-repro` requires
  the programs of `build/slop/bin` to be exactly the Makefile's `SLOPB_ALL_PROGRAMS`.
  It also checks `slopcc-packages` across default → `SLOPB_OPT=-O1` → default
  without cleaning. Each `slophello` must match one built with the packaged
  tools, headers, start object and library using the recipe's options.
  The package-order test runs with `-B` appended to `PYTHON` to exercise the
  ELF audit with a multi-word interpreter command.
- `make run-tests-order-test` (part of `make check`; Stage 8 #14j) — reads the
  Makefile's `run-tests` prerequisites and requires `.WAIT` between the last
  default suite and the first slopcc suite. No slopcc suite may precede a
  default-build suite (all eleven, 14i's `run-test-libc-slopcc` and `-debug` and 14k's four
  UBSan suites included; D-149 choice 11).
- `make run-test-images-test` (part of `make check`; Stage 8 #14j) — reads make's
  database (`make -pq`, which runs no recipe) and fails if any `run-*` rule passes an
  `INITRAMFS="$(VAR)"` or `IMAGE="$(VAR)"` that is empty or that no target reachable
  from its prerequisites makes. It catches an image variable defined with `:=` below
  the rule that lists it as a prerequisite (make expands prerequisites when it reads a
  rule), which a tree with the image already built hides. The same read also fails on
  any `warning:` make prints while reading the makefiles (such as "overriding recipe
  for target", which two rules giving the slopcc build's account-tool audit stamps a
  recipe caused after a merge) and on an `.audit-*` stamp listed with a `%` (a pattern
  rule that `make -pq` shows like a target, which `slopcc-diff` and `slopld-diff` would
  try to build); it failed on both trees before their fixes (D-149). Last, every QEMU suite
  of the slopcc build must boot like the default suite of the same name without `-slopcc`
  (`run-test-libc-slopcc-debug`: like `run-test-libc`): same script, same variables and
  values (banner, failure patterns, processors), except the image, `LABEL`, `RUN_TARGET` and
  the deadlines that D-081's rule sets apart. Those stand in one table, `TWIN_DEADLINES`,
  with the value of both builds, and the defaults behind them (60 s, 25 s) are checked
  too. Before its fix it reported `run-test-slopinit-slopcc`, which had no
  `UNEXPECTED_PATTERN`; five mutants (a variable gone, another value, another script, a
  variable only the twin has) fail, and so do ten of the deadlines (a slopcc deadline back
  at GCC's value or gone, a deadline or default of GCC's build changed, a longer deadline
  for a suite the table does not name). 14k's four UBSan suites, whose deadlines are in the
  same table, are compared the same way with
  the GCC UBSan suites (`run-test-login-ubsan-slopcc`: like `run-test-login-ubsan`), and
  the test needs all eleven slopcc suites. Since #403 it also requires each of the two
  suites of `spam-build-selftest` (`run-test-spam-build` and `run-test-slopcc-package`)
  to boot its own image variable and require its own final banner, and fails if either
  is swapped between the two targets.
- `make slopcc-components-test` (a CI job of its own, not part of `make check`: about 16
  minutes one at a time in the emulated dev container; Stage 8 #14j, owners' decision of
  2026-12-19, D-149 choice 1) — every component's host suite run unchanged on the slopcc-built programs, with `BUILD=build/slop-run` (its `bin/`, `lib/`
  and `obj/` are links into `build/slop/`, so the suites' own files stay out of the
  checked tree), one target each:
  `slophello-test-slopcc`, `slopfetch-test-slopcc`, `thread-fault-test-slopcc`,
  `slopbox-test-slopcc`, `slopsh-test-slopcc`, `sloplog-test-slopcc`, `slopinit-test-slopcc`, `logfwd-test-slopcc`,
  `journal-fuzz-slopcc`, `slopcrypto-test-slopcc`, `slopuser-test-slopcc`,
  `slopuser-auth-test-slopcc`, `passwd-test-slopcc`, `slopnet-test-slopcc`,
  `slopnet-unit-slopcc`, `slopnet-fuzz-slopcc`, `resolv-unit-slopcc`,
  `resolv-fuzz-slopcc`, `resolv-host-test-slopcc`, `slopgfx-test-slopcc`. Each first
  runs `slopcc-build.py verify`; `slopsh-test-slopcc` runs alone after the others, as in
  `make check`. **Left out**, by name in `SLOPSH_SLOPCC_LEFT_OUT` (Makefile) and printed
  as `LEFT OUT` by the suite: `test_deep_recursion_through_nested_bodies`,
  `test_eval_and_dot_nesting_with_a_small_stack` and
  `test_nesting_limits_with_a_small_stack` (a 1 MiB stack, D-149 open question A).
  The suite refuses `SLOPSH_LEFT_OUT` for any other test, on any other build (the GCC
  build, its UBSan suites and the `-O1` slopcc build) or when it would leave no test to
  run; `make slopsh-left-out-test` (in `make check`) checks this (#393).
  **On the `-O1` build** (Stage 8 #14l, owners' decision of 2026-12-19, D-151 choice 28) the
  job's last step, `make slopcc-slopsh-opt-test`, runs `slopsh-test-slopcc` and
  `slopsh-test-ubsan-slopcc` with no test left out (`build/slop-O1`, `build/slop-O1-run`,
  `build/slop-O1-ubsan`; their `suite-time:` lines end in `-O1`). They keep the limits of
  the two tables below: `slopsh-test` on the `-O1` build needs at most 0.81 s (plain) and
  1.09 s (UBSan) for a run of the shell on the D-070 host, and 0.25 s of 20 s for one with
  a 1 MiB stack (D-151 choice 30). `slopcrypto-test-slopcc` runs the branch audit of
  `slopcrypto-test-run` with a list of its own,
  `scripts/tests/slopcrypto-branches-slopcc.txt` (`SLOPCRYPTO_BRANCH_LIST`): for each
  function the number of conditional jumps, their instructions and their reviewed
  conditions. It is a review of the jumps in today's output, not a statement about timing
  (D-149 choice 4). Six suites have longer time limits than on GCC's builds, because
  slopcc's code is not optimised (D-081's rule on the D-070 host, per build as in D-191;
  D-149 question C). `NAME=N` (command line or environment) overrides each:

  | Limit | GCC's builds | Slowest on the D-070 host with slopcc | slopcc's build |
  |---|---|---|---|
  | `JOURNAL_FUZZ_TIMEOUT` (one run) | 90 s | 142.6 s | 600 s |
  | `SLOPCRYPTO_TEST_TIMEOUT` (one run) | 120 s | 296.9 s | 1,200 s |
  | `SLOPUSER_TEST_STEP_LIMIT` (one password hash) | 15 s | 81.6 s | 330 s |
  | `PASSWD_TEST_STEP_LIMIT` (one password hash) | 15 s | 81.7 s | 330 s |
  | `PASSWD_TEST_STOP_LIMIT` (two, until `passwd` stops under the lock) | 20 s | 125.8 s | 505 s |
  | `SLOPLOG_TEST_POLL_LIMIT` (a poll for a record) | 10 s | 4.0 s | 20 s |
  | `SLOPLOG_TEST_QUERY_LIMIT` (one `sloplog`) | 5 s | 1.32 s | 10 s |
  | `SLOPSH_TEST_RUN_LIMIT` (one run of the shell) | 5 s | 3.73 s | 15 s |

- `make component-limits-test` (part of `make check`; Stage 8 #14j, #14k) — pins that table
  and the one of the UBSan programs below. From make's database: each `*-slopcc` and
  `*-ubsan-slopcc` target passes its limits, with the override, and no target of GCC's
  builds passes one (`journal-fuzz-ubsan-slopcc` keeps the default too). Then each script
  runs with stand-ins for `timeout`, `sleep`, `python3` and the programs that only write
  down what they are given: with its defaults and with other limits, every limited step must
  get the right one (the three suites in Python are loaded, not run, and their limited
  functions called, `slopsh-fuzz`'s with a clock that stands still). A limit of
  `0`, `-5`, `1.5` or `abc` is refused (not checked for the older `JOURNAL_FUZZ_TIMEOUT`).
  Against the scripts and the Makefile before the change 46 of the 74 checks of then fail
  (92 since 14k). The
  stand-in for `python3` starts late on purpose and the one for `sleep` waits for it: the
  first version counted the polls of a loop that waits for a stand-in to start when there
  were more than 50, which happened only on CI's loaded runners.
- `make component-selectors-test` (part of `make check`; issue #392) — checks the
  build/archive selectors of `journal-fuzz-test.sh`, `slopcrypto-test.sh` and
  `slopuser-auth-test.sh` in an isolated fake build tree, with stand-ins for the test
  programs, `objdump` and `nm`: whitespace-only `JOURNAL_FUZZ_BINS`,
  `SLOPCRYPTO_TEST_BINS`, `SLOPCRYPTO_TEST_ARCHIVES` and `SLOPUSER_AUTH_TEST_BUILDS`
  values each fail with the variable's "at least one" diagnostic and run no entries for
  that selector; unset selectors run their defaults and the explicit slopcc subsets run
  exactly the named entries. All eight whitespace cases passed before the fix (each
  skipped its selected loop); 17 checks now pass.
- `make slopcc-components-ubsan-test` (not part of `make check`; part of the CI job
  `make slopcc-components-test` since 2026-12-20; about 21 minutes one at a time in the
  emulated dev container; Stage 8 #14k, D-150 choice 16) — the UBSan host suites run
  the same way on the slopcc build's UBSan programs, with `BUILD=build/slop-ubsan` (a
  suite and its UBSan twin may use the same work files), one target each:
  `ubsan-trap-slopcc`, `libc-test-ubsan-slopcc`, `malloc-debug-ubsan-slopcc`,
  `sloplog-test-ubsan-slopcc`, `slopbox-test-ubsan-slopcc`, `slopsh-test-ubsan-slopcc`,
  `slopuser-test-ubsan-slopcc`, `passwd-test-ubsan-slopcc`,
  `slopuser-auth-test-ubsan-slopcc`, `slopcrypto-test-ubsan-slopcc`,
  `journal-fuzz-ubsan-slopcc`, `slopgfx-test-ubsan-slopcc`, `slopsh-fuzz-ubsan-slopcc`,
  `userdb-fuzz-ubsan-slopcc`, `config-fuzz-ubsan-slopcc` (slopnet's UBSan programs,
  the parser and resolver tests, run in 14j's targets above). `MALLOC_DEBUG_BUILDS`
  (`plain ubsan` by default) selects the builds `malloc-debug-test.sh` runs;
  `USERDB_FUZZ_BINS` and `CONFIG_FUZZ_BINS` (by default `libc-test-debug
  libc-test-ubsan libc-test`) those of `userdb-fuzz-test.sh` and `config-fuzz-test.sh`,
  whose slopcc targets run only `libc-test-ubsan` (D-150 choice 20).
  `slopsh-test-ubsan-slopcc` leaves out the same three tests as `slopsh-test-slopcc`,
  and `slopcrypto-test-ubsan-slopcc` uses the same list of jumps (choice 27). Six suites
  have longer time limits than on GCC's builds, by the rule and with the overrides of 14j's
  table above (D-150's second open question; README §16 "The time limits" has every
  measurement); the other suites keep theirs:

  | Limit | GCC's builds | Slowest on the D-070 host | slopcc's UBSan build |
  |---|---|---|---|
  | `SLOPCRYPTO_TEST_TIMEOUT` | 120 s | 482.0 s | 1,950 s |
  | `SLOPUSER_TEST_STEP_LIMIT` | 15 s | 88.3 s | 355 s |
  | `PASSWD_TEST_STEP_LIMIT` | 15 s | 87.9 s | 355 s |
  | `PASSWD_TEST_STOP_LIMIT` | 20 s | 172.6 s | 695 s |
  | `SLOPLOG_TEST_POLL_LIMIT` | 10 s | 4.0 s (plain build; 2.3 s here) | 20 s |
  | `SLOPLOG_TEST_QUERY_LIMIT` | 5 s | 1.32 s (plain build; 0.76 s here) | 10 s |
  | `SLOPSH_TEST_RUN_LIMIT` | 5 s | 6.36 s | 30 s |
  | `SLOPSH_FUZZ_TOTAL_LIMIT` (all inputs) | 90 s | 69.5 s | 300 s |
- `make slopcc-ubsan-test`, `slopcc-ubsan-fuzz`, `slopcc-ubsan-sources` and
  `slopcc-ubsan-libc` (all part of `make check`; Stage 8 #14k, D-150,
  docs/slopcc/README.md §16) — slopcc's trap-on-undefined-behaviour instrumentation
  (`UBSAN_FLAGS`). `slopcc-ubsan-test` (`tests/slopcc/test_ubsan.py`): the accepted and
  refused sanitizer options, five IR dump cases, one case program per check and one for
  the thread features
  (`tests/slopcc/ubsan/*.c.in`: `CASE(name, slopcc, gcc, plain)` gives each case's
  outcome with the checks, GCC's with `UBSAN_FLAGS` — the oracle — and slopcc's without
  them) and a generated one of every exact float-to-integer bound, each case run in its
  own process in all three builds. `slopcc-ubsan-fuzz`
  (`tests/slopcc/ubsan_fuzz.py`): generated cases whose undefined behaviour is known by
  construction (computed in Python from the operand values), slopcc's and GCC's builds
  must trap exactly on those (seed 1 and 24 programs by default; `FUZZ_SEED`,
  `FUZZ_PROGRAMS`, `FUZZ_CASES`). `slopcc-ubsan-sources`
  (`tests/slopcc/ubsan_sources.py`): every real source compiled with and without the
  flags and assembled, with the size cost printed. `slopcc-ubsan-libc`
  (`tests/slopcc/ubsan_libc.py`): libc-test's UBSan build compiled by slopcc, linked
  against GCC's UBSan sloplibc and against one whose C members are slopcc's too, run by
  `scripts/tests/libc-test.sh` beside GCC's UBSan builds; every run's standard output and
  error must be byte for byte GCC's (`RUNNER=qemu-x86_64` runs the binaries through an
  emulator on hosts that cannot run them). The programs meant to trap run without core
  dumps, as the shell suites' `ulimit -c 0` does (`tests/slopcc/childrun.py`: the case
  programs make themselves non-dumpable, the child gets `RLIMIT_CORE` 0), with a
  per-run timeout reported as a timeout with its elapsed time; each suite prints its
  number of runs, their time and the host's `core_pattern`.
- `make slopcc-opt-test`, `slopcc-codegen-fuzz-opt`, `slopcc-opt-suites`,
  `qemu-insn-count-test` and `slopcc-opt-gain` (all part of `make check`; Stage 8 #14l,
  D-151, docs/slopcc/README.md §18) — slopcc's `-O1`. `slopcc-opt-test`
  (`tests/slopcc/test_opt.py`): case programs (`tests/slopcc/opt/*.c.in`) built with
  `-O0`, `-O1` and each `--opt-passes=` subset, assembled by GNU `as` and by slopas
  (objects compared through `tests/slopcc/as_elf.py`) and run (output and status fixed
  by the case), `ir`/`asm` directives on the IR dump and assembly of single functions, golden
  IR dumps before and after each transformation, the negative cases (volatile,
  address-taken, live across calls, `__asm__`, variadic, x87, `__int128`, bit-fields,
  14k's traps), atomic and thread-local objects, traps and file-scope `__asm__`, 1,820
  generated atomic accesses of every width, order and kind of object, what `-O1` may not
  touch in every case program (`tests/slopcc/optkeep.py`, whose assembly comparison has
  its own 21-case self-test), the options, a table of 6,535 integer expressions folded at `-O1` and
  compared with `-O0`, and floating expressions that must and must not fold
  (`RUNNER=qemu-x86_64` runs the case programs on hosts that cannot run them).
  `slopcc-codegen-fuzz-opt`: 10,000 generated programs built at `-O0` and `-O1`, which
  must agree and keep the same accesses (`optkeep.py`), and slopcc-ubsan `-O1` must give
  slopcc `-O1`'s text. `slopcc-opt-suites`:
  eleven slopcc suites again with `SLOPCC_OPT=-O1` (golden files stay `-O0`).
  `qemu-insn-count-test` (`tests/slopcc/insn_count_test.py`): the instruction counter
  (`scripts/count-insns.sh` with the plugin `scripts/qemu-insn-count.c`) on a probe of
  known count, status passthrough, errors and determinism, and a bound on the work of
  liveness (a 2,000-block backward jump chain: `-O1` under 4 times `-O0`'s
  instructions); a wrapper emulator (`QEMU_USER`) runs every counted phase of the test
  and of `opt_gain.py`'s compile and assemble runs, and is not passed to the guest.
  `slopcc-opt-gain`
  (`tests/slopcc/opt_gain.py`): criterion 12.6 on the two stage-2 builds of
  `make slopcc-stage2`; fails if the `-O1` build does not execute at least 2 times
  fewer instructions on the workload or its slopcc `.text` is not at least 25% smaller,
  or if any output of the four builds differs. `SLOPB_OPT=-O1` (not in `make check`; CI runs slopsh's suites on it)
  builds the slopcc build of 14i and 14j at `-O1` in `build/slop-O1`, so that
  `slopcc-components-test` and every `*-slopcc` suite can run on optimised code. The fixed
  time limits that runs with `-O1` meet were checked against D-081's rule on the D-070 host
  on 2026-12-20; none was changed. docs/slopcc/README.md §18 has the table, what was not
  measured there, and the four limits of older suites that GCC's own compiles do not meet
  4 times over.
- `make slopcc-stage3`, `slopcc-selfhost`, `slopcc-selfhost-compare-test`,
  `slopcc-libc-stage2`, `slopcc-stage2-suites-check` and `slopcc-limits-test` (all part of
  `make check`), `slopcc-stage2-suites` and `slopcc-stage2-opt-suites` (a CI job each;
  Stage 8 #14m, D-152,
  docs/slopcc/README.md §19) — self-hosting. `slopcc-stage3` builds stage
  3 (`build/slop-stage3-O0`, `-O1`) with stage 2's slopcc, slopas, slopld and sloparc
  through 14i's driver and the stage-2 makefile. `slopcc-selfhost` verifies the stage-2
  and stage-3 trees, runs the ELF audit on their 16 tool binaries and runs
  `scripts/slopcc-build.py compare` on each level: every file byte for byte (link maps
  after each tree's own path), the same recorded commands, stage 3's tools the links
  to stage 2's. `slopcc-selfhost-compare-test` (`tests/slopcc/selfhost_compare_test.py`)
  plants 25 differences in copies of the `-O0` trees (each tool, archive, `start.o`,
  object and assembly of slopcc and of sloplibc, map, extra and missing files, changed,
  dropped and swapped commands, paired empty and truncated records, whitespace-only
  commands alone or after another command in both records, a missing record,
  the wrong tools, a tree changed after its build) and requires each to fail and to pass
  once removed. `slopcc-libc-stage2` remakes the build of `build/slop` with stage
  2's tools (`SLOPB_TOOLS`) in `build/slop-by-stage2` and requires it to equal stage
  1's (with `SLOPB_OPT=-O1`, both at `-O1`). `slopcc-stage-ir`, a part of it, compares
  the UBSan IR dumps of stage 1 and stage 2 for `tests/slopcc/stage-ir.c.in`, which has
  a function for each place in slopcc where the order of evaluation changes the IR.
  `slopcc-stage2-suites` runs 29 slopcc suites with stage 2's tools
  (`SLOPCC_TOOLS=build/slop-stage2-O0/bin`; their UBSan builds stay `build/bin`'s), and
  `slopcc-stage2-opt-suites` the 30th, `slopcc-codegen-fuzz`, then the eleven of
  `slopcc-opt-suites` with `SLOPCC_OPT=-O1` on stage 2 too, each as a
  target (`stage2-NAME`, `stage2-opt-NAME`) with a `suite-time:` line; before the first,
  `stage2-no-tools-NAME` requires each suite to fail without the tools `SLOPCC_TOOLS`
  names. `slopcc-stage2-suites-check` (`scripts/tests/stage2-suites-check.py`) fails if a
  compiler suite of `make check` is neither in one of those jobs nor listed with the
  reason why not, if a run is in both, and if a suite names the GCC build's tools.
  Time of the two jobs: 23 and 32 minutes in their first run (50599417993, 2026-12-20);
  up to 49 and 58 are expected on a slow runner (estimated from two runs of the single job
  they replace, 59 min and 1 h 42 min).
  The suites' time limits on stage 2 follow D-081's rule (4 times the slowest measured,
  rounded up to 30 s) from one run of each step in the D-070 test VM on 2026-12-20; with
  the GCC-built tools the shared GCC and program runs use the same limits (#395).
  `tests/slopcc/limits.py` has both, chosen by
  `SLOPCC_LIMITS` (unset or `stage2`), and `slopcc-limits-test` pins them:

  | Limit | GCC-built tools | Slowest measured | Stage 2 |
  |---|---|---|---|
  | `slopas-test`, one command | 120 s | 345.4 s | 1,410 s |
  | `slopcc-codegen-test`, one command | 300 s | 225.9 s | 930 s |
  | `slopcc-codegen-fuzz` and `-opt`, one command | 1,530 s | 381.4 s | 1,530 s |
  | `slopcc-abi-matrix`, one command | 1,560 s | 382.9 s | 1,560 s |
  | `slopcc-run-test`, one command | 150 s | 31.0 s | 150 s |
  | `slopcc-ubsan-test`, one build command | 210 s | 49.9 s | 210 s |
  | `slopcc-opt-test`, one command | 120 s | 30.5 s | 150 s |
  | `slopld-test`, the rescan link | 60 s | 15.9 s | 90 s |
  | `slopld-diff`, one program's run | 150 s | 37.0 s | 150 s |
  | `slopcc-fuzz`, the whole fuzzer | 600 s | 164.2 s | 660 s |
  | `slopas-fuzz`, the comparison with GNU as | 1,200 s | 635.7 s | 2,550 s |

  `slopcc-ubsan-libc` has 14k's limits on both (900 s a command, 5,190 s one
  `libc-test.sh`, its tags' limits a program), which the test pins too. A hang is therefore
  reported after up to 86.5 minutes in `slopcc-ubsan-libc`, 42.5 in `slopas-fuzz` and 23.5 in
  `slopas-test` (20 and 2 for the last two with the GCC-built tools). README §19
  "Time limits on stage 2" has the arithmetic and how the other limits were checked.
- `make clippy` (part of `make analyze`) — Clippy on every Rust crate with warnings as
  errors and `clippy::undocumented_unsafe_blocks`; `analyze.sh` fails if a crate root
  (`#![no_std]`) exists that no Clippy target covers. `make analyze-test` also
  checks that Rust-only search errors and unreadable `.rs` files fail discovery
  with a diagnostic (the permissions case requires a non-root runner).
- `make elf-audit-test` (part of `make check`) — the audit's self-tests, including the
  Rust cases, check 7 and rejection of inputs under `build/rust-port/` and
  `build/rust-native-toolchain/`, including the distinction between old R6
  inputs and ordinary `build/r6/obj` files (ARCHITECTURE.md §4.1).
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
  The TLS `__errno_location` on P-256 error paths is scanned directly in
  sloplibc's `errno.o` and must have no conditional branches or unchecked calls.
  `slopcrypto-test.sh` also fails if `libslopcrypto.a` or `libslopcrypto-ubsan.a`
  contains the test-only RSA entry.
- `make sloptls-test-run` (part of `make check`, Stage 8 #13 part 3, D-115) — runs
  `sloptls-test` twice: linked with the normal C libraries, and as `sloptls-test-ubsan`
  with the UBSan-trap sloplibc (and its start object) and slopcrypto. The variant keeps
  the crate name `sloptls_test` (the `RUST_PROGRAM` macro's seventh argument), because
  `ubsan-trap-test.sh` reads any symbol containing "ubsan" as a sanitizer runtime and
  Rust puts the crate name into every symbol; the suite checks it like every `-ubsan`
  binary
  (`scripts/tests/sloptls-test.sh`, report `build/reports/sloptls-test-*.txt`). It only
  computes, so it runs on the host. Contents (`tests/sloptls/`): the DER reader (lengths
  and their minimal forms, INTEGER, BOOLEAN, NULL, BIT STRING, OID arcs and limits) and
  time values (UTCTime/GeneralizedTime, calendar, leap years, GeneralizedTime from year
  0000 on, fractions and offsets refused, epoch conversions); names (SET OF order,
  limits); every extension rule and limit, every subjectAltName GeneralName form with
  its malformed variants next to a matching dNSName (also quoted Mailbox local parts
  with a space or `@`, refused by the owners' decision on question 189, D-115), and the
  unused bits of every BIT
  STRING (unique identifiers, keyUsage, signature value, subject key); signature
  algorithm identifiers and RSA-PSS parameters; public keys and the key policy on both
  sides of each line (D-110); ECDSA-Sig-Value conversion; the certificate structure
  rules and the 64 KiB size limit at and past the limit; host name tables (DNS, IPv4,
  IPv6 text forms, wildcard positions, case, A-labels, trailing dots, NUL, overlong
  labels, mixed entry types); the PEM trust-anchor parser (several blocks, text around
  them, CRLF, private-key and other labels, broken boundaries, bad base64, headers, blank
  lines, a byte order mark, comment styles of real bundles (lines of `=` and `-`, `#`
  comments, OpenSSL's `-text` output), certificates the parser refuses skipped with
  their BEGIN line and a file of only such blocks refused, bad base64 and other labels
  still refusing the whole file, a synthetic bundle with one root of serial number 0
  (D-115 question A), the anchor, file and block limits with skipped blocks counted,
  and seven base64 faults (padding, final quartet) in blocks under and over the
  certificate size limit, each refusing the file next to a usable certificate (review
  of PR #123, P3));
  certificates after the anchor point (garbage, oversized, more than 8 in all) and
  before it; the 168 generated chains of `x509-cases.rs`, each also compared with the
  verdict `openssl verify` gave when the generator ran (`gen/gen-x509-cases.py`:
  OpenSSL agreed on 125, the 43 others are named exception classes, each backed by an
  owners' answer or a D-115 decision); `ServerKey` CertificateVerify checks for every key type
  and scheme; and the official certificates of RFC 5280 appendix C.1–C.3 and RFC 8448
  (`rfc-certs.rs` from `gen/extract-rfc-certs.py`). The owners' answers of D-115 and
  where both sides of each line are tested: 1 (SAN only, wildcard, IP entries) in the
  host tables and chain cases; 2 (SHA-1, RSA under 2,048 bits) on received certificates
  and the anchor; 3 (name constraints) on an intermediate only; 4 (8 certificates) with
  7 and 8 received; 5 (validity) at, before and after both ends; 6 (pinned server
  certificate) alone, with a wrong host and untrusted, and sent with its chain
  (question B, accepted); 8 (critical extensions, CA flag, path length, key usage,
  purpose) on the server certificate, intermediates and, since the review of PR #123,
  the anchor. Answer 7 names features that are absent. The owners' answers to the
  former open questions (2026-12-07): O-1 (no extendedKeyUsage accepted, clientAuth or
  anyExtendedKeyUsage only refused), O-6 (cases `extra-cert*`, `ignored-*`,
  `*-before-anchor`, `anchor-point-*`), O-14 (GeneralizedTime before 2050 accepted,
  with fractions or offsets refused), O-16 and G (SHA-1, unsupported and mixed
  self-signatures on anchors accepted, an anchor's small key still refused), B, C and D
  (cases named `question-*`), A and H (`anchor-cases.rs`); the confirmed ones keep
  their cases.
- `make sloptls-fuzz-run` (part of `make check`; Stage 8 criterion 3) — `sloptls-fuzz`
  with seed `0x5115` and 12,000 inputs per family (`SLOPTLS_FUZZ_SEED`,
  `SLOPTLS_FUZZ_COUNT`). Families and oracles:
  The generator's seed is the one given (until fix round 2 it was `seed | 1`, so an
  even seed ran the next odd seed's stream).
  - x509: mutations of the generated certificates (bits, bytes, a TLV's tag, length or
    contents, truncation, insertion, splicing with another generated certificate, or a
    whole other generated certificate). Oracle: when the signature verifies under a
    generated key, the tbsCertificate is one the holder of that key signed (raw DER walk
    over the generator's certificates and its `signer` record, independent of sloptls's
    parser). It is not "the original tbsCertificate": a splice can rebuild another
    certificate of the same issuer byte for byte (the fuzz report of 2026-12-07 on
    `cfeef70`, seed 0x63, was that false positive).
  - chains: half the inputs start from accepted cases; mutations are dropped, repeated,
    swapped, changed or extra certificates (also changed bytes appended at the end), a
    certificate replaced by a sibling the same issuer signed (the near-valid generated
    variants), anchors added, replaced, set to a certificate refused only for its own
    signature, or preceded by a twin with the same name and key that fails its own
    checks; other hosts and times. Unchanged cases keep their verdict; validation is
    deterministic. Oracle (`explained`): every accepted mutated chain is explained by
    the generator's metadata and the rules, walked independently of sloptls's code: at
    most 8 received certificates; up to the anchor point only unchanged generated
    certificates, each link signed by the real signer, each certificate valid at the
    time and not one some case refuses for what it is; the anchor point is the first
    certificate that is itself an anchor or whose real issuer (name and key) is an
    anchor with an accepted key, and one such anchor must pass the anchor rules (any of
    them, in file order: answer to D; if all fail, the chain must not be accepted); the
    anchor rules accept refusals of its own signature (`BadSignature`,
    `AlgorithmKeyMismatch`, `Sha1Signature`, `UnsupportedSignatureAlgorithm`,
    `PssParameters`: answers to O-16 and G); after the anchor point anything, changed
    bytes included (answer to O-6); at most 8 certificates in the path with the anchor;
    the host among the server certificate's names.
  - anchor files: PEM files built from the generated certificates (some of which the
    parser refuses) and mutated as text; oracle: a loaded file holds only parseable
    certificates, 1 to `MAX_ANCHORS`, every CERTIFICATE block is an anchor or a skipped
    block, and every skipped block is reported at its BEGIN line with a message
    (answer to A); every refusal has a message.
  - hosts: host strings and presented names; self-match, the wildcard rule, non-LDH
    names never match; IPv4/IPv6 round trips through every text form.
  - Coverage: the PASS line counts each oracle's use (seed 0x5115, 12,000 per family,
    after fix round 2: 4,000 parsed; signature oracle 882 times, 169 over another
    generated certificate; 1,033 unchanged accepted cases; accepted-chain oracle 2,988
    times, 1,677 at an anchor the case did not list, 1,176 at an anchor refused for its
    own signature, 1,656 with certificates ignored after the anchor point, 509 of them
    with changed bytes there, 134 at a matching anchor after one that failed; 3,755
    anchor files loaded, 1,067 of them with skipped blocks; 4,231 DNS names). From 1,000
    inputs on, minimums are asserted (signature oracle ≥ N/30 and ≥ N/200 over another
    certificate; accepted-chain oracle, other anchor, own-signature anchor and ignored
    certificates each ≥ N/30, ignored changed bytes ≥ N/100, later matching anchor ≥
    N/150; loaded files and DNS names ≥ N/10, files with skipped blocks ≥ N/50), so a
    change that starves an oracle fails the run. Fix round 2 also ran 200,000 inputs per
    family with seeds 0x5115, 0x2, 0x3, 0x63 and 0x1: all PASS (accepted-chain oracle
    48,737–49,021 times, 26,990–27,171 with ignored certificates, 2,293–2,404 at a later
    matching anchor; 17,487–17,570 anchor files with skipped blocks; about 230 s each).
  - A failure prints everything needed to reproduce it: for x509 the original, the
    mutation and the input in hex; for chains the case, each mutation, the certificate
    list (names or changed bytes in hex), the anchors, the host and the time.
  A panic aborts and fails the run; the runner allows 600 s.
- sloptls mutation checks (D-115; single-change mutants in scratch copies under
  `build/mutants/`, not committed):
  - Part 3's author, 2026-12-07 at `cfeef70`: eleven mutants, each failing
    `sloptls-test` (see the list below).
  - The independent review of PR #123, at `cfeef70`: fourteen mutants; eleven failed,
    three survived: the anchor's role checks removed (review finding 4), the inner and
    outer algorithm compared by OID only (finding 5), and the issuer-name recheck in the
    validation loop removed (finding 11).
  - Fix round 1, 2026-12-07 at `f4f9e26`: the eleven of the first list, the review's
    three survivors and three mutants reverting the round's fixes, each also run against
    `sloptls-fuzz` (seed 0x5115, 12,000 per family). Failed checks of `sloptls-test`:
    server certificate's signature not checked 10; CA flag not checked 6; notAfter
    compared with the wrong sign 141; a wildcard standing for several labels 3; a
    wildcard allowed in any label 13; a Common Name fallback 2; the inner/outer
    comparison dropped 8; the path length not decremented 2; extendedKeyUsage not
    required on the server certificate 3; SHA-1 taken as SHA-256 9; a non-minimal DER
    length accepted 1; the anchor's role not checked 8; inner/outer compared by OID only
    6; an anchor's key refusal reported at the received certificate 4; RSA keys not
    checked by slopcrypto 5; dashed text outside PEM blocks refused 6. `sloptls-fuzz`
    failed on 13 of them, four through the accepted-chain oracle (CA flag, several-label
    wildcard, SHA-1 as SHA-256, anchor role). **The issuer-name recheck removed is an
    equivalent mutant**: path building already chains the names, so the recheck cannot
    fail; it is kept as defence in depth (comment in `path.rs`) and both suites pass
    with it removed.
  - Fuzz round, 2026-12-07 at `454cbf6` (corrected oracles; 125 chains): the 17 above
    and an eighteenth, the link into an anchor that is in the received list not
    verified. `sloptls-test` failed on 16 (counts as above except the notAfter sign 147
    and extendedKeyUsage 5); the eighteenth passed it, so case
    `bad-link-into-received-anchor` was added and fails with that mutant (2 checks).
    `sloptls-fuzz` (seed 0x5115, 12,000) failed on 14 of 18, six through the
    accepted-chain oracle (server signature, several-label wildcard, Common Name
    fallback, extendedKeyUsage, anchor role, the eighteenth); it passed the non-minimal
    length, the anchor key position, dashed PEM text and the equivalent issuer-name
    recheck, which `sloptls-test` covers except the last.
  - Fix round 2, 2026-12-07 (after the owners' answers and the maintainer's P2/P3;
    `sloptls-test` 1,168 checks, fuzz seed 0x5115 × 12,000): 34 mutants. Kept from the
    lists above: 15. Rewritten because the answers moved their code: extendedKeyUsage
    without serverAuth accepted on the server certificate (4 failed checks), the
    anchor's role not checked (15), an anchor key error blamed on the received
    certificate (5). New, one or more per change of the round: iPAddress length not
    checked (14), dNSName syntax not checked (28), otherName contents not checked (2),
    unique-identifier unused bits not checked (10), ignoring starting one position
    early (the certificate the anchor issued dropped from the path; 154), ignored
    certificates not held to the size limit (1), the server's list not limited to 8
    (3), an unrelated certificate before the anchor point skipped (2), extendedKeyUsage
    not checked on CA certificates (4), GeneralizedTime with fractional seconds
    accepted (5), the anchor's own signature algorithm judged again (6), the
    next-anchor loop accepting on the failing anchor (24), the first error reported
    instead of the first verifying anchor's (1), the first verifying anchor ending the
    path even when it fails (2), a skipped anchor still used (12), an oversized block
    not reported (2). **All 33 non-equivalent mutants fail `sloptls-test`**; the
    issuer-name recheck is still the one equivalent mutant. `sloptls-fuzz` fails on 25
    of 34, the accepted-chain oracle catching the new path, anchor, subjectAltName,
    unique-identifier and time mutants and the anchor-file oracle the skipped anchor
    still used; it passes SHA-1 taken as SHA-256, the non-minimal length, dashed PEM
    text, the anchor key position, otherName contents, the size limit of ignored
    certificates, the error choice of D, the unreported oversized block and the
    equivalent mutant, which `sloptls-test` covers except the last.
- sloptls TLS 1.3 client (Stage 8 #13 part 4, D-117; docs/sloptls/README.md §10 has the RFC 8446
  conformance table naming the check for each requirement):
  - `sloptls-test` (and `sloptls-test-ubsan`, production library) also runs
    `tls-unit-cases.rs`: the codec; the key schedule and record layer against RFC 8448
    §3 and §5 (`rfc8448-trace.rs`, transcribed mechanically from the RFC text by
    `gen/extract-rfc8448.py`; each value tagged with section and step).
  - `make sloptls-test-run` also runs `sloptls-trace` and `sloptls-trace-ubsan`
    (test-hooks build of sloptls; slopcrypto's test-only RSA entry): the client replays
    RFC 8448 §3 and §5 byte for byte (every record it sends, the logged secrets,
    transcript hashes and verify_data, the decrypted data, the negotiated parameters);
    the sequence-number and AES-GCM usage limits; and every test against the scripted
    server of `tls-server.rs` (its own constants, key schedule and record protection in
    `tls-proto.rs`, written from the RFC, so a wrong library constant is not mirrored;
    Ed25519 chain from `gen/gen-tls-certs.py`; clients with fixed random bytes through
    `hooks::Random`): `tls-cases.rs` (successful handshakes for each suite × group,
    cookie echo and the second ClientHello's unchanged fields, the first ClientHello's
    exact extensions, IP hosts, CertificateRequest, re-fragmentation, KeyUpdate both
    ways, large and 1-byte writes and reads, backpressure, close_notify, legacy_version
    ignored with supported_versions, change_cipher_spec after the server's Finished,
    application data inside a fragmented post-handshake message, the received record
    header as additional data, and every fatal path with the alert decrypted from the
    client's output and `alert_sent`); `tls-io-cases.rs` (the output buffer under the
    review's pattern — write 16 KiB, consume all but 100 bytes, 6,000 times — and three
    other consume patterns, every buffer within its bound while 640 KiB are received,
    60 KeyUpdate requests while silent answered by one KeyUpdate before the next data;
    order independence: six stream endings — close_notify then ignored bytes, nothing,
    half a record, a forged record, a fatal alert, a KeyUpdate — each under 228
    combinations of receive chunk size, read size, eager or lazy reads and four
    positions of `receive_eof`, all giving the same data, final read result, closure,
    error and `delivered()`; the review's `[data][close_notify]` case; data readable
    after a local failure; `close()` in seven handshake states; `alert_sent` truthful);
    `tls-limit-cases.rs` (each limit of docs/sloptls/README.md §10.4 at its value and one past:
    32/33 KeyUpdates in a row, with empty records between, three runs separated by data;
    16/17 tickets and the review's 32,000 tickets; 64/65 empty records; Certificate
    messages of 524,332 and 524,333 bytes; a 2^14-byte plaintext record; inner
    plaintext 2^14 + 1 (also with 8,192 bytes of padding) and 2^14 + 2; ciphertext
    2^14 + 256 reaching decryption and 2^14 + 257 refused from its header; receive
    sequence 2^64 − 2 and 2^64 − 1; `write` at `MAX_PENDING_OUTPUT` and one below;
    `MAX_RECORD` taken behind unread data; 7 and 8 out-of-range P-256 draws; a failing
    random source).
  - `make sloptls-hooks-probe` (run by `sloptls-test-run`,
    `scripts/tests/sloptls-hooks-probe.py`): every test-only public item (a manifest;
    every item in the source whose attribute mentions `sloptls_test_hooks` must be in
    it) is used by a probe crate that must compile against the hooks rlib and fail to
    compile against the production rlib with an error naming it; a control probe must
    compile against both. Shown not to be vacuous in scratch copies: removing the gate
    of `Protection::set_sequence`, weakening the gate of `Client::buffer_capacities` to
    `cfg(any(sloptls_test_hooks, not(sloptls_test_hooks)))`, and adding an unlisted
    gated method each made it FAIL. `sloptls-test.sh` also checks by symbol that the
    hooks' symbols are in the hooks rlib, `sloptls-trace(-ubsan)` and `sloptls-fuzz`
    only, and `rsa_verify_test_entry` in the trace programs only.
  - `sloptls-fuzz` tls families (`tls-fuzz.rs`; count/4 handshakes, count/16
    post-handshake inputs; `sloptls-fuzz SEED COUNT tls` runs only these): 12 server
    setups (both suites; X25519, P-256 after a HelloRetryRequest, with a cookie; with and
    without CertificateRequest; the server signs with Ed25519 only, slopcrypto has no
    RSA or ECDSA signing, the loopback covers those keys); every input delivered in a
    random call order (receive chunk, read size, eager or lazy reads, position of
    `receive_eof`). Oracles: message mutations give the reference result (data,
    final read, closure, error, every byte the client sent) iff the server bytes are
    unchanged, else a failure with nothing delivered and, unless only bytes after the
    intact handshake were added, before the client's Finished; record mutations are
    classified before they are applied — harmless (plaintext legacy_record_version,
    change_cipher_spec at an aligned boundary before the server's Finished, bytes or a
    repeated close_notify after close_notify) must give the reference result, harmful
    (any other bit or header change, a protected record's version, CCS elsewhere, an
    empty or unknown record, truncation, a dropped, repeated or swapped record) must
    fail having delivered exactly the data of the records before the first affected
    one, with the alert as the client's last record, and before the client's Finished
    when the record is part of the handshake; unchanged messages re-fragmented with
    padding give the reference; post-handshake semantic mutations with exact results
    (request flipped, request_update 2–255, wrong KeyUpdate length, ticket fields
    changed, empty ticket, another message type) and byte-level ones (the reference, or
    a failure after exactly the first data record). The PASS line has the counts per
    setup and per oracle; minimums are enforced from 1,000 inputs on.
  - `make sloptls-loopback-run` (part of `make check`): `scripts/tests/sloptls-loopback-test.py`
    runs `openssl s_server` on 127.0.0.1 and relays its TCP connection to the standard
    streams of `sloptls-loopback` (the client opens no socket). Thirteen scenarios:
    ChaCha20/X25519/ECDSA P-256, AES-GCM/X25519/RSA-2048 (RSA-PSS), ChaCha20/P-256 after
    HelloRetryRequest/ECDSA P-384, AES-GCM/P-256 after HelloRetryRequest/Ed25519, each
    with an echo, 1 MiB from the client in one write, 200 one-byte writes, 2,000 lines
    (210 KB) from the server checked by count and FNV-1a hash, and KeyUpdate `K` and
    `k`; one scenario with `-msg` that sees exactly one client KeyUpdate per request on
    the wire, sent with the client's next data;
    the close by the client (close_notify both ways) and by the server (`Q` drops TCP
    without close_notify: the client reports `Truncated` with a `delivered=` count at
    least the 2,000 lines' bytes); an optional
    CertificateRequest (empty Certificate, handshake completes) and a required one
    (the server's certificate_required); a server without ALPN (`-tls1_3` without
    `-alpn`: refused with no_application_protocol, which s_server reports as alert 120,
    D-117 T-3 as answered on 2026-12-11; from 2026-12-07 to 2026-12-11 this scenario
    expected the connection to be accepted); an anchor file with a block that is not a
    certificate (a WARNING line, then connected); wrong host name, untrusted CA, expired certificate (s_server reports the client's
    alert 42, 48, 45 too); a TLS 1.2-only server (it refuses the TLS 1.3-only
    ClientHello with protocol_version). It needs the `openssl` command (check-env) and
    fails if it is missing; the client is a harmless test program (only local
    processes and the loopback interface).
  - Part 4 mutants (D-117, 2026-12-07, single changes in a scratch copy, each run
    against `sloptls-test`, `sloptls-trace` and `sloptls-fuzz 0x5115 4000`): fifteen,
    all detected. First failing named check: Finished not compared ("Finished
    corrupted"; 6 checks, and the fuzz oracle "connected with changed handshake
    messages"); CertificateVerify skipped ("CertificateVerify signature wrong"; 12);
    EncryptedExtensions missing from the transcript (every handshake; 13, trace 32,
    fuzz); nonce without the sequence number ("RFC 8448 3: server application data
    record (sequence 1)"; 3, trace 8); sequence number not incremented on send (27,
    trace 5, fuzz) or on receive (28, trace 10, fuzz); downgrade sentinel ignored ("TLS
    1.2 downgrade sentinel"; 4); a plaintext handshake record accepted after ServerHello
    ("plaintext handshake after ServerHello"; 5); the server name not checked in part
    3's `check_server_role` ("wrong host name" and part 3's chain cases; 30, fuzz); no
    message_hash after a HelloRetryRequest ("RFC 8448 5: server flight accepted"; 2,
    trace 15); KeyUpdate not answered ("client answers with
    KeyUpdate(update_not_requested)"; 5); ALPN protocol not checked ("ALPN protocol not
    offered"; 2); a second HelloRetryRequest accepted (3); the record length limit
    unchecked ("plaintext record of 2^14 + 1 bytes"; 6); extensions not offered accepted
    ("pre_shared_key not offered"; 14). The run found two harness bugs, fixed: a test
    loop that spun once the client had failed, and a fuzz mutation that indexed an
    emptied message.
  - Part 4 fix round 1 (2026-12-07, after merging `a8d6816`): 32 mutants in a scratch
    copy, each run against `sloptls-test`, `sloptls-trace` and `sloptls-fuzz 0x5115
    12000 tls`; all 32 fail `sloptls-trace`. They are the fifteen above (moved to the
    split `client/` files); eleven that restore a behaviour the round fixed (sent
    output prefix kept: "write 16 KiB, consume all but 100 bytes, 6,000 times: output
    buffer <= 399480 bytes (now 134258688)"; KeyUpdate answered on every receive: "60
    KeyUpdate(update_requested) while silent: nothing queued"; `receive_eof` without
    processing, and processing that waits for reads after EOF: "order independence
    (CloseNotify)" (31 checks each); abort wiping unread data: "order independence
    (Nothing)" (17); `close()` during the handshake sending close_notify only: "close()
    waiting for ServerHello" (38); `alert_sent` claiming unsent alerts (2); empty records
    ending a run, no ticket cap, no empty-record cap: "the 33rd KeyUpdate after empty
    records", "ticket 17", "empty record 65" (5 each); legacy_version checked with
    supported_versions (2)); the review's three survivors (change_cipher_spec after the
    server's Finished dropped: "change_cipher_spec after the handshake" (5); application
    data inside a fragmented post-handshake message: 10; additional data with a fixed
    0x0303: "protected record with legacy_record_version 0x0301" (6)); the
    CertificateVerify context constant (57; before the scripted server had its own
    constants this one passed every scripted-server test); and the two the review
    checked against the fuzz (read sequence number not reset at the application keys:
    138; KeyUpdate rekeying the wrong direction: 35). The fuzz alone detects 15 of 32,
    among them both of those two, m11, m13, the context constant and (after its oracle
    required a changed handshake to stop before the client's Finished) Finished not
    compared; the other 17 need an input the random mutations cannot build (a
    CertificateVerify re-signed with the Finished recomputed over it, a TLS 1.2
    ServerHello with the sentinel, a call pattern) and are left to the named checks.
    Fuzz runs, all PASS: the default `sloptls-fuzz SEED 12000` at seeds 0x5115, 1, 2, 4
    (TLS part: 3,000 handshakes, about 250 per setup; at 0x5115: 11 identical and
    reference, 1,028 message mutations refused, harmless record mutations 121 version /
    103 CCS / 195 after close_notify / 94 repeated close_notify, 531 harmful refused
    with the exact prefix, 950 re-fragmented; post-handshake 58/81/64/88/73/82/71/233 by
    class), and `sloptls-fuzz SEED 400000 tls` (100,000 handshakes and 25,000
    post-handshake inputs, 8,186 to 8,542 per setup) at seeds 0x5115, 0x77, 0xdead,
    0x63 (at 0x5115: 261 identical, 32,928 refused, harmless 3,513 / 3,419 / 6,510 /
    3,220, 17,795 harmful, 33,565 re-fragmented; post-handshake
    2,476/2,567/2,535/2,451/2,520/2,484/2,424/7,543). Note: the driver seeds with
    `seed | 1`, so seeds 2 and 3 run the same stream (the round therefore used 4).
  - T-3 round (2026-12-07, owners' answer): a missing ALPN reply is accepted ("no ALPN
    reply" with and without a server_name acknowledgement and after a
    HelloRetryRequest with CertificateRequest: `Alpn::NotConfirmed`, data both ways);
    wrong, repeated and malformed replies are refused (ten named cases); the fuzz has
    16 setups (four with a server without ALPN, whose reference result must report
    `Alpn::NotConfirmed`, the others `Confirmed`). Mutant "any ALPN reply accepted"
    (the reply recorded without any check): `sloptls-trace` fails 34 checks, among
    them all ten refusal cases ("ALPN protocol not offered" first) and "handshake ...:
    negotiated, http/1.1 confirmed"; the fuzz fails its reference handshake.
  - T-3 answered again (2026-12-11, question 138.a: refused). The tests were changed
    first (commit `5f77d3f`) and fail on the code that accepted: the three "no ALPN
    reply" success cases became refusal cases, with a fourth under AES-128-GCM, each
    checking status, alert, `alert_sent`, the alert on the wire (2, 120), the message
    "the server did not agree to http/1.1 (ALPN)", that nothing was negotiated and that
    `write` is refused (`sloptls-trace`: FAIL 28 of 858 checks before the fix, PASS 858
    after); the loopback scenario with a server without ALPN expects
    no_application_protocol again (FAIL "timed out waiting for client event ERROR",
    12 of 13, before; 13 of 13 after). The fuzz is back to 12 setups, every server
    confirming ALPN and every reference result required to report
    `Alpn::Confirmed(b"http/1.1")` (a refusing setup has no successful reference to
    mutate); the refusal itself is covered by the named cases. The ten wrong, repeated
    and malformed reply cases are unchanged.
  - Maintainer's P2s (2026-12-07), tests committed before the fixes and failing on the
    code of `7889d11` (with only the test-build observation added; 14 failed checks):
    `receive_limits` in `tls-limit-cases.rs` (AES-128-GCM: received sequence 2^24 − 1
    accepted, 2^24 refused with internal_error and nothing delivered; a KeyUpdate at
    2^24 − 1 starts the new key at 0, which then has the same limit; ChaCha20-Poly1305's
    bound stays the sequence space, `records`); `record_storage` in `tls-io-cases.rs`
    (both AEADs, contents of 1, 100 and 16,384 bytes, starting capacities 0–7 and the
    content length to 29 more: the buffer has room for the whole record when the
    plaintext is copied, which `Protection::grew_with_plaintext` observes in the test
    build independently of the allocator; after a forced failure,
    `Protection::fail_next_seal`, the output is as before and the record's span is
    zero). What this cannot show is in docs/sloptls/README.md §10.9. The loopback has a 13th
    scenario: an anchor file whose first block is not a certificate gives a WARNING
    naming line 1 and the connection still succeeds.
- No QEMU suite for sloptls: it makes no system calls besides memory, so the host run
  executes the same static binary a VM would (D-115, and for part 4's library D-117;
  the loopback suite uses only local processes). The TLS client gets system tests
  with part 6 (the `spam repo` commands, D-120; Stage 8 criteria 7 and 11); part 5
  (D-119) is the download library and runs on the host like PR #111's.
- `make slopsh-fuzz` (part of `make check`) — feed 12,288 seed-generated inputs
  to the UBSan build's `-n` syntax-only stdin path. Byte and token sequences,
  valid and deliberately incomplete grammar, and truncated and mutated
  commands exercise the lexer and parser without running the input. The test
  requires at least 10,000 distinct inputs and enforces 2 seconds per input
  and 90 seconds overall (`SLOPSH_FUZZ_TOTAL_LIMIT=N` overrides it; the slopcc build's
  target passes 300). The report lists the seed, counts and run time;
  failures include the case number and literal input bytes (D-041).
- `make userdb-fuzz` (part of `make check`) — generates 10,000 deterministic identity
  database files (seed `0x6A10`) and feeds every file to the passwd, group and shadow
  parsers through a host-only `libc-test` mode. It runs the debug, UBSan-trap and
  default builds under a 510-second limit per build (`USERDB_FUZZ_TIMEOUT=N` overrides it), requires every generated regular file to be enumerated and the full count reported,
  and writes a report. The corpus mixes valid and malformed fields, CRLF, NUL bytes,
  comments, 4 KiB boundaries, 256/257-member groups and random tails (#2c, D-047).
  The limit is a hang guard by D-081's rule, 4x the slowest measured run rounded up to
  30 s. The debug build's time depends on the order in which the directory lists the
  files. Since PR #296 a growing shadow buffer is copied and wiped instead of passed to
  `realloc`; measured on an x86_64 host on 2026-12-17, 10,000 files took 70-77 s in
  random orders (12-28 s before it) and 126 s largest first (1.6 s before). CI took 15 to
  75 s. The other two builds take about 1 s. Not measured on the D-070 host.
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
  error is reported and the new file is in place (D-086). The configured nameservers
  that `slopnet dhcp` restores are read through `slopnet-parser-test config-nameservers`
  from scratch configuration directories: file and line order, IPv4 and IPv6, no files
  or no directory, a malformed address and more than three nameservers.
- `make hostcaps-test` (part of `make check`) — unit tests of
  `scripts/tests/hostcaps.py`, the guard for host cases that expect `EPERM` from the
  kernel (`slopnet-test`'s permission checks, `slopbox-test`'s `insmod` check). It
  reads `CapEff` and `CapAmb` from `/proc/self/status`. The tests feed it made-up
  status texts: each of the 64 bits alone in either set, the other sets, root, and
  missing, repeated or malformed fields, which count as "held" so that an unknown
  state skips the case (D-084).
- `make httpfixture-test` (part of `make check`) — unit tests of
  `answered_status()` in `tests/spam/httpfixture.py`, which the SPAM HTTP suites use to
  tell whether an error message reports an HTTP status ("server answered 404", "the
  server answered HTTP status 404", stale short "HTTP 404"). Messages also carry
  addresses, so a port or another number that contains the code (`127.0.0.1:40487`,
  `.../404/...`) must not count, nor must a longer code (4040). It also scans every
  Python test under `scripts/tests/` and `tests/` and fails on a bare substring test of
  a registered HTTP status code (`"404" in message`, `"404" not in message`); counts
  such as `"256"` are not status codes and pass.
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
- `make slopsh-bench` — optional host benchmark: startup, one slopbox command,
  a 1,000-line script, a 4.25 MB text pipeline and RSS from `/proc/PID/smaps_rollup`.
- `make run-test-slopinit` — boot slopinit and run the end-to-end service, journal,
  orphan, stop-timeout, oneshot start-timeout, busy-output drain, per-service identity
  (uid/gid/groups, passwd environment, root-only file denied, no root regain, missing
  user/group units fail) and poweroff checks, plus the slopsh `-c`, kernel shebang and
  text pipeline tests against real slopbox commands. The journal checks also kill
  `sloplogd` mid-run and start the `outage` oneshot while PID 1 waits to restart it
  (`restart_delay = 2` in the test logger unit); after the restarted daemon answers,
  the queued record and the overflow drop note must be in the journal (#163).
- `make run-test-slopinit-reboot` / `-sigterm` / `-sigint` — the same boot with a
  `slopctl reboot`, SIGTERM poweroff or SIGINT reboot ending. In the SIGTERM boot the
  selftest first leaves PID 1 waiting for `notify-hang` (`ready_timeout = 3600`), so the
  poweroff must interrupt a start wait (D-061); `scripts/run-qemu.sh`
  accepts `EXPECT=poweroff|reboot` and records it in the report. Every slopinit
  runner target also sets `UNEXPECTED_PATTERN="slopinit: umount "` so any shutdown
  unmount failure fails the suite (#161; D-172).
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
  and DNS checks, as root and as `sloptest`, and the `resolv.conf` owner checks. The
  DHCP configuration also has a static `nameserver = 10.0.2.4` fallback. At the end
  the guest stops the `dhcp` unit with `slopctl stop dhcp` and checks that the lease
  address and default route are gone and that `/etc/resolv.conf` lists `10.0.2.4`
  instead of the lease's `10.0.2.3` (issue #138, D-187).
- `make slopgfx-test-run` (part of `make check`) — host tests for `slopgfx`'s colour
  parser and packing (XRGB and 16-bit channels), full-surface fill, clipped
  rectangles, Bresenham lines, P6 PPM decoding (comments, `maxval` scaling, truncation,
  trailing bytes, pixel/file limits, non-P6), BMP decoding (orientation, padding,
  alpha, masks, invalid headers and every truncated V4 fixture prefix),
  PNG filters, split IDAT, transparency, truncations, CRC damage,
  stored/fixed/dynamic DEFLATE and limits. Both graphics host targets run
  `scripts/tests/gfx-png.py`: it constructs checksummed chunks, compares
  decoded RGB bytes over blue, tests chunk ordering and DEFLATE rejection
  rules, and compares 500 deterministic Python zlib streams byte for byte.
  A guard page follows each decoder input. Fixtures include a complete
  over-limit image, Paeth's upper-left choice, a repeat after the end-of-block
  code length and a stored block missing its entire payload.
  Each stream must also fail with a destination one byte short, leaving
  the byte beyond the supplied size intact. Other tests cover RGB blit clipping, fit and integer
  zoom (sample centres, one-pixel axes, clipping and padding), the original 5x7 font
  (table invariants, descender baseline, `?` fallback, inked metrics, exact pixels,
  scale, newlines, clipping and no wrap past the unsigned int maximum), the `--hold`
  wait (deadline, a held signal, and a clock that fails at the start or during the
  hold, #151) and 10,000 mutated seed buffers in normal and UBSan builds. The same run
  also covers `sloplibc`'s `mmap`/`munmap` (anonymous and file mappings, `EINVAL` and
  `EBADF` paths) and `ioctl_int` (`EBADF`, `ENOTTY` for a regular file) in all four
  libc builds.
- `tests/slopgfx/lifecycle.c` runs 128 deterministic display sessions over
  socket pairs in both host builds. Each seed varies focus, resizes and input,
  ending with close, EOF, a stale serial or invalid commit arguments. It checks
  alternating slot ownership, replacement and discard serials, retained
  first/last pixels after slot mutation, incremental versus full
  composition and the surviving window's focus. Failures print the seed.
- The normal and UBSan `slopgfx` host suites also link G4a's `scene.c`:
  compare 72 incremental moves with a full pixel reference, including stride
  padding; check raise, idle, close, short buffers and damage-list overflow.
  G5a adds real Unix socket pairs, short/long and corrupt packets, state ordering,
  release, stale serials and mutation after release. Stall the first frame for
  32 presses, verify that the first 16 drain in order, then check fresh input
  and detection of a closed socket on the same connection. The
  libc filesystem suite checks that sealed buffers resist both changes of size.
  WM1–WM3 exercise hidden resize commits, restoration, taskbar clicks at
  640 pixels with a script grant, window limits, menu input and slot reuse.
  Text Fields checks cover ordered keys and discarded clicks during resize,
  End/Home caret pixels and mouse placement on a scrolled 64-cell line at
  356 pixels, stale SET rejection before dispatch and stderr from `slopui get`
  for controls belonging to the other app.
  Terminal cases cover split and malformed UTF-8, Polish glyph pixels, styled
  soft wraps spanning history, hard breaks, cursor mapping and a one-cell resize.
  Resize after a coloured `CSI 1 K` or `CSI 1 J` and after replacing an
  automatic wrap with an explicit newline.
  Font checks distinguish each visible Latin-1 cell from the fallback and
  measure box joins, stroke widths, shading density and clipped blocks.
  Feed decomposed accents across PTY reads and resizes, including when
  the previous letter has moved into scrollback. Verify colour, delayed
  wrap, unsupported combinations and interrupted pairs.
  Check that pre-HELLO presses are discarded and the six benchmark layers
  preserve both clients and the full-size wallpaper.
  These tests do not exercise a display device or measure frame times.
- `make run-test-gfx` (part of `run-tests`, 300 s limit) — boots `gfx-initramfs` through its real
  target `make run-gfx` with `QEMU_DISPLAY=none` and QMP
  (`scripts/tests/gfx-test.py`). The image loads the booting kernel's `bochs.ko` from
  the D-071 module set; the test checks `/dev/fb0` and `/dev/dri/card0`, runs
  `slopgfx info` (1280x800, 32 bpp, stride 5120), paints the screen red with
  `slopgfx clear ff0000 --hold 3` while the VT is in `KD_GRAPHICS`, captures a QMP
  screendump and requires three sampled pixels to be red; then it loads the centered
  `/etc/slop/test.ppm` with `slopgfx image --hold 2`, captures a second screenshot and
  checks its red, green and yellow pixels, runs `slopgfx mode` and requires `mode text`.
  Reject conflicting or invalid scale options, check 3× zoom geometry, then inspect
  the fitted image's black bars and colour boundaries in a QMP screenshot.
  Require the third capture in a stale, partial and complete sequence, and
  reject a permanently partial display. For the centered PPM, fit and text
  checks, wait up to the two-second hold for all samples in one frame.
  For the three-pixel V4 BMP at 16× wait up to the two-second hold for
  all six samples in one QMP frame. Check the margins, opaque red,
  half-alpha green blended to `(0,128,127)`, transparent white and VT release.
  Drive `view` with QMP keys and inspect the controls, zoom, pan, recentre,
  actual size and fit. Check split-IDAT PNG alpha against blue. Verify VT
  restoration after Esc, Q and SIGTERM;
  it requires `slopgfx text --hold 2` to be refused and `slopgfx text -- --x` to draw a
  17x7 box; then it draws `SLOP GFX` at scale 2 in green with `slopgfx text --hold 2`,
  captures a third screenshot and checks the centered 94x14 box, its S/G/X glyph
  pixels and the X's right edge on the box's last column; a
  background `clear --hold 30` interrupted by SIGINT must restore text and report
  exit 130. G4b starts `slopgfx desktop` from the serial shell and reads
  `/proc/PID/stat` for the shell and both clients. Each client must have a
  different session ID from the shell and `tty_nr` zero. The test checks title
  bars and cursor in a QMP screenshot, drives PS/2 press/drag/release on both windows, checks stacking
  and exposed pixels. G5a checks both client buffers, Alt-Tab focus and Enter,
  stops one counter, clicks the other, kills the stopped client, checks the
  surviving counter and closes it with X. G5b also closes a running and a
  stopped client with Alt-F4, checking focus and Enter on the survivor.
  A corner drag grows a client and tests a click beyond its old bounds.
  Maximise via the title control and restore via Alt-F10 check panel bounds,
  the resized geometry and counter state. Shrink to minimum verifies exposure.
  Reject an app path before leaving text mode, then run Counter beside Palette.
  Check keyboard and swatch selection, close Palette and activate the surviving
  counter. A single-app session must report just one client and centre its window.
  WM1–WM3 open a third counter and check focus on close, relaunch after
  the last exit, minimise and restore by number, fill the remaining four
  slots with PTYs and verify shell output survives a refused seventh launch.
  Read a UTF-8 file in a 29-column PTY and check that `e` + U+0301 fits
  in column 29, `Ł2` wraps, and maximising rejoins `éŁ2`. Send Shift+right Alt+L and
  check the shell echoes `Ł` in its output. Check that the top stroke of
  `┌─┐` is continuous across both character boundaries in the framebuffer.
  In canonical mode, type `ł`, Backspace, `7`, Enter and Ctrl-D into `cat`
  and verify via the serial console that the file contains exactly `7\n`.
  Close a script's target, relaunch in the same slot, then verify the old
  script cannot inspect or press the new counter.
  Pause a single counter, try Enter, change language, resume and verify
  both the unchanged value and the next enabled activation.
  In the graphics image, check Esc, both field limits, wrong password,
  root, locked and expired accounts, mandatory password renewal with the
  correct password (`renew`), prompt death, repeated SIGTERM and VT
  restoration. Check diagnostics, masked cells and `/dev/vcs1`. Log in as
  Alice after clicking Apps during login; check the pointer and closed menu,
  `id -u` glyphs, `id`, supplementary groups and the login environment.
  Kill the supervisor last and verify both descendants exit without input.
  Exercise SlopPad split/join, rejected typing and paste, unchanged saves,
  name exhaustion and cleanup after a one-byte RLIMIT_FSIZE on the host.
  In QEMU set a Polish line by script, type another, hold Ctrl+S for
  1.4 seconds, save again, edit and save. Read both UTF-8 copies back
  from the guest shell and check that the edit used the second name.
  Drive `/etc/slop/files.sl` to select `alpha.png`, refresh and go up.
  Check keyboard navigation, disabled Up at root and read-only rejection.
  Host checks cover invalid paths, wrong target and mismatched commits.
  Both graphics host suites also run `tests/slopgfx/files.py` in a private
  scratch directory. Check ordering, symlinks, failed navigation, deleted
  ancestors and the 64-cell and 512-entry boundaries. Run as a non-root
  user to exercise traversal through a search-only parent.
  Run `/etc/slop/fields.sl`, verify both Polish text values, caret and
  selection pixels, cut/paste, replacement and read-only rejection. Host
  tests cover editing at capacity, malformed UTF-8 and field packets.
  Verify the next desktop has no clipboard, cut Polish text, close the
  source and paste into the remaining window. Host checks include invalid
  selection ranges and a paste that loses focus before dispatch.
  Check Counter focus borders and disabled-button skipping using Tab,
  Space, Shift+Tab and Enter. Check that clicking Pause clears the Language
  outline and a scripted pause/resume clears the dark Increment outline.
  Host tests check all four edges on both Increment backgrounds.
  G6 runs `/etc/slop/counter.sl` to pause, translate, resume, loop over
  clicks and read the committed label and value. Verify read-only denial
  for pause and increment. Run `slopui` against the partially covered counter and
  checks the focused sibling's marker and value before closing it. Test
  stale generation, read-only denial, wait timeout, translation while paused,
  disabled press, wake on resume and F8 revocation including the panel marker.
  Stop the script at a barrier and then the client to force an unknown
  outcome after dispatch. Resume the client and verify only one physical
  Enter is counted. Socket-pair host tests use an explicit clock to check
  expiry, no retries and timeout before versus after dispatch.
  G7a runs `slopgfx bench` in the same VM and checks Esc interruption, frame count,
  metric fields, successful exit and text restoration. Timings are not
  pass/fail thresholds. Host tests check the exact area and visible pixels
  after a diagonal drag and a shrink.
  G7b checks 32 alternating, padded scanouts against full redraws and
  rejects stale or wrong-CRTC completion records. On bochs-drm, QMP checks
  a KMS client update, cursor-only flip, drag, normal restoration, reacquiring
  DRM, renderer death and a subsequent fbdev session. Holding card0 in the
  serial shell forces fallback. After releasing it the benchmark must report
  `input_to_event_us`, not just the fbdev metrics.
  G8a compares every scaled Bars pixel, gutters and row padding against
  the full-screen drawing routine. QMP checks Enter, click and maximise.
  G8b `slopgfx-test-run` also sends malformed records and a complete
  Wayland lifecycle over private streams to a separate host adapter.
  The raw client uses padded rows and checks deliberate rejection (66 for
  headers, 65 for requests), including pool and buffer limits, extra fds and
  unaligned sizes. An adapter crash, transport failure or timeout fails the test.
  Optional `make gfx-wayland-test` uses an external libwayland-client
  process and compares both complete composed frames against the expected
  patterns, checking pointer coordinates, releases and callback counts.
  G8c checks malformed X11 lengths and IDs, bridge death, a fresh resource
  namespace and partial image upload on the same desktop. `make gfx-x11-test`
  exercises expose, button events and WM_DELETE_WINDOW via Linux XCB.
  G8d compares complete images and exact transmitted bounds for one-pixel
  corner updates, disjoint changes and identical snapshots. The external
  Wayland test expects a 3×3 response to the click, then no third upload.
  The terminal tests cover grid bounds, split escapes, scrollback,
  keyboard bytes and asynchronous readiness during a pending frame.
  QMP reads rendered glyphs for edited commands, uid 65534, delayed
  output and recovery from Ctrl-C. Also check maximise, focus changes,
  shell exit and closing a terminal beside a working counter.
  Other sessions test Esc, renderer death (status 137), Ctrl-Z and F2
  followed by a switch back from tty2. Each must return to text
  before poweroff. No window is needed.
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
  (`config/slop/services-vga`: slopsh pinned to `tty1`, no serial shell), started
  through `make run-vga` with `QEMU_DISPLAY=none` and a QMP socket by the same script
  (`RUN_TARGET=run-vga`). Commands are typed on `tty1` with QMP `send-key` and redirect
  their output to `/dev/ttyS0`: a marker typed as `vga\ok`, `readlink /proc/self/fd/0`
  (must be `/dev/tty1`), then `tty2` is allocated, the foreground VT is switched to it
  with Ctrl-Alt-F2 (the shell reports `/sys/class/tty/tty0/active` = `tty2`), the
  shell exits, and after Ctrl-Alt-F1 a second marker must answer from the restarted
  shell; it powers off from `tty1`. Without `tty = tty1` in the unit (the old
  `/dev/tty0` behaviour) three of its checks fail. 8 checks, 44.18 s under KVM against
  the 180 s deadline on 2026-12-10 (D-124).
- `make run-test-login-termios` (part of `run-tests`) — boots
  `build/login-survivor-initramfs.cpio`, the console-login image plus the test-only
  helper `tests/login/tty-survivor.c`, through `make run-login-survivor`
  (`scripts/tests/login-termios-test.py`). It checks that each session's terminal
  state is reset by the next getty: Ctrl-C at `Password:` (ECHO), `no-icrnl`,
  `verase-a`, `iuclc` with an upper-case password, suspended output (`tcooff` and Ctrl-S),
  a hostile value in every termios field checked against the complete baseline,
  and `no-cread`; it also checks that a login succeeds after each case, logs in as
  root and powers off cleanly (issue #135). The host authentication suite also
  verifies Ctrl-S recovery on a private pty and two successive CRLF reads.
- `make run-test-login` — launches `make run-login` and drives the Stage 6 #5b console
  (`scripts/tests/login-console-test.py`) through the shared D-216 verifier:
  unknown user, wrong password, the two-second
  failure delay, no password echo, a locked account, the successful session's environment
  and passwd-backed `id`/`whoami`, `pwd`, terminal, setuid `passwd` with cross-user and
  wrong-old-password refusals, a password change, logout back to the login prompt,
  old/new password verification, root login, `/etc/shadow` read as root (every hash,
  the fixtures and the one `passwd` just wrote, carries `$pbkdf2-sha256$600000$`; the
  shipped count, D-045), a wrong old password refused only after at least 1.8 s and
  not echoed, the new password not echoed, and,
  after alice's `passwd`, `/etc/shadow` root:root, mode 0600, one link, with no
  temporary file or intent record left in `/etc` (D-083), the `login` failure records
  in `sloplog`, and a clean poweroff (D-048). D-194 adds checks through the real
  `login`/`passwd` binaries: `/etc/.slopuser.attempts` root:root 0600 single-link with
  no temporary file and no leftover records, six parallel login failures with no state,
  successful login despite expired, malformed, symlinked and non-root-owned state,
  and no mutation by login. The report records the
  accelerator, the deadlines and the time of each PBKDF2 step (D-081), and the
  requested and booted image; the first check is that they are the same file. Since D-188 it also
  checks surviving same-session and detached `setsid` descendants after normal
  logout and SIGKILL, refused unprivileged console reopens, the new session's
  controlling terminal and PID 1 console logs after `vhangup`.
- `make run-test-passwd-lock` (part of `run-tests`) — boots the test-only
  `passwd-lock-initramfs.cpio` (the console-login image plus `slopuser` and the audited
  `passwd-lock-probe` test helper, two QEMU CPUs) and drives
  `scripts/tests/passwd-lock-console-test.py`. The probe runs the unmodified
  production `/bin/passwd` (asserted mode 4755, root:root) as alice, uses the
  caller's permission to SIGSTOP it at the prompt, then root to freeze it while
  holding the pending verification lock, locked, staged and renamed. After dropping
  to alice the probe must receive EPERM for SIGSTOP at all four protected stages.
  After verification resumes root must be able to reset another password.
  A waiting root group edit must finish
  after root resumes the holder. After `waitpid` confirms a stop, the probe
  checks the lock and, for database updates, the shadow inode and staging
  state again. If the child advanced past the target, root resumes it and
  waits for a successful update. The staged kill case forces both an exit
  before SIGSTOP and a stop after rename (#451). The probe must undo each
  completed change with another real `passwd` before retrying, so readers
  and the next edit still use the original password.
  The test also checks:
  at the prompt a concurrent edit succeeds without waiting for the lock;
  at the three lock-holding stages a concurrent edit gives up after the real 10 s
  timeout with the exact message and writes nothing; readers (`id`, `whoami`,
  `/etc/passwd`), a stopped-holder root inspection (the staged file is root:root
  0600, readable by root only, and contains no plaintext password) and the real
  `/bin/login` work while the lock is held; alice cannot read `/etc/shadow` or
  `/proc/PID/mem` or the staged file, and cannot change root's password; SIGCONT and
  SIGKILL recover to the documented state and cleanup at every stage; the new hash is
  active at the rename and the old password is rejected afterwards; final
  `/etc/shadow` metadata is root:root 0600 one link with no temp files; clean poweroff
  (issue #119, D-196). The report and log are
  `build/reports/passwd-lock-*.txt` and `build/logs/passwd-lock-*.log`.
- `make run-test-slopinit-ubsan` (part of `run-tests`) — the slopinit self-test image
  rebuilt with `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan` and
  `slopsh-ubsan`; it must print the normal 144-check `slopinit-selftest: PASS` banner,
  power off and show no kernel panic or UBSan trap (D-056).
- `make run-test-login-ubsan` (part of `run-tests`) — the console-login image with
  `login-ubsan`, `passwd-ubsan`, `slopbox-ubsan`, `slopsh-ubsan`, `slopinit-ubsan` and
  `sloplogd-ubsan`, booted through its own target `make run-login-ubsan`
  (`RUN_TARGET`); all 114 login/passwd/console-session checks must pass, including
  that QEMU got the UBSan image. Both UBSan console suites get 70 s per PBKDF2 step instead of 25 s (see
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
  slopbox/slopsh, the root/alice fixtures from `config/slop/stage6-overlay`, the
  `services-stage6` units and the test-only `stage6-journal-record` and
  `stage6-crash-writer` programs. It uses a
  fixed UUID/hash seed, mode/ownership fixes inside fakeroot and `SOURCE_DATE_EPOCH=0`;
  two clean builds are byte-identical.
- `make stage6-journal-test` (part of `check`) replays a delayed logger and
  a failed write with stale console echo. Both Stage 6 suites retry missing
  or refused connections for up to 30 seconds within the boot deadline.
  The crash suite requires a successful send and a fresh `sloplog` response.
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
  record that `sloplog` returns. Login can precede the journal socket: retry
  only `ENOENT`/`ECONNREFUSED` at connect, before any write. Read back the
  service, PID and message. A socket write can precede ingestion: repeat
  only an empty query within the same 30 seconds. The root write probe uses
  `WRITE_TIMEOUT` like the durable acknowledgements. `make stage6-journal-test`
  replays a slow root write, startup, empty and failed queries, write failure,
  a wrong service and a shell history echo containing the marker.
  Boots 1-3 then start `stage6-crash-writer write`
  (64-byte records, fsync every 16, a temporary state file renamed into place and the
  directory fsynced, then a `durable N` line) and SIGKILL QEMU at a fixed pattern:
  after 1, 4 and 12 `durable` lines plus 0, 0.5 and 1.5 s. The writer must still be
  running at the kill. Boot 4 also logs in as alice and must power off cleanly. The
  exact cut point varies with timing; what the suite does does not. The same scenario
  against an image built without the journal is recorded in D-080.
- In `run-test-libc` and `run-test-libc-ubsan`, PID 1 forks a child that writes
  to a `PROT_NONE` page. The parent requires `SIGSEGV`. The host suite checks
  the page size, alignment errors, adjacent page and permission restoration
  without deliberately faulting.
- `make run-test-rust` (part of `run-tests`) — boots `rust-test` as `/init`: it runs its
  sixteen checks (including the Rust worker) as PID 1, prints `rust-test: PASS (16 checks)`
  on `ttyS0` and powers off through `slop_reboot`.
- `make run-test-rust-std` (opt-in only; **not** part of `make check` or
  `make run-tests`, D-167/168) — requires a local
  `RUST_SRC_ARCHIVE=/path/to/rust-src-1.100.1.tar.xz` (SHA-256 in
  DEPENDENCIES.md) and host Rust 1.100.1. `rust-port/build.py` extracts the
  official source under `build/rust-port/`, injects the `rust-port` adapters,
  builds the 13 target archives, compiles `tests/rust/optional-std.rs` with
  `rust-port/platform.c`, `tests/rust/optional-init.c`, sloplibc `start.o` and
  `libsloplibc.a`, and checks the link map against the expected inputs plus the normal ELF
  audit (7/7) with `--rust-std-guest`. The base audit rejects any input under
  `build/rust-port/` and `build/rust-native-toolchain/`; `--rust-std-guest` lifts that rejection
  only for a binary resolving to `rust-port/guest`. `make run-test-rust-std`
  then boots a dedicated initramfs where
  the wrapper creates `/dev/null`, brings up loopback, runs the Rust `std`
  guest in a child and compares its exact output. The guest checks `println!`,
  `thread::scope` with `Mutex`/`Barrier`, four worker TLS destructors,
  `std::io::pipe`, args/env/current_dir, filesystem operations, `Command`
  output/status/ENOENT, TCP echo with `ToSocketAddrs`, UDP loopback and the
  main TLS destructor. Issue #280 adds the review regressions: descriptors 0 to
  2 closed at exec start must be reserved with `/dev/null` before `main`; a
  signal storm during a full-backlog `connect_timeout` must keep its monotonic
  deadline; signals during `Command::output()` must not lose the pipe read
  (EINTR is retried); and a failed `ReadDir` must close once and return `None`
  on later calls (the guest link wraps `slop_std_next_dirent` and
  `slop_std_closedir` in the test fixture for the fault injection). #286 checks
  `ReadDir: Send + Sync`, four Linux error kinds, 1025-element reads and writes,
  failed exec after closing standard descriptors and large simultaneous stdout
  and stderr. The guest wraps `read` and `slop_std_spawn` to inject EIO and
  count threads. `waitpid` must report ECHILD after capture errors. Expected:
  `rust-std: PASS`. The base build and images never invoke or link this test.
  `tests/rust/optional-init.c` has a local `-Wanalyzer-fd-leak` suppression for
  the intentional redirected child standard descriptors; both C files pass
  `gcc -fanalyzer`.
- `make rust-linker-test` (part of `make check`) builds the linker with host
  rustc and checks archive selection, `-l`/`-L` search in either order, options,
  layout, relocation bounds, TLS, IFUNC, wrap, umask and failed writes. Since
  #280 it also rejects duplicate global definitions, PC32 overflow, unpaired
  TLSGD and corrupted relocation sections followed by another code object; it
  checks written R_X86_64_64/PC32 relocated values with a trailing code object,
  TLS symbol offsets and TPOFF32/64 data values, and the 16-byte TLSGD here-relaxed
  value. The synthetic package policy suite has one bad fixture per rule
  (PT_INTERP, PT_DYNAMIC, symlink, undefined symbol, host string and a missing
  required file), each checked for its exact error code. #286 adds W+X,
  REL/CREL, common/weak conflicts, non-regular outputs, verbatim `-l:`,
  both strip modes and native objects added to or substituted in an `.rlib`.
  A simulated `rustc -vV` change must invalidate both bootstrap caches.
  No guest needed.
- `make rust-native-package` (opt-in only; **not** part of `make check` or
  `make run-tests`, D-167/D-169) — requires the local
  `R6_SRC_ARCHIVE=.../rustc-1.100.1-src.tar.xz` (SHA-256 in DEPENDENCIES.md) and
  host Rust 1.100.1. `rust-port/compiler.py` extracts and patches the official
  source under `build/rust-native-toolchain/src`, builds the static-Cranelift native `rustc`,
  populates the public target `std` sysroot, builds the original
  `rust-port/rust-slopld.rs`, audits both link maps and unstripped
  executables, strips the two executables, gzip-compresses the
  standalone `.rmeta` files, runs `scripts/rust-package-audit.py` on the exact
  payload (static ELF checks, native objects, rlib archives, compressed
  metadata and the 256 MiB unpacked limit) and signs
  `build/rust-native-toolchain/rust-1.100.1-x86_64.slpkg` with the deterministic test-only key.
  Nothing is vendored or placed in a default image.
- `make run-test-rust-native` (opt-in only; **not** part of `make check` or
  `make run-tests`, D-169) — builds the package and initramfs, then boots
  `tests/rust/native-init.c` as PID 1 in QEMU (`QEMU_MEM=2048`,
  `RUST_NATIVE_TIMEOUT` default 600 s) with no toolchain installed. As uid 1000
  it first checks that `rustc`, `rust-slopld` and `~/.local/lib/rustlib` are
  absent, runs `spam install` and `spam verify` for the signed package, checks
  `rustc --version`, compiles and links `tests/rust/native-hello.rs` with the
  packaged `rustc`/`rust-slopld`, runs it and checks `native rustc: hello`,
  `threads ok` and `fs ok`, removes the package, checks that
  `~/.local/bin/rustc`, `~/.local/bin/rust-slopld` and `~/.local/lib/rustlib`
  disappeared and runs the base `slophello`. Expected:
  `rustc-native: PASS`. The guest needs `/proc/self/exe`, `/dev/null` and a
  writable home/tmp directory, which the fixture sets up. Limits: no proc
  macros, Cargo, self-hosting, unwinding or guest inline assembly (no assembler
  in the package).
- `make run-tests` — runs every QEMU suite (forty-six: `run-test`,
  `run-test-libc`, `run-test-libc-ubsan`, the five slopinit suites, `run-test-slopsh`,
  `run-test-slopbox-find-race`,
  `run-test-vga`, `run-test-vga-shell`, `run-test-gfx`, `run-test-login`,
  `run-test-login-termios`, `run-test-passwd-lock`, the two
  slopnet suites, `run-test-stage6-disk`,
  `run-test-stage6-system`, `run-test-stage6-crash`, `run-test-userdb-recovery`,
  `run-test-rust`, `run-test-spam-unit`, `run-test-spam-core`,
  `run-test-spam-sandbox`, `run-test-spam-build`, `run-test-spam-repo`,
  `run-test-spam-http`, `run-test-spam-https`, `run-test-spam-publish`, the three
  UBSan images, and last the slopcc build's eleven: `run-test-libc-slopcc` and
  `run-test-libc-slopcc-debug` (D-145 choice 13), 14j's five (D-149 choice 11) and
  14k's four UBSan suites (D-150 choice 17), and 14n's `run-test-slopcc-package`
  (D-219), so that their failure hides no
  default-build suite). The default suites can run in parallel (D-189).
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
  - 390 s `run-test-slopcc-package` (Stage 8 #14n, D-219): 96 s under TCG on the Mac
    (2026-12-20, 49 checks, another container busy), 4 x 96 = 384 → 390. The 42-check
    version took 73-88 s (360 s). 15 s under KVM in CI. No x86_64 TCG measurement yet.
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
  - 60 s `run-test-spam-https` (Stage 8 #13 part 6, D-120, one boot; the certificates
    and the repository are made and served by the host before the boot, outside the
    deadline; release 2 is published during the boot when the guest asks): the Mac
    under TCG in the dev container, 11 s and 12 s (2026-12-07) → 4 x 12 = 48 → 60, the
    minimum. No x86_64 TCG run yet; a slower one raises it by the rule.
  - The suites of the slopcc build (Stage 8 #14j, D-149 question C), whose programs are not
    optimised, by their own measurements: the Mac under TCG in the dev container,
    2026-12-20, one suite at a time (docs/slopcc/README.md §17 has every time). The
    default build's suites keep the values above.

    | Suite | Governing time | 4 x | Deadline |
    |---|---|---|---|
    | `run-test-slopcc`, `run-test-slopnet-slopcc` | 6 s, 14 s | 24, 56 | 60 s |
    | `run-test-libc-slopcc` | 19 s | 76 | 90 s |
    | `run-test-slopinit-slopcc` | 34 s | 136 | 150 s |
    | `run-test-libc-slopcc-debug` | 214 s | 856 | 870 s |
    | `run-test-login-slopcc`, whole run | 868.74 s | 3,475 | 3,480 s |
    | `run-test-stage6-system-slopcc`, per boot | 492.35 s (boot 2) | 1,969.4 | 1,980 s |
    | per PBKDF2 step of these two | 89.58 s | 358.3 | 360 s |

    No x86_64 TCG run yet; a slower one raises them by the rule. The cost of a hang is up
    to 58 minutes in the console login and 33 in a Stage 6 boot, of the CI job's 120.
  - The UBSan suites of the slopcc build (Stage 8 #14k, D-150's second open question), the
    same way, 2026-12-20 (docs/slopcc/README.md §16). GCC's UBSan suites keep 60, 120, 660,
    270 and 70 s.

    | Suite | Governing time | 4 x | Deadline |
    |---|---|---|---|
    | `run-test-libc-ubsan-slopcc` | 19 s | 76 | 90 s |
    | `run-test-slopinit-ubsan-slopcc` | 36 s | 144 | 150 s |
    | `run-test-login-ubsan-slopcc`, whole run | 995.9 s | 3,983.6 | 3,990 s |
    | `run-test-stage6-system-ubsan-slopcc`, per boot | 509.3 s (boot 2) | 2,037.3 | 2,040 s |
    | per PBKDF2 step of these two | 93.2 s | 372.7 | 375 s |

    The cost of a hang is up to 66.5 minutes in the console login and 34 in a Stage 6
    boot.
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
  session's `PATH` (in the console initramfs alice owns her home, so her
  `PATH` starts with `/home/alice/.local/bin`; `slopuser-auth-test` covers a
  home owned by someone else, D-093 answer d). As uid 0 (CI's root job) every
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
  any run. Delayed loopback DNS tests cover a queued job and a second mirror
  after another job expires, including job versus connect timeout priority (#191).
  It needs only loopback, no root and no external network.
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
  Stage 8 #13 part 5 (D-119) changed two of its checks by the owners' decision that
  an `https://` redirect target is now followed: "redirect to https" now expects
  `no-trust-anchors` (the suite passes no CA file, so the target is still refused
  and only that mirror fails), and "all mirrors failing" expects
  `2:no-trust-anchors` for the same mirror.

### Build sandbox suites (Stage 8 #11 part 1, D-112)

- `make spam-sandbox-run` (part of `make check`; `scripts/tests/spam-sandbox-test.sh`,
  program `spam-sandbox-test`) prepares `build/test/spam-sandbox` (`bin/` with copies of
  slopsh, slopbox with command links and `sandbox-probe`, `src/`, `build/`, a secret)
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
  EPERM and a separate read of `0` from `/proc/sys/user/max_user_namespaces`
  inside the sandbox, no leaked descriptor, the time limit, and no sandbox process
  left after a double fork. The report lists every SKIP line.
  Both sandbox suites check filter mode, `unshare(0)`, namespace `clone`, x32
  `getpid` and blocked calls with invalid arguments (including `open_tree_attr`)
  for EPERM, `clone3` for ENOSYS and filter inheritance across fork and exec.
  The QEMU suite also requires EPERM for i386 `getpid` via `int 0x80` on the
  guest kernel with IA32 emulation. `spam-unit` evaluates the generated BPF
  directly for both ABIs, each namespace flag, blocked numbers and ordinary
  native calls, without relying on the kernel's own permission checks.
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
  refusing the whole text, unrelated `nsfs` handles before and after a bind mount,
  malformed and requested handles refused, a duplicate mount id, text over 1 MiB, `mnt_id` from
  fdinfo, the in-filesystem path of a directory below a bind of a subdirectory,
  `/aliasx` not below `/alias`, nesting both ways) and `sandbox::conclude`, which turns
  the init's reports and the wait result into the run's result (the script's status
  counts even when the wait failed with ECHILD; a setup failure wins, then an output
  failure, then the time limit, then a lost wait).
- `make run-test-spam-sandbox` (part of `make run-tests`) boots
  `spam-sandbox-selftest` as PID 1 with the real `/bin/slopsh`, slopbox and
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
  overlayfs (D-112 residuals); a caller's SIGCHLD handler reaping the init
  (`conclude`'s ECHILD case is a table check); the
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
  program `spam-archive`, scratch `build/test/spam-archive`): cleanup of a
  simulated previous run removes a populated 0500 directory without changing
  the surviving targets of hard and symbolic links. Archives written by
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
  link, mislabelled compression), key (format, size, group-readable, symbolic link,
  the generated 97-byte keyfile accepted by `spam package` and `spam build`, a
  corrupt 97-byte file refused, a 32-byte header-only file refused as truncated, a
  `.pub` path refused, a key inside a repository or SPAM state directory refused
  and a missing key parent directory naming the path)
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
  before anything runs; exactly 65,536 bytes builds. 2,391 checks as an ordinary
  user (2026-12-16); the root-only cases are skipped as an ordinary user and run in
  the root CI job. Report in `build/reports/spam-build-*.txt`.
- `make run-test-spam-build` (part of `make run-tests`) boots `spam-build-selftest`
  as PID 1 (`scripts/make-spam-build-initramfs.py`: the real `spam`, slopsh,
  slopbox and `sandbox-probe` in `/bin`, three recipes in `/fixtures`), moves the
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
  root branch was not rerun). After the merge with `main` (branch
  `stage8-11-build`): dependencies from an `https://` repository added with `repo
  add --ca FILE` (a loopback TLS 1.3 server whose CA and certificate for 127.0.0.1
  the suite makes with `openssl`): built, handshakes seen, the dependency and its
  runtime dependency in the store and in the answer. The source tests now use
  a separate TLS server: explicit source CA, malformed or missing CA before
  connection, unrelated CA, downgrade and cross-port refusal, digest mismatch
  before the runner, same-origin redirect and packaged output. A local-only
  recipe refuses an unused CA.
- `make run-test-spam-build` publishes a signed `hello` recipe and binary
  inside QEMU. `build hello@1.0` must reproduce the local package byte for
  byte in the real sandbox. `install --build` changes an option visible
  in the active tree, then `install --binary` restores the published bytes
  for the same version. Both private build directories must be gone.
- `spam-build-run` checks named builds with a stand-in runner: source
  patches, cache reuse, damaged and missing recipes, build and runtime
  dependencies, locked profiles, binary dry runs, explicit HTTPS source
  CA and incompatible flags. A signed HTTP-only recipe built by name
  without `--ca` follows a same-origin redirect and rejects a different
  port before opening a TCP connection to it.
- `fetch-recipe`: `spam-build-run` checks HTTP and TLS repositories,
  exact bytes, one mirror request after primary shutdown or certificate
  refusal, and no request for an older recipe when the newest package
  has none. `spam-core-run` checks local tampering, symlinks, exclusive
  output creation, SIGXFSZ halfway through the write followed by a retry, mode 0600
  and withdrawal.
- `make spam-core-run` includes `paired_recipes` in the non-root publisher
  suite: separate publisher keys, a mixed pending release, tamper detection
  before cosigning, client discovery, binary installation and withdrawal.
  `repo clean` preserves recipes with truncated history, an invalid signature
  or a signature from a key authorized only for snapshots in this repository.
  With two published versions, withdrawing 1.0.0 removes only its two files
  and preserves both 2.0.0 archives byte for byte.
- `make spam-unit-run` covers `.slrecipe` signature, target binding, framing
  and local source checks. With two required targets signatures, `pending_recipes`
  checks that the second signer rejects changes to existing recipes on targets
  renewal, additions or drops on root renewal, and recipe withdrawals that
  disagree with binary withdrawals. Each corrected release must commit.
  `make spam-build-run` exercises `package --recipe`
  as an ordinary user, including reproducibility, declared inputs, an
  unreachable remote URL, a script symlink, accidental inclusion of the
  signing key and a changed local source.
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
  D-013's first-fit allocator (replaced by D-121) slowed down as long-lived blocks
  accumulated, and a cache over all scenarios made the run superlinear (2,000 inputs: 1,114 s before,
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
  parsed in the unit suite: D-013's allocator walked every heap block on each
  allocation, so building and parsing a targets document was quadratic in its
  entries (1,024 entries parsed in 8.5 s and 2,048 in 38 s under Rosetta), whatever
  the overlap check does. D-121 bounds every allocator call; the unit suite has not
  been extended to a whole document since (STATUS.md, *Known issues*).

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
  blocking only its names, unknown names blocking every name, recipes); removal
  with local providers, later claims and damaged state or list, and upgrade of a
  still-needed capability provider (D-197); error and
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
  held at `pending-written` and `timestamp-written` (`busy` even after replacing
  `.lock`, a client reads meanwhile); refusal of group/other writable repositories;
  error and self-SIGKILL at every checkpoint of `publish` (7),
  `sign` of three roles (6), `rotate-key` of the snapshot key (6) and `create` (7),
  each followed by a client update (old or new release accepted), `repo sign`
  (finishes or `usage`), no `pending/` left, the publish visible after a retry, and
  a further command that removes every leftover; and finally a search of every
  publisher command's output for each private key in hex and raw.
  `make run-test-spam-publish` (part of `run-tests`) boots a PID 1 selftest in which
  root prepares two homes and three signed archives and checks that even root
  cannot publish into another user's repository; uid 1000 generates keys,
  creates a repository in its home, publishes a program and its dependency, rotates
  the targets key and publishes a second version; uid 1001 adds the repository by
  fingerprint, installs, runs the program, updates through the rotation and upgrades;
  then expired metadata, an older `repository.json`, a tampered targets file, a
  tampered archive and unknown keys are each refused, and nothing outside the homes
  and /srv changes (46 checks). Its deadline is 120 s by D-081's rule (slowest Mac TCG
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
  fresh client after every step. The host publisher test `recipe_preservation`
  verifies that `repo sign` refuses signed unpaired additions, replacements and removals
  of recipe references without changing the repository. A fresh client reads the
  recipe and installs the binary after each refusal and after a normal renewal.
  The host suite adds a failed `key generate` under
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
- Stage 8 #9 part 4 (removing packages from a repository, D-130) adds to `spam-unit`
  `unpublish-cases`: the targets `removed` member (absent when there is no record,
  read back unchanged, precedence lookups, an empty array, unknown fields, empty or
  control-character reasons, overlapping records and a package entry beside its own
  record refused), the removal model (`split_kept`, one version on every
  architecture, every version, operands covered by another, unknown names and
  earlier removals, the dependents rule through runtime, build, optional and
  provided requirements, `--ignore-dependents`), 5 valid and 19 invalid unpublish
  command lines and 7 invalid `repo clean` lines (each also through
  `cli::validate_arguments`, the 64-operand bound), flows checked by the client
  workflow (one version removed, the archive kept, a fresh client reading the
  record, republishing refused as the same archive, a build-metadata twin and
  another architecture, dependents refused and overridden, records accumulating,
  removing again refused with the earlier reason), the threshold-2 waiting flow, an
  interruption at each of five checkpoints finished by `repo sign`, six forged
  pending targets files signed by one real targets key (an entry dropped without a
  record, a record for an entry never there, a record that does not match, a
  removal and an addition together, an earlier record dropped, an earlier record's
  reason changed; each refused `repository`, clients unaffected), records kept by
  a later publish and a targets renewal, and `repo clean` (nothing to delete, the
  removed archive deleted, a directory in its place left alone, a second run
  deleting nothing, a wrong fingerprint, refused while pending). `spam-fuzz`: the repository family
  adds a `removed` member to 40 % of generated targets documents (with invalid
  reasons sometimes) under an independent oracle (nonempty, the architecture rule
  among records, no equal-precedence package entry), and the publisher sequence
  oracle adds unpublish operations (a removed version must then be refused
  `exists`, a second removal `not-found`). `spam-core` runs
  `scripts/tests/spam-unpublish-test.py` after the publishing suite: 10 usage
  errors that change nothing; a client that installed the package before the
  removal; the JSON record and the kept archive; a reason with U+202E escaped in
  human output; `update`'s `disappeared` exactly once; `search` empty and `install`
  `not-found` for a fresh client; `check`'s `unpublished` and warning (plain output
  escaped); `info`'s `removal` and the not-found message naming the removal;
  republishing refused three ways; the dependents rule and `--ignore-dependents`;
  `repo clean` through the binary (usage, wrong fingerprint, the four removed
  archives deleted and a current one kept, a second run, clients unaffected, refused
  while pending); `repo remove --forget` and `repo add` of the repository (no
  `disappeared` warning invented from the forgotten state, `check` reporting the
  removals from the fresh one); install by name against removed versions (exact
  versions and series that only removed versions match are `not-found` without the
  reason, a series and a bare name choose the remaining version); a two-key
  targets removal finished by `repo sign`; error and
  self-SIGKILL at each of the six unpublish checkpoints followed by a client update,
  `repo sign` and a check that no `pending/` remains; and the private-key search
  over every output. Eight single-change mutants aimed at the new rules are each
  caught by named cases (STATUS.md).
  Review round of PR #166 (2026-12-12) adds: `cosigning` (spam-unit: a holder's
  pending removal completed by a co-signer, a removal planted in a pending targets
  renewal, an entry added to one; the co-signer's report, also of `repo sign`
  without keys, names each with its reason), `root_plans` (a renewal with root and
  a targets key rotation, each turned into a removal and into an addition by one
  targets holder: refused `repository`, clients unaffected; the honest forms
  commit), `selection` (removal records keep the name from a later repository,
  also records on another architecture; remaining versions still chosen; an
  unavailable repository's records do not block, open question 3),
  `clean_choice` (an archive a skipped entry mentions, or a current entry has, is
  kept), a pending record differing only in architecture, the dependents rule
  for a provider whose relation lists do not parse, and the 4,095-byte reason
  bound. The selection fuzz oracle follows the new rule (its targets already carry
  removal records). The host suite adds: the co-signer's JSON and human output
  for an honest removal and for the reviewer's swapped renewal file (identical
  plans), the reviewer's two-repository case (install by bare name, exact
  version, series and as a dependency, info and search, all naming the first
  repository's reason; another repository's reasons not shown), an installed
  version left only for another architecture by fixture-made metadata (reported
  with no reason), and error and self-SIGKILL at both checkpoints of `repo clean`.

- Stage 8 #10 part 2 (D-118, HTTP repositories in the commands). `spam-unit`
  (`http-repo-cases`): repository URL rules (stored forms, 33 refusals, the 4,095-byte
  bound), `https://` accepted (D-120; the command line requires `--ca`), publisher
  directories still local-only, mirror rules (order, normalisation, local and
  `https://` mirrors refused, duplicates, 8 and 9), list format 1 unchanged for
  local-only lists and format 2 with `mirrors` and the reserved `"ca":null` (16
  refused edits, a CA file refused by name, the 64 KiB bound), every network result
  code reading back, the classification of failed downloads (404/410 on any server is
  "missing", the last attempt otherwise) and their messages naming every server,
  archive sources (a relative path below the URL then each mirror in order, a local
  relative path, full `http://` and `https://` URLs unsupported in HTTP and local
  repositories with no request from a local one, and a path that is no URL path
  unsupported over HTTP), the progress renderer against exact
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

- Stage 8 #13 part 5 (D-119, HTTPS in the download library). `make spam-https-run`
  (part of `make check`; loopback only, no root):
  - `spam-https-test unit` and `spam-https-test-ubsan unit` (42 checks each):
    `spam::transport::TlsStream` over a fake socket against the scripted TLS 1.3
    server of `tests/spam/https-server.rs` (built only from the sloptls test server's
    independent `tls-proto.rs` and the Ed25519 chain of `tls-certs.rs`; the client is
    the production `Client` with kernel randomness). The reference exchange, ALPN
    confirmed, a server without ALPN refused in the handshake with
    no_application_protocol and no request sent (D-117 T-3 as answered on 2026-12-11;
    until then this case expected the server to be used), 1-byte reads of many small records with empty records and
    tickets (decrypted data waits in the client; the transport's own buffer is not
    used, since each 8 KiB `recv` is taken whole); 20 socket behaviours (recv and send limits of 1 to 4,096
    bytes, four would-block masks) each giving exactly the reference; would-block at
    each single call in turn (all identical to the reference); EPIPE at each of 12
    send calls (`Io(32)`, no stall); the end of the stream after every byte count of
    the server's output, with close_notify and without it: inside the handshake
    `Truncated` and nothing delivered, otherwise exactly the response bytes of the
    records complete before the cut, then `Truncated` (or the clean end); no request
    before the handshake for a server that stops before ServerHello, after it, or
    before Finished, and `user_canceled` then close_notify when such a stream is
    dropped; a wrong host name and an unknown CA refused with nothing sent after;
    close_notify when a connected stream is dropped; back-pressure (fix round 1):
    one 64 KiB `recv` of several full records while nothing is read makes the
    client refuse bytes, a second `fill` must not receive (the server's count of sent
    bytes is unchanged although more is queued), and the 150,000-byte response
    arrives whole and in order, then close_notify. `download::run`'s 16 KiB `recv`
    never makes the client refuse bytes (D-119 says why).
  - `spam-https-test fuzz` (400 cases, seed 0x5119) and its UBSan twin (100 cases,
    seed 0x5120): the real `spam::http::Transfer` over a TCP connection on
    127.0.0.1 to the scripted server in the same process. Each case draws the body
    (0 to 66,000 bytes), the framing (`Content-Length`, chunked with random chunk
    sizes and trailers, close-delimited), the record sizes (1 byte to 2^14), empty
    records, tickets, ALPN, suite, how the flight is split, the TCP write sizes, the
    `recv` buffer of each step (2 to 65,536 bytes), the order of server and client
    steps, false readiness reports, and time jumps to the next deadline when nothing
    can happen (after waiting 3 × 20 ms for bytes in flight). Half the cases are
    valid with every ending the owners accept (close_notify with and without the TCP
    close, a TCP close without close_notify after a complete response, a server that
    keeps the connection open): each must give exactly the body and success. The
    other half are hostile, each with its exact expected error and sink: a
    close-delimited body cut without close_notify (`tls-truncated`, body kept) or left
    open (`idle-timeout`), a response cut and closed without (`tls-truncated`) or with
    close_notify (`protocol:Truncated`/`NoResponse`), a damaged record after the
    response or inside it (`BadRecordMac`, nothing kept), a fatal alert after it,
    70 empty records, 17 tickets, a server that stops before ServerHello, after it or
    before Finished (`tls-handshake-timeout`, no request seen), no response
    (`idle-timeout`), the wrong host name (`HostNameMismatch`), a server without ALPN
    (`tls:Fatal(NoApplicationProtocol)`, no request seen; since 2026-12-11 the valid
    cases always confirm ALPN, before 30% of all cases had no ALPN and were expected to
    succeed). Every case: no
    application data before the client's Finished, no non-TLS byte from the client,
    the request seen exactly when the handshake completed, no hang (a step budget).
    Seeds 1 to 6 and 0xdead with 600 cases each passed locally. The cases depend
    on the seed and also on socket timing (the driver's random choices follow
    readiness), so two runs with one seed need not draw the same mix. Before them,
    three fixed cases (fix round 1): the server sends its whole response, in one
    write, with its handshake flight before the request arrives, and keeps the
    connection open (`Content-Length` with close_notify, chunked without it,
    close-delimited with it): each must succeed, which needs the read right after
    the request is sent. Then two deterministic seam cases: readiness at the connect
    limit (fix round 2) and, since fix round 3, a server that answers the client's
    Finished with a fatal alert (internal_error) and a reset (SO_LINGER 0) before the
    transfer's next step writes the request; once the reset has arrived that write
    fails, and the result must be `tls:PeerAlert(80)` (answer 145.b).
  - `scripts/tests/spam-https-test.py` drives `spam-http-test --ca FILE` (266
    checks). Certificates are made with the `openssl` command (a P-256 CA in the
    anchor file, an unrelated CA, leaves for mirror.test, second.test, wrong.test and
    the IP 127.0.0.1, an expired leaf, a chain whose intermediate is signed with
    SHA-1, a 1,024-bit RSA leaf). Against `openssl s_server -HTTP` (TLS 1.3): a plain
    download, a 20 MiB + 12,345-byte body with size and SHA-256 checked, a server
    without ALPN (refused: `tls:Fatal(NoApplicationProtocol):handshake`, "did not
    agree to http/1.1 (ALPN)", next mirror used; used until 2026-12-11), a TLS 1.2-only server (`tls:PeerAlert(70)`, "does not
    support TLS 1.3", next mirror used), and each certificate failure (wrong name,
    unknown CA, expired, SHA-1, small RSA key, a bad signature: the stated error and
    message for the first mirror, and since the owners' answer of 2026-12-07 the file
    from the second mirror). Against the plain suite's
    fixture behind Python's `ssl` (TLS 1.3 only; paths under `/nonotify/` end without
    close_notify): the exact request bytes, a host name in capitals, a trailing dot
    refused; every end of a response (`Content-Length` and chunked with and without
    close_notify: success; one byte short with a TCP close: `tls-truncated`, with
    close_notify: `protocol:Truncated`; a chunked body cut; close-delimited with
    close_notify: success, without: `tls-truncated` with the body kept and resumed by
    the next mirror through a 416); a server that keeps the connection open after a
    complete response (done after the idle limit of 1 s, not 5 s; with an idle limit
    of 10 s, after the 2 s cap: 2.06 s measured); resume after a cut
    with and without close_notify (`Range` checked); 10 downloads 5 at a time (the
    server's peak is 5; at most 5 sockets); redirects http → https (followed and
    verified; refused without a CA file), https → https to another name (its
    certificate is checked; the old name's certificate is refused), https → http
    (`https-downgrade`, next mirror used, nothing fetched over http), and on the
    second hop of https → https → http and http → https → http (refused; the final
    http server sees no connection); 5 redirects whose first goes from http to https
    succeed and a 6th is `too-many-redirects`; a loop after http → https is
    `redirect-loop`; `https://` without a CA file, as the mirror and as a redirect
    target, refused with no connection to the target, and a mixed mirror list
    refused before any connection; an IP
    literal with an iPAddress certificate (accepted) and with a DNS one (refused);
    stalls after the handshake and in the body (idle limit) and a server that keeps
    the socket readable (total limit). Against a raw TLS server on `ssl.MemoryBIO`
    that controls every TCP write: response, close_notify and the TCP end in one
    write (`Content-Length` and close-delimited: success), the same with the
    connection left open and unread (success at once, 0.03 s measured, idle limit
    10 s: the close_notify already received ends it), a damaged record after a
    complete response (`BadRecordMac`, nothing kept), silence after the ClientHello
    and a handshake kept alive by change_cipher_spec records every 100 ms (both end
    at the connect limit). Every stall also checks that the client's CPU time stays
    under a third of the time it waited (measured: 0.01 s over 1 to 2 s).
  - Mutants (single changes in a scratch copy, 2026-12-07; each run against
    `spam-unit`, `spam-https-test unit`, 200 fuzz cases and the loopback suite; all
    13 caught): the request written raw while the handshake runs (transport "no request
    before the handshake", 3 checks, the server sees non-TLS bytes); the TLS name kept
    from the previous URL after a redirect (loopback "redirect https -> https to another
    name" and "the new name must match"); a plaintext fallback after a failed handshake
    (transport "host name: handshake refused", fuzz WrongHost, loopback "TLS 1.2-only
    server"); unauthenticated bytes handed on after a TLS failure (fuzz TooManyEmpty
    gives `protocol:BadLineEnding`); `receive_eof` not called (transport end-of-stream
    cases, fuzz CutThenClose, loopback "end: …" truncation cases); a close-delimited
    body accepted without close_notify (`judge_tls_end` table, fuzz, loopback end and
    resume cases); an https → http redirect followed (loopback "redirect https ->
    http", 2 checks); trust anchors optional (loopback "https without trust anchors"
    and "redirect http -> https without trust anchors"); POLLOUT always wanted, a busy
    loop (loopback "no busy loop": CPU 5.0 s over 5.0 s, and the stall limits; fuzz
    total-timeout); a refused certificate trying the next mirror (loopback certificate
    cases "job stopped", "nothing written"); the handshake not bounded by the connect
    limit (loopback change_cipher_spec case: 8.1 s); the closing wait unbounded
    (loopback "server keeps the connection open": 5.02 s); an authentication failure
    after a complete response accepted (fuzz GarbageAfter, loopback damaged record).
  - Fix round 2 (the maintainer's P2 findings and the owners' answers of
    2026-12-07), each test committed before its fix (`82d69a5`) and failing on
    `75fc1d5`: the seam harness reports readiness at the connect limit during the
    handshake and expects `tls-handshake-timeout` (before: `Ok`; deterministic); the
    loopback CCS flood keeps the handshake's socket readable and must end within 0.5 s
    of a 1.5 s connect limit (before: 2.26 s, now 1.51 s; not deterministic alone,
    since the timer path also runs whenever the socket is momentarily empty); a fake
    socket whose send fails after the ClientHello must give the certificate failure,
    not `Io(32)` (unit, wrong name and unknown CA); a raw server that sends its
    certificate and resets at once, for expired, wrong name, unknown issuer and bad
    signature, must give `tls-certificate:KIND` (before: `io:104`), then the second
    mirror, with one connection to the refused server; the owners' answer: a refused
    certificate on the first mirror, on a redirect target, and on every mirror (each
    mirror's own failure listed), with one connection to the refused server; PR
    #111's 64-bit edge cases (`Content-Range` at 2^64−1, `Content-Length:
    18446744073709551615`, maximal chunk sizes) and two jobs writing one file, over
    TLS. `spam-unit`: a refused certificate is no longer final.
  - Fix round 3 (2026-12-11: the owners' answers 138.a and 145.b and the maintainer's
    P2 of 2026-12-07 on `d2617c3`), tests committed before each change:
    - ALPN (commit `7ae139d`, after the merge of `stage8-13d-tls13` brought the
      refusal): the expectations changed in the transport unit case, the fuzz (new
      hostile kind `NoAlpn`) and the s_server case. With the old expectations on the
      merged code: unit FAIL "transport: a server without ALPN is used None" (1 of 41),
      fuzz FAIL on its first fixed case (`tls:Fatal(NoApplicationProtocol)`), loopback
      FAIL "s_server without ALPN: used for HTTP/1.1" (1 of 246); with the new ones:
      42, PASS, 247.
    - Refused authorities (commit `0505541`, failing on `7ae139d`): four loopback
      cases with a server whose certificate has expired, each with two good mirrors:
      two mirrors on that server at different paths; two mirrors that redirect to it;
      a mirror on it, then a mirror that redirects back to the same URL; a mirror that
      redirects to it, then a mirror on it. Each must contact it once (before: twice,
      FAIL 4 of 266), fail the first two mirrors with `tls-certificate:Expired` and
      use the third. A fifth case pins answer 144.a: two files of one run each
      contact it once (passed before and after).
    - Alert before a reset while sending (commit `a2a4d55`): the seam case above.
      Before: `Err("io")` in 3 of 3 runs; after: PASS. Also run with seeds 0x77,
      0xdead and 0x1234 (400 cases each): PASS.
  - Mutants of fix round 1 (the independent review's survivors, rebuilt from its
    descriptions in a scratch copy; all 8 now caught): the downgrade refused only on
    the first hop (loopback "redirect https -> https -> http" and "http -> https ->
    http": refused on the second hop, the http server saw no connection); the visited
    list cleared when the scheme changes (loopback "6 redirects, the first from http to
    https: too-many-redirects"); the anchors check only after the connect (loopback
    "redirect http -> https without trust anchors: the target saw no connection");
    the closing cap replaced by the idle limit (loopback "the closing wait is capped
    at 2 s with idle 10 s": 5.02 s); no read of what the client holds when the
    response completes (loopback "data and close_notify in one write, connection left
    open": 2.02 s); pending bytes never given back (unit "back-pressure: every byte in
    order", fuzz fixed case "early response, close-delimited"); `fill` receiving
    while refused bytes wait (unit "back-pressure: no recv while refused bytes
    wait"); no read right after the request (fuzz fixed case "early response,
    Content-Length").
  - No QEMU suite in this part, like the HTTP library of D-092 (its QEMU end-to-end
    test belongs to the integration): the library has no command a booted image could
    run, and the host suites run the same static binaries a VM would. The HTTPS system
    test (ROADMAP criterion 11, a server on the test host with a test CA) comes with
    the `spam repo` commands in part 6 (D-120).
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
  `sequential-update`, `redirect-to-private`, `no-metadata-progress`). For #216
  the loopback redirect is refused until configured. The HTTP repository suite
  checks metadata and archive refusals without a request to the other port,
  a root probe redirected to a mirror and a second hop refused with fallback.
  The HTTPS suite checks that a trusted certificate cannot authorize an
  unconfigured server, then accepts it as a mirror and still refuses downgrades.
  An HTTP primary redirecting to an unconfigured HTTPS server must fetch the
  timestamp from a configured mirror with zero connections to the HTTPS server.
  A multi-hop downgrade still refuses HTTP and permits another attempt over
  configured HTTPS, including when both attempts refuse a downgrade. The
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

- Stage 8 #13 part 6 (D-120): `https://` repositories in the commands. What
  terminates TLS on the server side is Python's `ssl` module (OpenSSL) on the test
  host, in front of `tests/spam/httpfixture.py`'s `RepoServer` (`tls=` an
  `ssl.SSLContext`, replaceable while it runs; `accepted`, `handshakes`, `refused` and
  `plaintext` count connections); the client side is always sloptls inside the real
  `spam`. Test certificates are made with the `openssl` command at test time.
  - `spam-unit` (`tests/spam/https-repo-cases.rs`): `https://` URL and mirror rules
    (mixed schemes refused; hosts TLS cannot check a certificate for, such as
    `1.2.3.4.5`, `127.000.000.001`, `0x7f.0.0.1`, `example.123`, refused as URL, as
    mirror and in a stored list, naming the host, while `http://` keeps them), the list's `ca` field (exact shape, only on `https://`
    entries, unique files; format 2 only since D-118's answer 175.b: a list with `ca`
    values in format 3 is refused as unsupported and an `https://` URL in #124's old
    format 2 shape is refused), every `net-tls-*`
    code reads back with its own words, how each library TLS error is classified
    (an expired CA of the CA file apart from an expired server certificate; a refused
    certificate is a mirror failure), full archive URLs refused in every repository,
    `HttpRepository`/`RepoTransport::open` require CA certificates exactly for
    `https://`, and the CA file's error text with its line. `precedence` (owners'
    answer 187.a): `classify` and `combine` over a refused certificate and each other
    network failure in both orders give the refusal; a 404 or 410, a wrong file, a
    file over its bound and a local failure as the last attempt keep their class; of
    two refusals the later one; `combine` joins the messages with "; ".
  - `spam-fuzz`'s repository-list family generates entries with `ca` values (valid,
    missing, on `http://` or local entries, shared, hostile names and digests) and
    hand-written files with hostile `ca` values; every accepted list must keep the CA
    invariants.
  - `make spam-https-run`'s `deadline_cases` (`scripts/tests/spam-https-test.py`,
    after the merge of PR #129's per-job limit): a TLS server that never answers the
    handshake and one that floods it with ChangeCipherSpec records each end with
    `job-timeout` at a 1 s job limit (under 2.5 s; the connect limit is 6 s), and a
    complete response whose server neither sends close_notify nor closes is
    delivered whole at a 1.5 s job limit (with and without its SHA-256), not failed. The
    fixture's `RawTls.close()` shuts its listener down and joins its accept thread
    first: a closed server's thread otherwise took connections meant for a server
    opened later (seen as a "silent" server answering with another's response).
    `spam-https-run`: 258 checks (2026-12-11); 278 after the merge of PR #127's
    `a1713a9`, which brought its own new checks.
  - `make spam-https-repo-run` (`scripts/tests/spam-https-repo-test.py`, part of `make
    check`): the real `spam` against TLS servers on 127.0.0.1; its sections are listed in
    the file's docstring. Each rule of the owners' answers has a named check: no
    connection at all without `--ca` (`accepted == 0`), each certificate failure class
    (another CA, expired, not yet valid, wrong name) on the first server moving to the
    mirror with one connection per file to the refused server and one warning naming
    it per command (`repo add`, `update` and `install`, counted in text and `--json`),
    all servers refused listing each one's error, mixed schemes at `repo add` and `repo
    set-mirrors`, https → http refused on one hop and on a multi-hop chain (the plain
    server never contacted), a stale first server moving the update on, the first
    server's root 404 final, no archive download after a failed one, a stale cached
    archive fetched again, remove and add resuming the trusted state with the new CA
    copy, the stored copy surviving the deleted original, damaged copies (changed,
    another CA, missing, mode, symbolic link: damaged, no connection, remove + add
    repairs, the state is kept), a CA file with a skipped certificate (warning at add,
    silent later) and with no usable one (refused), two `https://` repositories with
    different CAs in one install, and the same two with every archive answering 500
    (one archive request in all: no second repository's run after a failed archive),
    hosts TLS cannot check refused at `repo add` and `repo set-mirrors`. Error and
    SIGKILL at every checkpoint of `repo add` (7, with `repo-ca-written`), `repo remove`
    (6, with `repo-ca-removed`) and the re-add of a removed `https://` repository (8:
    `locked repo-state-written repo-ca-written repo-list-written before-commit
    committed commit-synced repo-state-removed`): the list loads and names only files
    that exist, at most one CA copy no list names, and one more successful command
    (the add again, or an update where it was committed) leaves exactly the named files
    besides `.tmp-` files of interrupted writes; `spam check` then leaves exactly the
    named files (also after a remove). Section `root_limits` runs PR #129's three
    cases of one limit per metadata file over every server and pass over `https://`
    (limits 3 s connect, which also bounds the handshake, 1 s idle, 8 s total: 16 s
    per file over 3 servers, each attempt 6.5 s, so 19.5 s without the limit): the
    pinned root at `repo add`, the next root and the timestamp over passes each end
    with "overall limit" between 15 and 19 s (after the merge of PR #129's `3633e08`
    170.b ends a fetch at a main URL that fails slowly, so for the two root files the
    main URL answers at once with a root over its bound and the two mirrors fail
    slowly, at 3 s connect, 1 s idle and 10 s total: 18 s per file, "overall limit"
    between 17 and 21 s, 19 s without the per-file limit). Since that merge
    (170.b) a main URL whose certificate is refused ends `repo add` and `update` with
    that reason and no mirror asked (`mirror_moves`; the moves to a mirror start from a
    main URL that answers 404). Section `certificate_precedence` (owners' answer
    187.a): the stored code is `transport:timestamp:net-tls-unknown-ca` with a
    refused mirror before and after an unreachable one, `missing:timestamp` with a 404,
    and an install whose main URL and mirror fail by a refusal and a stopped server in
    either order names the certificate. Section `set_ca` (answer 178.b): after the
    server's certificate moves to another CA, `repo set-ca NAME FILE` replaces the copy
    with no connection, everything else in the row unchanged, the old copy gone and the
    next update passing; skipped certificates warned once; refusals (no certificate,
    a symbolic link, an unknown name, usage errors, `http://` and local repositories
    unchanged); a missing or symlinked copy repaired; and error and SIGKILL at its 7
    checkpoints in the fault matrix. `install --json` carries `tls_warnings` (empty
    without a refusal, one `secure: SERVER: … (another server was used)` item after
    one, no `warning:` line on standard error; answer 184.b), and `repo remove
    --forget` of an `https://` repository deletes its CA copy and says so. After the
    merge of PR #127's `a1713a9`: the suite's TLS servers, and the server of
    `run-test-spam-https` (not run locally), confirm ALPN `http/1.1` (138.a), and
    `refusals` has a server that does not; a CA file whose oversized
    block (1,400 base64 lines) has an incomplete final quartet is refused at its END
    line by `repo add --ca` and `repo set-ca`, and one with valid base64 is skipped
    with a warning; `mirror_moves` has two mirrors on one refused server (one
    connection per file, one warning; the pinned root lookup, which asks each
    server in its own run, asks it once more, D-120 S). `spam-unit` adds the class
    and precedence of an alert after a reset while sending and of a missing ALPN
    confirmation (`net-tls-other`, outranked by a refusal). Acceptance criterion 9 runs from a local directory, over
    `http://` and over `https://` with every command's exit status, error code and
    stored result fields recorded; the three records must be equal (40 commands). No
    TLS port ever receives plain HTTP. `SPAM_HTTPS_REPO_SECTIONS=a,b` runs only those
    sections (mutation runs). On the Mac it runs in the test VM (it runs installed
    programs): 520 commands as uid 1000 (2026-12-07); 610 commands as uid 1000 after fix
    round 1 of PR #130 (2026-12-07); after the owners' answers of 2026-12-11 and the merge of
    PR #129's `3633e08` every section passed in the container, one section per run,
    with installed programs' runs stubbed (Rosetta cannot run them; not yet in the
    test VM).
  - `make run-test-spam-https` (part of `run-tests`; criterion 11): see
    `tests/spam/spam-https-selftest.rs`. The test host makes a private CA, a server
    certificate for `DNS:repo.test` and `IP:10.0.2.2`, one from another CA, one for
    another name and an expired one (all but the expired one valid from a day before
    now, so the guest's RTC clock is after their start), publishes a repository with
    the real publisher commands and serves it over TLS 1.3 on four ports of 127.0.0.1.
    The guest gets the CA certificate over a plain control port (nothing generated is
    in the image, so `repro-check` compares an image without it), names 10.0.2.2
    `repo.test` in its own `/etc/hosts`, and as uid 1000 adds the repository by that
    DNS name with `--ca`, updates, installs a program with a dependency, runs it,
    upgrades through a second release published on request, and checks the refusals
    (another CA, wrong name, expired, tampered archive) by their messages with its
    state unchanged; offline commands; then root adds it in the system scope by the IP
    literal. 41 checks, 12 s under TCG on the Mac. A wrong guest clock is not booted
    (the host suite covers a server certificate not yet valid, which is what a clock
    behind the certificates gives: `net-tls-not-yet-valid`, "check the system clock").
  - Cost of a large CA file (2026-12-07, container, Rosetta): a file of 1,024
    certificates (1,153,151 bytes, RSA-2048) against one certificate: `repo add`
    0.30 s vs 0.27 s, `repo update` 0.15 s vs 0.11 s, `repo list` 0.02 s vs 0.01 s;
    peak RSS about 14 MiB either way.
  - Mutants (D-120, in a scratch copy, each a single change, each killed by the named
    check): 17 of 17 killed (2026-12-07; the host sections ran in the container with installed programs' runs stubbed, as for iteration; the full suite runs in the test VM). Fix round 1 of PR #130: M18 and M21 killed; M19 and M20 are the code before
    their fixes, on which the new checks were committed failing (55 `spam-unit` checks;
    the host check of four identical warnings). After the owners' answers of 2026-12-11 and the merge
    of PR #129's `3633e08` (container, host sections stubbed as above): M22 and M24
    are the code before their fixes, on which the new checks were committed failing;
    M23 killed.

    | # | Mutant | Killed by |
    |---|---|---|
    | M1 | `--ca` not required for `https://` at the command line | host `refusals` (`--ca` missing: usage error, no connection) |
    | M2 | the first `https://` repository's CA used for every download run | host `two_cas` |
    | M3 | an `https://` URL stored as `http://` | `spam-unit` (`https repo:` URL forms) |
    | M4 | the CA copy's SHA-256 not compared with the list | host `damaged_ca` (changed copy) |
    | M5 | `--ca` accepted and ignored for `http://` | host `refusals` (`--ca with http://`) |
    | M6 | the CA file read without the `--key` path rules | host `refusals` (unsafe paths) |
    | M7 | an unreadable CA copy treated as "no CA" | host `damaged_ca` (missing copy) |
    | M8 | an `http://` mirror of an `https://` repository accepted | `spam-unit` (`https mirrors:`) |
    | M9 | the CA copy left behind by `repo remove` | host `lifecycle` |
    | M10 | a refused certificate final again (no next mirror) | host `mirror_moves` |
    | M11 | no warning for a refused server when another served | host `mirror_moves` |
    | M12 | skipped CA certificates not reported at `repo add` | host `skipped_certificates` |
    | M13 | the CA copy written after the list commit | host `basics` |
    | M14 | an unknown CA stored as another TLS failure | `spam-unit` (`tls class:`) |
    | M15 | `repo remove` drops the trusted state when the CA copy is damaged | host `damaged_ca` (resumed after remove and add) |
    | M16 | `spam check` keeps a CA copy no list names | host `damaged_ca` (stray copy) |
    | M17 | a full archive URL followed in an `https://` repository | `spam-unit` (`archive source:`) |
    | M18 | a second repository's download run started after a failed archive (`repo_install.rs`, the `results…any(is_err)` condition removed) | host `two_cas` (both servers saw an archive request) |
    | M19 | an `https://` host checked by the URL rules only (no `ServerName::parse`) | `spam-unit` (`https host:`), host `refusals`, `lifecycle` |
    | M20 | a refused server warned once per file | host `mirror_moves` (four identical warnings at `repo add`) |
    | M21 | time already spent on a metadata file ignored (`left = limit`, after the merge of PR #129's `19cef90`) | host `root_limits` (pinned root: 18.2 s, no "overall limit") |
| M22 | a refused certificate outranks nothing (`ranked` keeps the last class; the code before answer 187.a) | `spam-unit` (`precedence`, 17 checks), host `certificate_precedence` (`net-connect` stored) |
| M23 | the job's deadline left out of a TLS transfer's wake-up time (`.min(self.job_deadline)` removed, after the merge of PR #129's `3633e08`) | `spam-https-run` `deadline_cases` (silent handshake: 6.02 s) |
| M24 | a complete TLS response awaiting close_notify failed at the job's deadline (the merged code before the scheduler's `awaiting_close` rule) | `spam-https-run` `deadline_cases` (`job-timeout` at 1.51 s, twice) |
| M25 | an oversized PEM block's padding and final quartet not checked (`sloptls::anchors` `Base64Check::valid` without `filled == 0`, after the merge of PR #127's `a1713a9`) | host `refusals` and `set_ca` (the file accepted) |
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
- Stage 8 #12 part 1 (D-131, history, rollback and clean). `spam-unit` adds
  `history-cases` (both `previous.json` encodings byte for byte, the round trip, 22
  malformed records refused, the 256-byte bound, the keep rule). `spam-fuzz` adds a
  nineteenth 12,000-input family, "history records" (no panic; an accepted record
  names a well-formed generation or none, fits the bound and survives SPAM's own
  encoding); the arguments family includes the new commands. `spam-core-run` runs
  `scripts/tests/spam-history-test.py`: the record in every new generation, the
  history newest first with its changes, `transaction list` equal to it (JSON and
  human), usage errors, one-step and ID rollbacks (pins, reasons and defaults
  restored exactly; a second rollback undoes the first; rollback to the current
  state publishes nothing), every refusal with the state byte for byte unchanged
  (unknown ID, a generation an interrupted install abandoned, a dirty tree, a
  missing or modified store object of the target, the held lock, malformed,
  looping and symlinked records, an unrecorded previous state, a first state,
  `--system` as an ordinary user), independent profiles, `~/.local/bin` following a
  rollback and a foreign entry refusing it, `clean` (`--yes` required, dry run,
  4 states kept, `unlisted` generations and the store untouched, the list ending in
  `removed`), hostile trees for `clean` (a regular file, a FIFO, a hard-linked
  database, unexpected entries at both levels, a generation or `tree/` replaced by
  a link or a file, foreign owners as root: all refused with nothing removed;
  links to other directories and read-only package directories removed without
  touching what they point to; an interrupted removal finished) and fault matrices
  with an error and a SIGKILL at each of rollback's 12 and clean's 8 checkpoints
  (after every cut `check` passes, the history is a chain of the kept states plus
  an unbroken newer part of the removed ones, and a retry reaches the new state).
  After the independent review (2026-12-12): the symbolic-link cases check
  `invalid` and the path; a listed generation replaced by a link to an identical
  copy; a damaged listed state (database missing, garbage, or another state's)
  refused by `history`, `transaction list`, `rollback` (default, older, newer,
  `--dry-run`), `clean` and `clean --dry-run` with nothing changed; "no longer
  exists" in the human history and in the rollback refusal when the previous
  generation directory is gone; clean's matrix has 11 checkpoints with
  `generation-emptying` inside each removal and checks after every cut that every
  listed state is complete; `oversized()` puts one entry above the 32,768 bound in
  `generations/` (`clean` and its dry run refused with the limit named, `history`
  and `check` still work). `run-test-spam-core` checks that root's `clean` reduced
  the system scope's generations. Mutants killed: removal without the rename (the
  review's M8), listed databases left unchecked, a link to a listed generation
  reported as `io`. Issue #197 adds `clean_finish_matrix`: a state with a partly
  emptied `.clean-g-...` directory (aliases and database removed, directories
  already 0700, previous.json and tree left) and two older listed states; an
  error and SIGKILL at each of the 10 checkpoints, including the finish loop's
  `generation-emptying` and `generation-removed`, leave `check` passing, the
  history a chain and every listed state complete, and the next `clean --yes`
  leaves exactly the kept generations. Mutant killed: removing the fault hook
  from the finish loop.
  `run-test-spam-core` adds the system scope: uid 1000 reads the history and is
  refused `rollback` and `clean`; root rolls back, undoes it and cleans.
  Local results (2026-12-12, emulated x86_64): `spam-unit` 3,689 checks, `spam-fuzz`
  19 families × 12,000, the history suite 494 commands; the full `spam-core` and
  `run-test-spam-core` run on CI.

- Stage 8 #12 part 2 (D-134): `outdated`, `upgrade [NAME]` and recommendations.
  `spam-unit` (`tests/spam/upgrade-cases.rs`, 19 checks): `upgrade::newer` (a newer
  release, the same version, an older one, nothing offered, a major version, a
  newer pre-release while a release is offered, a release never replaced by a
  pre-release, a pre-release by a newer pre-release or the release, the release
  rule picking a version older than an installed pre-release, every installed
  version compared, a patch release), `upgrade::compare` without repositories and
  with a damaged first repository (every name `unavailable`, never a later
  repository), the metadata ages and the status codes. `spam-fuzz`'s repository
  command lines also generate `upgrade`, `outdated`, `--with-optional` and
  `--yes`: an accepted `outdated` has no operand and no `--dry-run`, an accepted
  `upgrade` at most one NAME without `@` and none of `--with`, `--key`,
  `--with-optional`, `--forget`. `spam-core` runs
  `scripts/tests/spam-upgrade-test.py` (from `spam-repo-test.py`): dry-run and
  committed `remove` and `upgrade` with a provider cycle (D-197), checking the
  published graph, both beta aliases and `check`; usage errors and an empty
  state (nothing created); `update` refreshing
  what `outdated` compares while `outdated`/`upgrade` never fetch metadata (they
  report each repository's last update); a dry run's complete plan with nothing
  changed; an upgrade of an application and its library with both old versions
  removed, reasons and the default kept, `check` passing and a second upgrade a no
  change; no downgrade and no pre-release (repository newest older than installed,
  a newer pre-release only); a pinned name held (`upgrade NAME` is `pinned`, the
  pin and default unchanged); a version still needed by another package kept with
  a `keep` plan entry; a protected old version kept beside the new default; several
  installed versions (the newest replaced, a `use` default kept, a major version
  crossed); a named profile upgraded alone; the first-repository rule (a later
  repository's newer version never considered), a package from a local archive or
  from a removed repository held (`unsupported` for `upgrade NAME`), an unavailable
  first repository making `outdated` say `unavailable` and `upgrade` refuse with
  nothing changed, a name no repository lists; a newer archive swapped on the
  server refused `untrusted` with nothing changed; recommendations at install by
  name and from an archive, in a dry run, for a package already installed
  (`installed: true`), none with `--with-optional`, at upgrade, and an optional
  selection kept by the upgraded version; error and self-SIGKILL at every one of
  the upgrade's 24 checkpoints (two `cache-written`, two `store-published`), each
  followed by `check`, a state with either the old or the new versions, and a
  retry. Two mutants were caught: `newer` without the not-older check (5 unit
  checks and the host basics case fail) and removal ignoring protection (the
  protected-version case fails).
  After the independent review (510 commands): the recommendation line in its
  three cases (a local archive, a dependency recommender, a newer version in the
  repository), neutral with `installed`/`not installed`; the limits (two names of
  257 versions each upgraded in one run under the per-name 512-candidate count; 129
  names above the 256-version package limit refused with the limit, the counts and
  `spam upgrade NAME`, nothing changed, `outdated` saying so, and `upgrade NAME`
  working; issue #301: one outdated name at 256 installed versions gives no
  `spam upgrade NAME` advice in `outdated` or the refusal, while the 129-name case
  still does); a replaced version another package requires by name kept although a
  different name provides that version; a stuck pre-release (`available` the
  newest listed, never older than installed, and the reason); version order
  (1.9.0 → 1.10.0, a release not replaced by a pre-release, a pre-release by a
  newer pre-release and then by the release, a release with only a newer
  pre-release listed); the first repository dropping a name (`other-source`, the
  later repository's version never taken) and expiring (`unavailable`, upgrade
  refused); conflicts (a swapped archive `untrusted`, a conflict with an
  installed package and a self-conflict refused with nothing changed); a pinned
  dependency (upgrading `pa` installs `pb` 2.0.0 beside the pinned 1.0.0). The
  review's mutants M7 (versions compared as text; `multi9` stays current) and M2
  (the pre-release rule removed; `prer` becomes outdated) fail the host suite.

- Stage 8 #12 part 3 (D-135): `lock`, `unlock`, `export FILE`, `import FILE`.
  `spam-unit` (`tests/spam/lock-cases.rs`, 66 checks): the lockfile's canonical
  bytes from a profile (every record, version order, the same profile giving the
  same bytes) and its strict parser (another format, unknown or missing fields, a
  name that is not a package name, invalid or empty versions, uppercase, short or
  non-hex digests, no final LF, non-canonical spacing, duplicates, unsorted names
  or versions, more than 256 entries, larger than its bound, duplicate keys); the
  lock rule (`allows` on name, version and digest; `check` passing removals and
  unchanged records and refusing another version or archive with a message naming
  the locked versions and the file); the export file's lines (explicit records
  only, version order), canonical bytes and strict parser (no header, another
  format, blank lines, comments, CR, spaces, invalid names and versions, two `@`,
  duplicates, unsorted, more than 256 lines, larger than its bound). `spam-fuzz` has
  two new families (lockfiles and export files: generated from random profiles,
  hand-built with hostile fields, mutated; an accepted input must be canonical,
  within every bound, sorted, unique and valid) and command lines with the four
  commands (`lock`/`unlock` take no operand, `export`/`import` exactly one FILE,
  `export` no `--dry-run`, none of them install's or the repository commands'
  options). `spam-core` runs `scripts/tests/spam-lock-test.py` (from
  `spam-repo-test.py`): usage errors and an empty state;
  `RLIMIT_FSIZE` interrupts export halfway through the header with `SIGXFSZ`
  (D-232); the directory stays empty, retry succeeds and another attempt
  preserves the existing inode and bytes;
  `lock` (dry run, exact bytes and mode, `exists` on a second lock); with a newer
  release, every path that picks a version held to the lock: `outdated`
  (`locked`), `upgrade` of all (held), `upgrade NAME`, `install NAME` (the locked
  version), `install NAME@SPEC`, a local archive, `--with`, another archive of a
  locked version, dry runs, a dependency pulled in (the locked version, not the
  newest) and a dependency only an unlocked version satisfies (`locked`); remove,
  autoremove, pin and unpin unaffected; `unlock` then compared with a twin profile
  that was never locked (`outdated`, dry runs and the upgrade give the same
  answers); hostile lockfiles (non-canonical, another format, no LF, a bad name,
  duplicates, huge, empty, another mode, a symbolic link, a hard link, a directory,
  another owner as root) refusing additions, `upgrade` and `check` while removals
  work, `unlock` removing only a plain file of the scope's owner, `check` removing
  an interrupted write; `export` (exact bytes and mode, never replacing, never
  through a link, refused under a group-writable or missing directory or with `..`)
  and `import` (dry run, the same records and reasons, the same file exported
  again, `exists` for a profile with packages, all or nothing for a missing name,
  a version not offered and `1.0` against `1.0.0`, no repository, the first
  repository deciding a name, hostile files: group- or other-writable, duplicates,
  unsorted, a bad name, no LF, no header, huge, a symbolic link, a hard link, a
  FIFO, a group-writable directory) and import into a locked profile; error and
  self-SIGKILL at every checkpoint of `lock`, `unlock` and `import`, each followed by
  a passing `check`, the old or the new state, and a successful retry.
  After the independent review (`spam-unit` 71 checks in `lock-cases.rs`; the host
  suite 756 commands): the largest export file (256 lines of the longest
  `NAME@VERSION`, 65,552 bytes) reads back and one byte more is refused, in the
  unit cases and through `import`, and the largest lockfile (91,162 bytes) reads
  back; a lockfile placed while `spam-fault` is held after the commit step's check
  (`SPAM_TEST_HOLD` at `cache-written` for an install by name, at `locked` for a
  local archive) is still refused `locked` by `Store::publish`, with nothing
  installed; hostile `.tmp-` entries in the profile directory (a symbolic link, a
  hard link, a directory, a FIFO, another owner as root) are reported by `check`
  and left alone; a lockfile in a profile without a generation refuses a dry run,
  a local archive and `import`, is validated by `check` (its interrupted writes
  removed) and removed by `unlock` (a link left alone); a header-only import into a
  profile with packages is refused `exists`; a dependency no repository offers
  gives the same `dependency` error as a twin that was never locked (install, dry
  run, import, `upgrade NAME`, `upgrade`) while one only an unlocked version
  satisfies stays `locked`; two names with 257 listed versions each are imported
  together, and 129 listed packages with 129 dependencies are refused with the
  package limit and the numbers, nothing changed. The review's surviving mutants
  (no check in `Store::publish`; no check there or at the commit step; `check`
  removing any `.tmp-` entry) fail the host suite; `spam-unit` does not notice
  them. Removing only the commit step's check is not caught: no checkpoint lies
  between planning and that check for a local repository, and `Store::publish`
  refuses everything it would.

- Stage 8 #12 part 5 (D-136, `spam doctor` and `spam env shell`). `spam-unit`
  adds `env-cases`: the shell's environment (the profile's directory in front of
  PATH, followed by `/bin:/usr/bin` when PATH is unset or empty, every other
  variable kept, duplicate PATH entries, `SPAM_ENV`,
  nesting refused, hostile profile names and directories refused, a PATH that is
  not UTF-8), the shell (`$SHELL`, `/bin/slopsh`, unsafe values refused) and the
  accepted and refused `doctor`/`env` command lines; `repo-config-cases` now sees a
  read-only directory check report a `.tmp-` file without removing it. `spam-core`
  runs `scripts/tests/spam-doctor-test.py`: usage errors; a clean scope (exact JSON,
  `--fix --yes` changes nothing, a missing state is not created); pending pointers
  in an active and an inactive profile (reported, `confirm` without `--yes`, removed
  with nothing else changed) and hostile ones (a link out of the state, a regular
  file: reported, kept, not followed); five profiles damaged in five ways plus
  unmanaged `profiles/` entries, all reported in one run, none changed; the state
  root's mode and the old layout; every `~/.local/bin` repair (add, adopt,
  release, rebuild, a lost record) and the notes (an occupied name, a symlinked
  `~/.local/bin` nothing is written through, a dirty default profile whose links
  are not checked); `.tmp-` leftovers in `repositories/` and `cache/` removed and
  hostile ones (a link to a file outside, a directory) kept, and no repair in a
  directory with another problem; repository availability (a failed update, a
  damaged state reported once, an unusable retained state) with nothing fetched;
  the scope lock both ways; error and self-SIGKILL at each of the 9 checkpoints of a
  `--fix --yes` run that makes every kind of repair, after which the next run
  passes with the same final tree; and `env shell` through a real exec of a test
  `SHELL` that records its argv, environment and exit status (PATH, `SPAM_ENV`,
  every other variable, no PATH, the exit status, the dry run, refusals running
  nothing, a damaged profile, a state path with `:`, the `exec` checkpoint).
  `run-test-spam-core` (now with `/bin/slopsh` in its image) runs `env shell` as
  uid 1000 with the real slopsh reading a script: the profile's program is found
  through PATH, `SPAM_ENV` and PATH are as documented, the shell's exit status is
  spam's, and a nested call is refused (202 checks, 19 s under TCG).
  After the independent review the doctor suite also covers: a default profile whose
  `current.next` is not SPAM's (a link with another text, a directory, a file) next
  to a missing link, where `--fix --yes` leaves `~/.local/bin` as it is; as root, a
  pointer `lchown`ed to another uid, reported `foreign pending pointer` and kept
  (printed SKIP when not root); state names with a line break that try to forge
  `doctor: PASS`, `fixed:` and `note:` lines; as root, an ordinary user's read-only
  `doctor --system` hedging on a `.tmp-` file with root's remedy (needs the
  container's own storage: a macOS bind mount shows every file as owned by the
  caller; SKIP when uid 1000 cannot reach the scratch directory); two problems
  whose errors read the same (a symlinked profile, a symlinked `cache/`), both
  reported, each naming its path; and in `env shell`, the three hostile
  `current.next` forms refused (dry run too) while a valid pending pointer starts
  the shell, the shell's open descriptors (none in the state, not the lock) and a
  shell that cannot start (`SHELL` missing or not executable, the default
  `/bin/slopsh` absent) named with its source.

- Stage 8 #12 part 6 (D-137, completion and metapackages). `spam-unit` adds
  `completion-cases` (389 checks): every word of `spam --help` and the command
  words of specification §14/§15 that the parser accepts as a command or a
  `repo`/`profile`/`key` subcommand must be in `COMMANDS`; each table command has
  a sample line the parser accepts, and each of its options (with a valid value)
  keeps it accepted; a value option without its value is refused for that reason;
  the candidates at every position (commands, subcommands, options before and after
  the command, installed/profile/repository names, `--profile` values, the scope
  words before the cursor, `--`, unknown commands, second operands) through a fake
  name reader; names with a newline, space, tab, DEL, non-ASCII, NUL, an escape or
  over 255 bytes dropped; usage errors. `make spam-core-run` runs two new modules:
  `spam-completion-test.py` (the real `spam completion` against a real state:
  installed, profile and repository names; the same answers while another process
  holds the state lock, when `spam list` reports `busy`; the state's metadata
  unchanged; a missing state not created; an unsafe state root gives no names;
  a missing word exits 2) and `spam-meta-test.py` (a package with no files and no
  payload: install with its dependencies as dependencies, `info`/`files`/`verify`/
  `owns`/`deps`/`rdeps`/`graph`/`check`, removal refused while needed, `remove`
  then `autoremove`, explicit and protected dependencies kept, a metapackage of
  metapackages, one without dependencies, two versions with `use`, the user
  scope's `~/.local/bin`, and `repo create|publish` then `install NAME` from that
  repository). `make slopsh-test` (and `-ubsan`) adds twelve hook tests: eleven
  with a fake `spam` (`/bin/sh`) and one with the real `spam`. The first version
  had five of them (four fake, one real); the other seven came after the
  independent review. They cover:
  - arguments and unescaping, and common prefixes;
  - a session of the helper's own, without a controlling terminal: a helper
    writing to `/dev/tty` does not reach the screen, and one that cannot start
    its session does not run;
  - hostile output, output without a final newline, and a failing helper;
  - a helper that never ends and one that floods, each killed and reaped, with
    Tab answering within 4 s;
  - the 64 KiB limit at exactly 65,536 and 65,537 bytes;
  - a child of the helper killed with it;
  - descriptors: none of the shell's own reaches the helper (executable files
    that an emulator keeps open are not counted);
  - a `CHLD` trap that runs once;
  - a silent `fork` failure;
  - the cases where nothing may run, including a line with an earlier command.

  The fault-test shell gains `SLOPSH_TEST_SETSID_ERROR` and
  `SLOPSH_TEST_FORK_ERROR` (`--wrap=setsid,fork`). `slopsh-test` now also needs
  `build/bin/spam`. `completion-cases` checks that `profile remove` never offers
  `default`.

  Mutants, first version:
  - a `rdeps` line removed from `COMMANDS`, and `offerable()` accepting any
    name: each failed `spam-unit` (2 of 5,748 checks);
  - the installed-name reader taking the state lock: failed
    `spam-completion-test.py` (the lock-held case);
  - the hook accepting control bytes: failed the hostile-output test;
  - the hook without its time limit: failed the bounded test.

  After the review, its three surviving faults each fail one of the new tests:
  - no 64 KiB check: the output-limit test;
  - no kill of the helper's group: the children test;
  - the pipe without close-on-exec: the descriptor test.
- Stage 8 #12 part 7 (`spam cache clean`, D-138). `spam-unit` gains
  `cache-clean-cases` (both policies: an archive and an interrupted write accepted,
  one with its creation mode; 15 refused names; symbolic links, directories, FIFOs,
  devices and sockets under both names; hard links, other owners, archives of
  other modes). `spam-fuzz`'s argument family gains the tokens `cache` and `clean`
  and the property that an accepted `cache` command line has no `--profile`.
  `spam-core` runs `scripts/tests/spam-cache-clean-test.py` from
  `spam-repo-test.py`: usage errors; an absent state (an empty cache, nothing
  created); `confirm` without `--yes`, also for the dry run; the dry run's plan
  (two archives and a `.tmp-` file, sizes) with nothing changed; the real run with
  every entry outside `cache/` unchanged (type, mode, owner, links, content), then
  `check`, the installed packages, a refill by the next install, and the human
  output; the user scope with two profiles sharing the cache, and `--system`
  refused for an ordinary user; 19 hostile cache trees (22 as root: another owner
  for an archive, a `.tmp-` file and the directory; one links the cache directory
  to another state's cache holding only sound archives), each refused with `modified`
  for `--yes`, `--dry-run --yes` and no option, with nothing changed inside the
  state or in the directory a link points to; the scope lock: an install held at
  `cache-written` makes `cache clean` busy while its dry run answers, and `cache
  clean` held at `checked` makes install, `repo update`, `repo remove` and a
  second `cache clean` busy; a dry run held at `cache-listed` while a name is
  deleted leaves it out, a real run held there fails (`io`) with nothing removed;
  a cache of 32,769 entries refused (`invalid`, the message naming the directory,
  the limit, that nothing was removed and what to do), then cleaned once entries
  are moved out; error and self-SIGKILL at each of the 7 checkpoints (`locked`,
  `cache-listed`, `checked`, 3 × `cache-file-removed`, `cache-synced`), each followed by
  the expected subset of files, `check`, a retry that empties the cache, and the
  installed packages. `run-test-spam-repo` adds, as uid 1000, `cache clean --yes`
  (three archives before, none after, read by the root self-test without spam's
  state-path rule, which refuses the guest's home for root: a check pins that)
  and `check` after it; in the system scope, the user's `--system cache clean`
  refused with `/var/lib/spam` unchanged, root's `cache clean` without `--yes`
  refused, its dry run removing nothing, the real run leaving `cache/` empty
  (root 0755) and the list in place, `check`, and an install fetching into the
  cache again. Mutants killed: entries that are not regular files accepted
  (unit cases and hostile trees), a real run without the scope lock (the
  concurrency case).

- Stage 8 #12 part 4 (D-132, configuration files and `spam config`). `spam-unit`
  adds `config-cases` (212 checks; 5,580 in all, 5,368 before): the line of every
  TOML statement (`toml::parse_located`), the file parser with every refusal and
  its line (unknown tables and keys, wrong types, 0, negative, above 24 h, above
  32 and 63 bits, arrays of tables, syntax errors with their column, the first
  problem in document order), command-line values, precedence, which files a
  command reads (user scope, system scope, `--root`, no usable `HOME`), the
  faithful rewrite (in place, inserted, appended, CRLF, dotted keys; inline
  tables, quoted keys and headers and invalid files refused), files on disk
  (missing, modes of file and directory, size, a directory, symbolic links to the
  file and in the path, the system file's owner), `config::set` in a scratch home
  (directory and file modes, no change, leftovers removed, a foreign leftover
  kept, an injected failure at each of its four checkpoints, the lock, refusals)
  and `apply` (only configured keys change the limits in use; a broken file
  changes nothing). `spam-fuzz` adds two 12,000-input families: configuration
  files generated from a model (four spellings of the table, valid and invalid
  values, unknown keys, comments, CRLF) that knows the values or the line of the
  first problem, then mutated bytes (no panic, deterministic, values in range,
  problem lines inside the file); for every accepted file `set_text` must succeed
  exactly where the model says a faithful rewrite exists, give the expected
  settings and keep every comment in order; and `spam config [set KEY VALUE]`
  command lines against a model of their rules. `make spam-config-run` (part of
  `make check`, `scripts/tests/spam-config-test.py`): `spam config` in text and
  JSON with no file, both files (the user file wins) and `--system`; the real
  `spam` only with `--root` (no file read, also a broken one; `config set --root`
  is a usage error); `config set` creating `~/.config/spam` (0700) and the file
  (0600), the system file (0644 in a 0755 directory, as root; `permission` as an
  ordinary user), no change, comments kept, unfaithful and invalid files refused
  unchanged; 23 refused command lines (exit 2); files refused with the reason
  (syntax, unknown key, type, range with `FILE:LINE`; a symbolic link, a link in
  the path, a hard link, a FIFO, a directory, group- and world-writable files, a
  group-writable directory, 65,537 bytes, another owner as root or an unreadable
  file as an ordinary user, where the file system enforces modes); a broken file
  refuses `install NAME`, `update`, `repo update` and `repo add` before anything is
  created, but not `list`, `repo list`, `search`, `profile list` or `--root`;
  error and self-SIGKILL at each of `config set`'s four checkpoints (the file is
  the old or the new one, a retry removes the leftover); two `config set` at once
  (the second is `busy`). It runs `spam-fault` with `SPAM_TEST_SYSTEM_CONFIG` in
  place of `/etc/spam/config.toml` and checks that `/etc/spam` is unchanged.
  `make spam-http-repo-run`: `configured_limits()` in `spam-http-repo-servers.py`
  (owners' answer 174.b) runs without `--root` in the user scope of a test `HOME`
  (`--user`, also as root) and without `SPAM_TEST_HTTP_LIMITS`: the first request
  held back 1.5 s passes with no file (default 30 s), fails at 0.5 s with
  `idle_timeout_ms = 500` in the system file, passes with 3000 in the user file
  over it, passes with `--root` while the files say 500, fails with 500 in the user
  file; one file sent in 20 pieces over 2 s fails at 0.8 s with
  `attempt_timeout_ms = 800` and passes with 6000; `update` and `install` fail and
  pass the same way; a broken file refuses `update`, `install` and `repo add`
  before any request.
  After the independent review (2026-12-12): `config-cases` has 271 checks (5,639
  in all): `set_text` at the 64 KiB read limit (a result of 65,536 bytes written,
  65,537 refused), the line of the first problem in large files (line 6,003 after
  6,000 comment lines; out of key order among 3,000 keys, headers and dotted
  keys), and every command line spam accepts classified by
  `cli::reads_configuration` (true exactly for `repo add`, `repo update`,
  `update`, `install NAME`; this checks the classification, not which commands
  open a transport, and not that the limits stay applied until a download
  starts, which only `configured_limits()` measures). `make spam-config-run`
  adds a `set` refused because the result would exceed 64 KiB (file unchanged)
  and one that keeps it at exactly 65,536 bytes, and a `HOME` with a line break
  and an escape character (each human output line stays one line; `--json` keeps
  the exact path): 105 commands as uid 1000 and 106 as root with the state on the
  container's own storage (where the unreadable-file case runs as uid 1000).
  After the maintainer's review (P2, D-132 question 8), `make spam-config-run`
  adds eleven cases of a directory on the path that spam does not trust: a
  symbolic link `~/.config`, a group-writable (0775) `~/.config`, a dangling
  link `~/.config`, and a group-writable or symlinked parent of the system file,
  each with no `spam` directory below it, set nothing (`spam config` shows both
  files `missing` and exits 0; `install NAME`, `update`, `repo update` and `repo
  add` are not refused, `repo update` exits 0); a symlinked `~/.config` with
  `spam/config.toml` or an empty `spam` directory behind it, a group-writable
  `~/.config` with `spam/config.toml` or a dangling link named `spam`, and the
  system file's group-writable or symlinked parent with `spam/config.toml` are
  still refused by `spam config` and the four commands, with the ancestor reason
  and no "no such file", before any state is created. In every case `config set`
  is refused with the ancestor reason (`permission` for an ordinary user's
  `--system`) and writes nothing anywhere under the scratch directory, and
  `config get` is a usage error. 186 commands as uid 1000 with the scratch
  directory on the macOS bind mount.
- Stage 8 #12 combined (`stage8-12-management`, 2026-12-12): the seven parts merged
  onto `main`; each point where they meet has a case committed before its fix.
  `spam-unit`: the completion cases sample every command and option of the seven
  parts and of `repo set-ca`/`unpublish`/`clean` (`combined`), and the guard checks
  the table against the parser for the groups `repo`, `profile`, `key`,
  `transaction`, `cache`, `env` and `config` (it failed 17 checks after the merges);
  `config commands` classifies `upgrade` and `import` (with `--dry-run` and
  `--profile`) as reading the configuration and 14 more command lines of the parts
  (`outdated`, `lock`, `unlock`, `export`, `history`, `transaction list`,
  `rollback`, `clean`, `cache clean`, `doctor`, `doctor --fix`, `env shell`,
  `repo set-ca`, `repo clean`) as not reading it. `configured_limits()` adds
  `upgrade` and `import` (into a new profile after `cache clean`): a first archive
  request held back 1.5 s fails `fetch` under `idle_timeout_ms = 500` and passes
  under 3000, and a broken file refuses both before any request.
  `spam-unpublish-test.py` `basics()`: after every version of an installed
  package is removed, `outdated` names the repository and the removal (status
  `not-offered`), `upgrade NAME` refuses `not-found` with it, and a full
  `upgrade --dry-run` plans only the other name. `spam-lock-test.py`
  `rollback_locked()`: in a locked profile a rollback that removes records or
  brings back locked versions is done, one that brings back unlocked versions is
  refused `locked` with and without `--dry-run` and changes nothing, and after
  `unlock` it is done. `spam-doctor-test.py` `other_parts()`: history records
  after a rollback and a clean, a lockfile, an exported file and a user
  configuration file give no finding, and `--fix --yes` changes nothing.
- Stage 8 #11 and #12 joined (`stage8-11-12-spam`, 2026-12-12), each case committed
  before its fix where there was one. `spam-unit`: completion samples `build` and
  `package` for the guard and checks their options (`--sign-key`, `--output`,
  `--option`, `--time-limit` take a value; `package` offers no scope option);
  `config commands` classifies `build` as reading the configuration and `package`
  as not. `make spam-build-run`: `configured_limits()` runs the build fixture in
  the user scope of a test `HOME` against a server that holds every answer back
  1.5 s: a source and a build dependency's archive stop at `idle_timeout_ms =
  500` (nothing written, no build directory left) and download under 3000;
  `--time-limit 1` still reaches the runner and the download does not count
  against it; `--root` reads no file; a broken file refuses the build before any
  request. `management()`: a package from `build --install` is `not-offered` in
  `outdated`, refused by `upgrade NAME` and by `import` (`not-found`), listed by
  `export`, kept by history and rollback, and a lockfile refuses `build
  --install` of a new version (`locked`); with build-dependency store objects,
  cached archives, a build-cache entry, a leftover build directory and a
  `.spam-build-` temporary file, `doctor` (also `--fix --yes`) reports and changes
  nothing, `clean` leaves them, `cache clean` empties both cache directories, and
  `clean` and `cache clean` during a held build leave its objects and the build
  finishes. `cache_contention()` holds a writer at publication, checks cleanup
  returns `busy` and a second build waits at lookup or publication, and separately
  locks the directory after `build-run` to check publication resumes.
  `cache_replacement()` swaps a file at `checked` and verifies the diagnostic
  names the retained replacement. `install_answer()`: `build --install` of a recipe with an optional
  dependency gives `install.recommendations` (not installed, then installed),
  `install.tls_warnings == []` and the text recommendation line. Review of the
  joint PR: `dependency_refusals()` checks both damaged-store-object messages in
  full; `spam-unpublish-test.py` checks `upgrade NAME`'s whole refusal for a
  package its repository removed; `spam-unit` checks that completion offers
  `build --profile` only after `--install`.

## Continuous integration

The **Commit attribution** job runs on pull requests (D-226). To repeat it,
run `make attribution-test`, then `python3 scripts/check-attribution.py BASE HEAD`
in a full checkout. Use the actual target and contributor commit IDs. Git
selects the commits of HEAD that are on neither BASE nor `origin/main`, including
local merges and side branches; fetch `origin/main` first. An uncredited merge
passes only if Git's automatic merge of its two parents gives the same tree. The
job reports each offending commit by ID and reason. See AGENTS.md §6 for accepted credits.
The regression suite builds disposable Git histories under `BUILD` and also
runs in `make check`. The job does not edit history or verify signatures.

`.github/workflows/ci.yml` (D-085, D-087, D-149) runs four parallel jobs on every pull
request and every push to `main`, on GitHub's x86_64 Linux runners, in an Arch Linux
container pinned to one Arch Linux Archive snapshot (the versions in DEPENDENCIES.md).
Within each job the suites run side by side, `make -j$(nproc) -k -Otarget` (D-189): every
failing suite is reported, and a suite's output appears in one piece when it ends. The
same options work locally. A suite must therefore use its own scratch directory and
port 0, and one that depends on timing belongs after the first `.WAIT` in `check`, where
the slopsh suites and then `spam-http-run` and `spam-https-run` run on a quiet machine.
A manual TCG run keeps
`make run-tests` serial, because its times are measurements:

| Job | Runs | As | Artifact |
|---|---|---|---|
| `make check` | `make -j all`, then `make check` | ordinary user `slop` (with the supplementary group `slopextra`, D-083) | `check-reports` |
| `make run-tests` | `make -j all`, then `make run-tests` with `QEMU_ACCEL=kvm` | ordinary user `slop` (with `slopextra`) | `run-tests-reports` |
| `make slopcc-components-test` | `make -j all`, then `make slopcc-components-test`: the slopcc build, then every component's host suite on it and slopsh's on the `-O1` build (D-151 choice 28), each with a `suite-time:` line (D-149 choice 1); six suites have longer time limits than on GCC's build (D-149 question C) | ordinary user `slop` (with `slopextra`) | `slopcc-components-test-reports` (with `reports/` and `logs/` of `build/slop-run`, `slop-ubsan`, `slop-O1-run` and `slop-O1-ubsan`) |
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
Both a bare Clippy version (Arch) and one with build metadata must match
the whole compiler series, not just its prefix.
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
