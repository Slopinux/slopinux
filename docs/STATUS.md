# Status

Last updated: 2026-12-01. Only verified facts go here (see AGENTS.md §5).

**Current stage:** 1 — first boot (Stage 0 complete 2026-12-01).
**Builds:** `make check` ok 2026-12-01 (environment check, probe build, ELF audit and audit
self-tests). **Boots:** the chosen kernel boots a throwaway initramfs probe in QEMU
2026-12-01; no Slopinux system exists yet.

## In progress

| Agent / model | Since | Task |
|---|---|---|
| — | — | — |

## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

| Component | State | Implemented | Missing | Builds | Tests | Known problems | Next task |
|---|---|---|---|---|---|---|---|
| build system | UNIT-TESTED | `Makefile` (`all`, `check`, `check-env`, `clean`), `scripts/check-env.sh`, `scripts/build-step.sh` logging | initramfs/QEMU/image targets (Stage 1+) | n/a | ok 2026-12-01 (`make check`; missing-tool paths exit 1) | no reproducibility test yet | Stage 1 targets |
| ELF audit | UNIT-TESTED | `scripts/elf-audit.py` (six checks of ARCHITECTURE.md §4.1), wired into `make`; `scripts/tests/elf-audit-test.sh` and `scripts/tests/map-parser-test.py` | no real component to audit yet | n/a | ok 2026-12-01 (probe and space-path input accepted; dynamic, static-CRT/libgcc, missing/unreadable/no-LOAD map, dotted/double-slash, unrecognised/malformed LOAD, relocation and hex-size cases rejected) | linker scripts are outside the map check | audit every binary |
| sloplibc | PLANNED | — | everything | — | — | — | Stage 1 (`_start`, syscalls) |
| slopinit | PLANNED | — | everything | — | — | — | Stage 3 |
| slopbox | PLANNED | — | everything | — | — | — | Stage 4 |
| slopshell | PLANNED | — | everything | — | — | — | Stage 5 |
| sloppkg | PLANNED | — | everything | — | — | — | Stage 7 |
| slopcrypto | PLANNED | — | everything | — | — | — | Stage 7 |
| slopnet | PLANNED | — | everything | — | — | — | Stage 8 |

"Builds" and "Tests" give the result of the last real run with its date, e.g.
`ok 2026-12-03` or `FAIL 2026-12-03 (see build/reports/…)`, never a guess.

### sloplibc functions

Filled in from Stage 1 onward: one line per function — `implemented` / `partial (what is
missing)` / `unsupported`. Target list in `docs/ROADMAP.md` Stage 2.

## Stage 0 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Repository and docs (initial commit 2026-12-01)
- [x] 2. Build host inspected, versions recorded (2026-12-01, DEPENDENCIES.md)
- [x] 3. `make check-env` (2026-12-01; exits 1 and names every missing required tool)
- [x] 4. Toolchain verified (2026-12-01; D-009, probe is static x86_64 `ET_EXEC`)
- [x] 5. ELF audit script, tested both ways (2026-12-01; good + three bad cases)
- [x] 6. Kernel image chosen (2026-12-01; D-010, booted with an initramfs in QEMU)

## Known issues

- No Slopinux userspace component exists yet; the only binary is the Stage 0 toolchain probe.
- The kernel is the host's `linux-zen` image, a host-specific path (D-010). Its embedded
  config could not be extracted, so serial-console and initramfs support are proven by an
  actual boot, nothing more.
- `strace` and `cppcheck` are not installed. Both are optional; static analysis begins in
  Stage 2 with GCC `-fanalyzer`.
- The ELF audit resolves relative linker-map input paths from the repository root, so builds
  must run `make` from the repository root.
- Linker scripts, response files, version scripts and linker plugins are not listed on
  linker-map `LOAD` lines and are outside the audit's map check. None is used today; any
  future linker script must live in the repository (ARCHITECTURE.md §4.1).

## Next tasks (in priority order)

1. Stage 1 #1: minimal sloplibc (`_start`, raw `write`/`exit` syscalls, own headers) and
   `build/bin/slophello`, passing the ELF audit.
2. Stage 1 #2: host test that checks slophello's exact banner and its non-zero exit variant.
3. Stage 1 #3: `make initramfs` — reproducible cpio archive whose `/init` is a Slopinux
   binary, contents checked by the test script.
4. Stage 1 #4: `make run-test` — boot QEMU with the chosen kernel and initramfs, verify the
   serial log and power-off, write a report to `build/reports/`.
5. Record a kernel config once a project-built kernel is approved (D-010).
