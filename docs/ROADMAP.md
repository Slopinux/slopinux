# Roadmap

Rule: before a stage starts, its acceptance criteria must be written here in measurable form.
A stage is complete only when every criterion has been checked by an actual test run, with
the result recorded in the STATUS.md of the component (D-234). "STATUS.md" below means
that file, or `docs/STATUS.md` for shared matters. Evidence from before 2026-12-22 is in
[STATUS-ARCHIVE.md](STATUS-ARCHIVE.md).

## Stage 0 — Project foundation  *(complete 2026-12-01, evidence in STATUS.md)*

Objectives: inspect the build host, set up the repository and docs, choose and verify the
toolchain, create the build skeleton and the ELF audit.

Acceptance criteria:
1. Repository initialised with AGENTS.md, README, LICENSE and the `docs/` set; docs agree with each other.
2. Build host inspected; real tool versions recorded in `docs/DEPENDENCIES.md`
   (compiler, linker, make, Python, binutils/readelf, QEMU, git, Rust if present).
3. `make check-env` exits 0 when all required tools are present and otherwise names each
   missing tool and exits non-zero.
4. Toolchain approach recorded in DECISIONS.md and verified: the compiler's effective
   defaults (PIE, stack protector, fortify, CET) are inspected and recorded; a trivial
   freestanding C file with original `_start`, built with the chosen flags, produces a static
   x86_64 ELF whose linker map lists only Slopinux objects.
5. ELF audit script (all checks in ARCHITECTURE.md §4.1) is wired into the build so a
   failing binary fails `make`, and is itself tested: it **passes** the binary from (4) and
   **fails** (a) a normal dynamically linked host binary and (b) a static binary that pulls in
   host CRT or libgcc.
6. A kernel image to boot with in QEMU is chosen and recorded (path, version, how obtained).

## Stage 1 — First boot  *(complete 2026-12-01, evidence in STATUS.md)*

Objectives: minimal syscall wrappers, a freestanding program, a minimal initramfs, a real
kernel boot in QEMU.

Acceptance criteria:
1. `make` builds `build/bin/slophello`: static x86_64 ELF, passes the ELF audit.
2. Run on the host, it prints exactly the expected Slopinux banner to stdout and exits 0
   (checked by a test script, not by eye). A variant/flag that exits with a non-zero code
   is tested too, so exit-code handling is proven.
3. `make initramfs` produces a cpio archive whose `/init` is a Slopinux binary; its contents
   are listed and checked by the test script (only Slopinux files present).
4. `make run-test` boots QEMU (`-nographic`, serial console, timeout ≤ 60 s) with the chosen
   kernel and the initramfs. Pass condition: the serial log contains the banner printed by
   `/init`, `/init` powers the VM off via the `reboot` syscall, QEMU exits by itself, and the
   log contains no `Kernel panic`.
5. Each test run writes a report to `build/reports/` (what ran, pass/fail, log paths).

## Stage 2 — sloplibc foundation  *(complete 2026-12-05: criteria met 2026-12-03, `errno` subset accepted D-062; evidence in STATUS.md)*

Original startup code (`_start`, argv/envp/auxv parsing), syscall layer, and these
functions, each with unit and error-path tests run on the host and inside QEMU:

- **Memory:** `memcpy` `memmove` `memset` `memcmp` `malloc` `calloc` `realloc` `free`
  (allocator on `brk`, D-013)
- **Strings:** `strlen` `strcpy` `strncpy` `strcmp` `strncmp` `strcat` `strchr` `strstr` `strtok`
- **Standard I/O:** `printf` `fprintf` `snprintf` `sprintf` `puts` `putchar` `getchar`
  `fopen` `fclose` `fread` `fwrite`
- **Process and environment:** `getenv` `setenv` `unsetenv` `exit` `abort`
- **Other:** `errno`, character classification (`ctype.h`), basic maths, time interfaces,
  file operations (`open`/`read`/`write`/`close`/`lseek`/`stat` family wrappers)

More functions are added as later components need them. `docs/sloplibc/STATUS.md` keeps a per-function
list of implemented / partial / unsupported. No claim of POSIX or ISO C compliance without a
test suite demonstrating it.

Work items. `docs/STATUS.md` (*Next tasks*, *In progress*) and PR titles refer to them as
`Stage 2 #N`; a number names one item and is never reused or renumbered.

| # | Item | State |
|---|---|---|
| 1 | Startup (`_start`, argv/envp/auxv, `environ`), syscall error range, `pid_t`; libc tests on the host and as `/init` in QEMU | done (PR #3; the QEMU runner in PR #4, which was titled "Stage 2 #2" before this table existed) |
| 2 | Memory functions and the allocator, including the allocator debug mode (criterion 5b) | done (PR #6) |
| 3 | Strings and character classification | done (PR #8) |
| 4 | Standard I/O and file-operation wrappers | done (PR #9), including exact floating-point printf (owner decision, D-015) |
| 5 | Process and environment, time interfaces, basic maths | done (PR #10); scope set by the owner: exact maths basics, time with time zones (D-016) |
| 6 | UBSan trap build of the libc test suite (criterion 5a) | done (D-017) |
| 7 | Kernel path that survives host upgrades (follow-up from the Stage 1 review, below) | done (D-010 update 2026-12-03) |
| 8 | Transcendental maths, added to the Stage 2 scope by the owner on 2026-12-03 (D-016); scope: core functions in `double`/`float`/`long double`, under 1 ulp (D-018) | done (D-018) |

Acceptance criteria:
1. Every function and interface listed above is `implemented` in the `docs/sloplibc/STATUS.md` per-function
   table, each row naming its tests. Anything left `partial` or `unsupported` has a
   DECISIONS.md entry saying why, and the stage is not complete until the owner accepts it.
2. Every function has unit tests and an error-path test for each failure it can report
   (each `errno` value it sets, invalid arguments, `ENOMEM` where it allocates). The tests pass
   on the host (`make check`) and inside QEMU (`make run-tests`).
3. `make analyze` (GCC `-fanalyzer` over every C source) has no open findings, or each one is
   recorded in STATUS.md (TESTING.md quality gate).
4. Every runtime and test binary passes the ELF audit, and `repro-check` shows two clean
   builds are byte-identical.
5. Memory safety (TESTING.md):
   a. The libc test suite also builds with `-fsanitize=undefined -fsanitize-trap=all` (traps,
      no sanitizer runtime), passes the ELF audit, and passes on the host and in QEMU.
   b. The allocator has a debug mode with guard canaries around each block and poisoning of
      freed memory. Tests show that a write past the end of a block, a double `free` and
      a write to freed memory are each detected: the program aborts with a diagnostic
      instead of continuing silently.
6. Work item 7 is resolved and recorded in D-010.

Follow-up from the Stage 1 review (PR #2), Stage 2 #7 (resolved 2026-12-03: default
`/boot/vmlinuz-linux-zen`, see D-010):

- **Kernel path survives upgrades:** the default `KERNEL`
  (`/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`) disappears when the host's `linux-zen`
  package is upgraded. Choose a stable default (e.g. `/boot/vmlinuz-linux-zen`) or keep the
  pinned one, record the choice in D-010, and make the "kernel not found" message name
  `KERNEL=`.

## Stage 3 — slopinit  *(complete 2026-12-05: criteria met 2026-12-03, D-063; evidence in STATUS.md)*

Later follow-ups are listed in STATUS.md under Next tasks.

PID 1: mount `/proc`, `/sys`, `/dev` (devtmpfs), `/run`; environment; supervise services
described by plain configuration files; reap orphans; handle signals; clean shutdown and
reboot. A separate journal daemon collects service output; a small client manages services.
The architecture and the owner's scope decisions are recorded in D-019.

Before slopinit, from the Stage 1 review (PR #2): the initramfs must provide its own
`/dev/console` (character device 5:1). At the time it held only `/init`; the console most
likely came from the kernel's built-in initramfs, which a project-built kernel may not
have, and without it PID 1 starts with no fds 0–2. Resolved 2026-12-03 (Stage 3 #2,
D-020). GNU cpio cannot archive a device node without
creating it on disk (needs root), so this needs an original newc writer (D-011 lists that
option). `initramfs-test` checks the node, and slopinit guarantees fds 0–2 to its children
(ARCHITECTURE.md §6).

Work items. `docs/STATUS.md` and PR titles refer to them as `Stage 3 #N`; a number names one
item and is never reused or renumbered.

| # | Item | State |
|---|---|---|
| 1 | sloplibc process, signal, filesystem, socket and poll APIs, with tests | done 2026-12-03 |
| 2 | Original newc writer with directories, symlinks and device nodes; `/dev/console` | done 2026-12-03 (D-020) |
| 3 | `slopinit` PID 1: mounts, console, environment, orphan reaping, signals, shutdown/poweroff/reboot | done 2026-12-03 |
| 4 | Service manager and `slopctl`: `key = value` units, `available/` + `enabled/`, `after`/`requires`, restart policy, start/stop/status | done 2026-12-03 |
| 5 | Journal: `sloplogd` (in-memory ring) and `sloplog` (filter, last N, follow), fed by slopinit | done 2026-12-03; QEMU fallback/follow tests done 2026-12-03 |
| 6 | Integration/system tests in QEMU, fault injection, ELF audit, reproducibility, docs | done 2026-12-03 |
| 7 | Oneshot start timeout: a oneshot that never exits blocks PID 1 (no signals, no `slopctl`) until it ends; add a per-unit timeout after which it is killed and marked failed | done 2026-12-03: `start_timeout` (default 30 s, 0 disables), QEMU hang test |
| 8 | Keep draining other services' stdout/stderr while PID 1 waits for a oneshot, so a busy service does not stall on a full pipe | done 2026-12-03: `drain_all_outputs`, QEMU chatter test |
| 9 | Count the remainder of a half-sent journal record, dropped when the `sloplogd` connection dies, in the "records lost" note | done 2026-12-03: `logfwd_drop` on partial reconnect |
| 10 | `sloplog-test` fails when the build path makes its Unix socket path longer than 108 bytes; use a short socket path independent of the checkout location | done 2026-12-03: short relative path `build/s` under the checkout (a `/tmp` directory was tried first and replaced after review) |

Acceptance criteria:

1. `slopinit` runs as `/init` in QEMU, mounts `/proc`, `/sys`, `/dev` and `/run`, opens
   `/dev/console` for fds 0–2, and sets the documented environment. The test observes each
   mount and the environment from inside the booted system.
2. Enabled services start in `after`/`requires` order. `oneshot` services are waited for,
   with `start_timeout` (default 30 s) ending a hung one; `simple` services are
   supervised. A service that exits is restarted according to its policy; a service that
   ignores `SIGTERM` is killed after `stop_timeout`.
3. `slopctl list/status/start/stop/restart/enable/disable/poweroff/reboot` works against the
   running PID 1. `enable`/`disable` create or remove the symlink under
   `/etc/slop/services/enabled/`; the target is validated.
4. `sloplogd` records service stdout/stderr with service, stream, pid and timestamp.
   `sloplog -u NAME`, `sloplog -n N` and `sloplog -f` work. The ring is bounded; when
   `sloplogd` is not running, PID 1 neither blocks nor loses console output.
5. Broken units, a dependency cycle, a missing executable and a service that ignores
   `SIGTERM` are reported without ending PID 1. Orphans are reaped (no zombies).
6. `slopctl poweroff` and `slopctl reboot` shut services down in reverse order and end the
   QEMU run cleanly; `SIGTERM`/`SIGINT` do the same.
7. The initramfs contains `/dev/console` (5:1), all binaries and units; it is reproducible.
   Every runtime and test binary passes the ELF audit; `make check` and `make run-tests`
   pass and report evidence in STATUS.md.

## Stage 4 — slopbox  *(complete 2026-12-05: criteria met 2026-12-03, D-063; evidence in STATUS.md)*

A multi-call binary providing the filesystem, text and system-information commands from
docs/VISION.md. Commands are ordinary Slopinux programs: no shell, no third-party code,
and every command has a success and an error-path test.

Work items. `docs/STATUS.md` and PR titles refer to them as `Stage 4 #N`.

| # | Item | State |
|---|---|---|
| 1 | `slopbox` dispatcher (`slopbox CMD`, symlink name) and the libc calls it needs: `getcwd`, `rename`, `link`, `chown`, `getuid`, `getgid`, `uname`, `utimensat` | done 2026-12-03 |
| 2 | Filesystem commands: `ls`, `mkdir`, `rmdir`, `rm`, `cp`, `mv`, `ln`, `readlink`, `stat`, `touch`, `chmod`, `chown` | done 2026-12-03; `cp` regular files only |
| 3 | Text commands: `echo`, `cat`, `head`, `tail`, `wc`, `printf` | done 2026-12-03 |
| 4 | System information: `uname`, `env`, `date`, `id`, `whoami` | done 2026-12-03; `id`/`whoami` are numeric/root-only until Stage 6 |
| 5 | Remaining commands: `find`, `grep`, `sort`, `ps`, `kill`, `df`, `mount`, `umount`, `dmesg` | done 2026-12-03; narrow subsets in D-022 |
| 6 | Host suite (`slopbox-test`), QEMU smoke test, ELF audit, reproducibility and docs | done 2026-12-03 |

Acceptance criteria for this stage:

1. `make` builds `build/bin/slopbox`, a static audited binary. `slopbox CMD ARGS...`
   dispatches, and a symlink named after a command invokes the same implementation.
2. Every command in items 2–5 is implemented and has success, usage-error and
   representative I/O-error tests; exit codes follow SSI (0 success, 1 failure,
   2 usage). Filesystem tests run in a fresh directory under `build/`.
3. `cat`, `head`, `tail`, `wc` and `printf` handle binary data and stdin/stdout without a
   shell. Outputs are compared byte for byte.
4. `make check` runs `slopbox-test`, writes a report and fails on any mismatch.
5. A QEMU smoke test runs a representative subset inside the booted system without
   regressing the existing slopinit suites.
6. The binary passes the ELF audit; two clean builds are byte-identical.

## Stage 5 — slopsh  *(complete 2026-12-04, evidence in STATUS.md)*

The native shell grows in reviewable phases; each phase includes tests and an
implementation report before the next phase. See [the language and phase report](https://github.com/Slopinux/slopsh/blob/main/docs/slopsh/README.md).
On 2026-12-03 the owner set the scope of this stage to Phases 1, 2 and 5 below: a
complete Unix shell with interactive editing. Phases 3, 4 and 6 (typed scripting and
structured pipelines) move to [Stage 11](#stage-11--structured-slopsh) (D-026; Stage 10
before D-032 renumbered the stages).

1. **Minimal shell:** audited executable, prompt, lexer and command-list parser,
   argument quoting and expansion, environment, streams, status and shebangs.
2. **Unix shell:** text pipes, ordered redirections, globbing, command
   substitution, functions, conditions, loops, here-documents, subshells,
   signals and job control. Add a scripted QEMU terminal session before
   changing the default boot target to a slopsh prompt. (The scripted session
   initially drove `make run-slopsh`'s image, D-025; it now drives `make run`
   directly, D-043.)
5. **Interactive improvements:** history/search, completion, highlighting,
   suggestions, multiline editing and minimal configuration. Script semantics
   stay the same without interactive configuration.

Work items. `docs/STATUS.md` and PR titles refer to them as `Stage 5 #N`; a number names
one item and is never reused or renumbered.

| # | Item | State |
|---|---|---|
| 1 | Phase 1 minimal shell | done (PR #19) |
| 2 | Phase 2: text pipes and ordered redirections | done (PR #20, D-024) |
| 3 | `console = interactive` units, `make run-slopsh` and the scripted QEMU console session | done (PR #21, D-025) |
| 4 | Phase 2: globbing, command substitution, `&&`/`\|\|`, multiline input (quotes, escapes and compound commands spanning lines) | done 2026-12-03 (D-027; #5 uses the same multiline reader for compound commands, D-028) |
| 5 | Phase 2: `if`/`while`/`for`/`case`, functions with `return` and `local`, subshells, `cd`, here-documents | done 2026-12-03 (D-028); also `!`, `break`/`continue`, `{ ...; }` |
| 6 | Phase 2: signals (`trap`, Ctrl-C at the prompt) and job control (`&`, `jobs`, `fg`, `bg`, Ctrl-Z) | done 2026-12-04 (D-030); also `wait` and `$!` |
| 7 | POSIX subset table and deviations list in docs/slopsh/README.md, each row tied to a test (criterion 4) | done 2026-12-04 (with `"$@"`/`$*`, D-031) |
| 8 | Phase 5: line editor, history with search, completion, multiline editing | done 2026-12-04 (D-040) |
| 9 | Phase 5: highlighting, suggestions and the minimal configuration file | done 2026-12-04 (D-042) |
| 10 | UBSan trap build and bounded generated-input tests of the lexer and parser | done 2026-12-04 (D-041) |
| 11 | `make run` boots to a slopsh prompt; the QEMU console session covers the criteria below | done 2026-12-04 (D-043) |
| 12 | `true`, `false` and `test`/`[` as slopsh builtins (owner decision 2026-12-04, D-029) | done 2026-12-04 |
| 13 | Missing POSIX shell features found by #7 (owner decision 2026-12-04, D-032): prefix assignments (`x=1 cmd`), the special builtins `set`, `shift`, `eval`, `exec`, `.`, `readonly`, `times`, `${...}` parameter operators, arithmetic `$((...))`, tilde expansion, and the utilities `read`, `command`, `umask`, `getopts` as builtins; every POSIX `set` option (D-033) | done (PRs #31–#36, D-034–D-039) |

Acceptance criteria (agreed with the owner 2026-12-03):

1. `make` builds `build/bin/slopsh`, a static x86_64 ELF that passes the ELF audit; two
   clean builds are byte-identical (`repro-check`).
2. Every Phase 1, 2 and 5 construct is documented in `docs/slopsh/README.md` and has at least
   one success test and one error-path test (syntax error, failed expansion or failed
   system call) in `make slopsh-test`, comparing stdout, stderr and exit status exactly.
   Exit statuses follow docs/slopsh/README.md (0 success, 1 runtime failure, 2 syntax/usage, 126,
   127, 128 + signal).
3. Phase 2 is complete: globbing (`*`, `?`, `[...]`, documented no-match behaviour),
   `$(...)` command substitution, `&&` and `||`, `if`/`while`/`for`/`case`, functions
   with positional parameters, `return` and `local`, subshells `( ... )`, `cd`,
   here-documents with quoted and unquoted delimiters, input whose quotes, escapes and
   compound commands span physical lines, `trap`, and job control. Job control is
   tested on a pseudo-terminal on the host: `&` and `jobs` list a background job, Ctrl-Z
   stops the foreground job, `bg` and `fg` resume it, and Ctrl-C ends the foreground
   job while the shell keeps running.
4. `docs/slopsh/README.md` contains a table of the POSIX shell (XCU chapter 2) behaviours
   slopsh follows, each row naming the test that checks it, and a list of deliberate
   deviations (such as no field splitting), each with its reason. Expected outputs are
   written in the tests, not taken from a host shell. slopsh claims no full POSIX
   conformance.
5. Phase 5 is complete and tested on a host pseudo-terminal: in-line editing (cursor
   movement, insertion and deletion mid-line), history recall with up/down and
   incremental reverse search, history kept in a file with mode 0600 and a documented
   size bound, completion of command names from `PATH` and of file paths, editing of an
   incomplete multiline command, highlighting and suggestions. Without a terminal, or
   with `TERM=dumb`, none of these emit escape sequences. A test runs the same scripts
   with and without the configuration file and gets byte-identical output and status.
6. slopsh also builds with `-fsanitize=undefined -fsanitize-trap=all`, that build passes
   the ELF audit and the host suite, and a bounded generated-input test feeds the lexer
   and parser at least 10,000 inputs with no crash, no sanitizer trap and no run longer
   than its timeout (TESTING.md, fuzz category).
7. `make run` boots QEMU to a slopsh prompt on the serial console. The scripted console
   test (`run-test-slopsh`) types a pipeline with a redirection, a glob, a function, a
   here-document, a background job with `jobs` and `fg`, a Ctrl-C that interrupts a
   foreground command while the shell keeps running, a history recall, and
   `slopctl poweroff`, which ends the VM cleanly with no `Kernel panic`. The self-test
   images still run through `make run-tests`.
8. `make slopsh-bench` reports startup, a 1,000-line script and a text pipeline, and each
   phase's implementation report in docs/slopsh/README.md records the results.
9. `make check` and `make run-tests` pass, and the evidence is recorded in STATUS.md.
10. (Added by the owner 2026-12-04, D-032.) Every feature of work item 13 is
    implemented, documented in `docs/slopsh/README.md` with success and error-path tests
    (criterion 2), moved from the deviation list into the POSIX table (criterion 4),
    and the QEMU self-test runs a script that uses `set --`, `shift`, `eval`, a
    prefix assignment, `${x:-default}` and `$((...))`.

## Stage 6 — System management  *(complete 2026-12-05, D-063; evidence in STATUS.md)*

A multi-user system with a persistent ext4 root, per-service users, a console login, one
configuration parser, a persistent journal and the Stage 3 service-management follow-ups.
The owner accepted the split, order and the password-login direction on 2026-12-04; the
setuid-`passwd` exception is recorded and reviewed in D-045.

Work items. `docs/STATUS.md` and PR titles refer to them as `Stage 6 #N`; a number names one
item and is never reused or renumbered. `#2a`/`#2b` and `#5a`/`#5b` are PR-sized parts of
one work item, not new item numbers. The letters run before the next number where a
dependency requires it: `#5a` (crypto primitives) must land before `#5b` (login).
D-046, the persistence evidence, lands with the stacked #1 PR (#44); this plan treats it
as the accepted route.

| # | Item | State |
|---|---|---|
| 1 | Persistence spike: prove that an ext4 root filesystem on a virtio disk boots and survives a restart with the host kernel, or record why persistence moves to Stage 10 (D-045, D-046) | done 2026-12-04 (D-046; `run-test-stage6-disk` boots the same ext4 image twice) |
| 2 | User and group database in sloplibc. **2a:** `getpwnam`/`getpwuid`/`getgrnam`/`getgrgid`/`getspnam`, bounded `/etc/passwd`, `/etc/group` and `/etc/shadow` parsers, path-taking test hooks. **2b:** `setuid`/`setgid`/`seteuid`/`setegid`/`setreuid`/`setregid`/`setresuid`/`setresgid`, `getgroups`/`setgroups`/`initgroups`, `ioctl`/`isatty`. Host and QEMU tests plus the generated userdb fuzz suite. slopsh's existing `~NAME` parser is explicitly not migrated here (Stage 7 cleanup) | done 2026-12-04 (2a, 2b and the #2c userdb fuzz suite) |
| 3 | `slopuser` tool: add, delete and modify users and groups, lock/unlock an account, and a root-only password-set subcommand; atomic file replacement, `fsync`/`fdatasync`, a lock (`flock` or `F_SETLK`), correct modes and error paths including lock contention, `ENOSPC`, read-only `/etc` and partial writes. The setuid `passwd` session tool is #5b | done 2026-12-05 (PR #52; host tests cover lock contention, an injected `ENOSPC`, a read-only `/etc` and rollback of partial writes. A real full disk and the QEMU system test remain with #5b/#9; D-051 records the rollback limits) |
| 4 | Per-service users: `user`/`group` unit keys; `setgroups`/`setgid`/`setuid` before `exec`; `HOME`/`USER`/`LOGNAME`/`SHELL` from the passwd entry; a missing user or a failed privilege drop fails the unit without ending PID 1; QEMU tests | done 2026-12-05 (D-050; 117-check host suite, `run-test-slopinit` identity checks, and the Stage 6 #9 alice service, evidence in STATUS.md) |
| 5 | Login and sessions. **5a (prerequisite):** first slopcrypto increment — SHA-256, HMAC, PBKDF2-HMAC-SHA256, `getrandom`, RFC/NIST vector tests and constant-time comparison. **5b:** `getty`/`login`/`passwd` on the console, locked accounts, environment, controlling terminal, logout, failed-login delay and journal record | 5a done 2026-12-04; 5b done 2026-12-05 (D-048; the ext4 root boots getty/login in #9; UBSan builds and independent setuid review remain criterion 8) |
| 6 | One shared `key = value` configuration parser in sloplibc, with `file:line` diagnostics; migrate slopinit's unit parser and use it for `/etc/slop/sloplog.conf`; fuzzing | done 2026-12-05: parser (`slopconfig.h`), slopinit and sloplogd migration, host/QEMU tests and `config-fuzz` (10,000 inputs, three builds) pass (D-049) |
| 7 | Persistent journal: disk-backed records with checksums, `fsync`, truncated-tail recovery, size rotation, root:root 0666 `/dev/log` with peer credentials (new `setsockopt`/`recvmsg` wrappers) and per-uid rate limiting, queries after a reboot, survival of a `sloplogd` restart | done 2026-12-05 (D-053; `sloplog-test` 47 checks, restart/recovery/rotation and the #9 boot-1 record after reboot) |
| 8 | Service-management follow-ups: readiness (`type = notify`, per-unit `NOTIFY_SOCKET`, `READY=1`, timeout), `slopctl reload` (re-read unit files, start new, stop removed, restart changed), a post-start required-unit failure policy and `enable --now`; socket activation, targets and cgroups stay out of scope | done 2026-12-05 (D-052; host and QEMU evidence in STATUS.md) |
| 9 | Integration and documentation: two users, login, a service running as a user, passwd-backed slopbox `id`/`whoami`, and a persistent log across two boots; update the docs and record every gate | done 2026-12-05 (D-054; 256 MiB ext4 root, 33-check two-boot suite, reproducible image, docs updated) |

Acceptance criteria (written per the owner's direction, 2026-12-04; D-045):

1. The real Stage 6 root image boots from ext4 on virtio with `/` writable (D-046), so
   `/etc` and `/var` are persistent. A user created in boot 1 logs in during boot 2, and a
   journal record written in boot 1 is returned by `sloplog` in boot 2. The #1 probe
   marker alone does not satisfy this criterion. If #1 cannot prove the disk path, Stage 6
   stops before #2/#7 and the owner decides between a project kernel and moving persistence
   (and the affected criteria) to Stage 10; Stage 6 is not declared complete on a volatile
   image.
2. `slopuser` creates, modifies and deletes users and groups, locks/unlocks accounts and
   changes a password as root. `/etc/passwd` and `/etc/group` are mode 0644, `/etc/shadow`
   is 0600, writes are atomic with `fsync`/`fdatasync`, and duplicate names, UIDs or GIDs,
   malformed lines and hostile input are rejected with a `file:line` diagnostic. The libc
   parsers fail closed with `EINVAL`; host tests inject a path under `build/` and never
   write the host's `/etc`. Tests cover lock contention, `ENOSPC`, a read-only `/etc` and
   partial writes. A generated fuzz suite feeds at least 10,000 database lines
   (2 s per case, 90 s overall) with no crash, trap or timeout.
3. Per-service users: a unit with `user = NAME` (and optional `group =`) runs with that
   UID/GID and supplementary groups; `HOME`, `USER`, `LOGNAME` and `SHELL` come from the
   passwd entry; a failed `setgroups`/`setgid`/`setuid`, or a missing user, fails the unit
   without crashing PID 1; the service cannot read a root-only file or regain root; the
   control socket and `/run/slop/log.sock` stay root-only.
4. `login` on `ttyS0` authenticates the correct password with PBKDF2-HMAC-SHA256 after the
   #5a vector suite passes, then starts slopsh with the user's UID/GID, `HOME`, `SHELL`,
   `USER`, `LOGNAME`, `PATH`, `TERM`, `PWD` and a controlling terminal. A wrong password,
   an unknown user and an account whose shadow password starts with `!` or `*` fail after
   a 2-second delay and a journal record written through the root-only
   `/run/slop/log.sock` with the fixed service name `login` before login drops
   privileges; `logout` returns to the login prompt.
   `passwd` is the only setuid-root binary (D-045): a user may change only their own
   password after the old one, root may change any password, and `/etc/shadow` stays 0600.
   Tests cover wrong old passwords, cross-user attempts, `setgroups`/`setgid`/`setuid`
   failure paths and unreadable/corrupt shadow files.
5. `sloplogd` writes checksummed records to `/var/log/slop/` with mode 0600 and `fsync`,
   survives its own restart, recovers from a truncated or corrupt tail, and rotates at
   `max_file_size` (default 1 MiB) keeping `keep_files` (default 4). `/dev/log` is a Unix
   datagram socket owned root:root, mode 0666, with `SO_PASSCRED`/`SCM_CREDENTIALS`: it
   records the kernel-supplied uid/gid and a sanitized self-declared ident, but never
   treats that ident as a managed service name. Managed service names come only from
   the root-only `/run/slop/log.sock` (PID 1 forwarding and the fixed `login` writer).
   `/dev/log` rejects records over 4 KiB and rate-limits
   per uid (default 100 records/s, burst 200). `sloplog` returns records written before a
   reboot, and a dead `sloplogd` never blocks PID 1. Disk-full drops, oversized datagrams,
   spoofed idents and rate-limited senders are counted and reported; tests cover each.
6. One documented parser is used by slopinit units and `/etc/slop/sloplog.conf`. Invalid
   input reports `file:line` and does not crash; the same parser is fuzzed with at least
   10,000 generated inputs (2 s per input, 90 s overall).
7. Readiness is implemented as `type = notify` units: PID 1 creates
   `/run/slop/notify/<name>.sock` mode 0600 owned by the service uid/gid, passes its path
   as `NOTIFY_SOCKET`, waits up to a 30-second `ready_timeout` for `READY=1`, and fails
   the unit on timeout. `slopctl reload [NAME]` re-reads the available/enabled unit
   files, starts new enabled units, stops disabled/removed units and restarts running
   units whose definition changed; unchanged units are untouched and the response lists
   the action per unit. `RELOAD [NAME]` is part of the control protocol; `NAME` restricts
   reconciliation to that unit and an unknown or disabled name is an error. A required unit
   that fails after starting stops its dependents in reverse order and marks them failed
   without ending PID 1; `enable --now` is implemented. Each behaviour has a QEMU test.
8. `make check`, `make run-tests` (including `run-test-stage6-disk` and a new
   `run-test-stage6-system`), `make analyze`, the ELF audit, `repro-check` (including the
   disk image), the UBSan trap builds of `libc-test`, `slopcrypto`, `slopinit`,
   `slopctl`, `slopbox`, `slopuser`, `passwd`, `login`, `slopsh` and `sloplogd`, the
   userdb/config/journal fuzz suites and `slopsh-fuzz` pass; the evidence and dates are
   recorded in `docs/STATUS.md`.
9. The integration image has two users and a service running as one of them. A user created
   in boot 1 logs in during boot 2, slopbox `id`/`whoami` resolve that user's name, the
   service's output is journaled and returned by `sloplog` after the reboot, and no root
   shell is reachable without credentials. The scenario runs as one scripted QEMU suite.

Status 2026-12-05: criteria 1–9 are met with the evidence in STATUS.md (D-046,
D-048–D-058). Criterion 8 now includes the UBSan trap builds of `libc-test`,
`slopcrypto`, `slopinit`, `slopctl`, `slopbox`, `slopuser`, `passwd`, `login`,
slopsh and `sloplogd` (D-056); they are audited, run by the host suites and exercised by
`run-test-slopinit-ubsan`, `run-test-login-ubsan` and `run-test-stage6-system-ubsan`.
(Correction 2026-12-06: until then `run-test-login-ubsan` booted the normal login
image; see D-056.)
The D-057 "independent review: POSITIVE" update is unattributed and does not count;
D-059 records an attributed partial review (one defect found and fixed). A full
independent review is a D-048 condition for calling `passwd` production-ready, not a
Stage 6 criterion. The owner declared Stage 6 complete on 2026-12-05 (D-063).

## Stage 7 — Stabilisation: bugs and known issues

**Deferred until after Stage 8** (owner, 2026-12-05, D-064). A bug that blocks Stage 8
work is still fixed in that work.

Added by the owner on 2026-12-04 (D-032). A stage for fixing, not for new features:
bugs and known issues collected in STATUS.md (*Known issues* and review findings),
in every component built so far, are fixed before packaging and networking build on
them.

Proposed acceptance criteria (written 2026-12-04; to be confirmed with the owner
before the stage starts, per the rule at the top of this file):

1. Every entry in STATUS.md *Known issues* at the start of the stage, and every
   bug recorded during it, is either fixed or kept with a DECISIONS.md entry saying
   why, which the owner accepts.
2. Every fixed bug has a regression test that failed before the fix and passes
   after it, run by `make check` or `make run-tests`.
3. No new features or commands, except what a fix needs; each such addition is
   recorded in DECISIONS.md.
4. `make analyze` has no open findings; the ELF audit, `repro-check`, the UBSan trap
   builds and the generated-input (fuzz) tests pass.
5. `make check` and `make run-tests` pass, and the evidence is recorded in STATUS.md.

## Stage 8 — SPAM (Slop PAckage Manager) and slopcrypto

Started before Stage 7 (D-064). Stage 8 implements the whole SPAM specification in
[docs/spam/README.md](https://github.com/Slopinux/spam/blob/main/docs/spam/README.md): the `spam` command, `.slpkg` packages, repositories, profiles,
multiple versions, the build system and transactions. `sloppkg` was its working name.
SPAM is the first Rust component and calls the C sloplibc and slopcrypto (D-065);
SHA-512 and Ed25519 are added to C slopcrypto (D-066). Packages are gzip-compressed;
trust comes from Ed25519 signatures, and repositories work over a local directory,
then HTTP, then HTTPS (D-064).

Work items, in planned order. `docs/STATUS.md` and PR titles refer to them as
`Stage 8 #N`; docs/spam/README.md maps each to the specification.

| # | Item | State |
|---|---|---|
| 1 | Rust in the build (D-065): `rustc` without Cargo, audit Rust rules, Clippy, `repro-check`, FFI crate, panic handler, allocator; a Rust test program in QEMU | done 2026-12-05 (`sloplibc/rust/`, `rust-test`) |
| 2 | slopcrypto: SHA-512, Ed25519 | done 2026-12-05 (D-066) |
| 3 | SPAM foundations: TOML subset, JSON, semantic versions and constraints | done 2026-12-05 (D-067, rules in docs/spam/README.md) |
| 4 | `.slpkg` format version 1: reader, writer, gzip, safe extraction | done 2026-12-06 (D-096; host/QEMU evidence in STATUS.md) |
| 5 | Phase 1 — core: CLI, local install/remove, database, installation reasons, file ownership and verification | done 2026-12-06 (D-097; user-profile/permission limits and host/QEMU evidence in STATUS.md) |
| 6 | Phase 2 — dependency resolver, virtual packages, conflicts, `deps`/`rdeps`/`graph`, `autoremove` | done 2026-12-06 (D-089; signed local candidates, one active version/default user profile; full host/QEMU evidence in STATUS.md) |
| 7 | Phase 3 — versioned store, aliases, version selection and pinning | implemented 2026-12-06 (D-090; several versions per name, per-generation alias trees (D-090 amendment 2026-12-06), `use`/`current`/`versions`/`pin`/`unpin`, `install NAME@SERIES` over installed and `--with` archives; local evidence in STATUS.md, full `make check`/`run-tests` on CI) |
| 8 | Phase 4 — user and system scopes, profiles | implemented 2026-12-06 (D-093; user scope with `~/.local/bin` links, system scope in `/var/lib/spam` on the login `PATH`, named profiles sharing one store per scope, `profile list/create/remove`, `--profile`; local evidence in STATUS.md, full `make check`/`run-tests` on CI) |
| 9 | Phase 5a — signed repositories on a local directory (root/targets/snapshot/timestamp metadata, key rotation, expiry, rollback protection) | part 1 implemented 2026-12-06 (D-091: metadata library); part 2 implemented 2026-12-07 (D-114: `repo add/list/remove/update`, `update`, `search`, `info`, `install NAME` from signed local repositories with dependencies, package cache; criterion 7's local-repository half and criterion 9 through the commands, local evidence in STATUS.md, full `make check`/`run-tests` on CI); part 3 implemented 2026-12-07 (D-116: `repo create/publish/sign/rotate-key`, `spam key generate`; criterion 7's local half and criterion 9 with repositories made by the real commands, local evidence in STATUS.md, full `make check`/`run-tests` on CI) |
| 10 | Phase 5b — HTTP repositories: downloads, mirrors, resume, parallel downloads (needs the sloplibc resolver and connect requested in PR #67) | part 1 implemented 2026-12-06 (D-092: the HTTP/1.1 download library, PR #111); part 2 implemented 2026-12-07 (D-118: `http://` repositories in `repo add`/`update`/`install`, `--mirror`, 5 parallel downloads, progress on a terminal; criterion 7's HTTP half in `run-test-spam-http`, criterion 9 over HTTP; local evidence in STATUS.md, full `make check`/`run-tests` on CI); `https://` repositories with #13 part 6 (D-120) |
| 11 | Phase 6 — build system: recipes, sources, patches, isolated builds, cache, binary packages, cross-compilation | merged: the build sandbox (D-112), source archives and patches (D-129), recipes with `spam build`/`spam package` and the build cache (D-133), build dependencies from repositories (D-139); not built: `install --build NAME`, `https://` recipe sources, seccomp in the sandbox, cross-compilation (`x86_64` only) |
| 12 | Phase 7 — transactions, history, rollback, lockfiles, project environments, export/import, remaining commands | merged: history, rollback and clean D-131; `outdated`/`upgrade` D-134; lockfiles and export/import D-135; configuration D-132; `doctor` and `env shell` D-136; completion and metapackages D-137; `cache clean` D-138; `cache clean` removes private cached builds (D-138) and `clean` keeps build-dependency store objects (D-139); named groups postponed (D-137) |
| 13 | HTTPS: original TLS 1.3 client with certificate validation | in progress: part 1, TLS primitives in slopcrypto, done 2026-12-06 (D-094); part 2, P-256 ECDH, ECDSA and RSA verification (D-110, PR #114); part 3, `sloptls/` X.509 parsing, chain validation and host names (D-115, stacked on #114); part 4, `sloptls/` TLS 1.3 record layer, key schedule and handshake against the RFC 8448 traces and `openssl s_server` (D-117, stacked on #123); part 5, `https://` in SPAM's download library (D-119, stacked on #125); part 6 implemented 2026-12-07 (D-120: `https://` repositories in the `spam repo` commands with `--ca FILE` stored per repository; criterion 11's system test `run-test-spam-https` and criterion 9 over HTTPS with results identical to local and `http://`; local evidence in STATUS.md, full `make check`/`run-tests` on CI) |
| 14 | An original Slopinux compiler, `slopcc`, so packages build from source on Slopinux (D-064, D-095, [docs/slopcc/README.md](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md)); sub-items 14a–14n below | in progress (14a: lexer and preprocessor; 14b: parser; 14c: semantic analysis; 14d: code generation for integer and pointer code; 14e: floating point; 14f: the rest of the ABI, builtins and `__asm__`; 14g: assembler; 14h: static linker and archiver; 14i: sloplibc built with slopcc's tools; 14j: every other C component built with slopcc's tools) |

Acceptance criteria (written 2026-12-05, confirmed by the owner 2026-12-05):

1. `make` builds `build/bin/spam`, a static binary that passes the ELF audit with the
   Rust rules of D-065; two clean builds are byte-identical; `make analyze` (including
   Clippy) has no findings; `check-env` accepts only the pinned `rustc`.
2. SHA-512 passes the FIPS 180-4 vectors and Ed25519 the RFC 8032 §7.1 vectors, and
   non-canonical signatures, non-canonical points and small-order keys are rejected,
   in the normal and UBSan trap builds.
3. Every parser of external input — TOML subset, JSON, version constraints, `.slpkg`,
   gzip/DEFLATE, repository metadata, HTTP responses, and later TLS records and X.509
   certificates — has a generated-input (fuzz) test of at least 10,000 cases in
   `make check` with no crash, panic or timeout, plus hand-made malformed inputs that
   each give a defined error.
4. The `.slpkg` version 1 format is documented in docs/spam/README.md. Safe extraction is tested:
   absolute paths, `..`, symlink escapes, hard links, device nodes, set-ID bits,
   duplicate and oversized entries are rejected; a package is verified before any file
   is written; changing any byte of a signed package makes installation fail with no
   change on disk.
5. Every command and flag in the specification (§3, §4, §5.2, §7–§11, §13–§15) is
   implemented with success, usage-error and failure tests. A part the owners decide
   to leave out or postpone has a DECISIONS.md entry they accepted.
6. The rules of the specification are tested directly: installation reasons and
   `autoremove` (§3), alias selection over several installed versions (§5.1),
   independent profiles (§4), and file ownership: removing a package never removes
   another package's or the user's files (§13, §18).
7. In QEMU, as an ordinary user with no root, `spam` installs from a signed local
   repository and from an HTTP repository served by the test host (no internet), runs
   the installed program, keeps two versions side by side, switches between them and
   removes them; nothing outside that user's directories changes. As root, `--system`
   installs for every user; as a user, `--system` is refused.
8. A failure injected at every step of a transaction, and a process kill between
   steps, leaves the previous profile usable and the database consistent; `rollback`
   restores the previous state.
9. Repository security is tested: a tampered package, tampered or expired metadata, an
   older snapshot (rollback), an unknown or revoked key and a key rotation each give
   the defined result.
10. `spam build` builds a test recipe in isolation: the build script cannot write
    outside its build directory, reach the network or gain root, and two builds of
    the recipe give byte-identical packages.
11. HTTPS: the TLS 1.3 client passes the RFC 8448 example handshakes and the official
    vectors of each primitive it uses, connects to a test server on the host with a
    test certificate authority, and rejects a wrong host name, an expired or
    untrusted certificate and a downgrade.
12. The compiler is original Slopinux code (D-064). Its criteria follow the owner's
    decisions and answers of 2026-12-06 and 2026-12-07 (D-095, [docs/slopcc/README.md](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md)
    §1), which are **owner-approved**, including the wording the agents added to make
    each criterion testable (approved as proposed on 2026-12-07, D-095 items 24-29).
    1. *Originality and build.* `slopcc` (preprocessor, compiler and driver), `slopas`
       (assembler), `slopld` (static linker) and the archiver (its own command,
       `sloparc`) are original C17 code in `slopcc/` without GCC
       extensions; built by the Makefile like every C component they pass the ELF
       audit, `make analyze` and `repro-check`. Every parser of external input in them
       (preprocessor, C parser, assembler, linker/archive reader) has a generated-input
       test of at least 10,000 cases in `make check` with no crash, UBSan trap or
       timeout, and malformed input gives a `FILE:LINE` diagnostic and a non-zero exit.
       Every diagnostic about the input is one line
       `FILE:LINE: error: MESSAGE` with the presumed location; the only diagnostics
       without one are usage errors, an input file that cannot be opened or read, a
       failure before any file is open, the "too many errors" line after the 20th
       located error, and the memory-limit message. The format is checked by the exact `.err` files of each
       sub-item's case suite and by its generated-input test, which checks every
       diagnostic of every input and, for a sample, the real binary's output and status.
    2. *Preprocessor.* `slopcc -E` output is token-identical to `gcc -E` for every C
       source that an audited binary compiles — every component and every C test
       program (owner) — with the options of that real compile command (`make
       slopcc-diff`, which takes the runs from `make -n` of the build); any file that
       cannot match is listed with its reason in docs/slopcc/README.md and accepted by the owner.
       Every directive and every macro rule of C17 6.10, including the standard's
       examples, has a case with exact expected output (`make slopcc-test`); the table
       in docs/slopcc/README.md §6 maps each paragraph of 6.10 to its cases.
    3. *Language and ABI.* Every C source of every component is accepted, including the
       GCC constructs they use — `__attribute__`, the `__builtin_*` functions,
       `__int128` and the subset of `__asm__` the sources need — with no source
       rewritten to avoid them (owner); struct layouts equal GCC's; a run-test corpus and
       an ABI matrix (every argument class, variadic calls, structures by value) give
       the same results as GCC in calls in both directions.
    4. *Building Slopinux.* sloplibc's C library `libsloplibc.a` and `start.o` (its four
       `.S` files assembled by `slopas` as they are; sloplibc's Rust crate
       `sloplibc/rust/` stays with rustc — owner), slopbox, slopsh, slopinit, sloplog,
       slopcrypto, slopuser, slopnet, slophello and the C test programs, built with
       slopcc, `slopas`, `slopld` and the archiver alone, pass their suites (`libc-test`
       normal and debug-allocator builds, `slopbox-test`, `slopsh-test` and every other
       component suite) on the host and the QEMU suites that boot them. The UBSan trap
       builds are built with slopcc's own trap-on-undefined-behaviour instrumentation
       and pass their suites too (owner). "Alone" is shown by running these
       builds with a `PATH` that contains only the slop tools and the non-compiler build
       tools (in the test VM or a Slopinux image), so that any call of `gcc`, `cc`,
       `cpp`, `as`, `ld` or `ar` fails, and by checking the recorded compile and link
       commands.
    5. *Self-hosting.* slopcc built by GCC (stage 1) builds slopcc (stage 2), which
       builds slopcc (stage 3); stages 2 and 3 are byte-identical and stage 2 passes
       every slopcc test. Each stage is linked against the
       `libsloplibc.a` and `start.o` compiled by the stage before it (stage 2 against
       stage 1's, stage 3 against stage 2's), and those two archives are byte-identical
       too.
    6. *Basic optimisation (owner).* With optimisation on, slopcc performs constant
       folding and propagation, dead-code elimination and register allocation, each
       with tests showing the transformation; and the self-compiled slopcc (stage 2)
       is at least 2x faster and at least 25% smaller than the same compiler built
       with optimisation off. Measured on the workload "compile every C
       source of `libsloplibc.a` to objects": speed as the executed user-space
       instruction count, counted with QEMU's instruction-counting plugin
       (deterministic, so one run each), size as the `.text` size of the `slopcc`
       binary.
    7. *Delivery.* A `slopcc` SPAM package (`slopcc`, `slopas`, `slopld`, the archiver,
       sloplibc's headers, `libsloplibc.a`, `start.o`) is built by `spam build`; a test
       recipe that declares it as a build dependency builds a C program in QEMU and the
       program runs. slopcc is not in the base image.
13. `make check` and `make run-tests` pass, including every earlier suite, and the
    evidence is recorded in STATUS.md.

### Work item 14 — slopcc sub-items (order and tests approved by the owner, 2026-12-07)

One pull request each, in this order; [docs/slopcc/README.md](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md) §2 gives each one's
acceptance test in full. The scope comes from the owner's answers (D-095).

| # | Sub-item | Acceptance test (summary) | State |
|---|---|---|---|
| 14a | Criteria and plan; component; lexer and preprocessor | `slopcc-test` (every C17 6.10 rule), `slopcc-diff` (token-identical to `gcc -E` with the build's options), `slopcc-fuzz` (12,000 inputs) | merged (PR #108) |
| 14b | Parser and syntax tree, with the GCC syntax the sources use | all sources of all components parse; exact syntax-tree dumps; ≥ 10,000 generated inputs | merged (PR #112) |
| 14c | Semantic analysis, types, struct layout | `-fsyntax-only` on all sources; layouts equal GCC's; constraint cases | merged (PR #122) |
| 14d | Code generation, integer and pointer code | run-test corpus equal to GCC builds; calls both ways | merged (PR #185) |
| 14e | Floating point including `long double` | corpus with floating point; libc-test float/math/printf parts | merged (PR #188); the libc-test part runs in 14f (`slopcc-libc-math`) |
| 14f | Variadics, structs by value, rest of the ABI, `__int128`, builtins, `__asm__` subset | ABI matrix against GCC; each builtin and `__asm__` use in a run test | merged (PR #211); both tests pass, and so does 14e's libc-test part in CI (it fails under Rosetta, as GCC's build does) |
| 14g | Assembler `slopas` (ELF64 objects), sloplibc's `.S` files as they are | same sections, symbols, relocations as GNU `as`; ≥ 10,000 inputs | merged (PR #187) |
| 14h | Static linker `slopld` and the archiver `sloparc` | ELF audit passes; programs run; ≥ 10,000 inputs | merged (PR #186) |
| 14i | `libsloplibc.a` built by slopcc's tools | libc-test passes (host, QEMU) | merged (PR #212, D-145): CI on `c71a9d34` passed all three jobs, `libc-test: PASS (slopcc, slopcc-debug)` on the host and the QEMU boots of both slopcc builds among them, with `slopcc-libc-compare` and `slopcc-libc-repro`; the maintainer's review of that head made the check and the comparison stricter; sloplibc's thread library is built and compared since 2026-12-19, and `slopcc -c` runs `slopas` (D-145 choice 2) |
| 14j | Every other C component and the components' C test programs built by slopcc's tools (GCC alone builds `malloc-debug`, `malloc-test`, `sandbox-probe`, the C parts of the Rust tests and the four tools, D-149 choice 15) | every component suite and the QEMU suites | merged (PR #217, D-149): the QEMU suites in `make run-tests`, the component suites in the CI job `make slopcc-components-test`, without three slopsh tests with a 1 MiB stack, which 14l runs on its `-O1` build (owners' decisions, 2026-12-19) |
| 14k | Trap-on-undefined-behaviour instrumentation | a case per check (a missing return value is not one: the owners' decision of 2026-12-19, D-150); every UBSan suite with slopcc-built UBSan binaries | implemented, not accepted: on the slopcc build's UBSan programs slopsh's three small-stack tests are left out (14l runs them at `-O1`); the UBSan host suites run in the CI job of 14j, with time limits measured for this build (in review, branch `stage8-14k-slopcc-ubsan`, PR #218 against `main`; D-150) |
| 14l | Basic optimisation | criterion 12.6 | done on its branch (in review, `stage8-14l-slopcc-opt`, PR #221, on 14k; D-151): 2.990× fewer instructions on the workload, `.text` 63.9% smaller; both thresholds met; atomic and thread-local objects kept as they are; slopsh's suites run whole on the `-O1` build in CI (owners' decision, 2026-12-19) |
| 14m | Self-hosting | stage 2 = stage 3 byte for byte | implemented, not yet accepted (branch `stage8-14m-slopcc-selfhost`, on 14l; D-152): stage 2 = stage 3 byte for byte at `-O0` and `-O1` (317 files each, the four tools, `start.o` and `libsloplibc.a` included; ELF audit passes); stage 2's build of every component equals stage 1's; the stage-2 suites run in the CI jobs `make slopcc-stage2-suites` and `make slopcc-stage2-opt-suites` (owners' decision, 2026-12-19; two jobs: D-152 choice 12) and passed there on `65354e8f` (run 50599417993) |
| 14n | SPAM package | `spam build` recipe with slopcc as build dependency, in QEMU (needs item 11) | implemented, not yet accepted (branch `stage8-14n-slopcc-package`, on 14m; D-219): in QEMU `spam build` builds `slopcc` from source with the starting package `slopcc-bootstrap` (stage 2), byte-identical to stage 2, and a second recipe builds `slophello` with it, byte-identical to the slopcc build's, installed and run (`make run-test-slopcc-package`, in `make run-tests`); a key holder has still to publish the packages in the live test repository (owners' decision 326.b) |

## Stage 9 — Networking

slopnet: interfaces, addresses, routes via netlink, DNS resolver, diagnostics.

On 2026-12-04 the owner asked to start this stage before Stages 6–8 are done. Nothing
in it depends on users, packages or crypto. Changing the network needs root; name
lookup and TCP connections are a sloplibc API that works for any user, because Stage 8's
`spam` needs it (item 9, D-074).

Acceptance criteria (agreed with the owner 2026-12-04, who added DHCP; D-068). Scope:
IPv4 and IPv6 addresses and routes, a static configuration or an IPv4 address from
DHCP; no IPv6 autoconfiguration beyond what the kernel does itself, no firewall, no
network-listening service in the default image, no TLS.

Work items. `docs/STATUS.md` and PR titles refer to them as `Stage 9 #N`.

| # | Item | State |
|---|---|---|
| 1 | sloplibc: IPv4/IPv6/netlink socket families and address structs, `sendto` `recvfrom` `sendmsg` `recvmsg` `setsockopt` `getsockopt` `getsockname`, byte-order helpers, `inet_pton` `inet_ntop` | done 2026-12-05 (also `getpeername`, `if_nametoindex`, `if_indextoname`, `getrandom`, `finit_module`) |
| 2 | Netlink (rtnetlink) message builder and bounds-checked reply parser | done 2026-12-05 (D-069) |
| 3 | `slopnet link`, `addr`, `route`: list, set up/down, add/delete IPv4 and IPv6 addresses and routes | done 2026-12-05 |
| 4 | Resolver: `/etc/hosts`, `/etc/resolv.conf`, A/AAAA queries over UDP with retry, TCP when truncated; `slopnet lookup` | done 2026-12-05 (D-073) |
| 5 | Diagnostics: `slopnet ping` (ICMP echo, IPv4 and IPv6) and `slopnet check` (one-line summary of links, addresses, default route and nameservers) | done 2026-12-05 (also `slopnet connect` for the TCP check) |
| 6 | Boot configuration: a `network` oneshot unit applies `/etc/slop/slopnet/IFACE.conf` (static addresses, gateways, nameservers, or `dhcp`; first written as `/etc/slopnet.conf`, D-072) | done 2026-12-05 (`slopnet up`) |
| 8 | DHCPv4 client: `slopnet dhcp IFACE` obtains a lease (RFC 2131/2132), applies address, default route and nameservers, renews, rebinds and removes the address when the lease ends | done 2026-12-05 (D-073) |
| 7 | QEMU network test image and suite | done 2026-12-05 (virtio card from the kernel's modules, D-071; static and DHCP images) |
| 9 | For Stage 8 (review of PR #67): the resolver and a TCP connect with a time limit as a re-entrant sloplibc API (`slopresolv.h`) used by `slopnet`; resolv.conf and hosts safe to read as an ordinary user; lookups and TCP also tested as a non-root account in QEMU; one `getrandom`; `slopnet up` on the shared configuration parser | done 2026-12-05 (D-074) |

Acceptance criteria:

1. `make` builds `build/bin/slopnet`, a static binary that passes the ELF audit; two
   clean builds are byte-identical.
2. Every new sloplibc function has success and error-path tests on the host and in
   QEMU (`inet_pton`/`inet_ntop` against every RFC 4291 §2.2 text form and malformed
   inputs).
3. The netlink reply parser, the DNS message parser and the DHCP message parser each
   reject truncated, oversized,
   wrongly aligned and self-referencing input: a generated-input (fuzz) test of at least
   10,000 cases per parser runs in `make check` with no crash, UBSan trap or timeout,
   and a set of hand-made malformed replies each gives a defined error.
4. The resolver is tested on the host against a scripted DNS server on loopback:
   answers, CNAME chains, NXDOMAIN, SERVFAIL, wrong ID or source (ignored),
   compression loops, timeouts with retry to the next nameserver, and a truncated
   UDP reply completed over TCP; `/etc/hosts` entries win over DNS.
5. Every `slopnet` subcommand has success, usage-error (exit 2) and failure (exit 1)
   tests; output formats are documented.
6. In QEMU with a virtio network card on QEMU user networking, the `network` unit
   brings up `lo` and the card from `/etc/slop/slopnet/` (D-072); the suite then checks the
   address and default route through `slopnet addr`/`route`, pings the gateway,
   opens a TCP connection to a server the test runs on the host, resolves a name
   through a test DNS server and through `/etc/hosts`, deletes and re-adds a route,
   and powers off with no kernel panic. No test needs internet access.
7. The DHCP client's lease logic is tested on the host with a simulated clock and
   server: offer selection, ACK, NAK (restart), no answer (retry with backoff), renewal
   at T1, rebinding at T2 and expiry removing the address. In QEMU a second boot
   configures the card with `dhcp` from QEMU's built-in DHCP server and passes the
   gateway, TCP and DNS checks of criterion 6.
8. `make check` and `make run-tests` pass, including every earlier suite; the
   evidence is recorded in STATUS.md.

## Display workstream (owner request 2026-12-10; D-123–D-128)

This is not a numbered stage and does not change the order of Stages 7–11. It starts
with text and grows into framebuffer graphics.

Phase T (text, **implemented 2026-12-10**):

1. `slopinit` accepts `tty = ttyN|ttySN` on `console = interactive` units.
2. `make run-vga` boots a dedicated `vga-initramfs` (logger plus slopsh on an explicit
   `tty1`, no network) and shows the kernel's VGA text console in a QEMU GTK/SDL
   window; the serial console keeps the kernel log. An empty display is rejected;
   `none` is accepted only for the headless `run-test-vga-shell`.
3. `make run-vga-login` runs one getty on `ttyS0` and one on `tty1`.
4. `make run-test-vga` proves the VGA prompt, a real login on `tty1`, a command's output
   in `/dev/vcs1`, a screenshot and a clean poweroff without a window;
   `make run-test-vga-shell` proves the `run-vga` shell stays on `tty1` after a VT
   switch and a restart.
5. Acceptance evidence is in STATUS.md; `0xB8000` is not written from userspace.

Phase G (framebuffer graphics; **G0/G1a, G2a and G3 implemented 2026-12-10**):

1. **G0 spike (done):** `gfx-initramfs` stages QEMU's `bochs` DRM module with the D-071
   machinery, loads it and exposes `/dev/fb0` and `/dev/dri/card0`. A QMP `screendump`
   of a red fill is checked by `run-test-gfx`.
2. **G1 foundation (done as G1a):** `sloplibc` `mmap`/`munmap` and `ioctl_int` for the
   VT requests (D-125); `slopgfx` with 32 bpp XRGB packing, `info`, `clear`, `demo`,
   fills and clipped rectangles, and `KD_GRAPHICS`/`KD_TEXT` on the active VT (D-126).
3. **G2 images and drawing (G2a done, D-127):** bounded P6 PPM parsing, centered RGB
   blits, Bresenham lines, a 10,000-input host corpus and a QMP fixture screenshot.
   **G2b (D-204)** adds aspect-preserving fit and integer zoom.
   **G2c (D-205)** adds Windows BMP and explicit image alpha over a solid
   colour. **G2d (D-206)** adds a keyboard viewer with zoom and panning.
   **G2e (D-207)** adds non-interlaced 8-bit PNG with bounded DEFLATE.

   **Owner sequence (2026-12-19):** follow PNG with shared SlopUI controls,
   clipboard and text editing, SlopFiles and SlopPad, desktop visual updates,
   then graphical login and settings. Give controls stable IDs and semantic
   script actions from the start. Verify the same behaviour from pointer,
   keyboard and granted slopsh scripts, including permission failures.
4. **G3 text (done, D-128):** an original 5x7 bitmap font with 6x8 cells,
   `slopgfx text [--] TEXT [--color RRGGBB] [--scale N] [--hold N]`, centered
   white-on-black text, host tests and a QMP glyph-pixel screenshot. A framebuffer
   terminal is optional and later.
5. **G4 onwards:** owner requested input, composition, a simple WM, automation
   and compatibility on 2026-12-16. See D-173 and the milestones below.

Rules: the kernel provides drivers and framebuffer memory, not drawing. No third-party
graphics library, no copied fonts, no direct VGA register or `0xB8000` access. Every
phase has host and QEMU tests, an ELF audit and a decision entry.

### Display session design (D-173)

**First user story:** open two instances of a small counter, drag one over the
other, increment the obscured one from slopsh without stealing focus, close the
front window and see the updated value. Kill either client: the other still
responds. Exit the session to a usable text console. This is the first desktop
acceptance test, not a claim about today's `run-gfx`.

**Boundaries.** A small device supervisor owns VT restoration and the active
seat (one keyboard/pointer group and output initially). Pass only the required
device handles to the session, drop privileges before parsing clients. Revoke
input/output on VT loss; never leave an input reader watching a login prompt.
Keep the compositor, event routing and default WM in one event loop initially.
The WM chooses placement, stacking and focus from events; it never draws into
client buffers. Replace policy through this internal interface before considering
a privileged external WM protocol. Applications draw locally with a small client
library. Standard controls publish semantics automatically; custom canvases can
publish actions without adopting a toolkit.

#### Proposed native v1 contract (not frozen)

- Local `AF_UNIX` `SOCK_SEQPACKET`, private session directory, peer credentials
  and a session-issued connection. Do not equate a claimed application name or
  a shared uid with authority. Prototype socket/descriptor support in sloplibc
  first. No pointers, native C layouts or synchronous calls on the frame path.
- One little-endian packet per message: `bytes:u32` (including header, 16–65536),
  `opcode:u16`, `flags:u16` (zero in v1), `object:u32`, `serial:u32`. Object 0
  is the connection; other IDs are connection-local, nonzero and never reused.
  `HELLO(min,max,features)` → `WELCOME(version,features,limits)` or disconnect.
  Correlate replies by serial; input serials are separately issued by the server.
  Reject truncation, unexpected descriptors, illegal state transitions, stale
  IDs and arithmetic overflow before mutating state. Close received handles on
  every error. Disconnect only the offender on malformed messages.
- `CREATE(top_level)` → `CONFIGURE(token,w,h,scale)`; `ATTACH(buffer)`,
  `DAMAGE(local_rect)*`, optional `CONTROLS(revision,delta)` stage state.
  `COMMIT(token,frame)` validates and latches all or none. First map and resize
  require the latest configure token and full damage. Keep the old image until
  a matching commit; stale sizes get a retry, never a blocking resize. `DESTROY`
  or disconnect drops the subtree, captures and grants, exposing old bounds.
- Start with two server-sized shared XRGB8888 buffers per surface, fixed extent
  (verify shrink/grow seals before mapping), read-only compositor view. Validate
  dimensions, stride, byte range and budget independently of the client. Never
  read control data from mutable pixels. Producer must not write submitted pixels
  until `RELEASE(buffer)`; a malicious producer can corrupt its own picture.
  Keep the visible buffer until replaced or unmapped. Latest complete pending
  frame wins; release superseded frames with `DISCARDED` and accumulate their
  damage. `FRAME_READY` paces work; `PRESENTED` requires actual display feedback,
  not just a copy to fbdev. Hidden clients retain state but need no animation tick.
- Initial limits to measure: 32 windows/session, 8/client, 64 MiB buffers/client,
  256 MiB/session, 64 damage rectangles/commit, 1024 controls/window and 256 KiB
  queued output/client. Bound work per dispatch, coalesce motion between button
  transitions, disconnect persistently stalled peers rather than blocking input.
  Never silently drop key/button releases. Validate with two clients including
  a non-reader and a client that dies with a staged commit.

#### Frames and input

Use the existing fbdev image for correctness first. Sleep on input, IPC and the
next actual deadline. Batch changes once per frame. Damage both old and new
footprints (including cursor); skip fully covered layers. Render into retained
RAM and copy only changed spans to fbdev. Avoid reading from display memory.
Measure before choosing merged rectangles vs tiles. At 1280×800 a full XRGB
copy at 60 Hz alone writes 245.76 MB/s. Idle target: zero repaints and no timer
wakeups. Moving a small cursor must not trigger full-screen redraws.

For tear-free presentation probe DRM/KMS page flips and completion events on
the QEMU driver. Track damage since each scanout buffer was last displayed or
redraw it fully on unknown age. Never overwrite an in-flight buffer. Fall back
explicitly to unsynchronised fbdev; do not promise vsync there. Defer alpha,
GPU rendering and direct scanout until the opaque CPU path is measured.
Benchmark a reproducible 10-second drag over eight overlapping windows plus
idle and a stalled client, recording driver, KVM/TCG, CPU, pixels copied, missed
refreshes, p50/p95/p99 compose and input-to-flip times. Initial KVM goal at
1280×800/60 Hz: p95 compose under 8 ms, p95 input-to-flip under two refreshes.
Report input-to-copy separately on fbdev. Timing is not a shared-CI pass gate.

Route evdev events at report boundaries; recover from lost reports by resyncing
or cancelling held state. Hit-test front to back. Press raises and focuses;
capture drag until release even outside the window. Cancel on disconnect or VT
switch. Reserve session shortcuts and decorations to the WM: title drag,
edge resize, Alt-Tab, maximise/restore, close request and session exit. Separate
physical keys from text input. Keep the pointer responsive if an app hangs.

#### Automation by intent

slopsh commands in the graphics image, inside an authorised script session
with one selected Counter (D-181; [launch examples](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/README.md#script-a-counter)):

```sh
slopui wait counter/main/increment --enabled --timeout-ms 2000
slopui press counter/main/increment
slopui wait counter/main/value --equals 1 --timeout-ms 2000
```

`inspect` lists permitted roles, stable IDs, states and actions. Names are for
people; never select by translated label or screen location by default. Bind
the script to a specific instance and window lifetime. Reject ambiguous matches.
Each action carries the expected control generation and a request ID. Recheck
existence, enabled state and grant at dispatch and in the client. The toolkit
invokes the same handler as a physical press, returning `done`, `disabled`,
`stale`, `denied` or `unsupported`. A timeout after dispatch means outcome
unknown: no automatic repeat. Subscribe and snapshot atomically for `wait`;
avoid polling and fixed sleeps. CLI exits nonzero on errors.

Give scripts a revocable, expiring handle scoped to target, controls and verbs
via a trusted session chooser, never a transferable secret in argv. Separate
read, invoke, edit and window-management permissions. No password values,
login, lock screen or permission dialogs. Revoke on lock, exit or target restart.
For opaque legacy canvases, separately consented window-local input is a later
fallback, visibly indicated and cancelled on geometry/focus change. Never derive
global keyboard injection from permission to press one button.

#### Compatibility ladder

1. Provide a small software surface/event API, then a source adapter for
   framebuffer-style programs. Port a real sample and compare pixels and input.
   No direct `/dev/fb0` access for clients. slopsh now runs in a native
   terminal through a PTY (D-186).
2. Prototype an isolated, original Wayland wire adapter for `wl_shm`, `xdg-shell`,
   seat and frame callbacks. Test a simple external client in a separate Linux
   test environment. Translate lifecycle and buffers, advertise only implemented
   globals. No toolkit or Wayland library in the Slopinux image.
3. For X11 begin with a per-application bridge for a documented subset (setup,
   window/map, software image upload, expose, input and close). Isolate each
   client's object space. Add extensions only against named app requirements.
   Test malformed input and a bridge crash without losing the native session.
4. For unmodified Linux apps needing glibc, toolkit libraries or GPU stacks,
   prefer running them on a separate Linux host/VM. A companion there can send
   per-window damage and receive scoped input; never forward native shared-memory
   handles over a network. Prototype through a local test channel first. Remote
   transport requires a separate threat review, authentication and explicit
   approval. A display protocol alone provides neither binary compatibility
   nor a semantic control tree; document those gaps per application.

#### Delivery gates

| Step | Evidence before moving on |
|---|---|
| G4a scene experiment (done) | Host reference pixels for clipping, stacking, movement, close, idle and damage overflow (`slopgfx/scene.c`) |
| G4b seat and recovery (done, D-174) | QMP keyboard and mouse move a cursor and drag two test windows; exit, VT switch and killed renderer restore text/input; serial rescue remains usable |
| G5a private clients (done, D-175) | Two counter processes, fixed sealed slots, malformed packet cases, focus, shortcuts, stalled client, disconnect, ELF audit and QMP screenshots |
| G5b session and WM (done, D-176–D-179) | Client damage, bounded close, corner resize/configure tokens, maximise/restore, deterministic lifecycle fuzzing, paired client buffers and private launch contract (one or two instances of Counter or Palette) |
| WM1–WM3 (D-199) | [Dynamic windows, taskbar and launcher](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/README.md#managing-windows): up to six live instances, minimise and restore, keyboard and pointer menu, launch from an empty desktop |
| Terminal (D-201) | UTF-8 output with Polish glyphs and bounded reflow of screen and history |
| Terminal (D-202) | Latin-1, arrows, joined box drawing and block graphics |
| Terminal (D-203) | One-cell display of 67 decomposed Latin letter/mark pairs |
| G6 controls (Counter and Text Fields, D-180, D-181, D-208–D-211) | Scoped `slopui` inspect, wait, press, click, get and set; keyboard traversal, two single-line editors and a desktop clipboard between Text Fields windows. Wider toolkit and interactive grant chooser are future work |
| SlopFiles (D-212) | Read-only directory browser with named SlopUI path, selection and toolbar controls. File contents and mutations are outside this increment. |
| SlopPad (D-213) | Multiline notes, active-line automation, desktop clipboard and UTF-8 save copies in guest `/tmp`. No file loading yet. |
| Desktop appearance (D-218, D-215) | Seven app icons, adaptive task labels and a retained alpine landscape. |
| Graphical login (D-216, D-217) | Opt-in keyboard login to a desktop session in the dedicated QEMU image. Uses local account policy and starts an unprivileged terminal. |
| G7 presentation (on bochs-drm, D-182, D-183) | [Frame measurements](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/README.md#frame-benchmark), opt-in KMS flips, explicit fbdev fallback and alternating-buffer damage tests. Open: measure idle repaints, timer wakeups and stalled clients in the real event loop |
| G8 compatibility (prototype gates met) | [Client matrix](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/README.md#application-compatibility). G8a Bars source port (D-184), G8b/c isolated Wayland and X11 host labs, G8d local damage and scoped input (D-185). No guest wire service or remote transport |

## Rust host workstream (owner request 2026-12-14)

Target a native x86_64 Rust port using sloplibc. Measure progress with programs
running in QEMU, rather than counting glibc symbols. Build on the development
host first; producing Slopinux binaries and running the compiler on Slopinux
are separate milestones.

1. **Allocator (D-153):** share `posix_memalign` and `free` between C and Rust.
   Gate: odd sizes, invalid and exhausted allocations, debug guards, over-aligned
   `Box` and growing `Vec` on the existing `no_std` path.
2. **Target contract and virtual memory:** select a Rust release for the port;
   inventory its `std` platform calls, type layouts and link requirements against
   Slopinux headers. [Static bridge contract](ARCHITECTURE.md#rust-host-workstream-initial-x86_64-contract):
   Rust 1.96 reference, C/Rust layout comparison in `rust-test`. Memory subset
   tested 2026-12-14: `mprotect`, page size from
   auxv and Rust FFI, including a guarded mapping in a child and bad inputs.
   Verify the upstream `std` call sites during item 5.
3. **Thread runtime (R3 gate passed 2026-12-15 on `sloplibc-r3-complete`):**
   initial-thread static ELF TLS tested 2026-12-14 (D-154).
   C/Rust `errno` migrated to TLS (D-155, tested with two successive contexts).
   Guarded worker start/join and concurrent TLS isolation tested with C and
   Rust callbacks (D-156). Private futex locks and shared heap tested with
   concurrent C and Rust allocations (D-157). Thread-specific keys and worker
   destructors tested from C and Rust (D-158). Tokenizer and calendar results
   are thread-local; zone conversions share a lock (D-159). Environment calls
   are synchronized with retained lookup results (D-160). Account lookups and
   diagnostics are per-thread (D-161). Stdio locks each stream and protects
   the open list (D-162). Serialized exit handlers, static TLS destructors
   (D-163) and public pthread lifecycle (D-164) tested from C and Rust FFI.
   Gate passed in QEMU: concurrent allocations, isolated errors/TLS, teardown,
   join contention, detached workers and repeated C/Rust thread lifecycles.
4. **Unix interfaces (R4 gate passed 2026-12-15, D-165/166):** signal
   handlers and alternate stacks, vectored and positional I/O, fork/execvp,
   realpath and getaddrinfo. Host and KVM tests cover EINTR, restart, short
   reads/writes and child status. See ARCHITECTURE for the selected subset.
5. **Rust `std` (R5 opt-in core gate passed 2026-12-15, D-168):** built the
   separate `x86_64-unknown-slopinux` sysroot from official rust-src 1.100.1
   with `rust-port/` adapters and strict link-input audit. Dedicated QEMU guest
   booted `println!`, threads, TLS destructors, `std::io::pipe`, files,
   `Command`, stdio and TCP/UDP loopback. Still before distribution: assemble
   and sign the SPAM package and run its package audit/removal acceptance gate.
6. **Native compiler (R6 opt-in gate passed 2026-12-15, D-169):** built the
   static-Cranelift native `rustc` 1.100.1 with the built-in
   `x86_64-unknown-slopinux` target and the original `rust-port/rust-slopld.rs`
    static linker from the checked source archive (outputs under
    `build/rust-native-toolchain/` since D-227); packaged
   it as the opt-in `rust` SPAM package with compressed target metadata,
   native self-contained objects and a distinct package audit. The clean QEMU
   guest installs and verifies the signed package as an ordinary user, compiles,
   links and runs a `std` Rust program with the packaged `rustc`/`rust-slopld`,
   removes the package and rechecks the base. The acceptance package uses a
   deterministic test key and is not a distributed release. Proc macros, Cargo,
   self-hosting, guest inline assembly (no packaged assembler) and a production
   signing/licence release process remain later gates.

## Stage 10 — Complete distribution

1. QEMU x86-64 UEFI (D-228): `make image`, first-boot accounts and `make run-test-stage10`; `make iso`,
   the text installer from packages (D-284), and `make run-test-medium` (implemented). See the
   [VM installation guide](../README.md#stage-10-install-in-a-disposable-uefi-vm).
2. [Slopinux Live](../README.md#stage-10-slopinux-live) (D-229): hybrid
   UEFI ISO, RAM-only text and graphical sessions selected in SlopBoot
   (D-231), optical and USB tests under OVMF.
3. SlopBoot (D-230): build the pinned standalone EFI loader for all three
   media and test its normal and verbose startup in OVMF.
4. Before a stable release: review the shipped kernel and bootloader inputs
   and redistribution terms, run the release gates, publish versioned media,
   checksums and release notes with owner approval. Real x86_64 hardware
   remains a long-term goal.

The images are built from SPAM packages ([DECENTRALIZATION.md](DECENTRALIZATION.md)). The first installer and Live
ISO are on the [website](https://slopinux.github.io/download/) since 2026-12-31. They are not a stable release.

## Stage 11 — Structured slopsh

Moved out of Stage 5 by the owner on 2026-12-03 (D-026, where it is called Stage 10;
renumbered by D-032). The phase numbers are kept so docs/slopsh/README.md references stay valid.
Acceptance criteria are written with the owner before this stage starts. It may be
started before Stage 10 if the owner decides so.

3. **Modern scripting:** local typed values, arrays and maps, functions and
   control flow, structured errors, argv-based process API and the small native
   filesystem, process, system and JSON library.
4. **Structured pipelines:** separate `|>` grammar, compact values, filters,
   projection, sorting, limits, deduplication, counting and formatting;
   explicit JSON conversion at the boundary with Unix streams.
6. **slopbox interoperability and performance:** opt-in structured output for
   commands with a documented need, integration tests, and text/structured
   pipeline benchmarks. Preserve the existing slopbox command-line interface.
