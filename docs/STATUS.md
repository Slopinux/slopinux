# Status

Last updated: 2026-12-04. Only verified facts go here (see AGENTS.md §5).

**Latest completed stage:** 5 — Slopsh. Phase 1 (PR #19) and the first Phase 2 increment (text
pipes and redirections, PR #20) are merged; Stage 5 #4 (globbing, command substitution,
`&&`/`||`, multiline input) and #5 (compound commands, functions, `local`, `cd`,
here-documents) are implemented and tested, and so are #12 (`true`, `false`,
`test`/`[` builtins, D-029) and #6 (signals, `trap`, background jobs and job control,
D-030); #7 added `"$@"`/`$*` (D-031) and the POSIX table with its deviations
(SLOPSH.md); `make run` boots to a Slopsh prompt with job control (D-025, D-043).
Stages 3 and 4 met their criteria (PRs #14–#18). Stage 3 follow-ups are listed
under Next tasks. Stage 5 acceptance criteria were agreed with the owner on 2026-12-03:
Phases 1, 2 and 5; Phases 3, 4 and 6 move to Stage 11 (D-026, renumbered by D-032).
On 2026-12-04 the owner added Stage 5 #13 (missing POSIX features) and a new Stage 7 for
bugs and known issues; the later stages moved up by one (D-032). #13 was split into six
PRs (D-033: D-034 to D-039, PRs #31–#36), all merged on 2026-12-04. Stage 5 #8 added the
Slopsh editor, multiline editing, history and reverse search, and completion (D-040),
#10 the bounded lexer/parser suite (D-041), #9 lexical highlighting, history
suggestions and per-user editor configuration (D-042), and #11 made that prompt the
default boot and tests it directly (D-043). A review follow-up (D-044) shows UTF-8
letters in the editor and fixes four review findings.

**Language:** on 2026-12-04 the whole runtime and every test program were rewritten from
C to Rust at the owner's request (D-047): sloplibc is a `no_std` Rust crate on the
toolchain's `core` and `alloc`, and slopinit, slopctl, sloplogd, sloplog, slopbox,
slopsh and slophello are Rust programs on it. No C or assembly source is left. The
test scripts were kept and every C test check has a Rust counterpart except those
whose subject no longer exists (NULL arguments, `errno`, static buffers; listed in
D-047). **The Rust build has so far been verified only in the development container on
an Arm Mac** (`scripts/dev-container/`: the build under x86_64 emulation, everything that
runs Slopinux code in QEMU with a real 7.3.6-zen1-2-zen kernel). It has not yet been
built or tested on the x86_64 Arch build host; that is the first of the *Next tasks*.
The Stage 5 features that landed on `main` in C the same day (D-040 to D-043) were
added to the Rust shell before the two were merged.

**Builds:** `scripts/dev-container/check.sh` PASS 2026-12-04 (Rust, D-047), which is
`make check` in two halves. `make check-build` in the container: environment, every
program and test program built with warnings as errors and audited (seven checks),
the toolchain probe, the audit self-test (47 audit runs plus the parser unit tests; the
unreadable-map case is skipped there because the container runs as root), Clippy on
every crate with its self-test, the newc writer, initramfs contents, the QEMU runner's
tests, maths constants regenerated and compared, and reproducibility (29 artifacts of
two clean builds byte-identical, both sloplibc libraries included). `make host-tests`
in the test VM: slophello, the libc test suite with the default and the debug
allocator (including 10,561 generated printf cases, 5,282 + 16,962 generated maths
cases and the time tables), the allocator debug probes, the panic probes (21 modes),
the slopinit unit parser (47 checks), the logfwd partial-record test (4), the journal
(74 checks), Slopbox (206 checks), Slopsh (159 tests) and the Slopsh
lexer/parser corpus (12,288 generated inputs, 12,122 distinct, no crash, panic or timeout). **Boots:** `make run-tests`
PASS 2026-12-04 in the container (kernel 7.3.6-zen1-2-zen, QEMU 11.1.4) — slophello,
the libc test suite, five slopinit
images (normal poweroff, `slopctl reboot`, SIGTERM poweroff, SIGINT reboot, no journal daemon)
and the interactive Slopsh image (`run-test-slopsh` drives `make run` over serial:
redirected pipeline, sorted glob, function with here-document, history recall,
Ctrl-C, a trap, `&`, `jobs`, `fg` and Ctrl-Z, 49 checks) each run as
`/init`, print on `ttyS0`, end the VM through `reboot(2)`, with no kernel panic. The
slopinit suite exercises mounts, console, environment, service ordering, restart,
stop timeout, `slopctl`, enable/disable, the journal, orphan reaping, Slopbox smoke,
Slopsh `-c`, kernel shebang execution, text pipes and redirections and the POSIX
script of criterion 10 (also in the `nolog` image), and shutdown.

## In progress

| Agent / model | Since | Task |
|---|---|---|
| — | — | — |

## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

| Component | State | Implemented | Missing | Builds | Tests | Known problems | Next task |
|---|---|---|---|---|---|---|---|
| build system | UNIT-TESTED | `Makefile` (`all`, `check`, `check-env`, `slophello-test`, `libc-test-run`, `libc-test-debug`, `malloc-debug`, `malloc-debug-run`, `panic-probe`, `panic-probe-run`, `check-build`, `host-tests`, `clippy-NAME`, `run-qemu-test`, `math-consts-check`, `analyze`, `analyze-test`, `mkcpio-test`, `slopinit`, `slopctl`, `sloplogd`, `sloplog`, `slopinit-test`, `slopinit-selftest`, `slopinit-test-service`, `logfwd-test`, `logfwd-test-run`, `slopbox`, `slopbox-test`, `slopbox-guard-test`, `slopbox-ps-race-test`, `slopsh`, `slopsh-test`, `slopsh-bench`, `slopinit-initramfs[-test]`, `slopinit-reboot/sigterm/sigint-initramfs`, `slopinit-nolog-initramfs`, `slopsh-initramfs`, `slopinit-test-run`, `sloplog-test`, `initramfs`, `libc-test-initramfs`, `run`, `run-slophello`, `run-slopsh`, `run-test`, `run-test-libc`, `run-test-slopinit[-reboot\|-sigterm\|-sigint\|-nolog]`, `run-test-slopsh`, `run-tests`, `repro-check`, `clean`), `scripts/check-env.sh`, `scripts/build-step.sh` logging, per-suite reports; builds with `rustc` directly, no Cargo (D-047); `scripts/dev-container/` (container image, `run.sh`, the test VM `vm-run.sh`, `check.sh`) for hosts that are not x86_64 Linux | image/ISO targets (Stage 10) | n/a | ok 2026-12-04 (`scripts/dev-container/check.sh`; 29 artifacts of two clean builds byte-identical: every runtime and test binary, both sloplibc libraries and eight initramfs archives; missing-tool paths exit 1) | kernel default is Arch `linux-zen` specific (`KERNEL=` elsewhere, D-010) | keep audit coverage |
| ELF audit | UNIT-TESTED | `scripts/elf-audit.py` (seven checks of ARCHITECTURE.md §4.1; `--rust-sysroot` admits only the toolchain's `core`, `alloc` and `compiler_builtins` libraries, check 7 attributes `memcpy` & co. to Slopinux inputs by address, D-047), wired into `make`; audits slophello, libc-test, libc-test-debug, malloc-debug, panic-probe, slopinit, slopctl, sloplogd, sloplog, slopbox, slopbox-guard-test, slopbox-ps-race-test, slopsh, slopsh-fault-test, logfwd-test, slopinit-test, slopinit-selftest, slopinit-test-service and the probe; self-tests in `scripts/tests/` | — | n/a | ok 2026-12-04 (47 audit runs: probe, slophello and space-path input accepted; dynamic and static Rust `std` programs with CRT/libc/libgcc, missing/no-LOAD map, dotted/double-slash, unrecognised/malformed LOAD, relocation and hex-size cases, every toolchain library except the three admitted, look-alike and symlinked sysroots, and foreign, unlisted, duplicated and file-local helpers rejected; the unreadable-map case was skipped because the container runs as root) | linker scripts are outside the map check | audit every new binary |
| sloplibc | UNIT-TESTED | Rust `no_std` crate (D-047), one module per area: `arch` (x86_64 `_start`, raw syscalls, numbers and kernel structures), `rt` (start-up, `exit`/`atexit`/`abort`, the panic handler), `mem` (`memcpy` & co. for the compiler), `heap` (the allocator of D-013 behind `alloc`, with a debug mode), `errno`, `env`, `fd`, `fs`, `io` (buffered streams and the print macros), `printf` (exact C formatting, D-015), `ctype`, `bytes`, `process`, `signal`, `termios`, `socket`, `poll`, `sys`, `math` (exact basics and transcendental functions below 1 ulp in `f32`, `f64` and the x87 `F80`; D-016, D-018), `time` (clocks, calendar, time zones from POSIX strings and TZif files, `strftime`; D-016), `cstr`, `global`; see the module table below | other C17 maths functions (`erf`, `tgamma`, `asinh`, `fma`, …) and `f32`/`F80` variants of the D-016 basics (outside the agreed scope, D-018); the parts of the C library's API that only served C strings and static buffers were not carried over (D-047) | ok 2026-12-04 | `libc-test` (15 test modules: start-up, strings, ctype, files, process, signals, sockets, filesystem, maths, transcendental maths, time, printf, floating-point printf, environment, stdio) PASS 2026-12-04 on the host (test VM) with the default and the debug allocator and in QEMU as `/init`; the script also feeds a fixed stdin, compares stdout byte for byte, checks stderr is unbuffered, runs the exit/atexit, abort, closed-stdout and allocation-failure modes, the limited-memory runs and times out a hung run; `malloc-debug` proves canary overflow (including alignment slack), double free, write-after-free and realloc-after-free detection; `panic-probe` proves that 20 kinds of run-time fault end with one report line and SIGABRT; Clippy clean for both allocator builds | default build has no canaries (debug mode is opt-in); no thread safety (process-wide state is in `Global` cells; a second borrow panics); `EINTR` paths mostly untested; `env::get` and `env::vars` panic instead of failing when memory runs out; the D-018 maths functions take about 0.6–1.4 µs per call (measured for the C version, not re-measured) | added as later components need them |
| slophello | SYSTEM-TESTED | banner, `--fail` exit variant, PID 1 power-off | — | ok 2026-12-04 | host exact-output/exit test ok; `make run-test` PASS 2026-12-04 | Stage 1 fixture only | replaced by slopinit in Stage 3 |
| slopinit | SYSTEM-TESTED | PID 1 mounts `/proc` `/sys` `/dev` `/run` `/tmp`, opens `/dev/console` for fds 0–2, sets `PATH`/`HOME`/`USER`/`SHELL`/`TERM`/`PWD`, blocks signals and reads them through `signalfd`, reaps children and orphans, loads `key = value` units from available/ and enabled/ symlinks, orders `after`/`requires`, starts `simple`/`oneshot` units, restarts per policy with backoff, enforces `start_timeout` (oneshot default 30 s, 0 disables), drains every service while waiting for a oneshot, stops process groups with SIGTERM then SIGKILL after `stop_timeout`, forwards stdout/stderr to sloplogd through a bounded non-blocking buffer, serves `/run/slop/control.sock` (`slopctl list/status/start/stop/restart/enable/disable/poweroff/reboot`), hands `console = interactive` units the console's tty as stdin/stdout/stderr and controlling terminal (D-025), and powers off/reboots on command or SIGTERM/SIGINT | readiness notification (`READY=1`), socket activation, targets, reload, per-service users, persistent logs; runtime failure of a required unit does not stop dependents | ok 2026-12-04 (Rust, D-047; ELF audit) | `slopinit-test` 47 host checks (including `console = interactive` parsing); `logfwd-test` 4 checks for the partial-record drop count; QEMU `run-test-slopinit` (poweroff), `-reboot`, `-sigterm`, `-sigint`, `-nolog` and `run-test-slopsh` (interactive console with job control: Ctrl-C reaches the foreground job, never PID 1) all PASS 2026-12-04, including a oneshot over the start timeout, a busy service drained during the wait, root mode, restart cancellation, slopbox smoke, a `sloplog -f` live-follow check and a boot without `sloplogd` (missing-binary restart loop, queue overflow); report in `build/reports/` | root-only control/journal sockets; no cgroups; journal volatile | Stage 3 follow-ups: readiness, reload, post-start required-unit failure |
| sloplog | SYSTEM-TESTED | `sloplogd`: in-memory 512-entry ring, ingest/query Unix sockets mode 0600, service/stream/pid/timestamp records, filters by service, last N, sequence cursor and drop counter; `sloplog`: `-u`, `-n`, `-f` polling snapshots | persistent journal, `/dev/log`, kernel log capture, rate limiting, structured priorities | ok 2026-12-04 (Rust, D-047; ELF audit) | host `sloplog-test` 74 checks (filters, tail, follow, ring eviction, no daemon, wire-format limits, twelve hostile records, eight bad queries, one writer at a time, exact client output in two time zones, the ring kept out of the binary's file); QEMU journal checks in `run-test-slopinit` | volatile ring; one ingest connection; query responses block the daemon while being written; a query client that closes before reading a large answer kills the daemon with SIGPIPE (see Known issues) | Stage 6: persistence and `/dev/log` |
| slopbox | INTEGRATION-TESTED | multi-call `slopbox` dispatcher; `ls mkdir rmdir rm cp mv ln readlink stat touch chmod chown echo cat head tail wc printf uname env date id whoami find grep sort ps kill df mount umount dmesg`; command symlinks in the image; libc `getcwd`/`rename`/`link`/`chown`/`getuid`/`getgid`/`uname`/`utimensat`/`strrchr`/`strerror`/`statfs`/`fstatfs`/`klogctl` | recursive `cp`, symbolic `chmod`, passwd-backed `id`/`whoami`, regex `grep`, `kill` process groups, `mount` fstab/listing, richer `ps` options | ok 2026-12-04 (Rust, D-047; ELF audit) | host `slopbox-test` 206 checks (2026-12-04) plus `slopbox-guard-test` (18 path cases) plus `slopbox-ps-race-test` (deterministic ps exit race, 7 checks), including the PR #16 regressions, the issue #26 regression (empty and all-hidden `ls` directories succeed silently; `ls -a` shows the hidden entry; a missing path still reports its real error) and success/error paths for every new command; QEMU slopinit selftest runs `find`, `grep`, `sort -n`, `ps`, `kill -0`, `df`, a real tmpfs `mount`/`umount` pair and `dmesg`, plus the earlier command smoke checks | `grep` is fixed-string; a pattern with BRE metacharacters needs `-F`; `sort -n` compares a decimal numeric prefix (no exponent); `ps` prints the kernel `comm`; `df` uses the path as the filesystem name; `dmesg` needs CAP_SYSLOG; `mount`/`umount` host tests cover usage only (QEMU mounts tmpfs) | Stage 4 #5 done; Stage 5 |
| Slopsh | SYSTEM-TESTED (implemented subset) | shared script/prompt parser, quoting and parameters, local/exported variables, command lists, PATH lookup, foreground execution, kernel shebang, language version marker, concurrent text pipes, ordered file and fd redirections, `&&`/`\|\|`, `$(...)` command substitution, pathname expansion (`*` `?` `[...]`, classes), commands spanning lines with a `> ` continuation prompt (Stage 5 #4, D-027), `if`/`while`/`until`/`for`/`case`, `!`, subshells, `{ ...; }`, functions with `return` and `local`, `break`/`continue`, `cd`, here-documents (Stage 5 #5, D-028), `true`, `false`, `test` and `[` (Stage 5 #12, D-029), background lists and `$!`, `wait`, `trap` (EXIT and signals), job control with `jobs`, `fg`, `bg`, Ctrl-C and Ctrl-Z (Stage 5 #6, D-030), `"$@"`/`$*` (Stage 5 #7, D-031); prefix assignments (`x=1 cmd`), `readonly`, `exec` and `command` with `-p`/`-v`/`-V` (Stage 5 #13 PR 1, D-034), `set --` and the variable listing, `shift`, `eval`, `.` and `times` (PR 2, D-035), the `set` options `-abCefhmnuvx`, `-o` names with `ignoreeof`, `nolog`, `pipefail`, `set -o`/`+o` listings, `$-`, `>|` and the same options at invocation (PR 3, D-036), the `${...}` operators `:-` `-` `:=` `=` `:?` `?` `:+` `+` `%` `%%` `#` `##` and `${#x}`, tilde expansion with `~NAME` from `/etc/passwd` (PR 4, D-037), arithmetic `$((...))` on signed 64-bit integers with overflow errors (PR 5, D-038), `read` (`-r`, `-d`), `umask` (octal, symbolic, `-S`), `getopts` and `OPTIND` (PR 6, D-039); POSIX table and deviations in SLOPSH.md | rest of Phase 2 and Phase 5 (Stage 5), Phases 3, 4 and 6 (Stage 11); see [SLOPSH.md](SLOPSH.md) and [ROADMAP.md](ROADMAP.md#stage-5--slopsh) | ok 2026-12-04 (Rust, D-047; ELF audit, reproducibility) | 159 host tests, 18 of them for the editor in the next row (with the regression tests for the findings of three rounds of 2026-12-04 reviews of #31–#36; third round: `command exec` keeping prefix assignments temporary, a backslash-newline inside a tilde-prefix, Ctrl-C in `read` after a backslash on a byte-at-a-time terminal; second round: comment-only `.` files, a loop condition's status when it unwinds (also `while return 3`), `set -x` lines written with one write (a stress test of 200 traced pipeline stages), tilde expansion across a backslash-newline, `$(($x))` with the lowest 64-bit value, `read` escapes of newline and NUL; first round: `exec` redirections all or nothing, `$?` at the start of a `.` file, `set -e` on a compound command's own redirection, a 100-level budget for nested `${...}`/`$((...))` that ended a stack overflow, tilde only after the first `=`, the lowest 64-bit value in arithmetic variables, `read`'s terminator, `getopts` resets) including `read` (splitting, escapes, continuation, end of file, byte-by-byte input, Ctrl-C at the prompt), `umask` (octal, symbolic, `-S`, a new file's mode), `getopts` (grouped options, arguments, silent mode, `OPTIND` reset) with their errors, and the criterion-10 script `posix.sl`, which the QEMU self-test also runs through its `#!` line in all five slopinit images; arithmetic (every operator and base, variables, assignment operators, short-circuiting, nested expansions, 26 error cases including overflow, division by zero, shifts and nesting, `set -u`, in loops, here-documents, `case` and operator words); also every `${...}` operator with and without `:` (only the needed word expanded, words with blanks, quotes, newlines and `}`), assignments and errors through them (readonly, positional, interactive recovery), lengths and pattern removal (bytes, quoted and expanded pattern parts), `set -u` with operators, operator syntax errors, operators in here-documents and `case`, tilde expansion (assignments, quoting, `HOME` unset, `~NAME`); also every `set` option (the `-e` exemptions, `-u` errors in each kind of word, `-x` trace format and `PS4`, `-C` with `>|` and devices, `-a`, `pipefail`, `-v` and `-n` scripts), the option listings read back, `$-`, invocation options and their errors, a shebang option, and on a pseudo-terminal `set +m`/`-m`, `set -b`, `ignoreeof`, `-n`, `-u` and `-e`; also `set` operands and the listing read back, `shift`, `eval` (joining, `break` and `exit` through it, syntax errors ending a script), `.` (PATH search, `return`, nesting, syntax errors with file positions, unreadable and missing files), `times` format, `eval`/`.` nesting under a 1 MiB stack and interactive recovery from their syntax errors, prefix assignments for programs, functions, regular and special builtins and with no command name, readonly variables (listing read back, every refusal, assignment errors ending a script, interactive recovery), `exec` with and without a command (126/127, kept descriptors, failed exec restoring descriptors and the signal mask on a pseudo-terminal), `command` and its `-v`/`-V`/`-p` errors, and malformed pipe/redirection input, injected close/restore failures, and success and error paths for globbing, substitution, `&&`/`\|\|`, multiline input, every compound command, functions, `local`, `cd`, here-documents and every `test`/`[` operator and usage error, background lists, `wait`, `jobs`, traps (EXIT, ignore, reset, listing, errors, `trap '' CHLD`, a CHLD action with a command, a job ending during a CHLD action), the 1,024-job limit and, on a pseudo-terminal, Ctrl-C, Ctrl-Z, `fg`, `bg`, job specs and terminal modes, plus nesting limits and deep recursion through nested bodies under a 1 MiB stack; all five slopinit QEMU suites run Slopsh and Slopbox together, including a two-line glob/substitution/`&&` command and a multi-line function with `local`, `cd`, `for`, `case`, a subshell and a here-document, and `test` device, directory and root permission checks; `run-test-slopsh` types into an interactive prompt on the QEMU console, including a two-line command, Ctrl-C at the prompt and on `cat`, an INT trap, `cat &`, `jobs`, `fg` and Ctrl-Z | 256 words and redirections per simple command; user fds 0–9; no backquotes (full list in SLOPSH.md, "Deviations from POSIX"); `set -o vi` waits for the line editor, `-h` and `nolog` have no effect, `PS4` is not expanded, and `set -u` errors in a program's own redirections fail only that command (D-036); `export` of an unset readonly name is an error (D-034); `.` takes one operand (D-035); physical `cd` only; no `kill` builtin or job listing in subshells (D-030); no field splitting (by design, D-027) or structured pipes; `test` takes at most four arguments (no `-a`/`-o`) and checks `-r`/`-w`/`-x` with the real IDs (D-029) | Stage 5 #10 (generated-input tests of the lexer and parser; overflow checks are on in every build since D-047) |
| Slopsh editor (Stage 5 #8/#9) | SYSTEM-TESTED | inline and multiline editing, searchable session history and private bounded snapshots, `PATH` and file completion, `TERM=dumb` fallback (D-040); lexical highlighting, explicit history-suggestion acceptance and `$HOME/.slopsh.conf` (D-042); UTF-8 letters shown and edited whole, NUL keystrokes ignored, only the visible suggestion accepted, unusable config reported (D-044) | — | ok 2026-12-04 (Rust, D-047; part of the `slopsh` binary) | PTY editor cases in the host suite; new cases cover colours, suggestions and config, including script output/status parity; D-044 regression tests (NUL keystroke, visible suggestion on a 30-column terminal, UTF-8 editing and escapes, untrusted config diagnostics) failed before the fix; serial history recall, multiline and job-control checks in QEMU | only narrow Latin/Greek/Cyrillic/currency UTF-8 is shown as text (others `\xNN`); the prompt-width guard has no test while prompts are fixed; literal-word completion and lexical colouring; see [editing reference](SLOPSH.md#interactive-editing-and-history) | Stage 5 #11 |
| Slopsh lexer/parser suite (Stage 5 #10) | UNIT-TESTED | `slopsh-fuzz` (D-041), one of the host suites; it ran against a UBSan trap build of the C shell and runs against the one Rust build, whose overflow checks are always on (D-047) | — | n/a | 12,288 generated syntax-only inputs (12,122 distinct, seed `0x5a10`) with no crash, panic or timeout, 2026-12-04 in the test VM, where the run needs 77 to 108 s and the limit was raised to 300 s; the 90 s limit on a native host is not yet tested for the Rust shell | — | keep the suite in `make check` |
| sloppkg | PLANNED | — | everything | — | — | — | Stage 8 |
| slopcrypto | PLANNED | — | everything | — | — | — | Stage 8 |
| slopnet | PLANNED | — | everything | — | — | — | Stage 9 |

"Builds" and "Tests" give the result of the last real run with its date, e.g.
`ok 2026-12-03` or `FAIL 2026-12-03 (see build/reports/…)`, never a guess.
Every suite named in the table passed on 2026-12-04 against the Rust build (D-047) in
the development container and its test VM (*Builds* and *Boots* above). A row's
description of what a suite covers was written for the C implementation and holds for
the Rust one, whose tests were ported check by check.

### sloplibc modules

One line per module of the Rust crate (`sloplibc/src/`, D-047):
`implemented` / `partial (what is missing)` / `unsupported`. Fallible functions return
`Result<T, Errno>`; there is no global `errno`. The test modules are in
`tests/sloplibc/libc-test/`; "host" means `libc-test.sh` against the default and the
debug allocator, "QEMU" means `make run-test-libc` (the suite as `/init`).
Target list in `docs/ROADMAP.md` Stage 2.

| Module | Interface | State | Evidence |
|---|---|---|---|
| `arch::x86_64`, `rt` | `_start` (argc/argv/envp/auxv), `syscall0`…`syscall6`, syscall numbers and kernel structures, `entry!`, `exit`, `_exit`, `atexit` (32 handlers), `abort`, the panic handler, `rust_eh_personality`, `_Unwind_Resume` | implemented | `startup.rs`: argument count, sentinel argument, auxv placement, the -4095..-1 error range; host script modes for `exit`/`atexit` (reverse order, a handler registered during exit, the 33rd failing, streams flushed after handlers), `abort` (status 134 normal, blocked and inherited-ignored SIGABRT, nothing flushed), a closed standard output and a failed allocation (one panic line, status 134); `panic-probe` (21 modes) on the host; every QEMU suite starts and ends through this code |
| `mem` | `memcpy` `memmove` `memset` `memcmp` `bcmp` `strlen` (the helpers the compiler calls; audit check 7 proves no binary takes them from elsewhere) | implemented | `strings.rs` (overlap both ways, zero count, count limit, embedded NUL), host and QEMU |
| `heap` | `malloc` `calloc` `realloc` `free` and the `GlobalAlloc` behind `alloc`, first fit on `brk` (D-013); debug mode with `--cfg slop_malloc_debug` | implemented | `startup.rs` and `env.rs` (split adjacency, alignment, forced move, shrink, zeroing, coalescing, calloc overflow, near-`usize::MAX` requests, limited-`brk` failure), host and QEMU; the low-RLIMIT_AS runs are host-only; `malloc-debug`: guard-canary overwrite (including alignment slack), double free, write after free and realloc after free each abort with status 134 and a diagnostic |
| `errno` | `Errno` (the constants in use, `Display` with the former `strerror` texts), `check`, `syscall_failed` | partial (only the constants used so far) | `strings.rs` (known and unknown texts), `startup.rs` |
| `env` | `args`/`arg`/`argc`, `get` `set` `unset` `is_set` `for_each` `vars`, `environ`, `auxv` | implemented; `get` and `vars` allocate infallibly (an allocation failure there is a panic, D-047) | `env.rs`: whole-name matching, overwrite flag, empty and `=` values, growth to 200 variables, 1000 replacements under the debug allocator, a duplicated environment passed through `execve`, EINVAL cases, ENOMEM (limited run), host and QEMU |
| `fd` | `open` `read` `write` `write_all` `close` `lseek` `dup2` `pipe` `pipe2` `fcntl` (`F_GETFD` `F_SETFD` `F_GETFL` `F_SETFL` `F_DUPFD` `F_DUPFD_CLOEXEC`), `memfd_create`, `flock` | implemented | `files.rs`: advisory locks (exclusive, shared, non-blocking refusal, release on unlock and on close, EINVAL, EBADF); create/O_EXCL/O_TRUNC/O_APPEND, holes, seeks from each origin, EOF; ENOENT, ENOTDIR, EISDIR, EEXIST, ENAMETOOLONG, EBADF (bad fd, wrong direction, double close), EINVAL (whence, negative offset, a NUL in a path); descriptor and status flags, duplication with and without close-on-exec; host and QEMU |
| `fs` | `stat` `fstat` `lstat` (`Stat`), `chdir` `getcwd` `mkdir` `rmdir` `unlink` `mknod` `chmod` `chown` `rename` `link` `symlink` `readlink` `utimensat` `umask` `sync` `access`, `ReadDir`, `mount` `mount_with_type` `umount2`, `statfs` `fstatfs` | implemented | `files.rs` and `filesystem.rs`: sizes, types, modes, inode agreement; access modes for root and non-root; directory lifecycle; rename, hard link, chown, utimensat, umask, symlink follow/no-follow, readlink truncation; `mknod` (FIFO, EEXIST, EPERM, a device number wider than 32 bits refused with EINVAL; a device node as root in QEMU); directory listing; `statfs`; host and QEMU. `mount`/`umount2`: argument checks and the refusal of an unprivileged caller on the host, a real tmpfs mounted and unmounted as PID 1 in QEMU; slopinit mounts and unmounts in every slopinit QEMU suite |
| `io` | `Stream` (`open`, `from_fd`, `read`, `getc`, `read_line`, `write`, `write_all`, `putc`, `flush`, `eof`, `error`, `clear_err`, `close`), `stdin` `stdout` `stderr`, `print!` `println!` `eprint!` `eprintln!`, flush at exit (D-015) | implemented | `stdio.rs`: all open modes, invalid modes, ENOENT, EISDIR, EEXIST, buffered and direct paths in order, wrong direction EBADF, 0xff bytes, sticky EOF, indicators, `read_line` failing with ENOMEM without losing input (limited run), ENOSPC from `/dev/full` and close-on-exec (host); host script: stdout line buffered, a stdin read flushes the prompt, stdout flushed after `main`, stderr unbuffered |
| `printf` | `format` (to any `Sink`), `snprintf` `sprintf` `fprintf` `printf` with typed arguments; exact floating point (D-015); `%n`, wide characters and `L` rejected with EINVAL | implemented | `printf.rs`: more than 100 integer and string cases (all lengths, flags, width and precision including `*`, the minimum values, `#` rules, truncation, an empty buffer), EINVAL for unsupported or malformed formats and for a missing or mistyped argument with nothing written, EOVERFLOW; `float.rs`: 10,561 generated `%e %f %g %a` cases bit for bit; host and QEMU |
| `ctype`, `bytes` | C-locale classes and case mapping on `u8` (`is_alpha` … `to_upper`, D-014); `find`, `next_token`, `tokens`, `Lossy` | implemented | `ctype.rs`: every function for every byte against reference lists from C17 7.4, bytes 128–255 unclassified and unmapped; `strings.rs`: search (empty needle and haystack, retry after a partial match), tokenizing (empty fields, delimiter sets, independent state), lossy display; host and QEMU |
| `process` | `fork` `execve` `execv` `waitpid` and the status tests, `setsid` `setpgid` `getpgrp` `getpid` `getuid` `getgid` `kill`, `times` | implemented | `process.rs`: process group of PID 1 and of a new group leader, exit status, WNOHANG, SIGTERM, ECHILD, exec ENOENT, setsid, a child's CPU time in the parent's `times`; host and QEMU; slopinit execs every service in QEMU |
| `signal` | `SigSet`, `sigprocmask`, `signalfd`, `read_siginfo`, `sigaction` | partial (D-030): only the default action and "ignore" can be installed; no function handlers (D-019) | `signals.rs`: set membership, invalid signals, blocked SIGUSR1 through signalfd, poll, non-blocking read, EINVAL/ESRCH; ignore survives a real signal and is inherited, default kills a child; host and QEMU; SIGTERM/SIGINT by the slopinit QEMU suites |
| `termios` | `tcgetattr` `tcsetattr` `tcgetpgrp` `tcsetpgrp` `isatty`, `tcgetwinsize` `tcsetwinsize`, the mode flags the line editor uses | implemented | `process.rs`: ENOTTY on a pipe and EBADF (also for the window size), host and QEMU; editor modes set, read back and restored and a window size set and read back on the pseudo-terminal; on a host pseudo-terminal as the controlling terminal of a new session (host only: the QEMU test image has no devpts): attributes read, changed and restored, EINVAL for a bad action, foreground group handed over and back |
| `socket`, `poll` | `socket` `socketpair` `bind_unix` `connect_unix` `listen` `accept` `accept4` `shutdown` `send` `recv`; `poll` | implemented (Unix-domain sockets only) | `sockets.rs`: pair I/O, poll, shutdown/EOF, named socket, EADDRINUSE, missing path, unknown family; host and QEMU; slopinit's control and journal sockets in QEMU |
| `sys` | `uname`, `klogctl`, `reboot` | implemented | `filesystem.rs` (Linux sysname, terminated fields, kernel log size); `reboot` ends every QEMU suite |
| `math` | `F80` (x87 extended precision); `fabs` `copysign` `floor` `ceil` `trunc` `round` `fmod` `sqrt` `fmin` `fmax`; classification; `frexp` `ldexp` `scalbn` `modf`; `exp` `exp2` `expm1`; `log` `log2` `log10` `log1p`; `pow`; `sin` `cos` `tan`; `asin` `acos` `atan` `atan2`; `sinh` `cosh` `tanh`; `cbrt`; `hypot`, each in `f32`, `f64` and `F80` where the C library had the three types (D-016, D-018) | implemented (transcendental functions: error below 1 ulp) | `math.rs`: 5,282 generated cases bit for bit (signed zeros, ties, 2^52 boundaries, subnormals, infinities, quiet and signaling NaN); `mtrans.rs`: 16,962 generated cases, each result one of the two neighbours of the oracle's value, plus pair arithmetic, the x87 control word and pseudo-denormal arguments; host and QEMU. `make math-consts-check` regenerates `math/consts.rs` and compares. The table generator was re-run in the test VM on 2026-12-04 and reproduced the committed cases byte for byte |
| `time` | `time` `clock` `clock_gettime` `nanosleep` `sleep` `difftime`; `gmtime` `timegm`; `localtime` `mktime` `tzset` `tzname` `timezone` `daylight` (`TZ`, `TZDIR`, `/etc/localtime`, TZif v1–v3, POSIX rules, D-016); `strftime` `strftime_append` (C locale) | implemented (`sleep`'s EINTR path untested) | `time.rs`: clocks (realtime after 2020, monotonic advance across a sleep, CPU clock, EINVAL), 324 generated `gmtime` cases with both year limits, 24 zones with 1,168 generated `localtime` cases, RFC 8536 cases, rule periods, invalid and changing `TZ`, 1,456 generated `mktime` cases and repeated/skipped hours, 261 generated `strftime` cases, 4,200 fuzzed TZif files, length limits; host and QEMU. The `/etc/localtime` check runs only where that file exists (it passed in the test VM with one installed, 2026-12-04, by hand) |
| `cstr`, `global` | `with_path`, `CStringArray` (fallible: ENOMEM, array unchanged), `until_nul`; `Global<T>` | implemented | used by every module; `process.rs` (exec argument arrays, ENOMEM in the limited run); `panic-probe` (`refcell`, `library`: a second borrow panics) |

## Stage 0 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Repository and docs (initial commit 2026-12-01)
- [x] 2. Build host inspected, versions recorded (2026-12-01, DEPENDENCIES.md)
- [x] 3. `make check-env` (2026-12-01; exits 1 and names every missing required tool)
- [x] 4. Toolchain verified (2026-12-01; D-009, probe is static x86_64 `ET_EXEC`)
- [x] 5. ELF audit script, tested both ways (2026-12-01; good + bad cases)
- [x] 6. Kernel image chosen (2026-12-01; D-010, booted with an initramfs in QEMU)

## Stage 1 checklist (criteria in docs/ROADMAP.md)

- [x] 1. `make` builds `build/bin/slophello`, static x86_64 ELF, ELF audit PASS (2026-12-01)
- [x] 2. Host run prints exactly `Slopinux slophello: boot ok` and exits 0; `--fail` exits 1
  (checked by `scripts/tests/slophello-test.sh`, 2026-12-01)
- [x] 3. `make initramfs` produces a newc cpio whose only file is `/init`, byte-identical to
  slophello (checked by `scripts/tests/initramfs-test.sh`, 2026-12-01)
- [x] 4. `make run-test` boots QEMU, sees the banner, VM powers off via `reboot`, no
  `Kernel panic`, QEMU exits 0 (2026-12-01, report in `build/reports/qemu-test-*.txt`)
- [x] 5. Test reports are written to `build/reports/` by every suite (2026-12-01)

## Stage 2 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Every listed function and interface is `implemented` in the table above, each
  row naming its tests; exclusions are recorded and accepted by the owner (D-015 printf,
  2026-12-03; D-018 maths scope, 2026-12-03)
- [x] 2. Unit and error-path tests pass on the host (`make check`) and in QEMU
  (`make run-tests`), 2026-12-03
- [x] 3. `make analyze` has no open findings (2026-12-03 with GCC `-fanalyzer`; since
  D-047 Clippy on every crate, no findings and no exemptions, 2026-12-04)
- [x] 4. Every runtime and test binary passes the ELF audit; `repro-check` byte-identical,
  2026-12-03
- [x] 5. a. UBSan trap build passes on the host and in QEMU (D-017, 2026-12-03); since
  D-047 every build has overflow checks and `panic-probe` proves they end the program
  (2026-12-04); b. allocator debug mode detects overflow, double free and write after
  free (2026-12-02/03, again 2026-12-04)
- [x] 6. Stage 2 #7 resolved and recorded in D-010 (2026-12-03)
## Stage 3 checklist (criteria in docs/ROADMAP.md)

- [x] 1. sloplibc process, signal, filesystem, socket and poll APIs, host and QEMU tests
  (2026-12-03)
- [x] 2. Original newc writer with directories, symlinks and `/dev/console` (D-020,
  2026-12-03)
- [x] 3. slopinit PID 1: mounts, console, environment, orphan reaping, signals,
  shutdown/poweroff/reboot (2026-12-03)
- [x] 4. Service manager and slopctl: units, available/enabled, dependencies, restart,
  start/stop/status (2026-12-03)
- [x] 5. Journal: sloplogd ring and sloplog filters/last/follow, host tests (2026-12-03)
- [x] 6. QEMU suite: normal poweroff, `slopctl reboot`, SIGTERM, SIGINT (2026-12-03)
- [x] 7. Initramfs device/symlink checks, ELF audit, reproducibility (2026-12-03)
- [x] 8. Oneshot `start_timeout`, including a QEMU hung-oneshot test (2026-12-03)
- [x] 9. Drain every service while waiting for a oneshot (2026-12-03)
- [x] 10. Count the unsent remainder of a dropped journal record (2026-12-03)
- [x] 11. `sloplog-test` uses a short socket path independent of the checkout (2026-12-03)
- [x] 12. Partial journal record drop count has a host regression test (2026-12-03)
- [x] 13. QEMU test with `sloplogd` absent and a QEMU `sloplog -f` test (2026-12-03).

## Stage 4 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Multi-call dispatcher and libc helpers (2026-12-03)
- [x] 2. Filesystem commands (2026-12-03; `cp` regular files only)
- [x] 3. Text commands (2026-12-03)
- [x] 4. System-information commands (2026-12-03; numeric `id`/`whoami`)
- [x] 5. Host suite, QEMU smoke, ELF audit and reproducibility (2026-12-03)
- [x] 6. Stage 4 #5: `find`, `grep`, `sort`, `ps`, `kill`, `df`, `mount`, `umount`, `dmesg` (2026-12-03).

## Stage 5 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Static x86_64 Slopsh passes the ELF audit; `repro-check` compares byte-identical builds.
- [x] 2. `SLOPSH.md` documents the implemented Phase 1, 2 and 5 features and links their tests;
  `make slopsh-test` passes 154 host tests with success and error paths.
- [x] 3. Host and QEMU cover text pipelines, expansion, compound commands, multiline input,
  redirections, traps and job control. The host PTYs exercise `jobs`, `bg`, `fg`, Ctrl-Z and Ctrl-C.
- [x] 4. [POSIX subset and deviations](SLOPSH.md#posix-conformance-xcu-chapter-2) names the
  corresponding tests and describes the limits.
- [x] 5. Host PTYs cover editing, history and search, completion, highlighting and suggestions.
  History mode `0600`, `TERM=dumb` and byte-identical script behaviour with and without editor
  configuration are checked.
- [x] 6. UBSan shell and fault-injection variant pass ELF audits and all 159 tests; 12,288
  lexer/parser inputs (12,122 distinct) produced no crash, trap or timeout.
- [x] 7. `run-test-slopsh` drives `make run` through 49 serial checks including redirection,
  globbing, a function with a here-document, history and job control, then `slopctl poweroff`
  with no kernel panic. The same driver rejects the previous default (`make run` with the
  service self-test image).
- [x] 8. `make slopsh-bench` ran on 2026-12-04; results are in the [implementation reports](SLOPSH.md#implementation-reports).
- [x] 9. `make check` and all nine `make run-tests` QEMU suites passed 2026-12-04.
- [x] 10. The Stage 5 #13 features are in the host suite and the POSIX table; the
  criterion-10 script passes in the five slopinit self-test images (D-039).

The checklist records the C shell's results on the Arch build host. The Rust shell
(D-047) passed the same host suite, corpus and serial session in the development
container on 2026-12-04 (*Builds* and *Boots* at the top); its results differ in item 6
(there is no UBSan shell: every build has overflow checks) and item 9 (eight QEMU
suites: the UBSan libc image is gone).

## Known issues

- All Stage 2 work items (#1–#8) are done. On 2026-12-03 the owner accepted the printf
  exclusions (`%n`, wide characters, `L`; D-015) for now and set the maths scope (D-018).
- The D-018 maths functions favour accuracy and simplicity over speed: about 0.6 µs
  (`exp`, `log`, `atan`), 0.9 µs (`sin`) and 1.3 µs (`pow`) per `double` call on the
  build host (measured 2026-12-03 with a scratch loop, not a maintained benchmark), where
  a tuned libm takes tens of nanoseconds. Faster paths can come later, with the same
  generated table as the guard.
- The maths table checks results to within 1 ulp; internal errors below that cannot be
  seen by it (dropping π/2's or the atan table's low parts passes; recorded in the
  per-function rows).
- Time zones and `strftime` follow RFC 8536 and C17 where glibc differs (all-year DST,
  footers without transitions, type 0 first, POSIX rules before 1970, rule periods
  across 1 January and order-swapping rules, `%C` below year 1000, `mktime` on
  repeated/skipped hours without a hint); see D-016.
- printf follows C17, not glibc, for `%#g` after a rounding carry (`1.00000e+06`, where
  glibc prints `1.e+06`); see D-015.
- The Rust rewrite (D-047) was built and tested only in the development container on
  an Arm Mac: the compiler runs under x86_64 emulation and everything that executes
  Slopinux code runs in QEMU without KVM. Timing-sensitive tests passed there, but
  nothing has run on the x86_64 Arch build host yet.
- The Rust binaries are larger than the C ones were (in thousands of bytes:
  slopsh before the editor 320 against 149, slopbox 160 against 94, slopinit 134 against 71, sloplogd 68
  against 51) and Slopsh
  uses about 100 KiB more memory (292 against 188 KiB RSS in the benchmark, one run in
  the test VM). Speed was within a few percent in that one run.
- An allocation failure where the Rust code allocates infallibly is a panic (one line
  on standard error, status 134), where the C code printed "out of memory" or returned
  `ENOMEM`: in Slopsh (function definitions, the job table, `for`/`set`/`eval`/`.`)
  and in `env::get`/`env::vars`. Paths that are tested for memory exhaustion
  (streams, exec argument arrays, the environment's `set`, Slopbox `sort` and `tail`)
  fail cleanly as before.
- Slopsh's stack use in deeply nested commands depends on a few functions not being
  inlined (`#[inline(never)]`); the 1 MiB stack tests of the host suite are the only
  guard.
- The Slopsh corpus (`slopsh-fuzz`) does not finish within its 90 seconds in the
  emulated test VM (77 to 108 s measured; the C shell did not either), so
  `scripts/dev-container/check.sh` sets `SLOPSH_FUZZ_SECONDS=300`. `make check` on a
  native host keeps the 90-second limit, which the Rust shell has not been run
  against.
- `sloplogd` dies of SIGPIPE when a query client closes before reading a large answer
  (found 2026-12-04; the C daemon did the same). The sockets are mode 0600, so only
  root can do it. Sending with `MSG_NOSIGNAL` would fix it.
- The `/etc/localtime` check of the time tests runs only where that file exists; the
  test VM has none (it passed there on 2026-12-04 with one installed by hand).
- The kernel is the host's `linux-zen` image at `/boot/vmlinuz-linux-zen`, which follows
  package upgrades (D-010). A QEMU result is tied to a kernel only through its report's
  `kernel version:` line. Its embedded config could not be extracted, so serial-console
  and initramfs support are proven by an actual boot, nothing more. `KERNEL=` overrides
  the path.
- The initramfs is uncompressed. The Stage 1/2 test archives contain only `/init`; the
  slopinit archives (self-test variants, no-journal and `slopsh-initramfs.cpio`) contain
  slopinit, its tools, Slopbox, Slopsh, test services, units and `/dev/console`.
- At shutdown slopinit logs `umount /dev failed: errno 16` (EBUSY) in every slopinit
  boot, because PID 1 still holds `/dev/console` open. It is harmless for the RAM-only
  images (power-off follows) but should be handled before a disk root exists.
- Slopsh `$(...)` costs one fork per substitution and its output is never split into
  fields, so `for f in $(ls)`-style scripts need rewriting (D-027); glob results are
  sorted by insertion sort, bounded by the 4,096-argument limit. Backquotes and
  `$((...))` are syntax errors.
- Slopsh here-documents use `memfd_create(2)`; a project-built kernel must keep
  `CONFIG_MEMFD_CREATE` (D-028). `cd` is physical only (no `-L`, no `CDPATH`), and
  case patterns treat expansion results literally, and a here-document inside
  `$(...)` must have its body before the `)`; all go into the POSIX deviation
  table (Stage 5 #7).
- `make run` runs the interactive shell as root with no login (Stage 6); its output
  is not journaled, and the RAM-only image cannot keep history across boots. An
  interactive shell ignores SIGTERM (POSIX), so the `shell` unit has `stop_timeout = 1`
  and is killed one second into a shutdown.
- Slopsh job control (D-030) has no `kill` builtin (`kill %1`), lists no jobs in
  subshells, sends no SIGHUP to jobs when it exits, and `wait` does not return for a
  stopped job. A Ctrl-C typed in the instant between starting a command and handing it
  the terminal reaches the shell instead (it abandons the rest of the line once the
  command ends). Two host tests rely on short sleeps (0.2–0.3 s) to let a command take
  the terminal or `wait` block; the suite passed in all 9 runs after they were added (2026-12-04).
- Slopbox `cat` reads through a buffered stream, so on a terminal it prints
  nothing until end of input (Ctrl-D); found while testing job control (2026-12-04).
- Slopbox `wc` ignores its options (`wc -l` prints lines, words and bytes), and
  Slopbox `printf` exits 0 when writing its output fails (`printf a >&-`; `echo`
  correctly exits 1). Found while writing the POSIX table (2026-12-04).
- The slopinit journal is volatile: `sloplogd` keeps 512 records (4 KiB payload maximum)
  in memory and loses them on restart. It accepts one ingest connection. `sloplog -f` is
  covered by the host suite and by the QEMU slopinit suite.
- PID 1's fallback when `sloplogd` is absent is covered by the `slopinit-nolog` QEMU image:
  a `logger` unit points at the missing binary with `restart = always`, and PID 1 records
  the failed exec and keeps retrying with backoff; a `console = no` oneshot writes 80 KiB,
  overflowing the 64 KiB forwarding queue, and completes without blocking PID 1; PID 1
  keeps serving the control socket and supervising `selftest`; `sloplog` exits 1 with
  "cannot connect". Mutation-checked: `restart = no` on `logger` and a queue that waits
  for room instead of dropping both fail the boot.
- A `sloplogd` that dies mid-run (PID 1 reconnecting and flushing its queue to a restarted
  daemon) is not tested in QEMU; the host `logfwd-test` covers only the partial-record
  drop on a lost connection.
- Slopinit runs services as root, exposes control and journal sockets only to root
  (mode 0600), and stops a service tree by process group, not a cgroup. Per-service users
  and cgroups wait for later stages.
- A `oneshot` is waited for during boot and is killed after `start_timeout` (default
  30 s; `0` disables the timeout). While PID 1 waits, it drains service output but does
  not serve the control socket or `signalfd`; a `slopctl start` of a long oneshot can
  wait up to that timeout. Readiness notification, socket activation, targets, reload
  and `enable --now` are not implemented.
- `mount`/`umount2` have no host test because the host must not be mounted; slopinit's
  QEMU suites exercise them.
- Stage 1 review follow-up (PR #2) resolved 2026-12-03: the Stage 3 initramfs carries a
  real `/dev/console` (5:1) node written by `scripts/mkcpio.py` (D-020).
- Static analysis is Clippy with warnings as errors (`make analyze`, part of
  `make check`). `strace` 7.3 is available for debugging.
- The ELF audit resolves relative linker-map input paths from the repository root, so builds
  must run `make` from the repository root.
- Linker scripts, response files, version scripts and linker plugins are not listed on
  linker-map `LOAD` lines and are outside the audit's map check. None is used today; any
  future linker script must live in the repository (ARCHITECTURE.md §4.1).

## Next tasks (in priority order)

1. Run `make check` and `make run-tests` on the x86_64 Arch build host: the Rust
   rewrite (D-047) has only been verified in the development container (see the top
   of this file). Fix what differs there before anything else.
2. Stage 6 — system management: define measurable acceptance criteria in ROADMAP.md
   for users, groups, permissions, login, logging, configuration and service management.
3. Stage 3 follow-ups: readiness notification (`READY=1`), `slopctl reload`, and a
   post-start required-unit failure policy.
3. Record a kernel config once a project-built kernel is approved (D-010).
4. Stage 7 (bugs and known issues, D-032) collects the Slopbox issues (`wc` options,
   `printf` exit status on write errors, `cat` buffering on a terminal) and the
   other *Known issues*; its proposed criteria need the owner's confirmation before
   it starts. A bug that blocks current work is still fixed in that work.
