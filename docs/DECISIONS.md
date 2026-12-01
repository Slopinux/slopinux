# Decisions

Numbered, never renumbered. To change a decision, add a new entry that supersedes the old
one and mark the old one `Superseded by D-NNN`.

---

## D-001 — Agent rules live in AGENTS.md

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Problem:** several different AI tools work on the project; each looks for its own rules file.
- **Options:** per-tool files (CLAUDE.md, .cursorrules, …); one shared file.
- **Choice:** `AGENTS.md` holds all rules. `CLAUDE.md` contains only `@AGENTS.md` (an import),
  no rules of its own. Other tools get pointer files the same way if needed.
- **Why:** one source of truth; AGENTS.md is the most widely supported convention.

## D-002 — MIT license

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Choice:** MIT, copyright "The Slopinux contributors".

## D-003 — C by default, Rust where it clearly fits better

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Choice:** C17 freestanding is the default. Rust (`no_std`, `panic = "abort"`, only
  `core`/`alloc`, no crates.io runtime dependencies) for components where it clearly makes
  more sense — typically parsers of untrusted input, crypto, networking, package handling.
  Each Rust component needs its own decision entry giving the reason.
- **Consequence:** Rust's `core` and its `compiler_builtins` are toolchain-provided language
  runtime that cannot be avoided without rebuilding the standard library. They are accepted
  for Rust components and listed in DEPENDENCIES.md. Whether that also requires building
  `core` from source (`-Z build-std`) is decided with the first Rust component.

## D-004 — Smaller documentation set than the original brief

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** the original project brief (not kept in the repository) asked for 19 root-level documents, many
  overlapping (goals/vision/readme; architecture/system design/SSI;
  status/roadmap/plan/known issues). With many agents editing, overlap causes drift.
- **Choice:** README, AGENTS.md and `docs/` {VISION, ROADMAP, ARCHITECTURE (incl. SSI and
  filesystem layout), STATUS (incl. known issues and next tasks), DECISIONS, DEPENDENCIES}.
  Git history replaces a hand-kept changelog until releases exist.
- **Consequence:** a topic gets its own file only when its section outgrows the parent doc.
  `docs/TESTING.md` was split out on the same day because test categories and quality gates
  are referenced by every component. Build system and security model live in
  ARCHITECTURE.md §8–9 instead of separate BUILD_SYSTEM.md / SECURITY.md files.

## D-005 — No libgcc / compiler-rt in C runtime binaries

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** `-nostdlib` drops libgcc; some code makes the compiler emit calls into it,
  and the compiler emits `memcpy`/`memset`/`memmove`/`memcmp` calls even when freestanding.
- **Options:** link libgcc (third-party runtime code in every binary); avoid it and implement
  what is needed.
- **Choice:** do not link libgcc/compiler-rt. sloplibc provides the memory functions from
  Stage 1 onward and any other compiler helper the moment the ELF audit reports one undefined.
- **Why:** keeps the "only the kernel is pre-existing" rule literal for C code; the needed
  set on x86_64 is small.

## D-006 — No kernel UAPI headers

- **Date:** 2026-12-01 · **Status:** accepted
- **Choice:** Slopinux defines its own syscall numbers, constants and kernel structures,
  per architecture, citing kernel documentation. Compile with `-nostdinc`.
- **Why:** keeps the build independent of host headers and makes every ABI detail explicit
  and reviewable.

## D-008 — Mandatory automated ELF audit; flags are not proof

- **Date:** 2026-12-01 · **Status:** accepted (owner, relayed from the project's originator)
- **Problem:** `-ffreestanding` / `-nostdlib` do not guarantee independence. Compilers and
  linkers can silently add CRT objects, libgcc/compiler-rt helpers, stack-protector or PIE
  runtime requirements and libc calls.
- **Choice:** original `_start`; explicit `-nostdlib -nostartfiles -nodefaultlibs`; every
  runtime binary is inspected by an automated audit (ARCHITECTURE.md §4.1) whose primary
  check is that the linker map contains only Slopinux inputs. The build fails on any finding.
  Compiler-generated dependencies are never silently accepted: each is either removed via
  flags or implemented in Slopinux, with a DECISIONS.md entry.

## D-007 — Originality rule: implement from specifications

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** "do not copy other projects" is fuzzy for models trained on musl, BusyBox, etc.
- **Choice:** no pasting, porting or line-by-line transliteration of external source; work
  from POSIX, man pages, RFCs, ABI and kernel documentation. No external source in the tree.
