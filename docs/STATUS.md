# Status

Last updated: 2026-12-01. Only verified facts go here (see AGENTS.md §5).

**Current stage:** 0 — project foundation.
**Builds:** nothing to build yet. **Boots:** no.

## In progress

| Agent / model | Since | Task |
|---|---|---|
| — | — | — |

## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

| Component | State | Implemented | Missing | Builds | Tests | Known problems | Next task |
|---|---|---|---|---|---|---|---|
| build system | PLANNED | — | everything | — | — | — | Stage 0 #3 |
| ELF audit | PLANNED | — | everything | — | — | — | Stage 0 #5 |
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
- [ ] 2. Build host inspected, versions recorded
- [ ] 3. `make check-env`
- [ ] 4. Toolchain verified
- [ ] 5. ELF audit script, tested both ways
- [ ] 6. Kernel image chosen

## Known issues

- The build host has not been inspected; DEPENDENCIES.md lists expected tools, none verified.

## Next tasks (in priority order)

1. Stage 0 #2: inspect the build host (OS, arch, RAM, disk, gcc/clang, ld, make, python3,
   readelf/objdump, qemu-system-x86_64, cpio, rustc/cargo, git); record results in DEPENDENCIES.md.
2. Stage 0 #4: verify the proposed toolchain flags in ARCHITECTURE.md §4; record the decision.
3. Stage 0 #5: write and test the ELF audit script.
4. Stage 0 #3: Makefile skeleton with `check-env`, `all`, `check`, `clean`.
5. Stage 0 #6: choose the kernel image for QEMU boots.
