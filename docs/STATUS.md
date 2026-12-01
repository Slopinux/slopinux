# Status

Last updated: 2026-12-01. Only verified facts go here (see AGENTS.md §5).

**Current stage:** 2 — sloplibc foundation (Stage 1 complete 2026-12-01).
**Builds:** `make check` ok 2026-12-01 (environment, slophello, libc startup test,
initramfs, reproducibility, ELF audit and its self-tests). **Boots:** `make run-test` PASS
2026-12-01 — the chosen kernel runs slophello as `/init` from the initramfs, prints the
banner on `ttyS0`, powers the VM off via `reboot(2)`, and no kernel panic appears.

## In progress

| Agent / model | Since | Task |
|---|---|---|
| — | — | — |

## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

| Component | State | Implemented | Missing | Builds | Tests | Known problems | Next task |
|---|---|---|---|---|---|---|---|
| build system | UNIT-TESTED | `Makefile` (`all`, `check`, `check-env`, `slophello-test`, `libc-test-run`, `analyze`, `analyze-test`, `initramfs`, `run`, `run-test`, `repro-check`, `clean`), `scripts/check-env.sh`, `scripts/build-step.sh` logging, per-suite reports | image/ISO targets (Stage 9) | n/a | ok 2026-12-01 (`make check`; missing-tool paths exit 1) | kernel path is host-specific | keep audit coverage |
| ELF audit | UNIT-TESTED | `scripts/elf-audit.py` (six checks of ARCHITECTURE.md §4.1), wired into `make`; audits slophello, libc-test and the probe; self-tests in `scripts/tests/` | — | n/a | ok 2026-12-01 (probe and space-path input accepted; dynamic, static-CRT/libgcc, missing/unreadable/no-LOAD map, dotted/double-slash, unrecognised/malformed LOAD, relocation and hex-size cases rejected) | linker scripts are outside the map check | audit every new binary |
| sloplibc | UNIT-TESTED | x86_64 `_start` (argc/argv/envp), C startup (environ, auxv, `main(argc, argv, envp)`), raw syscall entry and range check, `write`, `getpid` (`pid_t`), `_exit`, `slop_reboot`, `errno` with `EBADF`/`ENOSYS`, `stddef`/`errno`/`unistd`/`sys/reboot` headers | everything else in ROADMAP Stage 2 | ok 2026-12-01 | `libc-test` checks the argc/argv count for 1, 2 and 4 arguments, controlled envp/environ, exact auxv placement and contents, pid_t, the -4095..-1 range and write's EBADF path; `make analyze` discovers every C source in the repository (9 today, including future top-level components) and `analyze-test` proves a new bad source is caught; boot via slophello | many functions missing (allocator, strings, stdio, env, files); libc tests are host-only so far | QEMU-side libc test runner (next task) |
| slophello | SYSTEM-TESTED | banner, `--fail` exit variant, PID 1 power-off | — | ok 2026-12-01 | host exact-output/exit test ok; `make run-test` PASS 2026-12-01 | Stage 1 fixture only | replaced by slopinit in Stage 3 |
| slopinit | PLANNED | — | everything | — | — | — | Stage 3 |
| slopbox | PLANNED | — | everything | — | — | — | Stage 4 |
| slopshell | PLANNED | — | everything | — | — | — | Stage 5 |
| sloppkg | PLANNED | — | everything | — | — | — | Stage 7 |
| slopcrypto | PLANNED | — | everything | — | — | — | Stage 7 |
| slopnet | PLANNED | — | everything | — | — | — | Stage 8 |

"Builds" and "Tests" give the result of the last real run with its date, e.g.
`ok 2026-12-03` or `FAIL 2026-12-03 (see build/reports/…)`, never a guess.

### sloplibc functions

One line per function: `implemented` / `partial (what is missing)` / `unsupported`.
Target list in `docs/ROADMAP.md` Stage 2.

| Function / interface | State | Evidence |
|---|---|---|
| `_start` (argc/argv/envp/auxv) | implemented | `libc-test` (argc vs argv count, sentinel argv, auxv placement), host and QEMU runs of slophello |
| raw syscall entry (`slop_syscall6`) | implemented | `libc-test`, host and QEMU runs |
| `slop_syscall_failed` (-4095..-1) | implemented | `libc-test` boundary checks |
| `write` | implemented | slophello banner tests, `libc-test` EBADF path |
| `getpid` (`pid_t`) | implemented | slophello PID 1 power-off path, `libc-test` |
| `_exit` | implemented | host exit-code tests |
| `slop_reboot` | implemented | `make run-test` power-off |
| `environ` / auxv handoff | implemented | `libc-test` (two controlled vars, `SLOP_TEST_ENV=ok`, AT_NULL/AT_PAGESZ) |
| `errno` (storage, `EBADF`, `ENOSYS`) | partial (only the constants used so far) | `libc-test` |
| everything else in Stage 2 | not implemented | — |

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

## Known issues

- sloplibc has the startup/syscall foundation only; allocator, strings, stdio, environment
  and file wrappers arrive in the rest of Stage 2.
- The kernel is the host's `linux-zen` image, a host-specific path (D-010). Its embedded
  config could not be extracted, so serial-console and initramfs support are proven by an
  actual boot, nothing more. `KERNEL=` overrides the path.
- The initramfs is uncompressed and contains only `/init`; mounting `/proc`, `/sys`, `/dev`
  and `/run` is Stage 3 work.
- Open follow-ups from the Stage 1 review (PR #2) are listed in `docs/ROADMAP.md`: a kernel
  path that survives upgrades (Stage 2) and a `/dev/console` node in the initramfs
  (Stage 3).
- `strace` and `cppcheck` are not installed. Both are optional; static analysis begins in
  Stage 2 with GCC `-fanalyzer`.
- The ELF audit resolves relative linker-map input paths from the repository root, so builds
  must run `make` from the repository root.
- Linker scripts, response files, version scripts and linker plugins are not listed on
  linker-map `LOAD` lines and are outside the audit's map check. None is used today; any
  future linker script must live in the repository (ARCHITECTURE.md §4.1).

## Next tasks (in priority order)

1. Stage 2 #2: run the libc test suite inside QEMU, so every later function lands with
   host and QEMU coverage from the start (ROADMAP Stage 2; currently host-only).
2. Stage 2 #3: memory functions (`memcpy` `memmove` `memset` `memcmp`) and the allocator
   (`malloc` `calloc` `realloc` `free`) on `brk`/`mmap`, with unit and error-path tests.
3. Stage 2 #4: strings (`strlen` `strcpy` `strncpy` `strcmp` `strncmp` `strcat` `strchr`
   `strstr` `strtok`) and character classification, with tests.
4. Stage 2 #5: stdio (`printf` family, `puts`/`putchar`/`getchar`, `fopen` family) and file
   operation wrappers, with tests.
5. Stage 2 #6: process/environment (`getenv` `setenv` `unsetenv` `exit` `abort`), time
   interfaces and basic maths.
6. Choose a kernel path that survives host upgrades (ROADMAP Stage 2 follow-up, D-010).
7. Record a kernel config once a project-built kernel is approved (D-010).
