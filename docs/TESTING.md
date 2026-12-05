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
| **Integration** | Components together (Slopsh running Slopbox, slopinit starting services, sloppkg + slopcrypto) | QEMU | Stage 3 |
| **System / boot** | Full image boots in QEMU, scripted session over serial console, checks output and exit status | QEMU | Stage 1 |
| **Regression** | One test per fixed bug, failing before the fix | Wherever the bug was | Always |
| **Static analysis** | Compiler warnings as errors; plus `-fanalyzer`, `clang --analyze`, `cppcheck` — whichever are available (see DEPENDENCIES.md) | Host | Stage 2 |
| **Memory safety** | Bounds/overflow tests; UBSan/ASan-style builds where possible without host runtimes (e.g. `-fsanitize=undefined -fsanitize-trap`), sloplibc malloc debug mode (canaries, poisoning) | Host and QEMU | Stage 2 |
| **Fuzz** | Parsers of external input: printf formats, TZif zone files (in `libc-test` since Stage 2), user/group/shadow database, shell parser, config parser, journal records, `.slpkg` archives, network replies | Host, as build-time harness, or inside the test suite | Stage 5 (shell), Stage 6 (identity/config/journal), Stage 8 (packages), Stage 9 (network) |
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
  sloplibc's `abs`, must each end with SIGILL. It also requires traps in both UBSan
  libraries, a UBSan library in every UBSan binary's linker map, and no sanitizer runtime
  symbol. Stage 3 adds `slopinit-test-run` (unit parser including `console = interactive`,
dependency order),
  `sloplog-test` (journal daemon/client on the host), `logfwd-test` (partial journal
  record drop count), `slopinit-initramfs-test` (entries, modes, symlinks,
  `/dev/console`) and `mkcpio-test` (the newc writer). Stage 4 adds `slopbox-test`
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
  default/UBSan builds in QEMU. The userdb fuzz suite (#2c) is implemented in
  2026-12-04; a shared-config parser fuzz suite and a journal-record fuzz suite follow. The
  PBKDF2/SHA-256/HMAC code from Stage 6 #5a is checked against NIST CAVP SHA-256 vectors
  (the FIPS 180-4 algorithm), RFC 4231 and RFC 6070-derived PBKDF2-HMAC-SHA256 reference vectors (#5a implemented 2026-12-04) before
  login uses it. `make run-test-stage6-disk` (#1) is implemented 2026-12-04 and runs in
  `make run-tests`; `make run-test-stage6-system` is the planned two-boot integration
  suite (two users, per-user service, persistent journal, `id`/`whoami`) and joins
  `make run-tests` too.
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
- `make slopcrypto-test-run` (part of `make check`) — SHA-256, HMAC-SHA256 and
  PBKDF2-HMAC-SHA256 vectors (FIPS 180-4/NIST CAVP, RFC 4231, PBKDF2 c=1/2/4096), the
  embedded-NUL and error paths, `getrandom` and constant-time comparison, in the normal
  and UBSan-trap builds; both binaries pass the ELF audit. Report in
  `build/reports/slopcrypto-*.txt` (D-045). Stage 8 #1 adds SHA-512 (FIPS 180-4
  examples), the RFC 8032 §7.1 Ed25519 vectors from `tests/slopcrypto/ed25519-rfc8032.txt`
  with every single-bit flip of signature, key and message rejected, the
  strict-verification rejections of D-061, and 1,000 cases generated by the independent
  Python implementation `scripts/ed25519.py` (whose own selftest runs first) that must
  match byte for byte.
- `make run-test-sloppkg` (part of `make run-tests`) — boots `build/sloppkg-initramfs.cpio`
  (slopinit, Slopsh, Slopbox, sloppkg, the test key as the only trusted key, three
  `file://` repositories and two broken packages, all made at build time by
  `scripts/make-sloppkg-initramfs.sh`) and runs `tests/sloppkg/qemu-test.sl` as the
  `pkgtest` unit: update, install by name with a dependency, run the installed program,
  upgrade keeping a modified config file, refuse an older index, a tampered index, a
  tampered package and an unsigned package with the installed state unchanged, remove the
  package and its dependency. The `http://` part waits for the Stage 9 guest network
  (D-065).
- `make sloppkg-test` (part of `make check`) — `tests/sloppkg/test_sloppkg.py` against
  `sloppkg` and `sloppkg-ubsan`, below `build/test/sloppkg` with `--root`: the C and
  Python builders give byte-identical packages, builds are reproducible, and every
  refusal of SLOPPKG.md (signature, key, truncation, hashes, limits, paths, canonical
  form, key-file modes, FIFOs) is checked with its message; plus the version table.
  Report in `build/reports/sloppkg-*.txt`.
- `make sloppkg-fuzz` (part of `make check`) — `tests/sloppkg/gen-fuzz.py` makes 10,000
  mutated manifests, 2,000 repository index texts, 10,000 HTTP responses (fed to the
  response parser in 1–64-byte pieces) and 500 whole packages (seed `0x5108`; packages signed with the test
  key so the parser behind the signature is reached), fed to the UBSan-trap reader
  harness with 2 s per input and 90 s overall. Report in `build/reports/sloppkg-fuzz-*.txt`.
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
- `make slopsh-bench` — optional host benchmark: startup, one Slopbox command,
  a 1,000-line script, a 4.25 MB text pipeline and RSS from `/proc/PID/smaps_rollup`.
- `make run-test-slopinit` — boot slopinit and run the end-to-end service, journal,
  orphan, stop-timeout, oneshot start-timeout, busy-output drain and poweroff checks,
  plus the Slopsh `-c`, kernel shebang and text pipeline tests against real
  Slopbox commands.
- `make run-test-slopinit-reboot` / `-sigterm` / `-sigint` — the same boot with a
  `slopctl reboot`, SIGTERM poweroff or SIGINT reboot ending; `scripts/run-qemu.sh`
  accepts `EXPECT=poweroff|reboot` and records it in the report.
- `make run-test-slopinit-nolog` — the slopinit boot without the `sloplogd` binary
  (see above).
- `make run-test-slopsh` — launches `make run` and types into its serial console
  (`scripts/tests/slopsh-console-test.py`). It checks the prompt, history recall,
  multiline input, a redirected pipeline, a sorted glob, a function with an
  expanding here-document, Ctrl-C at the prompt and during `cat`, an INT trap,
  background jobs with `jobs` and `fg`, Ctrl-Z and `fg`, and `slopctl status`.
  `slopctl poweroff` must end the VM cleanly without a kernel panic (D-043).
- `make run-test-stage6-disk` — builds a 64 MiB ext4 image with a test `/init`, boots
  it twice with `root=/dev/vda` on virtio, and requires the marker written by the first
  boot to match in the second. Both boots must power down without a kernel panic
  (D-046). The image is rebuilt before every run, so a stale marker cannot pass; the
  report records the image SHA-256 and the QEMU/mke2fs versions.
- `make run-tests` — runs every QEMU suite (`run-test`, `run-test-libc`,
  `run-test-libc-ubsan`, the five slopinit suites, `run-test-slopsh`, the Stage 6 disk
  probe from #1, and the planned `run-test-stage6-system`; future suites join too);
  it fails if any suite fails.
- Every test run writes a report to `build/reports/` (what ran, pass/fail, log paths).
- Tests that are slow or need QEMU are marked so they can be selected separately; they are not
  skipped silently. A skipped test is reported as SKIPPED with the reason.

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
