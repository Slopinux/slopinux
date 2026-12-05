# Roadmap

Rule: before a stage starts, its acceptance criteria must be written here in measurable form.
A stage is complete only when every criterion has been checked by an actual test run, with
the result recorded in `docs/STATUS.md`.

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

## Stage 2 — sloplibc foundation  *(all criteria met 2026-12-03, evidence in STATUS.md)*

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

More functions are added as later components need them. `docs/STATUS.md` keeps a per-function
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
1. Every function and interface listed above is `implemented` in the STATUS.md per-function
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

## Stage 3 — slopinit  *(all criteria met 2026-12-03, evidence in STATUS.md)*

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

## Stage 4 — slopbox  *(all criteria met 2026-12-03, evidence in STATUS.md)*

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

## Stage 5 — Slopsh  *(complete 2026-12-04, evidence in STATUS.md)*

The native shell grows in reviewable phases; each phase includes tests and an
implementation report before the next phase. See [the language and phase report](SLOPSH.md).
On 2026-12-03 the owner set the scope of this stage to Phases 1, 2 and 5 below: a
complete Unix shell with interactive editing. Phases 3, 4 and 6 (typed scripting and
structured pipelines) move to [Stage 11](#stage-11--structured-slopsh) (D-026; Stage 10
before D-032 renumbered the stages).

1. **Minimal shell:** audited executable, prompt, lexer and command-list parser,
   argument quoting and expansion, environment, streams, status and shebangs.
2. **Unix shell:** text pipes, ordered redirections, globbing, command
   substitution, functions, conditions, loops, here-documents, subshells,
   signals and job control. Add a scripted QEMU terminal session before
   changing the default boot target to a Slopsh prompt. (The scripted session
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
| 7 | POSIX subset table and deviations list in SLOPSH.md, each row tied to a test (criterion 4) | done 2026-12-04 (with `"$@"`/`$*`, D-031) |
| 8 | Phase 5: line editor, history with search, completion, multiline editing | done 2026-12-04 (D-040) |
| 9 | Phase 5: highlighting, suggestions and the minimal configuration file | done 2026-12-04 (D-042) |
| 10 | UBSan trap build and bounded generated-input tests of the lexer and parser | done 2026-12-04 (D-041) |
| 11 | `make run` boots to a Slopsh prompt; the QEMU console session covers the criteria below | done 2026-12-04 (D-043) |
| 12 | `true`, `false` and `test`/`[` as Slopsh builtins (owner decision 2026-12-04, D-029) | done 2026-12-04 |
| 13 | Missing POSIX shell features found by #7 (owner decision 2026-12-04, D-032): prefix assignments (`x=1 cmd`), the special builtins `set`, `shift`, `eval`, `exec`, `.`, `readonly`, `times`, `${...}` parameter operators, arithmetic `$((...))`, tilde expansion, and the utilities `read`, `command`, `umask`, `getopts` as builtins; every POSIX `set` option (D-033) | done (PRs #31–#36, D-034–D-039) |

Acceptance criteria (agreed with the owner 2026-12-03):

1. `make` builds `build/bin/slopsh`, a static x86_64 ELF that passes the ELF audit; two
   clean builds are byte-identical (`repro-check`).
2. Every Phase 1, 2 and 5 construct is documented in `docs/SLOPSH.md` and has at least
   one success test and one error-path test (syntax error, failed expansion or failed
   system call) in `make slopsh-test`, comparing stdout, stderr and exit status exactly.
   Exit statuses follow SLOPSH.md (0 success, 1 runtime failure, 2 syntax/usage, 126,
   127, 128 + signal).
3. Phase 2 is complete: globbing (`*`, `?`, `[...]`, documented no-match behaviour),
   `$(...)` command substitution, `&&` and `||`, `if`/`while`/`for`/`case`, functions
   with positional parameters, `return` and `local`, subshells `( ... )`, `cd`,
   here-documents with quoted and unquoted delimiters, input whose quotes, escapes and
   compound commands span physical lines, `trap`, and job control. Job control is
   tested on a pseudo-terminal on the host: `&` and `jobs` list a background job, Ctrl-Z
   stops the foreground job, `bg` and `fg` resume it, and Ctrl-C ends the foreground
   job while the shell keeps running.
4. `docs/SLOPSH.md` contains a table of the POSIX shell (XCU chapter 2) behaviours
   Slopsh follows, each row naming the test that checks it, and a list of deliberate
   deviations (such as no field splitting), each with its reason. Expected outputs are
   written in the tests, not taken from a host shell. Slopsh claims no full POSIX
   conformance.
5. Phase 5 is complete and tested on a host pseudo-terminal: in-line editing (cursor
   movement, insertion and deletion mid-line), history recall with up/down and
   incremental reverse search, history kept in a file with mode 0600 and a documented
   size bound, completion of command names from `PATH` and of file paths, editing of an
   incomplete multiline command, highlighting and suggestions. Without a terminal, or
   with `TERM=dumb`, none of these emit escape sequences. A test runs the same scripts
   with and without the configuration file and gets byte-identical output and status.
6. Slopsh also builds with `-fsanitize=undefined -fsanitize-trap=all`, that build passes
   the ELF audit and the host suite, and a bounded generated-input test feeds the lexer
   and parser at least 10,000 inputs with no crash, no sanitizer trap and no run longer
   than its timeout (TESTING.md, fuzz category).
7. `make run` boots QEMU to a Slopsh prompt on the serial console. The scripted console
   test (`run-test-slopsh`) types a pipeline with a redirection, a glob, a function, a
   here-document, a background job with `jobs` and `fg`, a Ctrl-C that interrupts a
   foreground command while the shell keeps running, a history recall, and
   `slopctl poweroff`, which ends the VM cleanly with no `Kernel panic`. The self-test
   images still run through `make run-tests`.
8. `make slopsh-bench` reports startup, a 1,000-line script and a text pipeline, and each
   phase's implementation report in SLOPSH.md records the results.
9. `make check` and `make run-tests` pass, and the evidence is recorded in STATUS.md.
10. (Added by the owner 2026-12-04, D-032.) Every feature of work item 13 is
    implemented, documented in `docs/SLOPSH.md` with success and error-path tests
    (criterion 2), moved from the deviation list into the POSIX table (criterion 4),
    and the QEMU self-test runs a script that uses `set --`, `shift`, `eval`, a
    prefix assignment, `${x:-default}` and `$((...))`.

## Stage 6 — System management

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
| 1 | Persistence spike: prove that an ext4 root filesystem on a virtio disk boots and survives a restart with the host kernel, or record why persistence moves to Stage 10 (D-045, D-046) | done 2026-12-04 (PR #44) |
| 2 | User and group database in sloplibc. **2a:** `getpwnam`/`getpwuid`/`getgrnam`/`getgrgid`/`getspnam`, bounded `/etc/passwd`, `/etc/group` and `/etc/shadow` parsers, path-taking test hooks. **2b:** `setuid`/`setgid`/`seteuid`/`setegid`/`setreuid`/`setregid`/`setresuid`/`setresgid`, `getgroups`/`setgroups`/`initgroups`, `ioctl`/`isatty`. Host and QEMU tests plus the generated userdb fuzz suite. Slopsh's existing `~NAME` parser is explicitly not migrated here (Stage 7 cleanup) | done 2026-12-04 (2a, 2b and the #2c userdb fuzz suite) |
| 3 | `slopuser` tool: add, delete and modify users and groups, lock/unlock an account, and a root-only password-set subcommand; atomic file replacement, `fsync`/`fdatasync`, a lock (`flock` or `F_SETLK`), correct modes and error paths including lock contention, `ENOSPC`, read-only `/etc` and partial writes. The setuid `passwd` session tool is #5b | planned |
| 4 | Per-service users: `user`/`group` unit keys; `setgroups`/`setgid`/`setuid` before `exec`; `HOME`/`USER`/`LOGNAME`/`SHELL` from the passwd entry; a missing user or a failed privilege drop fails the unit without ending PID 1; QEMU tests | planned |
| 5 | Login and sessions. **5a (prerequisite):** first slopcrypto increment — SHA-256, HMAC, PBKDF2-HMAC-SHA256, `getrandom`, RFC/NIST vector tests and constant-time comparison. **5b:** `getty`/`login`/`passwd` on the console, locked accounts, environment, controlling terminal, logout, failed-login delay and journal record | 5a done 2026-12-04; 5b next |
| 6 | One shared `key = value` configuration parser in sloplibc, with `file:line` diagnostics; migrate slopinit's unit parser and use it for `/etc/slop/sloplog.conf`; fuzzing | planned |
| 7 | Persistent journal: disk-backed records with checksums, `fsync`, truncated-tail recovery, size rotation, root:root 0666 `/dev/log` with peer credentials (new `setsockopt`/`recvmsg` wrappers) and per-uid rate limiting, queries after a reboot, survival of a `sloplogd` restart | planned |
| 8 | Service-management follow-ups: readiness (`type = notify`, per-unit `NOTIFY_SOCKET`, `READY=1`, timeout), `slopctl reload` (re-read unit files, start new, stop removed, restart changed), a post-start required-unit failure policy and `enable --now`; socket activation, targets and cgroups stay out of scope | planned |
| 9 | Integration and documentation: two users, login, a service running as a user, passwd-backed Slopbox `id`/`whoami`, and a persistent log across two boots; update the docs and record every gate | planned |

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
   #5a vector suite passes, then starts Slopsh with the user's UID/GID, `HOME`, `SHELL`,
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
   in boot 1 logs in during boot 2, Slopbox `id`/`whoami` resolve that user's name, the
   service's output is journaled and returned by `sloplog` after the reboot, and no root
   shell is reachable without credentials. The scenario runs as one scripted QEMU suite.

## Stage 7 — Stabilisation: bugs and known issues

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

## Stage 8 — sloppkg and slopcrypto

`.slpkg` format, package builder, install/remove/upgrade, dependency resolution, manifests
and file ownership, hashing and signature verification, signed repositories fetched from
a local directory or over plain HTTP. The owner started this stage on 2026-12-05, before
Stage 6 is merged and before Stage 7, and chose C for every component and network fetch
in scope (D-060). The stage builds on the Stage 6 #5a slopcrypto core (PR #51).

Work items. `docs/STATUS.md` and PR titles refer to them as `Stage 8 #N`; a number names
one item and is never reused or renumbered.

| # | Item | State |
|---|---|---|
| 1 | slopcrypto: SHA-512 (FIPS 180-4) and Ed25519 key derivation, signing and strict verification (RFC 8032, D-061); a pure-Python oracle for build-time signing and cross-checks | done 2026-12-05 |
| 2 | sloplibc: the `*at` file calls, `fsync`/`fdatasync`, `flock`, `fchmod`/`fchown` and `ftruncate` that safe extraction and the database need, with libc tests | done 2026-12-05 |
| 3 | `.slpkg` v1 format and manifest (`docs/SLOPPKG.md`), version ordering, `sloppkg keygen`/`build`/`verify`/`info`, the Python reference builder, reproducible packages and a generated fuzz suite | done 2026-12-05 |
| 4 | Local install, remove and upgrade: package database under `/var/lib/slop/pkg`, file ownership, a lock, atomic per-file replacement with `fsync`, config-file preservation, interrupted-transaction recovery, `--root`; `list`/`files`/`owner` queries | done 2026-12-05 |
| 5 | Dependencies and repositories: `depends`/`conflicts` with version constraints, a signed repository index with a serial number (rollback refused), `file://` repositories, `update`, `install NAME`, `upgrade`, dependency-ordered installation and removal that refuses to break dependents | done 2026-12-05 |
| 6 | Network fetch: `http://` repositories over TCP with a bounded HTTP/1.1 client (Content-Length and chunked bodies, size limits, timeouts) on the Stage 9 sockets and resolver; fuzzed response parser. Lands after Stage 9 (PR #67) is merged, or stacked on it | done 2026-12-05 for numeric IPv4 hosts (D-065); host names wait for the Stage 9 resolver |
| 7 | Integration and documentation: a QEMU suite that installs, upgrades and removes signed packages with dependencies from a `file://` and an `http://` repository and refuses every tampered input; docs and every gate recorded | `file://` part done 2026-12-05 (`run-test-sloppkg`); the `http://` QEMU part waits for the Stage 9 guest network (D-065) |

Acceptance criteria (written 2026-12-05 from the owner's direction; D-060):

1. SHA-512 passes the FIPS 180-4 example vectors (`abc`, the 448- and 896-bit messages
   and one million `a`), and Ed25519 passes every RFC 8032 §7.1 vector for key
   derivation, signing and verification. Verification rejects `S >= L`, a non-canonical
   or off-curve `A` or `R`, a wrong-length key or signature, and any single flipped bit in
   message, key or signature. At least 1,000 generated (seed, message) pairs give
   byte-identical public keys and signatures from the C code and the independent Python
   oracle. The vector suites pass in the normal and UBSan-trap builds, and no libgcc or
   compiler-rt helper is linked (ELF audit).
2. The `.slpkg` v1 format, manifest grammar, limits and version ordering are documented in
   `docs/SLOPPKG.md`. `sloppkg build` and the Python reference builder produce
   byte-identical packages from the same input, and building twice gives identical bytes.
   `sloppkg verify` checks the Ed25519 signature against the trusted keys in
   `/etc/slop/pkg/keys/` before any manifest field is used and every file's SHA-256 before
   that file is placed. An unsigned package, an unknown key, a bad signature, a truncated
   or extended file, a hash mismatch, an oversized field, a duplicate path and a path
   with `..`, an absolute path, an empty or `.` component or a disallowed byte are each
   refused with a specific message and a non-zero exit, and leave the target root
   unchanged. A generated fuzz suite feeds at least 10,000 package and manifest inputs
   (2 s per input, 90 s overall) to the parser in a UBSan-trap build with no crash, trap
   or timeout.
3. `sloppkg install FILE` places files with the manifest's mode and owner and never
   follows a symlink in the target tree (each component is opened with `O_NOFOLLOW`
   relative to its parent). A path owned by another package, or an unowned existing
   file, is refused. Each file is written to a temporary name, `fsync`ed and renamed;
   the database entry is written last, atomically. `sloppkg remove NAME` removes exactly
   the package's files and the directories it alone created when empty. `upgrade`
   replaces a package, removes files the new version dropped, and keeps a locally
   modified config file (installing the new one as `PATH.slpkgnew`). One `sloppkg` runs
   at a time (a lock; a second run fails at once with a message). A transaction stopped
   after any step leaves either the old or the new package state, which the next run
   reports and completes or rolls back; tests stop it at each step. `list`, `files NAME`
   and `owner PATH` report the database. Host tests run only with `--root` under `build/`.
4. Version ordering and the constraints `=`, `<`, `<=`, `>`, `>=` match a documented
   table of at least 50 cases. `install NAME` from a repository installs the highest
   version that satisfies every constraint, with its dependencies first; a missing
   dependency, an unsatisfiable constraint, a conflict or a cycle is refused before
   anything changes, naming the packages involved. `remove` refuses to remove a package
   another installed package depends on. The repository index is signed with the same
   key format and carries a serial; `update` refuses an index with a bad signature or a
   lower serial than the stored one, and a package whose SHA-256 differs from the index.
5. With an `http://` repository, `update` and `install` fetch over plain HTTP/1.1
   (Content-Length or chunked), honour a per-file size limit taken from the index, and
   time out a stalled server. Authenticity comes only from the signatures and hashes: a
   tampered index or package served over HTTP is refused exactly as from `file://`.
   Malformed status lines, headers and chunk sizes are refused; the response parser is
   fuzzed with at least 10,000 generated inputs (2 s per input, 90 s overall).
6. A QEMU suite, `make run-test-sloppkg`, boots an image whose trust store holds only the
   test key, then: installs a package with a dependency from a `file://` repository and
   from an `http://` repository served by the host over QEMU user networking; runs the
   installed program; upgrades it, keeping a modified config file; removes it and its
   dependency; and refuses a tampered package, a tampered index, an older index and an
   unsigned package, each leaving the installed state unchanged.
7. `make check`, `make run-tests` (including `run-test-sloppkg`), `make analyze`, the ELF
   audit, `repro-check` (including `sloppkg`, the test packages and the test repository),
   the UBSan trap builds of `slopcrypto` and `sloppkg`, and the package, manifest and
   HTTP fuzz suites pass; the evidence and dates are recorded in `docs/STATUS.md`.

## Stage 9 — Networking

slopnet: interfaces, addresses, routes via netlink, DNS resolver, diagnostics.

## Stage 10 — Complete distribution

Disk image and ISO via `make image` / `make iso` (existing bootloader allowed), installer,
release docs, install testing, first stable release. Real x86_64 hardware is a long-term goal
after this.

## Stage 11 — Structured Slopsh

Moved out of Stage 5 by the owner on 2026-12-03 (D-026, where it is called Stage 10;
renumbered by D-032). The phase numbers are kept so SLOPSH.md references stay valid.
Acceptance criteria are written with the owner before this stage starts. It may be
started before Stage 10 if the owner decides so.

3. **Modern scripting:** local typed values, arrays and maps, functions and
   control flow, structured errors, argv-based process API and the small native
   filesystem, process, system and JSON library.
4. **Structured pipelines:** separate `|>` grammar, compact values, filters,
   projection, sorting, limits, deduplication, counting and formatting;
   explicit JSON conversion at the boundary with Unix streams.
6. **Slopbox interoperability and performance:** opt-in structured output for
   commands with a documented need, integration tests, and text/structured
   pipeline benchmarks. Preserve the existing Slopbox command-line interface.
