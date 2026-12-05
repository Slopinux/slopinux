# Status

Last updated: 2026-12-05. Only verified facts go here (see AGENTS.md §5).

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
bugs and known issues; the later stages moved up by one (D-032). #13 is split into six
PRs (D-033); the first (prefix assignments, `readonly`, `exec`, `command`, D-034) is in
review as PR #31, the second (`set --`, `shift`, `eval`, `.`, `times`, D-035) as PR #32
stacked on it, the third (every `set` option, `$-`, invocation options, D-036) as PR #33
stacked on #32, the fourth (`${...}` operators, tilde expansion, D-037) as PR #34 stacked
on #33, the fifth (arithmetic `$((...))`, D-038) as PR #35 stacked on #34, and the sixth
(`read`, `umask`, `getopts`, the criterion-10 QEMU script, D-039) is implemented and
tested on branch `slopsh-stage5-13-read`, stacked on #35. With it every #13 feature is
implemented and criterion 10 is met on that branch (QEMU self-test PASS 2026-12-04);
#13 is done: PRs #31–#36 are merged. Stage 5 #8 adds the Slopsh editor, multiline
editing, history and reverse search, and completion (D-040). Stage 5 #10 adds the
UBSan trap build and bounded lexer/parser suite (D-041). Stage 5 #9 adds lexical
highlighting, history suggestions and per-user editor configuration (D-042).
Stage 5 #11 makes that prompt the default boot and tests it directly (D-043).
**Stage 9 (networking)** was started early at the owner's request (D-050) and meets its
criteria on branch `claude/stage-9-implementation-2b5f80`. `slopnet` provides interfaces,
addresses, routes, the boot configuration, a resolver, ping, connect, check and a DHCPv4
client ([SLOPNET.md](SLOPNET.md)), and two new QEMU suites boot it with a virtio card.
These results come from the emulated setup of D-052; see the Stage 9 checklist.
A review follow-up (D-044) shows UTF-8 letters in the editor and fixes four review findings.
**Builds:** `make check` ok 2026-12-04 (environment, slophello, libc test suite with the
default and debug allocator, each with and without UBSan traps, including 16,962
generated maths cases, UBSan trap probes, maths constants regenerated and compared,
initramfs and its newc/symlink/device checks, reproducibility, allocator debug mode,
`-fanalyzer`, ELF audit and its self-tests, the slopinit unit parser, sloplogd/sloplog
host tests, the logfwd partial-record test, the Slopbox (206 checks) and Slopsh host
suites (159 tests each on the regular and UBSan builds), and the Slopsh lexer/parser
corpus (12,288 inputs, 12,122 distinct, no crash, trap or timeout)).
**Boots:** `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`
(same 7.3.6-zen1-2-zen kernel; `/boot` is not readable by the test process)
PASS 2026-12-04 — slophello, the libc test suite, its UBSan trap build, five slopinit
images (normal poweroff, `slopctl reboot`, SIGTERM poweroff, SIGINT reboot, no journal
daemon), the interactive Slopsh image and the Stage 6 ext4 disk probe
(`run-test-stage6-disk` boots the same image twice). `run-test-slopsh` drives `make run` over serial:
redirected pipeline, sorted glob, function with here-document, history recall,
Ctrl-C, a trap, `&`, `jobs`, `fg` and Ctrl-Z, 49 checks) each run as
`/init`, print on `ttyS0`, end the VM through `reboot(2)`, with no kernel panic. The
slopinit suite exercises mounts, console, environment, service ordering, restart,
stop timeout, `slopctl`, enable/disable, the journal, orphan reaping, Slopbox smoke,
Slopsh `-c`, kernel shebang execution and text pipes and redirections (also in the
`nolog` image), and shutdown.
**Stage 6 #1:** `make run-test-stage6-disk KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`
PASS 2026-12-04 — two boots of a 64 MiB ext4 image on virtio; the first wrote
`/persist/marker`, the second verified it, both powered down with no kernel panic; report
`build/reports/stage6-disk-20261204T212955Z-1124686.txt` (D-046).
**Stage 6 #2a:** `make libc-test-run` PASS 2026-12-04 (default and debug allocator,
each with and without UBSan traps), and `run-test-libc` plus `run-test-libc-ubsan`
PASS 2026-12-04 — the user, group and shadow parser tests pass on the host and as
`/init` in QEMU.
**Stage 6 #2b:** `make libc-test-run` PASS 2026-12-04 (all four builds), `run-test-libc`
and `run-test-libc-ubsan` PASS 2026-12-04; `make analyze` PASS 2026-12-04 (127 sources).
The identity, group-list, `initgroups`, `ioctl` and `isatty` tests pass, including the
forked privilege-drop cases.
**Stage 6 #2c:** `make userdb-fuzz` PASS 2026-12-04 — 10,000 generated database files,
seed `0x6A10`, fed to the passwd, group and shadow parsers in the debug, UBSan and
default builds (90 s limit per build); 30,000 parser calls in total, no crash, trap or
timeout. Report in `build/reports/userdb-fuzz-*.txt`.

## In progress

| Agent / model | Since | Task |
|---|---|---|

## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

| Component | State | Implemented | Missing | Builds | Tests | Known problems | Next task |
|---|---|---|---|---|---|---|---|
| build system | UNIT-TESTED | `Makefile` (`all`, `check`, `check-env`, `slophello-test`, `libc-test-run`, `libc-test-debug`, `malloc-debug`, `malloc-debug-run`, `libc-test-ubsan`, `libc-test-ubsan-debug`, `malloc-debug-ubsan`, `ubsan-trap`, `ubsan-trap-run`, `libc-test-ubsan-initramfs`, `run-test-libc-ubsan`, `run-qemu-test`, `math-consts-check`, `analyze`, `analyze-test`, `mkcpio-test`, `slopinit`, `slopctl`, `sloplogd`, `sloplog`, `slopinit-test`, `slopinit-selftest`, `slopinit-test-service`, `logfwd-test`, `logfwd-test-run`, `slopbox`, `slopbox-test`, `slopbox-guard-test`, `slopbox-ps-race-test`, `slopsh`, `slopsh-test`, `slopsh-bench`, `slopinit-initramfs[-test]`, `slopinit-reboot/sigterm/sigint-initramfs`, `slopinit-nolog-initramfs`, `slopsh-initramfs`, `slopinit-test-run`, `sloplog-test`, `initramfs`, `libc-test-initramfs`, `run`, `run-slophello`, `run-slopsh`, `run-test`, `run-test-libc`, `run-test-slopinit[-reboot\|-sigterm\|-sigint\|-nolog]`, `run-test-slopsh`, `userdb-fuzz`, `stage6-disk-test`, `stage6-disk-image`, `run-test-stage6-disk`, `run-tests`, `repro-check`, `clean`; Stage 9: `slopnet`, `slopnet-test`, `slopnet-parser-test`, `slopnet-unit`, `slopnet-fuzz`, `slopnet-initramfs`, `slopnet-dhcp-initramfs`, `run-test-slopnet`, `run-test-slopnet-dhcp`), `scripts/kernel-module.py` (D-053), `scripts/check-env.sh`, `scripts/build-step.sh` logging, per-suite reports | image/ISO targets (Stage 10) | n/a | ok 2026-12-03 (`make check`; nine initramfs archives and every test binary compared and reproduced; missing-tool paths exit 1); Stage 6 #1 `stage6-disk-test` audited, `run-test-stage6-disk` PASS 2026-12-04 (two boots; image SHA-256 `5b76c597…`) and the image is in `repro-check` | kernel default is Arch `linux-zen` specific (`KERNEL=` elsewhere, D-010); the Stage 6 #1 probe image is 64 MiB and has no journal (D-046) | keep audit coverage |
| ELF audit | UNIT-TESTED | `scripts/elf-audit.py` (six checks of ARCHITECTURE.md §4.1), wired into `make`; audits slophello, libc-test, libc-test-debug, libc-test-ubsan, libc-test-ubsan-debug, malloc-debug, malloc-debug-ubsan, ubsan-trap, slopinit, slopctl, sloplogd, sloplog, slopbox, slopbox-guard-test, slopbox-ps-race-test, slopsh, slopsh-fault-test, logfwd-test, slopinit-test, slopinit-selftest, slopinit-test-service, slopnet, slopnet-parser-test and the probe; self-tests in `scripts/tests/` | — | n/a | ok 2026-12-03 (probe and space-path input accepted; dynamic, static-CRT/libgcc, missing/unreadable/no-LOAD map, dotted/double-slash, unrecognised/malformed LOAD, relocation and hex-size cases rejected) | linker scripts are outside the map check | audit every new binary |
| sloplibc | UNIT-TESTED | x86_64 `_start` (argc/argv/envp), C startup (environ, auxv, `main(argc, argv, envp)`), raw syscall entry and range check, `write`, `getpid` (`pid_t`), `_exit`, `slop_reboot`, `brk`; `access`; process control (`fork` `execve` `waitpid` `wait4` `dup2` `pipe` `pipe2` `setsid` `setpgid` `getpgrp`), signals (`sigemptyset` `sigfillset` `sigaddset` `sigdelset` `sigismember` `sigprocmask` `signalfd` `kill`, `sigaction` for SIG_DFL/SIG_IGN only, D-030), terminals (`tcgetattr` `tcsetattr` `tcgetpgrp` `tcsetpgrp`), `times`; filesystem (`chdir` `getcwd` `mkdir` `rmdir` `mknod` `chmod` `chown` `rename` `link` `symlink` `readlink` `utimensat` `umask` `sync` `mount` `umount2` `statfs` `fstatfs`), `getuid`/`getgid`/`geteuid`/`getegid`, the `setuid`/`setgid`/`setreuid`/`setregid`/`setresuid`/`setresgid` family with `seteuid`/`setegid`, `getgroups`/`setgroups`/`initgroups`, `ioctl`/`isatty` (`sys/ioctl.h`, Stage 6 #2b), `uname`, `klogctl`, Unix sockets and `poll`, `opendir`/`readdir`/`closedir`; user/group/shadow database (`getpwnam` `getpwuid` `getgrnam` `getgrgid` `getspnam`, bounded `/etc/passwd` `/etc/group` `/etc/shadow` parsers, headers `pwd.h` `grp.h` `shadow.h`, Stage 6 #2a, parser limits D-047); file wrappers (`open` `read` `close` `lseek` `unlink` `stat` `fstat` `lstat`); stdio streams and the printf family (integers, strings, pointers, exact floating point; D-015) with flush after `main`; environment (`getenv` `setenv` `unsetenv`), `exit`/`atexit`/`abort`, exact maths basics and integer arithmetic, transcendental maths in `float`/`double`/`long double` with error below 1 ulp (`exp exp2 expm1 log log2 log10 log1p pow sin cos tan asin acos atan atan2 sinh cosh tanh hypot cbrt` and the exact helpers `frexp ldexp scalbn modf`; D-018), `<time.h>` with time zones (POSIX TZ strings and TZif files; D-016); `memcpy`/`memmove`/`memset`/`memcmp`/`memchr`; string functions (`strlen` `strcpy` `strncpy` `strcmp` `strncmp` `strcat` `strchr` `strrchr` `strstr` `strtok` `strtok_r` `strdup` `strerror`); `<ctype.h>` (C locale, D-014); `malloc`/`calloc`/`realloc`/`free` (brk, first-fit, coalescing) with an opt-in debug mode (canaries from the requested size, poison, double-free/realloc-freed detection); `errno` with the values these functions report; `stddef`/`stdarg`/`errno`/`stdlib`/`string`/`ctype`/`stdio`/`fcntl`/`unistd`/`math`/`time`/`signal`/`poll`/`dirent`/`sys/types`/`sys/stat`/`sys/reboot`/`sys/wait`/`sys/signalfd`/`sys/socket`/`sys/un`/`sys/mount`/`sys/utsname`/`sys/statfs`/`sys/klog`/`sys/ioctl` headers | other C17 maths functions (`erf`, `tgamma`, `asinh`, `fma`, …) and `float`/`long double` variants of the D-016 basics (outside the agreed scope, D-018); `mount`/`umount2` are exercised by slopinit and slopbox in QEMU | ok 2026-12-03 | `libc-test` checks startup/envp/auxv, syscalls, memory functions, string functions, ctype (every value from EOF to 255 against reference lists), file wrappers, user/group/shadow parsers (valid, missing, malformed, over-long, embedded NUL, members and shadow fields; all four host builds and the default/UBSan builds in QEMU), identity syscalls (no-op and forked setuid/setgid/seteuid/setreuid/setresuid families, setgroups/initgroups, group-list bounds, PTY isatty/TIOCGWINSZ/TIOCSWINSZ/TIOCSCTTY and non-terminal ioctl errors, a 10,000-file identity-database fuzz corpus in the debug, UBSan and default builds), printf formatting (10,561 generated floating-point cases), stdio streams, environment, maths (5,282 generated cases for the D-016 basics; 16,962 for the D-018 functions in all three types), time (gmtime, strftime, localtime and mktime against 24 zones, hostile and fuzzed TZif files) and the heap (split adjacency, odd-size alignment, forced realloc move and shrink, zeroing, ENOMEM including PTRDIFF_MAX and a low RLIMIT_AS, coalescing) on the host and in QEMU; `libc-test-process` also checks `times` (a child's CPU time, a null buffer, EFAULT); `libc-test-process`, `libc-test-signal`, `libc-test-socket` and `libc-test-fs` cover Stage 3's process, signal, Unix-socket, poll and filesystem additions, and Stage 4's `statfs`/`fstatfs`/`klogctl` additions, on the host and in QEMU; `libc-test-debug` runs the same suite against the debug allocator; `libc-test-ubsan` and `libc-test-ubsan-debug` run it with sloplibc and the tests built with UBSan traps (D-017; default allocator on the host and in QEMU, debug allocator on the host), with no trap hit; `ubsan-trap` proves eight kinds of undefined behaviour trap with SIGILL, plus an overflow inside sloplibc's `abs` (nine probes); `malloc-debug` proves canary overflow (including alignment slack), double free, write-after-free and realloc-after-free detection; the script also feeds a fixed stdin, compares stdout byte for byte, checks stderr is unbuffered, runs exit/atexit and abort (normal, blocked, ignored SIGABRT) modes and times out a hung run; the low-RLIMIT_AS cases, `/dev/full`, `/proc` symlink and `O_CLOEXEC` checks are host-only; `make analyze` covers all C sources and both allocator builds | default build has no canaries (debug mode is opt-in); no thread safety (`strtok`, stdio, the environment, time zones and userdb keep static state); `EINTR` paths untested until signals exist; the error tests' deliberate fd misuse is exempt from three `-fanalyzer` fd checks (`DELIBERATE_FD_MISUSE_BEGIN/END` in `libc-test-file.c`); the D-018 maths functions take about 0.6–1.4 µs per call | Stage 6 #3: `slopuser`, then #4/#5a/#5b/#6/#7/#8/#9 |
| slophello | SYSTEM-TESTED | banner, `--fail` exit variant, PID 1 power-off | — | ok 2026-12-02 | host exact-output/exit test ok; `make run-test` PASS 2026-12-02 | Stage 1 fixture only | replaced by slopinit in Stage 3 |
| slopinit | SYSTEM-TESTED | PID 1 mounts `/proc` `/sys` `/dev` `/run` `/tmp`, opens `/dev/console` for fds 0–2, sets `PATH`/`HOME`/`USER`/`SHELL`/`TERM`/`PWD`, blocks signals and reads them through `signalfd`, reaps children and orphans, loads `key = value` units from available/ and enabled/ symlinks, orders `after`/`requires`, starts `simple`/`oneshot` units, restarts per policy with backoff, enforces `start_timeout` (oneshot default 30 s, 0 disables), drains every service while waiting for a oneshot, stops process groups with SIGTERM then SIGKILL after `stop_timeout`, forwards stdout/stderr to sloplogd through a bounded non-blocking buffer, serves `/run/slop/control.sock` (`slopctl list/status/start/stop/restart/enable/disable/poweroff/reboot`), hands `console = interactive` units the console's tty as stdin/stdout/stderr and controlling terminal (D-025), and powers off/reboots on command or SIGTERM/SIGINT | readiness notification (`READY=1`), socket activation, targets, reload, per-service users, persistent logs; runtime failure of a required unit does not stop dependents | ok 2026-12-03 (ELF audit) | `slopinit-test` 47 host checks (including `console = interactive` parsing); `logfwd-test` 4 checks for the partial-record drop count; QEMU `run-test-slopinit` (poweroff), `-reboot`, `-sigterm`, `-sigint`, `-nolog` and `run-test-slopsh` (interactive console with job control: Ctrl-C reaches the foreground job, never PID 1) all PASS 2026-12-03, including a oneshot over the start timeout, a busy service drained during the wait, root mode, restart cancellation, slopbox smoke, a `sloplog -f` live-follow check and a boot without `sloplogd` (missing-binary restart loop, queue overflow); report in `build/reports/` | root-only control/journal sockets; no cgroups; journal volatile | Stage 6 #8: readiness, `slopctl reload`, post-start required-unit failure |
| sloplog | SYSTEM-TESTED | `sloplogd`: in-memory 512-entry ring, ingest/query Unix sockets mode 0600, service/stream/pid/timestamp records, filters by service, last N, sequence cursor and drop counter; `sloplog`: `-u`, `-n`, `-f` polling snapshots | persistent journal, `/dev/log`, kernel log capture, rate limiting, structured priorities | ok 2026-12-03 (ELF audit) | host `sloplog-test` 16 checks (filters, tail, follow, malformed record, ring eviction, no daemon); QEMU journal checks in `run-test-slopinit` | volatile ring; one ingest connection; query responses block the daemon while being written | Stage 6 #7: persistence, `/dev/log`, rate limiting |
| slopbox | INTEGRATION-TESTED | multi-call `slopbox` dispatcher; `ls mkdir rmdir rm cp mv ln readlink stat touch chmod chown echo cat head tail wc printf uname env date id whoami find grep sort ps kill df mount umount dmesg insmod sleep` (`insmod` and `sleep` added in Stage 9, D-053/D-054); command symlinks in the image; libc `getcwd`/`rename`/`link`/`chown`/`getuid`/`getgid`/`uname`/`utimensat`/`strrchr`/`strerror`/`statfs`/`fstatfs`/`klogctl` | recursive `cp`, symbolic `chmod`, passwd-backed `id`/`whoami`, regex `grep`, `kill` process groups, `mount` fstab/listing, richer `ps` options | ok 2026-12-04 (ELF audit) | host `slopbox-test` 206 checks (2026-12-04) plus `slopbox-guard-test` (18 path cases) plus `slopbox-ps-race-test` (deterministic ps exit race, 7 checks), including the PR #16 regressions, the issue #26 regression (empty and all-hidden `ls` directories succeed silently; `ls -a` shows the hidden entry; a missing path still reports its real error) and success/error paths for every new command; QEMU slopinit selftest runs `find`, `grep`, `sort -n`, `ps`, `kill -0`, `df`, a real tmpfs `mount`/`umount` pair and `dmesg`, plus the earlier command smoke checks | `grep` is fixed-string; a pattern with BRE metacharacters needs `-F`; `sort -n` compares a decimal numeric prefix (no exponent); `ps` prints the kernel `comm`; `df` uses the path as the filesystem name; `dmesg` needs CAP_SYSLOG; `mount`/`umount` host tests cover usage only (QEMU mounts tmpfs) | Stage 6 #9: passwd-backed `id`/`whoami`; Stage 7 for the remaining subsets |
| Slopsh | SYSTEM-TESTED (implemented subset) | shared script/prompt parser, quoting and parameters, local/exported variables, command lists, PATH lookup, foreground execution, kernel shebang, language version marker, concurrent text pipes, ordered file and fd redirections, `&&`/`\|\|`, `$(...)` command substitution, pathname expansion (`*` `?` `[...]`, classes), commands spanning lines with a `> ` continuation prompt (Stage 5 #4, D-027), `if`/`while`/`until`/`for`/`case`, `!`, subshells, `{ ...; }`, functions with `return` and `local`, `break`/`continue`, `cd`, here-documents (Stage 5 #5, D-028), `true`, `false`, `test` and `[` (Stage 5 #12, D-029), background lists and `$!`, `wait`, `trap` (EXIT and signals), job control with `jobs`, `fg`, `bg`, Ctrl-C and Ctrl-Z (Stage 5 #6, D-030), `"$@"`/`$*` (Stage 5 #7, D-031); prefix assignments (`x=1 cmd`), `readonly`, `exec` and `command` with `-p`/`-v`/`-V` (Stage 5 #13 PR 1, D-034), `set --` and the variable listing, `shift`, `eval`, `.` and `times` (PR 2, D-035), the `set` options `-abCefhmnuvx`, `-o` names with `ignoreeof`, `nolog`, `pipefail`, `set -o`/`+o` listings, `$-`, `>|` and the same options at invocation (PR 3, D-036), the `${...}` operators `:-` `-` `:=` `=` `:?` `?` `:+` `+` `%` `%%` `#` `##` and `${#x}`, tilde expansion with `~NAME` from `/etc/passwd` (PR 4, D-037), arithmetic `$((...))` on signed 64-bit integers with overflow errors (PR 5, D-038), `read` (`-r`, `-d`), `umask` (octal, symbolic, `-S`), `getopts` and `OPTIND` (PR 6, D-039); POSIX table and deviations in SLOPSH.md | rest of Phase 2 and Phase 5 (Stage 5), Phases 3, 4 and 6 (Stage 11); see [SLOPSH.md](SLOPSH.md) and [ROADMAP.md](ROADMAP.md#stage-5--slopsh) | ok 2026-12-04 (ELF audit, reproducibility) | 141 host tests (with the regression tests for the findings of three rounds of 2026-12-04 reviews of #31–#36; third round: `command exec` keeping prefix assignments temporary, a backslash-newline inside a tilde-prefix, Ctrl-C in `read` after a backslash on a byte-at-a-time terminal; second round: comment-only `.` files, a loop condition's status when it unwinds (also `while return 3`), `set -x` lines written with one write (a stress test of 200 traced pipeline stages), tilde expansion across a backslash-newline, `$(($x))` with the lowest 64-bit value, `read` escapes of newline and NUL; first round: `exec` redirections all or nothing, `$?` at the start of a `.` file, `set -e` on a compound command's own redirection, a 100-level budget for nested `${...}`/`$((...))` that ended a stack overflow, tilde only after the first `=`, the lowest 64-bit value in arithmetic variables, `read`'s terminator, `getopts` resets) including `read` (splitting, escapes, continuation, end of file, byte-by-byte input, Ctrl-C at the prompt), `umask` (octal, symbolic, `-S`, a new file's mode), `getopts` (grouped options, arguments, silent mode, `OPTIND` reset) with their errors, and the criterion-10 script `posix.sl`, which the QEMU self-test also runs through its `#!` line in all five slopinit images; arithmetic (every operator and base, variables, assignment operators, short-circuiting, nested expansions, 26 error cases including overflow, division by zero, shifts and nesting, `set -u`, in loops, here-documents, `case` and operator words; also run once on a UBSan-trap build of Slopsh with no trap); also every `${...}` operator with and without `:` (only the needed word expanded, words with blanks, quotes, newlines and `}`), assignments and errors through them (readonly, positional, interactive recovery), lengths and pattern removal (bytes, quoted and expanded pattern parts), `set -u` with operators, operator syntax errors, operators in here-documents and `case`, tilde expansion (assignments, quoting, `HOME` unset, `~NAME`); also every `set` option (the `-e` exemptions, `-u` errors in each kind of word, `-x` trace format and `PS4`, `-C` with `>|` and devices, `-a`, `pipefail`, `-v` and `-n` scripts), the option listings read back, `$-`, invocation options and their errors, a shebang option, and on a pseudo-terminal `set +m`/`-m`, `set -b`, `ignoreeof`, `-n`, `-u` and `-e`; also `set` operands and the listing read back, `shift`, `eval` (joining, `break` and `exit` through it, syntax errors ending a script), `.` (PATH search, `return`, nesting, syntax errors with file positions, unreadable and missing files), `times` format, `eval`/`.` nesting under a 1 MiB stack and interactive recovery from their syntax errors, prefix assignments for programs, functions, regular and special builtins and with no command name, readonly variables (listing read back, every refusal, assignment errors ending a script, interactive recovery), `exec` with and without a command (126/127, kept descriptors, failed exec restoring descriptors and the signal mask on a pseudo-terminal), `command` and its `-v`/`-V`/`-p` errors, and malformed pipe/redirection input, injected close/restore failures, and success and error paths for globbing, substitution, `&&`/`\|\|`, multiline input, every compound command, functions, `local`, `cd`, here-documents and every `test`/`[` operator and usage error, background lists, `wait`, `jobs`, traps (EXIT, ignore, reset, listing, errors, `trap '' CHLD`, a CHLD action with a command, a job ending during a CHLD action), the 1,024-job limit and, on a pseudo-terminal, Ctrl-C, Ctrl-Z, `fg`, `bg`, job specs and terminal modes, plus nesting limits and deep recursion through nested bodies under a 1 MiB stack; all five slopinit QEMU suites run Slopsh and Slopbox together, including a two-line glob/substitution/`&&` command and a multi-line function with `local`, `cd`, `for`, `case`, a subshell and a here-document, and `test` device, directory and root permission checks; `run-test-slopsh` types into an interactive prompt on the QEMU console, including a two-line command, Ctrl-C at the prompt and on `cat`, an INT trap, `cat &`, `jobs`, `fg` and Ctrl-Z | 256 words and redirections per simple command; user fds 0–9; no backquotes (full list in SLOPSH.md, "Deviations from POSIX"); `set -o vi` waits for the line editor, `-h` and `nolog` have no effect, `PS4` is not expanded, and `set -u` errors in a program's own redirections fail only that command (D-036); `export` of an unset readonly name is an error (D-034); `.` takes one operand (D-035); physical `cd` only; no `kill` builtin or job listing in subshells (D-030); no field splitting (by design, D-027) or structured pipes; `test` takes at most four arguments (no `-a`/`-o`) and checks `-r`/`-w`/`-x` with the real IDs (D-029) | merge the stacked PRs #31–#35 and PR 6; then Stage 5 #10 (UBSan build, generated-input tests) |
| Slopsh editor (Stage 5 #8/#9) | SYSTEM-TESTED | inline and multiline editing, searchable session history and private bounded snapshots, `PATH` and file completion, `TERM=dumb` fallback (D-040); lexical highlighting, explicit history-suggestion acceptance and `$HOME/.slopsh.conf` (D-042); UTF-8 letters shown and edited whole, NUL keystrokes ignored, only the visible suggestion accepted, unusable config reported (D-044) | — | ok 2026-12-04 (ELF audit, reproducibility) | PTY editor cases in both host suites; new cases cover colours, suggestions and config, including script output/status parity; D-044 regression tests (NUL keystroke, visible suggestion on a 30-column terminal, UTF-8 editing and escapes, untrusted config diagnostics) failed before the fix; serial history recall, multiline and job-control checks in QEMU | only narrow Latin/Greek/Cyrillic/currency UTF-8 is shown as text (others `\xNN`); the prompt-width guard has no test while prompts are fixed; literal-word completion and lexical colouring; see [editing reference](SLOPSH.md#interactive-editing-and-history) | Stage 5 #11 |
| Slopsh UBSan and lexer/parser suite (Stage 5 #10) | UNIT-TESTED | `slopsh-ubsan`, `slopsh-test-ubsan`, `slopsh-fuzz` (D-041) | — | ok 2026-12-04 (ELF audits) | 149 host tests including instrumented fault injection; 12,288 generated syntax-only inputs (12,122 distinct, seed `0x5a10`) in 5.08 s, plus line/word limits and NUL checks; scratch checks confirmed the runner rejects SIGILL, SIGSEGV and expiry of the per-input timeout | — | keep both test targets in `make check` |
| sloppkg | PLANNED | — | everything | — | — | — | Stage 8 |
| slopcrypto | PLANNED | — | everything | — | — | — | Stage 6 #5a: SHA-256/HMAC/PBKDF2/`getrandom` for login; Stage 8: package signatures |
| slopnet | SYSTEM-TESTED | `slopnet link`/`addr`/`route` over rtnetlink (IPv4 and IPv6), `up` (boot configuration from `/etc/slop/slopnet/IFACE.conf`, D-054), `ping` (ICMP/ICMPv6, ping or raw socket), `connect` (TCP), `lookup` (`/etc/hosts`, then DNS A/AAAA over UDP with retries and TCP fallback, D-055), `check`, `dhcp` (DHCPv4 client: select, request, renew, rebind, expiry, NAK; D-055); bounds-checked cursor parsers for netlink, DNS and DHCP (D-051); `network` and `dhcp` units in the test images; reference in [SLOPNET.md](SLOPNET.md) | IPv6 autoconfiguration of our own, DHCPv6, search domains, EDNS, DNSSEC, DHCP INIT-REBOOT/DECLINE/relays, firewall, network-listening services (out of Stage 9 scope) | ok 2026-12-05 (ELF audit, reproducibility) | 2026-12-05, emulated setup of D-052: `slopnet-test` 168 host checks (every subcommand's success, usage-error and failure paths; resolver against a scripted DNS server on loopback); `slopnet-unit` 139 hand-made netlink/DNS/DHCP cases including the DHCP client on a simulated clock, with UBSan traps; `slopnet-fuzz` 12,000 inputs per parser (36,000 checks; 6,562 netlink, 4,389 DNS and 3,805 DHCP inputs rejected, no trap or timeout); QEMU `run-test-slopnet` 50 guest checks (4 TCP connections and 9 DNS queries over UDP and TCP seen by the host side) and `run-test-slopnet-dhcp` 19 guest checks (lease `10.0.2.15/24 via 10.0.2.2` from QEMU's DHCP server), both PASS | built and tested only in the emulated setup of D-052; the network images need the booting kernel's modules (D-053) | Stage 10 |
| slopuser | PLANNED | — | everything | — | — | — | Stage 6 #3/#5: `slopuser`, `getty`, `login`, `passwd` |

"Builds" and "Tests" give the result of the last real run with its date, e.g.
`ok 2026-12-03` or `FAIL 2026-12-03 (see build/reports/…)`, never a guess.

### sloplibc functions

One line per function: `implemented` / `partial (what is missing)` / `unsupported`.
Target list in `docs/ROADMAP.md` Stage 2.

| Function / interface | State | Evidence |
|---|---|---|
| `_start` (argc/argv/envp/auxv) | implemented | `libc-test` on the host (argc vs argv count, sentinel argv, auxv placement) and as `/init` via `make run-test-libc` |
| raw syscall entry (`slop_syscall6`) | implemented | `libc-test`, host and QEMU |
| `slop_syscall_failed` (-4095..-1) | implemented | `libc-test` boundary checks |
| `write` | implemented | slophello banner tests, `libc-test` EBADF path |
| `getpid` (`pid_t`) | implemented | slophello PID 1 power-off path, `libc-test` |
| `_exit` | implemented | host exit-code tests |
| `slop_reboot` | implemented | `make run-test`, `make run-test-libc`, the five slopinit QEMU suites and `run-test-slopsh` power off/reboot |
| `fork` `execve` `waitpid` `wait4` `dup2` `pipe` `pipe2` `setsid` `setpgid` `getpgrp` | implemented | `libc-test-process.c` (getpgrp of PID 1 and of a new group leader, exit status, WNOHANG, SIGTERM, ECHILD, exec ENOENT, setsid, dup2 and pipe) on the host and in QEMU; slopinit execs every service in QEMU |
| `sigemptyset` `sigfillset` `sigaddset` `sigdelset` `sigismember` `sigprocmask` `signalfd` `kill` | implemented | `libc-test-signal.c` (set membership, invalid signals, blocked SIGUSR1 through signalfd, poll, non-blocking read, EINVAL/ESRCH) on the host and in QEMU; SIGTERM/SIGINT tested by the slopinit QEMU suites |
| `tcgetattr` `tcsetattr` `tcgetpgrp` `tcsetpgrp` (`termios.h`, kernel `struct termios`) | implemented | `libc-test-process.c`: ENOTTY on a pipe and EBADF on the host and in QEMU; on a host pseudo-terminal as the controlling terminal of a new session (host-only: the QEMU test image has no devpts): attributes read, changed with TCSANOW, restored with TCSADRAIN/TCSAFLUSH, EINVAL for a bad action, foreground group handed to another group and taken back with SIGTTOU blocked, EPERM for a group in another session; layout checked by `_Static_assert` |
| `sigaction` | partial (D-030): only SIG_DFL and SIG_IGN can be installed; function handlers and `sa_flags` are refused with EINVAL (no asynchronous handlers, D-019) | `libc-test-signal.c`: read, install SIG_IGN (survives a real SIGUSR1, inherited by a child), restore SIG_DFL (kills a child), EINVAL for a handler, flags, SIGKILL, signals 0 and 65 |
| `chdir` `getcwd` `mkdir` `rmdir` `mknod` `chmod` `chown` `rename` `link` `symlink` `readlink` `utimensat` `umask` `sync` `access` | implemented | `libc-test-fs.c` (access modes for root and non-root, ENOENT/ENOTDIR/EINVAL, directory lifecycle, getcwd/ERANGE, rename, hard link, chown, utimensat, umask, symlink follow/no-follow, readlink truncation, QEMU-only mknod, mknod rejecting a device number wider than 32 bits with EINVAL, opendir/readdir) on the host and in QEMU |
| `getuid` `getgid` `uname` (`struct utsname`) | implemented | `libc-test-fs.c` (id values, Linux sysname, terminated fields) on the host and in QEMU; used by slopbox |
| `sendto` `recvfrom` `sendmsg` `recvmsg` `setsockopt` `getsockopt` `getsockname` `getpeername`; `AF_INET`/`AF_INET6`/`AF_NETLINK` address structs (`netinet/in.h`, `sys/uio.h`) | implemented (Stage 9 #1) | `libc-test-inet.c`: UDP over IPv4 and IPv6 loopback with sender addresses, `sendmsg`/`recvmsg` with scatter/gather and truncation, TCP connect/accept with `getsockname`/`getpeername`, socket options read back, error paths (EBADF, ENOTSOCK, EINVAL, EAFNOSUPPORT, ECONNREFUSED, ENOTCONN, ENOPROTOOPT), on the host and in QEMU; slopnet uses them over netlink, UDP, TCP and ICMP in the QEMU network suites |
| `htonl` `htons` `ntohl` `ntohs` `inet_pton` `inet_ntop` | implemented (Stage 9 #1) | `libc-test-inet.c`: byte order; every RFC 4291 §2.2 text form (full, `::` compression, embedded IPv4), dotted quads, and malformed inputs (leading zeros, out-of-range parts, extra colons, two `::`, trailing garbage); `inet_ntop` RFC 5952 output and ENOSPC for short buffers; host and QEMU |
| `if_nametoindex` `if_indextoname` (`net/if.h`, `ioctl`) | implemented (Stage 9 #1) | `libc-test-inet.c`: `lo` round trip, unknown name and index (ENXIO/ENODEV), over-long name; host and QEMU |
| `getrandom` (`sys/random.h`) | implemented (Stage 9 #4) | `libc-test-inet.c`: full-length reads, two reads differ, zero length, non-blocking read, EFAULT and EINVAL (bad flags); mutation-checked; host and QEMU |
| `finit_module` (`sys/module.h`) | implemented (Stage 9, D-053) | `libc-test-fs.c`: `finit_module` EPERM unprivileged, EBADF, EINVAL for an unknown flag, ENOEXEC for a non-module as root; `slopbox insmod` loads the virtio network modules in the QEMU network suites |
| `strrchr` `strerror` | implemented | `libc-test-string.c` (last separator, NUL, absent; known and unknown errno text) on the host and in QEMU |
| `mount` `umount2` | implemented | slopinit mounts and unmounts `/proc` `/sys` `/dev` `/run` `/tmp` in every slopinit QEMU suite; no host test |
| `socket` `socketpair` `bind` `listen` `accept` `accept4` `connect` `shutdown` `send` `recv` `poll` | implemented | `libc-test-socket.c` (pair I/O, poll, shutdown/EOF, named socket, EADDRINUSE, missing path) on the host and in QEMU; slopinit's control and journal sockets in QEMU |
| `opendir` `readdir` `closedir` | implemented | `libc-test-fs.c` (listing, `.`/`..`, child type, ENOENT) on the host and in QEMU; used by slopinit to scan units |
| `memchr` `strtok_r` `strdup` | implemented | `libc-test-string.c` (count limits, NUL, independent state, independent copy) on the host and in QEMU |
| `environ` / auxv handoff | implemented | `libc-test` (controlled env on the host, kernel env as PID 1, AT_NULL/AT_PAGESZ) |
| `memcpy` `memmove` `memset` `memcmp` | implemented | `libc-test` (overlap both ways, zero count, memcmp count limit and embedded NUL), host and QEMU |
| `malloc` `calloc` `realloc` `free` | implemented | `libc-test` (split adjacency, odd-size alignment, forced move, shrink, zeroing, realloc preservation, coalescing, calloc overflow including a wrapping product, near-SIZE_MAX/PTRDIFF_MAX ENOMEM, limited-brk ENOMEM), host and QEMU; the low-RLIMIT_AS case is host-only |
| UBSan trap build (`libsloplibc-ubsan.a`, `libsloplibc-ubsan-debug.a`, D-017) | implemented | `libc-test-ubsan` passes every `libc-test` script mode on the host and `make run-test-libc-ubsan` in QEMU (761 trap sites, none hit); `libc-test-ubsan-debug` and `malloc-debug-ubsan` run the suite and the allocator corruption probes against the UBSan debug allocator (host); `ubsan-trap`: signed overflow, shift, integer division by zero, out-of-bounds index, misaligned load, null read, float-to-int overflow, `__builtin_unreachable` and an overflow inside sloplibc's `abs` each end with status 132; both libraries contain traps, every UBSan binary links a UBSan library, no sanitizer runtime symbols (mutation-checked) |
| allocator debug mode (`-DSLOP_MALLOC_DEBUG=1`) | implemented | `malloc-debug`: guard-canary overwrite (including alignment slack), double free, write-after-free and realloc-after-free each abort with status 134 and a diagnostic; normal allocation passes; `libc-test-debug` runs the full suite against this allocator |
| `strlen` `strcpy` `strncpy` `strcat` | implemented | `libc-test-string.c` (empty and 1000-byte strings, embedded NUL, guard bytes after each destination, `strncpy` NUL padding, no terminator at count, truncation, count 0, no read past the source NUL), host and QEMU |
| `strcmp` `strncmp` | implemented | `libc-test-string.c` (equal, ordering both ways, prefixes, unsigned-char comparison of high bytes, bytes after NUL ignored, `strncmp` count 0 and count limit), host and QEMU |
| `strchr` `strstr` | implemented | `libc-test-string.c` (first/middle/last match, absent, `strchr` finds the NUL, int-to-char conversion, high bytes; `strstr` empty needle and haystack, needle past the end, retry after a partial match), host and QEMU |
| `strtok` | implemented (not reentrant, D-014) | `libc-test-string.c` (initial NULL state, empty fields, leading/trailing and multi-byte delimiter sets, only delimiters, empty string, no delimiter, empty set, set changed between calls, NULL after the end), host and QEMU |
| string functions and `errno` | implemented (none can fail) | `libc-test-string.c` checks that `errno` is unchanged |
| `<ctype.h>`: `isalnum` `isalpha` `isblank` `iscntrl` `isdigit` `isgraph` `islower` `isprint` `ispunct` `isspace` `isupper` `isxdigit` `tolower` `toupper` | implemented (C locale only, D-014) | `libc-test-ctype.c`: every function for every value from EOF to 255 against reference lists from C17 7.4, seven out-of-range values unclassified/unmapped, `errno` unchanged; host and QEMU |
| `brk(2)` syscall use in the allocator | implemented | heap tests on the host and in QEMU |
| `open` `read` `close` `lseek` `unlink` | implemented | `libc-test-file.c`: create/O_EXCL/O_TRUNC/O_APPEND, holes, seeks from each origin, read back, EOF; errors ENOENT, ENOTDIR, EISDIR, EEXIST, ENAMETOOLONG, EFAULT, EBADF (bad fd, wrong direction, double close), EINVAL (whence, negative offset), host and QEMU |
| `fcntl` | implemented for `F_GETFD`, `F_SETFD`, `F_GETFL`, `F_SETFL`, `F_DUPFD`, `F_DUPFD_CLOEXEC` | `libc-test-file.c` covers descriptor and status flags, duplication with and without `FD_CLOEXEC`, and unknown commands |
| `stat` `fstat` `lstat` (`struct stat`) | implemented | `libc-test-file.c`: size, type, mode, nlink, inode agreement between the three; ENOENT, ENOTDIR, ENAMETOOLONG, EFAULT, EBADF; lstat/stat of a symlink host-only; layout checked by `_Static_assert` in `stat.c` |
| `fopen` `fclose` `fflush` | implemented | `libc-test-stdio.c`: all modes incl. `+`/`b`/`x`, invalid modes EINVAL, ENOENT, EISDIR, EEXIST, ENOMEM (limited run), `fflush(NULL)` after an `fclose`, ENOSPC from `/dev/full` and O_CLOEXEC (host) |
| `fread` `fwrite` | implemented | `libc-test-stdio.c`: buffered and direct (larger than the buffer) paths in order, partial items, zero sizes, size overflow EINVAL, wrong direction EBADF |
| `fgetc` `getc` `getchar` `fputc` `putc` `putchar` `fputs` `puts` `feof` `ferror` `clearerr` | implemented | `libc-test-stdio.c` (0xff vs EOF, sticky EOF, indicators) and the host script (stdin to EOF, stdout byte-for-byte) |
| standard streams and exit flush | implemented | host script: stdout line buffered, stdin read flushes the prompt, stdout flushed after `main`, stderr unbuffered |
| `printf` `fprintf` `sprintf` `snprintf` `vprintf` `vfprintf` `vsprintf` `vsnprintf` | implemented (`%n`, wide characters and `L` deliberately rejected with EINVAL, D-015) | `libc-test-printf.c`: >100 integer/string cases (all lengths, flags, width/precision incl. `*`, INT_MIN/LLONG_MIN, `#` rules, truncation, size 0, `%.Ns` against a guard page), EINVAL for unsupported/malformed formats with nothing written, EOVERFLOW for widths/precisions/results above INT_MAX; `libc-test-float.c`: 10,561 generated `f F e E g G a A` cases (edge values, ties, subnormals, DBL_MAX, precisions to 1100, every flag/width/precision) plus `*`, `l`, streams and EOVERFLOW before writing; streams via `libc-test-stdio.c` |
| `errno` (storage and the values the functions above report) | partial (only the constants used so far) | `libc-test` |
| `getenv` `setenv` `unsetenv` | implemented | `libc-test-env.c`: whole-name matching, overwrite flag, empty and `=` values, growth to 200 variables, 1000 replacements under the debug allocator, an assigned `environ` with duplicates, EINVAL cases, ENOMEM (limited run), host and QEMU |
| `exit` `atexit` (32 handlers) | implemented | host modes checked by the script: reverse order, a handler registered during exit, the 33rd `atexit` failing, stdio flushed after handlers, return from `main` |
| `abort` | implemented | host modes: status 134 with SIGABRT normal, blocked and inherited-ignored; stdio not flushed |
| `abs` `labs` `llabs` `div` `ldiv` `lldiv` | implemented | `libc-test-math.c` (signs of quotient and remainder, LONG_MAX range), host and QEMU |
| `fabs` `copysign` `floor` `ceil` `trunc` `round` `fmod` `sqrt` `fmin` `fmax` | implemented (double only, errno never set, D-016) | `libc-test-math.c`: 5,282 generated cases bit for bit (signed zeros, ties, 2^52 boundaries, subnormals, inf, quiet and signaling NaN); 3 million scratch differential cases against glibc |
| `isnan` `isinf` `isfinite` `isnormal` `signbit` `fpclassify`, `NAN` `INFINITY` `HUGE_VAL` | implemented (compiler builtins, inline) | `libc-test-math.c` |
| `frexp` `ldexp` `scalbn` `modf` and their `f`/`l` variants | implemented (exact; D-018) | `libc-test-mtrans.c`: 2,634 generated cases over all three types (signed zeros, inf, NaN, subnormals, the largest finite values, rounding into the subnormal range including ties and the double-rounding cases, overflow, `int` shift limits), bit for bit; mutation-checked (a narrowed clamp and a double-rounding pre-scale are both caught) |
| extended-pair arithmetic (internal, `xpair.h`) and the x87 control word | implemented (D-018) | `libc-test-mtrans.c`: TwoSum both orders, exact Dekker product, pair division, x87 precision 64-bit and round-to-nearest checked |
| `exp` `exp2` `expm1` and their `f`/`l` variants | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 1,758 generated cases (all three types: Annex F special values, overflow and underflow thresholds ±3 ulp, tiny arguments, reduction boundaries, exact `exp2` of integers, `expm1` cancellation and its -1 limit), each result one of the two neighbours of the decimal oracle's value; oracle cross-checked against glibc; mutation-checked (too few series terms, a table without its low parts) |
| `log` `log2` `log10` `log1p` and their `f`/`l` variants | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 3,426 generated cases (all three types: Annex F special values, the whole positive range including subnormals and the top binade, 1 ± k ulps, two points in every reduction-table interval, exact `log2` of powers of two and `log10` of representable powers of ten, `log1p` near -1 and for tiny arguments); oracle cross-checked against glibc; mutation-checked (3 series terms, a table without its low parts) |
| `pow` `powf` `powl` | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 1,438 generated cases (all three types: the full Annex F F.10.4.4 grid of zeros, infinities, NaN, ±1 and odd/even/non-integer exponents; x = -1 with the largest finite y and, for `long double`, y = ±2^16001; random pairs aimed at results across the whole range; x near 1 with huge y; integer y with negative x; exact results for integer exponents and exact roots; powers of two at the overflow and subnormal edges); oracle cross-checked against glibc; mutation-checked (z from log's high part only, a wrong odd/even test) |
| `sin` `cos` `tan` and their `f`/`l` variants | implemented (error below 1 ulp for every argument, Payne–Hanek reduction; D-018) | `libc-test-mtrans.c`: 2,699 generated cases (all three types: Annex F special values, every magnitude up to the largest finite value, tiny arguments, near multiples of π/2 with small and huge quotients, continued-fraction convergents of π/2, and per-exponent worst-case reductions built from the continued fraction of 2^E·2/π); oracle π independent (Gauss–Legendre vs Machin for the runtime) and cross-checked against glibc; mutation-checked (a 2- or 3-limb window of 2/π, a wrong quadrant sign). Not detectable by a within-1-ulp table: dropping π/2's low part (about 0.3 ulp) |
| `asin` `acos` `atan` `atan2` and their `f`/`l` variants | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 2,433 generated cases (all three types: Annex F special values including every `atan2` zero/infinity combination, ±1 and ±1 ∓ k ulps, two points in every atan-table interval, tiny arguments, all magnitudes up to the largest finite value, subnormal and extreme-ratio `atan2` pairs, equal magnitudes); atan oracle by Newton's method (independent of the runtime's angle-halving table), cross-checked against glibc; mutation-checked (naive 1 − x², a missing π − a for negative x). Not detectable by a within-1-ulp table: dropping the atan table's low parts (under half an ulp in the same binade) |
| `sinh` `cosh` `tanh` and their `f`/`l` variants | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 1,449 generated cases (all three types: Annex F special values, the overflow threshold ±3 ulps, tiny and small arguments, the 0.005/25/40 switch points, `tanh` saturation); mutation-checked (a cancelling `sinh` near 0, `tanh` saturating at 15) |
| `cbrt` `cbrtf` `cbrtl` | implemented (error below 1 ulp; exact cubes exact; D-018) | `libc-test-mtrans.c`: 465 generated cases (all magnitudes, subnormals, exact cubes across the exponent range, negative arguments) |
| `hypot` `hypotf` `hypotl` | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 660 generated cases (the Annex F infinity-beats-NaN rule, signed zeros, Pythagorean triples scaled across the range, exponent gaps up to ±80, both operands subnormal, the largest finite values); mutation-checked (no scaling: overflowing squares) |
| maths constant tables (`math-consts.c`) | implemented (generated, D-018) | `make math-consts-check` regenerates them from their definitions and compares |
| `time` `clock` `clock_gettime` `nanosleep` `sleep` `difftime` | implemented (`sleep`'s EINTR path untested) | `libc-test-time.c`: realtime after 2020, monotonic advance across a 20 ms sleep, CPU clock advance, EINVAL and EFAULT cases, difftime beyond LONG_MAX |
| `gmtime` `gmtime_r` `timegm` | implemented | `libc-test-time.c`: 324 generated cases including both tm_year limits (EOVERFLOW beyond), timegm round trips |
| `localtime` `localtime_r` `tzset` `tzname` `timezone` `daylight` | implemented (D-016) | `libc-test-time.c`: 24 zones (POSIX strings, TZif v1–v3 files), 1,168 generated cases, RFC 8536 cases, rule periods (overlapping ends, southern and cross-year periods, order-swapping rules), invalid TZ, TZ changes, `/etc/localtime` (host), `..` refusal, 19 corrupted files, limit files, 4,200 fuzzed files |
| `mktime` | implemented (D-016) | `libc-test-time.c`: 1,456 generated cases (every tm_isdst hint, around transitions, normalisation) and hand-tested repeated/skipped hours |
| `strftime` | implemented (C locale) | `libc-test-time.c`: 261 generated cases over all conversions and modifiers, ISO weeks around new year, short buffers, out-of-range fields |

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
- [x] 3. `make analyze` has no open findings (the three recorded fd exemptions excepted),
  2026-12-03
- [x] 4. Every runtime and test binary passes the ELF audit; `repro-check` byte-identical,
  2026-12-03
- [x] 5. a. UBSan trap build passes on the host and in QEMU (D-017); b. allocator debug
  mode detects overflow, double free and write after free (2026-12-02/03)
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

## Stage 6 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Persistence probe: the ext4 root on virtio wrote `/persist/marker` in boot 1
  and verified it in boot 2, `run-test-stage6-disk` PASS 2026-12-04 (D-046). The real
  root-image criterion with a user and journal record is still #9.
- [ ] 2. User/group/shadow database, atomic files, correct modes, hostile-input tests and
  a 10,000-input fuzz suite (2a/2b/#2c done 2026-12-04; the `slopuser` writers and
  `/etc` mode/atomicity checks are #3)
- [ ] 3. Per-service `user`/`group`, passwd-derived environment, no path back to root,
  privilege-drop failure fails only the unit
- [ ] 4. `login`/`passwd` on `ttyS0`, PBKDF2 vectors, locked accounts, correct environment
  and controlling terminal, 2-second failure delay and journal record
- [ ] 5. Persistent journal with recovery, rotation, credential-checked `/dev/log`,
  rate limiting and post-reboot queries
- [ ] 6. One shared configuration parser used by slopinit and `sloplog.conf`, with
  `file:line` diagnostics and a 10,000-input fuzz suite
- [ ] 7. Readiness, `slopctl reload`, required-unit failure policy and `enable --now`
- [ ] 8. The named gates in criterion 8 pass and the evidence is recorded here
- [ ] 9. Two-user integration boot: boot-1 user logs in on boot 2, per-user service,
  persistent journal record and passwd-backed `id`/`whoami`

## Stage 9 checklist (criteria in docs/ROADMAP.md)

Evidence from 2026-12-05 in the emulated x86_64 setup of D-052 (Docker on an arm64
Mac). The build side and `make run-tests` ran in the container. The host suites ran in a
QEMU guest booted from the same image. Kernel 7.3.6-zen1-2-zen.

- [x] 1. `make` builds `build/bin/slopnet`, a static binary that passes the ELF audit.
  `repro-check` now compares `slopnet` and `slopnet-parser-test` too; two clean builds
  were byte-identical.
- [x] 2. Every new sloplibc function has host and QEMU tests: `libc-test-inet.c` and
  `libc-test-fs.c` (rows above). `inet_pton` covers the RFC 4291 §2.2 forms and
  malformed IPv4 and IPv6 inputs. `libc-test` passed on the host in all four builds and in QEMU
  (`run-test-libc`, `run-test-libc-ubsan`).
- [x] 3. `slopnet-fuzz`: 12,000 generated inputs per parser (netlink, DNS, DHCP). The
  inputs are truncated, oversized, odd-aligned and self-referencing (compression loops,
  forward pointers). No crash, UBSan trap or timeout. `slopnet-unit` gives each
  hand-made malformed reply a defined error. Fuzzing found one real bug: a malformed
  DNS reply could still hand out addresses. It is fixed, with a regression test that
  failed before the fix.
- [x] 4. The resolver ran against `tests/slopnet/dnsserver.py` on loopback. Cases:
  answers, CNAME chains, NXDOMAIN, SERVFAIL, wrong ID, source port and question
  (ignored), compression and CNAME loops, timeouts moving to the next server, TC
  completed over TCP, and `/etc/hosts` winning with no DNS query sent.
- [x] 5. `slopnet-test` (168 checks) covers success, exit 2 and exit 1 for every
  subcommand. Output formats are in [SLOPNET.md](SLOPNET.md).
- [x] 6. `run-test-slopnet` (50 guest checks). The `network` unit brings up `lo` and the
  virtio card from `/etc/slop/slopnet/eth0.conf` (D-054). The suite then checks:
  - IPv4 and IPv6 addresses and default routes, and `check`;
  - ping to the gateway;
  - TCP to the host's server, by address and by its `/etc/hosts` name;
  - DNS over UDP and TCP through the test server;
  - deleting and re-adding a route, an address and the link state.

  The VM powers off with no kernel panic. The host side saw 4 TCP connections and 9 DNS
  queries; no internet is needed.
- [x] 7. `slopnet-unit` drives the DHCP client on a simulated clock and server: offer
  selection, ACK, NAK and restart, backoff, renewal at T1, rebinding at T2, and expiry
  removing the address. `run-test-slopnet-dhcp` (19 guest checks) gets
  `10.0.2.15/24 via 10.0.2.2 lease 86400` from QEMU's DHCP server and passes the
  gateway, TCP and DNS checks.
- [x] 8. Before merging `main`'s Stage 6 work (2026-12-05): `make check` passed, with the
  build-side checks and `check-env` in the container and the host suites in the guest.
  The guest's GCC cannot link, so `check-env`, `analyze`, `analyze-test` and
  `repro-check` fail there and were taken from the container run. `make run-tests`
  passed all 11 suites: slophello, libc, libc UBSan, five slopinit images, the Slopsh
  console session (49 checks), slopnet static and slopnet DHCP.

  After the merge (same day), every suite passed again except the parts that need
  `fakeroot`, which the dev image lacks: `check-env`, the Stage 6 disk image in
  `repro-check` (every other compared binary and archive was byte-identical) and
  `run-test-stage6-disk`. The 11 other QEMU suites passed. In the emulated guest,
  `libc-test-debug` takes about 82 s, over the libc script's 60-second per-run limit.
  The suite passed in all four builds with that limit raised to 300 s, run from a
  scratch copy of the script. The merge also exposed a test bug from `main`: the
  too-small `getgroups` buffer check failed for a user with exactly one group,
  because a size of 0 is a size query. That is fixed. Only the one-group path was
  exercised; the guest user has one group. A native x86_64 run is still to be done
  (*Known issues*).

## Known issues

- PR #42 review (2026-12-04, `0f65339`, merged as `0836b8b`): a dangling or
  unreadable `.slopsh.conf` symbolic link is still ignored silently: `open()`
  reports `ENOENT` for a broken link and the new `errno` check treats it as
  missing, while a link to an unreadable file reaches the generic read-error
  branch. The editor otherwise shows and edits soft-hyphen and Cyrillic
  combining code points as escapes, and flushes an interrupted UTF-8 keystroke
  before the next key. Reported in the PR review comment.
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
- A UBSan trap reports nothing beyond SIGILL; find the check that fired with `objdump -d`
  at the faulting address (D-017).
- The kernel is the host's `linux-zen` image at `/boot/vmlinuz-linux-zen`, which follows
  package upgrades (D-010). A QEMU result is tied to a kernel only through its report's
  `kernel version:` line. Its embedded config could not be extracted, so serial-console
  and initramfs support are proven by an actual boot, nothing more. `KERNEL=` overrides
  the path.
- The initramfs is uncompressed. The Stage 1/2 test archives contain only `/init`; the
  slopinit archives (self-test variants, no-journal and `slopsh-initramfs.cpio`) contain
  slopinit, its tools, Slopbox, Slopsh, test services, units and `/dev/console`.
- The Stage 6 #1 disk image is a 64 MiB ext4 test image without a journal. It proves
  persistence and a disk root, but it is not the user/root image yet. It is in
  `repro-check`; fixed UUID, hash seed and `SOURCE_DATE_EPOCH=0` keep two builds
  byte-identical (D-046).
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
- Slopbox `cat` reads with `fread` into a large buffer, so on a terminal it prints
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
  arrive in Stage 6 #4; cgroups wait for a later stage.
- A `oneshot` is waited for during boot and is killed after `start_timeout` (default
  30 s; `0` disables the timeout). While PID 1 waits, it drains service output but does
  not serve the control socket or `signalfd`; a `slopctl start` of a long oneshot can
  wait up to that timeout. Readiness notification, socket activation, targets, reload
  and `enable --now` are not implemented.
- `mount`/`umount2` have no host test because the host must not be mounted; slopinit's
  QEMU suites exercise them.
- GCC `-fanalyzer` cannot model `dup2` replacing descriptors 0–2; `setup_console` and
  `child_exec` carry a local `-Wanalyzer-fd-leak` exemption for that deliberate pattern.
  Every `dup2`, `setsid`/`setpgid`, `sigprocmask`, `open`, `close`, `chdir` and `execve`
  result in those paths is checked at runtime. It also cannot follow pointers stored in a
  reallocated array; `slopbox/fs.c` `collect_names` and `slopbox/sort.c` `merge`
  carry local `-Wanalyzer-malloc-leak` exemptions, and so does `slopsh/functions.c`
  `save_variable`, whose record goes into the caller's `local` frame list (D-028).
- Stage 1 review follow-up (PR #2) resolved 2026-12-03: the Stage 3 initramfs carries a
  real `/dev/console` (5:1) node written by `scripts/mkcpio.py` (D-020).
- `cppcheck` is not installed (optional); static analysis uses GCC `-fanalyzer`
  (`make analyze`, part of `make check`). `strace` 7.3 is available for debugging.
- The ELF audit resolves relative linker-map input paths from the repository root, so builds
  must run `make` from the repository root.
- Stage 9 was built and tested in the emulated x86_64 setup of D-052 (Docker on an
  arm64 Mac, host suites in a QEMU guest), not on a native x86_64 host. There,
  `slopsh-fuzz` is close to its fixed 90-second budget: one run on 2026-12-05 stopped
  after about 10,800 of its 12,288 inputs (no crash, trap or per-input timeout), the
  final run finished all of them in 67.45 s. `libc-test-debug` needs about 82 s
  there, over the libc script's 60-second per-run limit. The guest's GCC cannot link,
  so `check-env`, `analyze`, `analyze-test` and `repro-check` run in the container
  instead (D-052). The dev image has no `fakeroot`, so the Stage 6 disk image and
  `run-test-stage6-disk` were not run on this branch. A native run should confirm
  `make check` and `make run-tests`.
- The slopnet network images contain the booting kernel's `virtio_net`, `failover`
  and `net_failover` modules (D-053), so they are built only by `make run-tests`, not
  by `make check`, and are reproducible only for one kernel. There is no module
  autoloading.
- slopnet limits (SLOPNET.md): no search domains, cache, EDNS or DNSSEC; the DHCP
  client uses no jitter, no ARP probe or DECLINE, no INIT-REBOOT, no option overload
  or relays, takes the first router only, and needs a server that honours the
  broadcast flag; no DHCPv6 or IPv6 autoconfiguration of our own. Commands that
  change the network are tested only in QEMU; on the host they run unprivileged and
  only their refusal paths are checked (AGENTS.md §7).
- The `slopnet dhcp` QEMU test runs against QEMU's built-in DHCP server only; renewal,
  rebinding, NAK and expiry are covered by the simulated-clock host test, not by a
  real server.
- Linker scripts, response files, version scripts and linker plugins are not listed on
  linker-map `LOAD` lines and are outside the audit's map check. None is used today; any
  future linker script must live in the repository (ARCHITECTURE.md §4.1).

## Next tasks (in priority order)

1. Stage 6 — system management (D-045): #1 persistence (PR #44) and #2a/#2b/#2c
   (identity database, identity syscalls, userdb fuzz; PRs #45, #48, #49) are done;
   #5a (crypto primitives, PR #51) and #3 (`slopuser`, PR #52) are in review; #4
   (service users), #5b (login), #6 (configuration), #7 (journal), #8
   (service-management follow-ups) and #9 (integration) follow.
2. Stage 9 follow-ups: confirm `make check` and `make run-tests` on a native x86_64
   host (D-052); port `scripts/dev-container/` to `main` so the emulated setup is
   reproducible; consider a network card for `make run`.
3. Record a kernel config once a project-built kernel is approved (D-010).
4. Stage 7 (bugs and known issues, D-032) collects the Slopbox issues (`wc` options,
   `printf` exit status on write errors, `cat` buffering on a terminal) and the
   other *Known issues*; its proposed criteria need the owner's confirmation before
   it starts. A bug that blocks current work is still fixed in that work.
