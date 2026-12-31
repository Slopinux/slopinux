# Testing

Principle: nothing is assumed to work. A component state (AGENTS.md §5) only moves forward
when the tests for that state have actually been run and passed, and the result is recorded
in the component's `STATUS.md` (D-234). Test results are never invented, edited or summarised more favourably
than the real output.

The D-102 security regressions include an expired account with a correct password
in both console-login suites. `sloplogd-test` and `sloplog-test` also verify that hostile controls,
literal backslashes, UTF-8 bytes and embedded newlines remain intact in the stored
record but are escaped/indented in the client output. Its two rendering assertions
fail against the original client. D-188 adds the permanent console-session
compatibility test to `login-console-test.py`: the preceding session creates
`/tmp/tty-next` to request a witness for one getty start. The test-only launcher
consumes that file and leaves an unprivileged witness with PID 1 before executing
the real getty. Ordinary starts skip the fork. The test rejects orphan exit
messages printed over a login prompt. Each test session arms
the witness by session ID. It and its detached `setsid` child ignore SIGHUP
and keep the same inherited descriptors plus an extra `/dev/tty` descriptor.
They remain outside login's process tree so slopuser#5 can reap all actual
login descendants. The guest bounds the waits for both readiness markers and
both result files. Missing files abort the test. PID 1 must report status 0
after normal logout and status 9 after killing the leader, each between
the command and the following login prompt. For shell SIGKILL, compare `$$`
to the session ID before sending the signal. Expect raw wait status 9 if
the shell is the leader, or 35072 (exit 137) from a supervising login.
Each round requires exactly one status. After logout, SIGKILL
of Alice's shell and a separate SIGKILL of the root session leader (identified
by the session ID, since the monitor can be distinct from the shell), it checks from the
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

Tests of one component are described in its own file (D-234): [sloplibc](https://github.com/Slopinux/sloplibc/blob/main/docs/sloplibc/TESTING.md), [slopinit](https://github.com/Slopinux/slopinit/blob/main/docs/slopinit/TESTING.md), [slopctl](https://github.com/Slopinux/slopctl/blob/main/docs/slopctl/TESTING.md), [sloplogd](https://github.com/Slopinux/sloplogd/blob/main/docs/sloplogd/TESTING.md), [sloplog](https://github.com/Slopinux/sloplog/blob/main/docs/sloplog/TESTING.md), [slopbox](https://github.com/Slopinux/slopbox/blob/main/docs/slopbox/TESTING.md), [slopsh](https://github.com/Slopinux/slopsh/blob/main/docs/slopsh/TESTING.md), [slopuser and slopauth](https://github.com/Slopinux/slopuser/blob/main/docs/slopuser/TESTING.md), [slopcrypto](https://github.com/Slopinux/slopcrypto/blob/main/docs/slopcrypto/TESTING.md), [sloptls](https://github.com/Slopinux/sloptls/blob/main/docs/sloptls/TESTING.md), [slopnet](https://github.com/Slopinux/slopnet/blob/main/docs/slopnet/TESTING.md), [spam](https://github.com/Slopinux/spam/blob/main/docs/spam/TESTING.md), [slopgfx](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/TESTING.md), [the components as compiled by slopcc](slopcc-build/TESTING.md), [rust-port](rust-port/TESTING.md), [stage10](stage10/TESTING.md), [slopsetup](https://github.com/Slopinux/slopsetup/blob/main/docs/slopsetup/TESTING.md), [test-journal-record](https://github.com/Slopinux/test-journal-record/blob/main/docs/test-journal-record/TESTING.md), [test-crash-writer](https://github.com/Slopinux/test-crash-writer/blob/main/docs/test-crash-writer/TESTING.md).
This section keeps the tests of shared tools and of whole images. Describe a new test in
the file of the component it tests.

The tests run in two trees (D-287, [ARCHITECTURE.md §8](ARCHITECTURE.md#8-build-system)). In this repository are
those of images, which contain the components' released programs. Those that need sources run in
`build/source`, and so do `make check` and `make run-tests` after the ones here, by themselves. Their
reports are in `build/source/build/reports/`. A component's own suites run in its repository, and here with
`make check-components`.

- `make source-tree-test` (part of `check`) — `source-tree.py` in a small repository with two components: files,
  links and modes, changes here that are not committed, another commit, a file that is in two places, and what
  must be refused. A second run may fetch and write nothing. The commits in `releases/sources.lock` must be
  those of the releases in `releases/programs.lock`, or differ from them only in tests, documents and `scripts/`.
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
  `slopctl-test` (the client with a socket in the place of PID 1's), `sloplogd-test` and `sloplog-test` (journal daemon and client on the host, each alone, D-273), `logfwd-test` (partial journal
  record drop count and per-service loss attribution), `slopinit-initramfs-test`
  (entries, modes, symlinks,
  `/dev/console`), `mkcpio-test` (the newc writer) and `initramfs-deps-test` (a `make -n`
  against an empty build directory proves every `$(BIN)` initramfs rule builds each
  binary `make-slopinit-initramfs.sh` packs; `gfx-initramfs` once missed `getty`,
  `login` and `passwd`),
  and `object-deps-test` (make's database and a dry run prove the
  Makefile reads the `.d` file of every C and assembly object, so a header change
  rebuilds it; 11 objects were once missing). Stage 6 #5b extends
  `sloplogd-test` with a second ingest writer that must not displace PID 1's connection. Stage 4 adds `slopbox-test`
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
  oneshot exceeds its share of PID 1's 64 KiB journal queue. `journal-chain-test`
  (`slopinit`'s forwarder, `sloplogd` and `sloplog` together on the host)
  sends a uid-1000 flood before and after 80 quiet root records through the
  forwarder, requiring all 80 in the journal and a loss note naming the noisy
  service in either order. The flood fixture limits each pressure flush to
  one byte during enqueue, then restores normal sends. `logfwd-test` checks
  both orders with a fast reader too. `journal-chain-test` also sends a single service's >16 KiB burst
  through `supervise_read` (200 lines) and `supervise_close_output` (400 lines)
  with a live daemon, requiring every line and no loss note. A burst of 900 lines, more than a pipe
  or the queue holds, must end too, with whole lines in order and a note if some are lost. The
  bursts come from a file in memory, so a system that gives small pipes changes nothing (#536).
  `logfwd-test` also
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

  `libc-test-ubsan-slopcc` passes the last two tags.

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
- `make kernel-pin-test` (part of `make check`) — `scripts/kernel-pin.py`, which fetches the pinned
  kernel (D-283), with small archives and a curl that has no network. It must unpack exactly the files
  that the archive's list names, use the kept download again, and take the other kernel when the lock
  changes. It must refuse a wrong SHA-256, a file that is changed, missing, twice there or in no list,
  a link, a device, a path that leaves the directory, a damaged archive, and a directory that it did
  not make; what was there before then stays. Four runs at a time must end with one whole tree. Then
  `make` itself chooses the drivers for the kernels of
  two locks: a changed lock or a damaged tree must count also with an old time, and without a change
  nothing may be built again. `make run-test-images-test` checks that every rule that uses the kernel
  has it as a prerequisite, that nothing in `make check` has it, and that `KERNEL=FILE` fetches nothing.
- `make released-programs-test` (part of `make check`) — `scripts/released-programs.py`, which fetches the released
  programs of the images (D-286, D-287), with small archives and a curl that has no network. It must write
  the programs of the lock, repair a changed one, use the kept download again, and leave other files in the
  directory alone. It must refuse a release without its program, one of an unknown package, one that is no
  archive, the same program twice, a wrong SHA-256, a wrong lock, and a lock that has not exactly the programs
  that are asked for, also if an old one is still there; what was there before then stays. Then
  `make stage6-root-image` with a lock that lacks a release must stop without an image, with the old programs in
  its `bin/` and in a new directory. The real lock must name versions in `packages/released.txt`.
- `make run-qemu-test` (part of `make check`, no boot) — the QEMU runner refuses a
  missing or unset `KERNEL` with a message naming `KERNEL=`, the bzImage version reader
  is unit-tested (D-010), the runner works from another repository's `sdk/` with only its
  helper scripts beside it (D-240), and a fake-QEMU log with passing check lines but a final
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
- `make ubsan-components` (part of `make check` and `all`) — build and audit
  `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan`,
  `slopuser-ubsan`, `login-ubsan`, `passwd-ubsan` and the UBSan `slopuser-test` and
  `passwd-test` builds. Every component object is compiled with the UBSan trap flags,
  and every binary links the original `_start`, `libsloplibc-ubsan.a` and, where it uses
  crypto, `libslopcrypto-ubsan.a`; the account tools also
  `libslopauth-ubsan.a`. `ubsan-trap-run` scans every `build/bin/*-ubsan` for trap
  instructions, sanitizer-runtime symbols and the UBSan libraries, and rejects a link
  against a plain sloplibc/slopcrypto/slopauth (D-056).
- `make checkout-path-test` (part of `make check`) — runs the real `make clean` in small copies
  of the make files, in paths such as `R&D/slopinux`, `slopinux[1]` and `my projects/slopinux`,
  each beside a directory that an unquoted path would hit, and in an ordinary checkout with
  `build/bench$1`, which make expands to `build/bench`, and other values
  of `BUILD` such as `build/bench[1]`. make must refuse the path and delete nothing; with ordinary
  paths it must delete `BUILD` and nothing else, also when `find` may not open a directory there.
  A symbolic link in `BUILD` is not followed: `build/link/`, `build/link/.` and `build/` remove
  the link, and what it points to keeps its mode and content. If `BUILD` is a directory behind a
  link, such as `build/link/sub`, it is deleted, but no mode there is changed first. `make clean`
  of the components' repositories, which always removes `build/`, is tried with the links and with
  `find` too. `make -n` must not run this test.
  With `BUILD=build/link/../x` a rule must write to `build/x`, not beside the directory that the link
  leads to (#538). If `build/test`, `build/slop-run/test` or something directly in one of them is a
  link, make must refuse to run a rule and change nothing there (#539); `make clean` must still
  remove the link. Other directories in `build/`, such as `build/archive (old)/test`, may have any
  name: the shell must not read it as part of a command, and a link in there must be found too. If
  `find` fails, make must stop, unless the directory is gone by then.
- `make run-tests-order-test` (part of `make check`; Stage 8 #14j) — reads the
  `run-tests` prerequisites from make's database and requires `.WAIT` between the last
  default suite and the first slopcc suite. No slopcc suite may precede a
  default-build suite (all twelve, 14i's `run-test-libc-slopcc` and `-debug` and 14k's four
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
  rule that `make -pq` shows like a target, which `slopcc-diff` and `slopld-diff` in
  `slopcc`'s repository would try to build); it failed on both trees before their fixes (D-149). Last, every QEMU suite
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
  the test needs at least eleven slopcc suites. Since #403 it also requires each of the two
  suites of `spam-build-selftest` (`run-test-spam-build` and `run-test-slopcc-package`)
  to boot its own image variable and require its own final banner, and fails if either
  is swapped between the two targets. It also fails if
  a configuration file of the Stage 6 image is not a prerequisite of every rule that builds
  one (#492).
- `make clippy` (part of `make analyze`) — Clippy on every Rust crate with warnings as
  errors and `clippy::undocumented_unsafe_blocks`; `analyze.sh` fails if a crate root
  (`#![no_std]`) exists that no Clippy target covers. `make analyze-test` also
  checks that Rust-only search errors and unreadable `.rs` files fail discovery
  with a diagnostic (the permissions case requires a non-root runner), and that a tree
  without C sources passes only if Clippy covers its Rust crates (D-254).
- `make elf-audit-test` (part of `make check`) — the audit's self-tests, including the
  Rust cases, check 7 and rejection of inputs under `build/rust-port/` and
  `build/rust-native-toolchain/`, including the distinction between old R6
  inputs and ordinary `build/r6/obj` files (ARCHITECTURE.md §4.1).
- `make hostcaps-test` (part of `make check`) — unit tests of
  `scripts/hostcaps.py`, which is also in the SDK, the guard for host cases that expect
  `EPERM` from the kernel (`slopnet-test`'s permission checks, `slopbox-test`'s `insmod` check). It
  reads `CapEff` and `CapAmb` from `/proc/self/status`. The tests feed it made-up
  status texts: each of the 64 bits alone in either set, the other sets, root, and
  missing, repeated or malformed fields, which count as "held" so that an unknown
  state skips the case (D-084).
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
  `services-stage6` units and the test-only `test-journal-record` and
  `test-crash-writer` programs, put together by `scripts/stage10.py` (D-247). It uses a
  fixed UUID/hash seed, mode/ownership fixes inside fakeroot and `SOURCE_DATE_EPOCH=0`;
  two clean builds are byte-identical.
- `make stage6-packages-test` (part of `check`) — packs all packages of
  `packages/base.toml` (D-245), publishes them to a repository with keys made for the run,
  installs them and builds the image from the installed profile, which must equal the normal image byte
  for byte (D-237). `passwd` comes from `libexec/` of its package (D-243). Each missing
  package of the image, a changed byte in each of its installed programs and in a stored archive, and an archive
  changed in the repository must stop the build with a message that names the file and
  leave the previous image untouched. So must two valid packages of which another one than
  `packages/base.toml` names has `passwd` (D-251); `locked-image-test` tries that for all images. So
  must another version that is installed during the build, before or after SPAM is asked for the
  versions, also if it is taken back at once. A valid package with another program must reach the
  image, so the test fails if the build reads `build/bin`.
  As root it packs as user 65534, because `spam package` refuses root.
- `make released-inputs-test` (part of `check`) — `scripts/released_inputs.py` (D-259) with small
  repositories made by the test, about 10 s. After a fix in a library it must name each package
  whose release is older, although every `sdk.lock` on `main` is new, and `spam` when only its
  `sloptls.lock` is old or missing. `slopcc`, which is in no image, must be named too, and a fix that the
  SDK or the copy of a library here did not get. An SDK that changes nothing in a package must
  pass with it, also if only `slopcrypto` changed and the package does not link it. The command
  without arguments must accept a first release that is made here. It must also refuse a missing
  or wrong record, repository, tag, commit, version or library, a `slopcc-bootstrap` recorded with
  any commit but that of the lowest `slopcc` release with its version, an SDK that is not
  published, and a release named with `--library` that has no tag, and say so if Git fails for
  another reason. A `NAME.lock` must be one line with a lowercase SHA-256 and an https address, with
  spaces or tabs between them: the test gives the same locks, good and bad, to the Makefile of a
  component's repository, which must accept and refuse the same, also with an SDK that is unpacked
  already. A package made here needs the tag
  `NAME-vX.Y.Z` on the recorded commit (D-267). That commit must be in the history of `main` of the
  repository it is from, here or its own, and so must the release of a library and the SDK: the same
  tagged commit must be refused before the merge and pass after it, whatever is checked out.
  `--tag`, the check before signing, must refuse the same mistakes.
- `make released-records-check` (part of `check`) — every package in a `packages/*.lock` has a
  line in `packages/released.txt` (D-259). It needs no network and passes without a lock. What
  the packages contain is not checked there: somebody has to run `scripts/released_inputs.py`.
- `make locked-image-test` (part of `check`) — publishes all packages with keys made for the
  run, writes a lock of the Stage 6 image and builds the image from it, which must equal the
  normal one (D-250). A newer package must change nothing until the lock is written again,
  and then exactly one line of it. A missing package, another version or SHA-256, an
  additional package or module, a changed or missing archive, another repository, kernel,
  loader, module, tool version or `mke2fs.conf`, a list of modules that names itself, a module twice
  or no module, another place of a program in `packages/base.toml` with the same packages, a place
  outside its package, a program from another package than that file names, a changed file of
  `config/slop` or script that writes the image (in a copy of the checkout), another tool version
  during the build, a package that brings an additional one, and a lock changed by hand must each
  stop the build, with a message that names this input and no other, and leave the previous image
  alone. If `config/slop`, `make-disk-image.sh` or `mke2fs.conf` changes during the build, the image
  must have the bytes from before. The kernel, loader, modules and media tools are stand-ins here;
  `run-test-locked-media` builds the real media ([stage10](stage10/TESTING.md)). With the stand-ins
  `scripts/locked_set.py` writes the three locks into `packages/` and builds three images with their
  reports, in a copy of the checkout. A place outside must be refused with nothing changed there or
  beside it. A replacement that fails or gets a signal at the first, a middle or the last file, a
  directory or link in the place of a file, and a signal during the work must leave every old file,
  and no file that was not there before. If the old files cannot be put back, they must be kept. A
  run that writes or reads the locks while another one has replaced only the first of them must
  wait, and all three must then be of one run, also if the first run is stopped. No lock may be
  written if a package does not have a program where `packages/base.toml` says, or if a file changes
  while the three are written, so that they do not agree
  with each other or with the checkout. `locked_image.py` alone must also replace an image and all
  its reports or none. About 220 s.
- `make image-report-test` (part of `check`) — reads every entry of the Stage 6 image with
  `debugfs` and requires exactly the entries of `stage6-root.img.report` (D-251). In a copy of
  the image a changed file, mode and link, an additional file and directory, and a missing
  file and FIFO must each be found. The same programs must give the same report, and a
  program of the host in place of `slopsh`, or a file that is no ELF file or is cut off in the
  place of any program, must stop the build and leave the previous image and report alone. With a
  link or a directory in the place of the report, or a link in that of the image or its tree, no
  other file may be written, and either both are replaced or none. An error or SIGTERM at each
  move of the image, the report and the tree, with previous ones and without, a file in the place
  of the tree and a tree that overlaps the image or the programs must leave all three as they were,
  and nothing else. An old tree that cannot be put back must be kept. While one build stops before
  it makes the filesystem, after each of the three moves, or after it let others replace them again,
  another one with another program runs: the image, the report and the tree must all be from the
  build that replaced them last. The test works in a new directory in `build/`; what a link at
  `build/test` leads to must stay as it is. With the Stage 6
  image in the place of the disk in an installer, a report of that disk that is
  missing, is about another disk, lacks a file or is not named by the installer's must be refused.
  `locked-image-test` and `run-test-locked-media` compare the reports of the other images and
  check the package and version of each program.
- `make base-commands-test` (part of `check`) — `BASE_COMMANDS` in `scripts/release.py` must
  be exactly the names in `/bin` of the Stage 6 image, the disk and Live (without the two
  test programs) and `COMING_COMMANDS` in `scripts/stage10.py`, which no image may have yet, and no set-user-ID program may belong to a package (D-243). Packages with
  `bin/passwd`, or with a command of another package, must be refused before anything is
  written. Every program of the Stage 6 image, the disk, the installer and Live must be in
  exactly one package of `packages/base.toml`, every packaged program in an image, and the
  `test-only` packages in Stage 6 alone (D-245). `slopbase` must depend on exactly the packages of the
  disk (D-284). `stage10.py` builds the last three for this from
  files that contain only their own name, without the tools that make filesystems. What `make
  packages` wrote must be exactly `slopbase` with these dependencies and `SHA256SUMS`.
- `make sdk-test` (part of `check`) — builds `sloplibc`, `slopcrypto`, `slophello`, `slopbox`,
  `slopsh`, `slopgfx`, `sloptls`, `spam`,
  `slopsetup`, `test-journal-record` and `test-crash-writer` one at a
  time in `build/test/sdk/`, from a copy of the component's directory and the unpacked archive of
  `make sdk-archive` (D-238, D-240).
  Every program must pass the audit there and equal the ordinary build's byte for byte;
  for `sloptls`, `slopcrypto` and `sloplibc` that is the library, which holds nothing to audit until a program
  links it.
  No command, source or header may lie elsewhere in this repository. `spam` also gets
  `sloptls/`. No production build may use the SDK's `test/` or `source/`.
  Then the component's directory in `tests/` is added and its test programs are compared in
  the same way: every one that links the SDK's test part, UBSan builds above all, and the
  other C ones. The SDK's source of `sloplibc` and its copy of the driver of the `slopcc` build are
  used by `slopcc`'s repository, where `slopcc` compiles itself (D-248, D-255).
  The test then requires a failure for: a private `sloplibc` header, a header
  and an object of another component, a header and a command that reach out of the
  directory, `spam` without `sloptls`, a production program that uses the SDK's test or
  source part, an SDK without each file of the test part, a changed SDK file, and a program
  that differs.
  The archive must have the same bytes when it is made again from a copy with other times
  and modes, contain the files and modes the test lists and the program that `SDK_SPAM` names, and
  nowhere name this repository's path. `repro-check` compares the archives of its two builds.
  An SDK whose number is in `scripts/sdk-published` must have the files that were published, except
  what a compiler made (D-280). No earlier number may be missing there.
- `make run-recipe-test` (part of `check`) — `run-recipe.py` in the SDK, with small recipes that compile
  nothing (D-280). The good one must make exactly the files of the package. Refused are a file too many, a
  missing one, a link, a pipe, an empty directory, another mode, a failure, a source that is not released, a package
  that `package.toml` does not name, and a place outside `build/` or behind a link; what is there must stay.
- `make repository-tests` (part of `check`) — works in the repository of each component in
  `releases/sources.lock`, at its pinned commit, with the SDK made here, the `Makefile` from
  `scripts/component-repository/` and the libraries and headers of this tree in the place of the
  pinned ones (D-249, D-287). So a change of a shared file is tried with every component before it is
  published. `make repository-test-NAME` does it for one. A stand-in for `curl` serves what the locks there
  name. The programs must equal the ordinary build's, `make release` must make and try a release, and
  the suites that `SETTINGS` in `component-repository-test.py` names must pass; `spam` builds only what these need.
  A recipe must ask for exactly the packages that it uses. If it takes the C library from `slopcc`'s package, step 3
  of D-261 must name it, and it must ask for the versions of `slopcc` that D-277 gives; `recipe-compiler-test`
  ([slopcc-build](slopcc-build/TESTING.md)) tries that.
  The recipe's commands, run on this host with `slopsh` and the pinned `slopcc`, must install the files of
  the package with their modes and no others, so that a recipe cannot hide a command of the
  system either (D-243), and its programs must pass the suite `recipe-suite` there, also with a
  source file more. That suite must fail with a broken program in the place of the recipe's, or it
  tests something else. `slopsetup` and `slopinit` may not run on the host,
  `test-journal-record` needs `sloplogd` and `slopctl` needs PID 1, so they have no such suite
  (D-264, D-265, D-274): there the recipe's program is only built. For `slopuser`, whose recipe asks for
  `slopcrypto`'s package, that is made first (D-282). A release must have the file `TEST-ONLY` exactly if `packages/base.toml` says `test-only`.
  The `make release` of a library builds it from the released archive (D-254). The packages of `sloplibc` and
  `slopcrypto` must have exactly their headers and libraries, which `slopcc` compiled and not GCC (D-280);
  `slopcrypto`'s is made again after a change of the recipe and after a source was removed, and refused with a wrong
  pin of the compiler or a file too many.
  `spam` gets the source of `sloptls` as such an archive, made here. That
  archive must be refused when it is changed, and the unpacked source when its lock is newer or
  changed, or when a file in it was edited or added.
  `test-journal-record` pins the header of `sloplogd` (D-272): one that was edited, whose pin
  changed, that another file lies beside or that arrives with other bytes must be refused, and another
  one with its own pin must make the program again.
  `spam`'s suite must also fail with an archive that lacks one of the files in `sloptls/testing/`.
  `sloplibc` is built there without the SDK's own `sloplibc` (D-260): when every file of the SDK
  that is or contains it is replaced by a line that no tool accepts, `libc-test`, `libc-test-ubsan`
  and `rust-test` still have the ordinary bytes, and `make analyze` must name all C sources of the
  library and its tests. `slopbox` with a `sloplibc.lock` must not pass `sdk-parts-check` with a test part, must equal the ordinary one with the same source,
  differ with a changed one, and fail for a header that only the SDK has, for a `sloplibc/` without
  its lock, without the lock when the SDK is spoiled as above, and when `build/` was made with the
  other one of the two libraries. A release of `sloptls` is built with such a lock too. `sloplogd` makes all three fuzz builds with the
  SDK's `sloplibc`; with such a lock and an empty `build/` it must leave out the one that needs the
  debug allocator, and the other two must link only that library (D-273).
  `slopcrypto` gets the same tests (D-263): its three test programs have the ordinary bytes although
  the SDK's own `slopcrypto` is spoiled, and `sloptls-trace` with a `slopcrypto.lock` must link that
  library and RSA test entry, differ with a changed source, and fail for a declaration that only the
  SDK's crate has, for a `slopcrypto/` without its lock and for a `build/` made with the other one.
  What is the same for every component is tested with `slopbox` only: all of `make check` and what
  must fail: a UBSan program that `settings.mk` does not
  name, a release with the SDK's test or source part or with another `BUILD`, a missing file, a
  broken download, a changed archive, and a wrong SDK or version. As root it
  runs make as user 65534, because `spam package` refuses root. `slopsh`'s runs `slopsh-test`, so
  `make check` runs it alone at the end. The whole `make check` of each repository, with the static
  analysis, a second build and every UBSan suite, runs there and not here.
- `make run-test-sdk` (part of `run-tests`) — boots components without this repository, in
  `build/test/sdk-boot/` (D-240). `make run-tests` must pass in the own repository of each
  component in `releases/sources.lock` that has a `tests/NAME/boot.sl`, and run that script in the
  SDK's test image; for `spam` it is only `make boot-test-spam`, because its other QEMU suites
  take minutes and run in its CI. A boot has the time limit of the component's repository, unless
  `TIMEOUT` is given here: 60 s, for `slopuser` 300 s. `sloplibc` has no such script and boots `libc-test`
  with `make run-test-libc`. Without `KERNEL=FILE` here each repository must fetch and boot the kernel that the
  SDK pins (D-288): the report of the boot has to name the repository's own copy, and that has to be the kernel
  in the archive that `scripts/kernel.lock` names. The two programs of Stage 10 boot twice: alone as PID 1, where they must
  give up and power off, and with their `boot.sl`. `slophello` must boot as PID 1 from its own directory and
  the unpacked archive. With this build's `slopinit` as the component's program a boot test
  must pass.
  Six more boots must fail, each with the line on the console that shows why: a script
  that prints the success line in four ways and exits 1, a script killed by a signal, a
  script that hangs (30 s deadline), a test image without a script, a PID 1 that prints
  the expected text only as part of a longer line, and `slophello` in the place of
  `slopinit`. A script file that does not exist must
  stop make before a boot. Up to three guests run at a time.
- `make run-test-sdk-kernel` (the last of `run-tests`) — which kernel `run-test-sdk` boots, only with `slophello`'s
  repository. It starts the real target here and in the tree with the sources. An ordinary run boots the
  repository's own copy of the pinned kernel. With a broken `kernel.lock` in the SDK it fails without a boot. With
  `KERNEL=FILE` it boots that file and fetches nothing. Another kernel with the same version is refused.
- `make component-ci-test` (part of `check`) — the reusable workflow for components names the
  container image and package snapshot of `ci.yml`, can only read and uses no secret, and
  `sdk-release.yml` publishes only the archive that a successful run of `ci.yml` on main kept
  for the tagged commit (D-242). `ci.yml` and `component.yml` must
  try up to five times to install their tools, because the package archive is slow at times
  (#496); the test runs that function with a `pacman` that fails, and refuses any other `pacman`
  command except `pacman -Q`. The Rust of the SDK's
  `toolchain.mk` must be installed as in `ci.yml`, and only for a repository with Rust sources
  (D-254) or a job in a checkout of this one. slopcc must have a job for each `system-` target
  (D-255). Both workflows must give their test user a second group, which `passwd-test` needs (D-083).
  The test breaks each of these rules in copies of the three files and must notice it.
  The workflows themselves run only on GitHub.
- `make release-test` (part of `check`) — `scripts/release.py` in copies of a repository of
  `slophello`, with the recipe files in `tests/release/slophello/` (D-241). The inputs made in
  two directories, with other modes, times and umask, must be the same and have exactly the
  expected files, modes and manifest. Then a trial release: signed, published, installed, updated
  and rolled back. SPAM runs behind a script that notes every key: each must be one of the
  trial's own, mode 0600 in a directory with mode 0700, and none may be left, also after SIGTERM.
  The test requires a clear refusal of wrong versions, placeholders, manifests, sources,
  programs, names and output directories, of changed inputs, and when SPAM signs differently the
  second time, fails to publish, returns another recipe, does not update, or installs other files
  or modes. A package that needs another one to run is tried with that one beside it (`--beside`, D-288): SPAM must
  install both, and a package that is there without being needed, or a wrong file of it, must be noticed. The source archive of a library must unpack to one directory and have the same bytes
  when it is made again (D-254). A library's package is tried with a stand-in made from
  `sloplibc`'s headers, `start.o` and `libsloplibc.a` (D-261): an update adds, changes and
  removes headers, and one that is left, missing or old after the update or the rollback must be
  noticed. Two files at one place, a place outside, a missing file, a program that is not
  executable, prepared files or directories with other modes and a manifest that promises a
  missing recipe must be refused. `make release` starts by removing what an earlier or a stopped one left in
  `build/previous` and `build/release`: a second release must be the same as the first. No other
  directory, and none that is reached through a link, may be removed. `make release` runs in the stand-in with the real
  `component.mk`, with and without `RELEASE_PACKAGE`, and refuses another `BUILD` whose library
  differs from that in `build/`. About 40 s. As root it runs `release.py` as user 65534, because `spam package` refuses root. It does not build the recipe:
  `run-test-slopcc-package` builds `slophello` with `slopcc` in the sandbox, from the recipe in
  `spam/recipes/`, which must ask for exactly the packages that it uses.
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
- `make run-test-stage6-packages` (part of `run-tests`) — boots a copy of the root image
  with a second disk that holds `spam` and a repository with keys made for the run
  (`scripts/tests/stage6-packages-boot-test.py`, D-243). Root installs `slopuser` 1.0.0 in
  the system profile, upgrades to 2.0.0 and rolls back (`tests/stage6/packages.sl`). After
  each step alice logs in with `/bin/login`, fed through a pipe: `login` must be found in
  the profile, `passwd` must be `/bin/passwd`, root's and mode 4755, and must change her hash;
  her next login needs the new password. Then root installs a package with `bin/passwd`, and
  the same check must fail with `passwd: must be setuid root`.
- `make run-test-stage6-crash` (part of `run-tests`) — unclean power-off on the real
  root (`scripts/tests/stage6-crash-test.py`, D-080). It reads the image's ext4
  superblock (journal present, error behaviour `remount-ro`), copies the image and boots
  the copy four times. Each boot must reach the login prompt; root logs in and `dmesg`
  must show `/dev/vda` mounted read-write, after a kill also `recovery complete` (the
  journal replay), and no ext4 error, "unchecked fs", "fs with errors", read-only
  remount or root-mount failure line; `/` must be writable, `test-crash-writer verify`
  must accept every earlier cycle's log and state file and find at least the number of
  records the writer had acknowledged before the kill, and `sloplogd` must accept a
  record that `sloplog` returns. Login can precede the journal socket: retry
  only `ENOENT`/`ECONNREFUSED` at connect, before any write. Read back the
  service, PID and message. A socket write can precede ingestion: repeat
  only an empty query within the same 30 seconds. The root write probe uses
  `WRITE_TIMEOUT` like the durable acknowledgements. `make stage6-journal-test`
  replays a slow root write, startup, empty and failed queries, write failure,
  a wrong service and a shell history echo containing the marker.
  Boots 1-3 then start `test-crash-writer write`
  (64-byte records, fsync every 16, a temporary state file renamed into place and the
  directory fsynced, then a `durable N` line) and SIGKILL QEMU at a fixed pattern:
  after 1, 4 and 12 `durable` lines plus 0, 0.5 and 1.5 s. The writer must still be
  running at the kill. Boot 4 also logs in as alice and must power off cleanly. The
  exact cut point varies with timing; what the suite does does not. The same scenario
  against an image built without the journal is recorded in D-080.
- `make run-tests` — runs every QEMU suite (forty-nine: `run-test`,
  `run-test-libc`, `run-test-libc-ubsan`, the five slopinit suites, `run-test-slopsh`,
  `run-test-slopbox-find-race`,
  `run-test-vga`, `run-test-vga-shell`, `run-test-gfx`, `run-test-login`,
  `run-test-login-termios`, `run-test-passwd-lock`, the two
  slopnet suites, `run-test-stage6-disk`,
  `run-test-stage6-system`, `run-test-stage6-packages`, `run-test-stage6-crash`,
  `run-test-userdb-recovery`, `run-test-sdk`, `run-test-sdk-kernel`, `run-test-rust`, `run-test-spam-unit`, `run-test-spam-core`,
  `run-test-spam-sandbox`, `run-test-spam-build`, `run-test-spam-repo`,
  `run-test-spam-http`, `run-test-spam-https`, `run-test-spam-publish`, the three
  UBSan images, and last the slopcc build's twelve: `run-test-libc-slopcc` and
  `run-test-libc-slopcc-debug` (D-145 choice 13), 14j's five (D-149 choice 11) and
  14k's four UBSan suites (D-150 choice 17), and 14n's `run-test-slopcc-package`
  (D-219), so that their failure hides no
  default-build suite). The default suites can run in parallel (D-189).
- Every test run writes a report to `build/reports/` (what ran, pass/fail, log paths).

### QEMU accelerator and deadlines (D-081)

- Every QEMU invocation (`scripts/run-qemu.sh` in run and test mode, and the suites
  that start QEMU themselves: `disk-persistence-test.sh`, `stage6-system-test.py`,
  `stage6-packages-boot-test.py`, `stage6-crash-test.py` and `userdb-recovery-test.py`) takes its accelerator from `scripts/qemu-accel.sh`: `kvm` when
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
  - 420 s `run-test-slopcc-package` (Stage 8 #14n, D-219): 98 s under TCG on the Mac
    (2026-12-22, 57 checks since slopcc-001), 4 x 98 = 392 → 420. The 49-check version
    took 96 s (390 s), the 42-check one 73-88 s (360 s). 15 s under KVM in CI. With the real
    package of `sloplibc` (103 checks, 2026-12-24) 91 s under TCG on x86_64: unchanged.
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
  - 210 s `run-test-stage6-packages` (one boot): 26 s under TCG on an x86_64 host
    (2026-12-23), where boot 2 of `run-test-stage6-system` takes 22.2 s. The rule alone gives
    120, but no slow host has run it yet, so it is the 180 s above x 26 / 22.2 = 211. 8 s
    under KVM.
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
    2026-12-20, one suite at a time ([slopcc's README](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md) §17 has every time). The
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
    same way, 2026-12-20 (the same README, §16). GCC's UBSan suites keep 60, 120, 660,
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

`.github/workflows/ci.yml` (D-085, D-087, D-149, D-287) runs six parallel jobs on every pull
request and every push to `main`, on GitHub's x86_64 Linux runners, in an Arch Linux
container pinned to one Arch Linux Archive snapshot (the versions in DEPENDENCIES.md).
Within each job the suites run side by side, `make -j$(nproc) -k -Otarget` (D-189): every
failing suite is reported, and a suite's output appears in one piece when it ends. The
same options work locally. A suite must therefore use its own scratch directory and
port 0, and one that depends on timing belongs after a `.WAIT`, where it runs on a quiet machine:
`repository-test-slopsh` at the end of `check`, and in `check-components` the slopsh suites and then
`spam-http-run` and `spam-https-run` one after the other.
A manual TCG run keeps
`make run-tests` serial, because its times are measurements:

| Job | Runs | As | Artifact |
|---|---|---|---|
| `make check` | `make -j all`, then `make check` | ordinary user `slop` (with the supplementary group `slopextra`, D-083) | `check-reports` |
| `make run-tests` | `make -j all`, then `make run-tests` with `QEMU_ACCEL=kvm` | ordinary user `slop` (with `slopextra`) | `run-tests-reports` |
| `make run-tests-media` | `make -j image live-iso`, then `make run-tests-media` with `QEMU_ACCEL=kvm`: `run-test-stage10`, `run-test-live`, `run-test-locked-media` and `run-test-medium` side by side ([stage10](stage10/TESTING.md)). Only this job installs the media tools and checks out SlopBoot (D-244) | ordinary user `slop` (with `slopextra`) | `run-tests-media-reports` |
| `make slopcc-components-test` | `make -j all`, then `make slopcc-components-test`: the slopcc build, then every component's host suite on it and slopsh's on the `-O1` build (D-151 choice 28), each with a `suite-time:` line (D-149 choice 1); six suites have longer time limits than on GCC's build (D-149 question C) | ordinary user `slop` (with `slopextra`) | `slopcc-components-test-reports` (with `reports/` and `logs/` of `slop-run`, `slop-ubsan`, `slop-O1-run` and `slop-O1-ubsan` in `build/source/build`) |
| `make check (root)` | the same | root, Docker's default capabilities | `check-root-reports` |
| `make check-components (root)` | `make -j all`, then `make check-components`: the components' own suites on their pinned sources (D-287) | root, Docker's default capabilities | `check-components-root-reports` |

`make check-parts-test` fails in either tree if a suite is in one of these targets twice, if one that depends on timing does
not run after the others, if `make check` or `make run-tests` leaves out the other tree, or if a target has no job for one of its users. It also fails if
`make run-tests-media` leaves out one of its four suites, has no job, or may run without KVM,
and if a Makefile uses a variable before its definition, because a target added to a list that
way is never made (#495). A recipe that names `$(MAKE)` without calling it is an error too, because
`make -n` would run it (#537).
A pull request that changes documentation only (`scripts/docs-only.py`: Markdown in `docs/`,
at the top of the repository or a component's `README.md`) skips all six jobs. The attribution job decides
this and also runs `scripts/check-decisions.py`, the only check that reads documentation.
A push to `main` always runs everything.

The ordinary-user jobs run as on a developer host: root-only checks report SKIP. The
root jobs run those root-only branches (D-087) and in turn report SKIP for the checks
that only hold for an ordinary user (a mode-0 file is readable by root; the cases that
expect the kernel to refuse a network or module change are never tried as root,
`scripts/hostcaps.py`). They are safe only because the container is thrown away:
do not run them as root on a developer host (AGENTS.md §7). `make run-tests`
is not repeated as root because the QEMU suites already run as root inside the guest.
In `make run-tests` and `make run-tests-media`, a boot fails instead of falling back to
TCG when KVM does not start, and each suite keeps its own deadline (D-081); `grep qemu-timing:` over the job
log lists the accelerator and every margin. A manual run can choose TCG instead, which
is how x86_64 TCG times are measured for the deadline rule (sets D and F above came
from such runs): `gh workflow run ci.yml --ref BRANCH -f qemu_accel=tcg` (pushes and
pull requests always use KVM; the input changes only `make run-tests` and
`make run-tests-media`).
Each job first copies the repository to a directory below its test user's home,
`/home/slop/slopinux` or `/root/slopinux`, owned by that user (D-088), and builds and
tests there, so SPAM's state and signing keys have trusted directory ancestors (the
runner's `/__w` workspace belongs to another uid). A real-CLI empty-state probe checks
this before the longer suites; numeric ownership and modes of the original workspace
ancestors and of the copy's ancestors remain in the setup log. Each job uploads that
copy's `build/reports/` and `build/logs/`, and those in `build/source/build/`, as its artifact.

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
