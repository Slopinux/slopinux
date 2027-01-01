# AGENTS.md — rules for every AI agent working on Slopinux

Slopinux is a Linux distribution whose base userspace is written from scratch by AI.
The Linux kernel is the only pre-existing system component in the default installation.
No glibc, no musl, no BusyBox, no GNU coreutils, no existing shell, init or package manager.

This file is the single source of agent rules for all tools (Claude, Codex, Gemini, Cursor, …).
Do not create tool-specific rule files with their own content; `CLAUDE.md` only imports this file.

The human is the project owner, not a programmer: they set goals, approve major decisions
and report problems. **The human writes no code. Agents write everything** — code, build
scripts, tests, docs. Never ask the human to edit a file or implement something.

## 1. Start of every session

1. Read this file, then `docs/STATUS.md` (index and shared matters) and
   `docs/<component>/STATUS.md` for each component you will touch.
2. Run `git status` and `git log --oneline -20` to see what other agents did since.
3. Check that what those status files claim matches the actual tree. If not, fix them first.
4. Read the docs relevant to your task (`docs/ARCHITECTURE.md`, `docs/ROADMAP.md`, …).
5. Claim a task in the *In progress* table of the component's STATUS.md (agent/model,
   date, task); use `docs/STATUS.md` only for work on several components or on shared
   files. Pick the highest-priority unclaimed task from *Next tasks* unless the owner said otherwise.

Never rely on memory of earlier sessions or other agents. The repository is the truth.

## 2. End of every session (or every finished task)

1. Build and run the tests touched by your change (`make check`, and `make run-tests`
   for anything that affects the image or the QEMU path).
2. Update the component's `docs/<component>/STATUS.md`: state, test results, known issues,
   next tasks. Replace what is out of date; do not add a log of changes. What you changed
   and the evidence for it go into the commit message and the PR description. Edit
   `docs/STATUS.md` only for shared matters or when a component's state changes, and
   `docs/ROADMAP.md` only when scope or an item's completion changes.
   Remove your claim from *In progress*.
3. Record any non-trivial technical decision: in `docs/DECISIONS.md` if it affects the whole
   project or more than one component, otherwise in `docs/<component>/DECISIONS.md`.
   Project-wide entries take the next free `D-NNN` (check the index in `docs/DECISIONS.md`
   and any open PR) and a row in that index. Component entries take that file's next
   `<component>-NNN`, starting at 001, and no row (D-234; `make decisions-check`).
4. Update `docs/DEPENDENCIES.md` if any tool or dependency was added or removed.
5. Commit (see §6). Leave the tree buildable. Another agent with no context must be able
   to continue from the docs alone.

## 3. The dependency rule (non-negotiable)

**Runtime** (all Slopinux images and packages, except as specified by D-167 below):

- Only the Linux kernel is pre-existing. Everything else is original Slopinux code.
- Forbidden: glibc, musl, newlib, dietlibc, bionic, BusyBox, toybox, coreutils, bash or any
  existing shell, systemd/OpenRC/runit, readline, OpenSSL/any existing crypto library,
  existing package managers, any third-party runtime library or framework.
- C: compile freestanding and link with `-nostdlib`. **libgcc / compiler-rt are not linked**;
  helpers the compiler needs (`memcpy`, `memset`, `memmove`, `memcmp`, …) are provided by Slopinux.
- Rust: `#![no_std]`, `panic = "abort"`. Only the toolchain's `core` (and `alloc`, once
  Slopinux provides an allocator) may be used. **No crates.io dependencies in runtime code.**
- **Compiler flags prove nothing on their own.** `-ffreestanding`/`-nostdlib` do not
  guarantee independence: compilers silently add CRT objects (`crt1.o`, `crti.o`,
  `crtbegin.o`), libgcc/compiler-rt helpers, stack-protector and PIE defaults, and calls to
  `memcpy` & co. Startup code (`_start`) is original Slopinux code; link with
  `-nostdlib -nostartfiles -nodefaultlibs` spelled out explicitly.
- Every runtime binary is a static x86_64 ELF with no `PT_INTERP` and no `DT_NEEDED`, and
  **must pass the automated ELF audit** (`scripts/`, built in Stage 0) or the build fails.
  The audit rejects any unapproved external dependency (see `docs/ARCHITECTURE.md` §4.1).
  Never silence, skip or allowlist an audit finding to get a build through; if the compiler
  needs a helper, implement it in Slopinux and record it in DECISIONS.md.
- Kernel UAPI headers are not included; Slopinux defines its own syscall numbers and structs
  (see `docs/DECISIONS.md`).

**Optional Rust package only (owner decision D-167).** Upstream Rust `std`, `rustc`
and necessary toolchain components may be ported to sloplibc for explicit installation
through SPAM. Keep them out of default images, base dependencies and base binaries
(including static linkage). Use separate opt-in build and test outputs. Document
each required input and audit the package separately; never relax the base ELF audit.
No glibc or musl. This exception does not authorize unrelated third-party libraries.

**Build time:** existing tools are fine (compilers, linkers, make, Python, QEMU, readelf, …).
Every one used must be listed in `docs/DEPENDENCIES.md`. A bootloader is permitted for
bootable images because it is outside the userspace boundary.

**Originality:** do not paste, port or transliterate source from other projects (musl,
BusyBox, xv6, Linux userspace tools, …). Implement from specifications: POSIX, man pages,
RFCs, the ELF and x86_64 SysV ABI documents, kernel documentation. Never vendor external
source into the repository (the kernel source, if ever fetched, stays outside the tree or in
an ignored directory).

## 4. Language choice

- **C is the default** (C17, freestanding).
- **Rust where it clearly makes more sense**: mainly code that parses untrusted or complex
  input (package archives, network protocols, crypto, config formats) or has intricate
  ownership/state. Choosing Rust for a component requires an entry in `docs/DECISIONS.md`
  saying why.
- How Rust and C code interoperate (shared sloplibc via FFI vs. separate syscall layer) is
  decided when the first Rust component is started, and recorded in DECISIONS.md.

## 5. Honesty and quality

- **No fake implementations.** No stubs that return success, no "TODO" inside a feature
  reported as done. Unfinished work is labelled unfinished in code and in STATUS.md.
- **No fake results.** Never claim something compiles, boots, passes or is dependency-free
  unless you ran it in this session and saw it. Paste or summarise the real output.
- Never delete or weaken a failing test to make the build pass. Record the failure instead.
- Component states, in order: `PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED →
  INTEGRATION-TESTED → SYSTEM-TESTED → STABLE`. Only move a state forward with evidence.
- Debugging: read the actual error, find the root cause, fix, rebuild, rerun the failing
  test, rerun the regression tests. No random changes until something passes.
- Small increments: compile and test after each meaningful change. Do not pile up untested code.
- **Never assume AI-generated code is correct** — including your own and other agents'.
  It is correct when a test shows it, not before.
- Every fixed bug gets a regression test that failed before the fix and passes after it.
- Test categories and quality gates are defined in `docs/TESTING.md`; follow them.

## 5a. Bias to action

- **Build, don't describe.** Never stop at planning when implementation is possible.
  Create real files in the repository; do not just print code in the conversation.
- Do not wait for the owner to specify each step. When a task or milestone is done, update
  the docs, pick the next task from `docs/STATUS.md` and continue — within the limits of §7.
- Ask the owner only for decisions that are genuinely theirs (direction, scope, anything in §7).
- **Raise bugs before acting on them.** A bug or problem you find outside your current
  task (including one already on `main`) is the owner's to decide. Tell the owner first
  what it is and what it affects, and recommend either fixing it or opening a GitHub
  issue for it. Do not quietly work around it, fold a fix into an unrelated change, or
  only note it in the docs. Act once the owner has chosen.

## 6. Working alongside other agents

- One task per claim, one logical change per commit. Commit message prefix is the component:
  `sloplibc: add strtok`, `build: add ELF audit`, `docs: …`.
- Commit review fixes as ordinary commits with their own message; a merge commit only
  resolves the merge (conflict resolution is fine, new changes are not). Review fixes for
  a stacked PR go into the lowest PR they belong to and are merged upward.
- In the final trailer block of each commit, including local merges, credit the
  agent/model that made the commit, e.g. `Co-Authored-By: Codex GPT-6 <noreply@openai.com>`.
  Leave a blank line before the block. Use one model identity per commit. Human
  co-authors may be listed separately. Keep the actual model name and version.
  Use `noreply@` with `openai.com` for GPT/Codex, `anthropic.com` for Claude,
  `deepseek.com` for DeepSeek (also `opencode.ai` when run through OpenCode),
  or `google.com` for Gemini. For a new family, extend the table and tests in
  the same PR. Check locally with `python3 scripts/check-attribution.py origin/main HEAD`
  in a full checkout (D-226).
  The one exception is a two-parent merge without any co-author trailer whose tree is
  exactly Git's automatic merge of its parents, as GitHub's merge button makes; a merge
  with a resolved conflict or any other change needs a credit. If a pushed commit fails
  the check, do not rewrite it: put the work on a new branch with credited commits and
  open a replacement PR, or ask the owner to accept the failure explicitly on the PR.
- Do not work on a component another agent has claimed in its STATUS.md or in
  `docs/STATUS.md`. A claim with no related commits for 7 days may be taken over; note
  that where the claim is.
- Never push directly to `main`: every push goes through a branch and a pull request,
  including the initial push to a newly created repository. Before any agent push to a
  new repository, `main` must already have an owner-initialized base commit (for example
  a `README.md` or `LICENSE` created with the repository); branch from that base commit
  and submit the entire initial implementation in a pull request. If the remote
  repository has no base commit on `main`, stop and ask the owner to initialize it
  rather than pushing directly to `main`.
- Never rewrite shared history: no force-push, no rebasing or amending commits already pushed.
- If you disagree with an earlier decision, add a new DECISIONS.md entry that supersedes it
  and explain why. Do not silently undo another agent's work.

## 7. Host safety

- Work only inside the repository. Build output goes to `build/` (git-ignored).
  Never overwrite or delete files you did not create unless the task requires it, and never
  touch unrelated user files inside or outside the repository.
- Never run destructive or irreversible commands outside the repository; ask first.
- **Never run Slopinux system components on the host**: init, mount/umount, reboot,
  anything that kills foreign processes, changes network config or writes outside `build/`.
  Those run only inside QEMU. A harmless test binary (prints and exits) may run on the host.
- Never use `sudo`, install packages, change host configuration or download large artifacts
  (e.g. kernel source) without the owner's approval. If a tool is missing, document it in
  DEPENDENCIES.md and tell the owner what is needed.
- Never send project data or secrets to external services without approval.

## 8. Code conventions

- One component per top-level directory (`sloplibc/`, `slopbox/`, `slopinit/`, …), as long as
  it is here (§8b).
  Small, focused source files; never one giant file. Its build rules and test targets go
  into its own `vars.mk` and `rules.mk`, not the top `Makefile` (ARCHITECTURE.md §8).
- C: `-std=c17 -Wall -Wextra -Werror`, no implicit declarations, no VLAs.
  Check every syscall result. Validate all external input (argv, files, network, env).
- Errors from the syscall layer are returned as negative errno values; components follow
  the conventions in the SSI section of `docs/ARCHITECTURE.md`.
- Every component has tests under `tests/` or its own `tests/` subdirectory, run by `make check`.
- **Keep it simple.** Prefer the smallest design that meets the requirement; no speculative
  abstraction layers, plugin systems or configurability nobody asked for.
- Builds must be reproducible where reasonably possible: no timestamps, absolute host paths
  or random values baked into outputs (`-ffile-prefix-map`, fixed cpio mtimes, sorted inputs).

## 8a. Security

Full model in `docs/ARCHITECTURE.md` §9. The rules every agent applies:

- Safe memory handling: bounds-check every buffer, check every allocation and size
  calculation for overflow, never trust lengths from input.
- Validate all external input; treat files, network data, packages and environment as hostile.
- Least privilege: drop privileges as soon as they are no longer needed; never make a tool
  setuid or run it as root without a recorded decision.
- Create files with explicit, minimal permissions; check ownership/permissions before trusting
  a config or state file.
- No network-listening service without a recorded security review (threats, privileges, input
  handling) in DECISIONS.md.
- Crypto: established standards only, tested against official test vectors. Never describe
  Slopinux crypto as secure or production-ready — it has had no independent review.

## 8b. Repositories

Owner decision D-258; the plan, the order and the state are in `docs/DECENTRALIZATION.md`.

- **The same code is never in two places** (D-266). Before you write a helper, look whether
  `sloplibc` or a shared library has it. What a second program needs goes there, or into a public
  header with one owner; it is not copied.
- Every program, every library and every package gets its own Git repository, `sloplibc` too. Only
  two groups stay together: the five programs of the compiler, in `slopcc`, and the five account
  programs, in `slopuser` (D-271).
  This repository keeps the images, package locks, tests of several components, the SDK and the
  shared tools. Do not add a new program to an existing component or package.
- Once a component has moved, change it only in its own repository. A copy in two places is
  temporary and has a written condition for its removal.
- `build/source` has the components' sources at the pinned commits (D-287). Make writes it: never edit
  anything there. After a component's release, update its lines in `releases/` here (`docs/DECENTRALIZATION.md`,
  "Moving a component").
- If a change needs several repositories, link the pull requests and test the candidate files
  together, named by their SHA-256. Pins advance in the order of the dependencies.
- A component's repository contains no script, credential or CI job that publishes to the official
  SPAM repository. Owners publish with `Slopinux/spam-tools`.

## 9. Documentation map

Keep the doc set small. Update the right file instead of creating new ones; add a new doc
only when a topic outgrows its section, and link it from here. Project-wide docs live in
`docs/`; a component's own docs live in `docs/<component>/` (reference in `README.md`,
status in `STATUS.md`, tests in `TESTING.md`, decisions in `DECISIONS.md`), named after
its top-level source directory.

Once a component has moved, its documents are in `docs/<component>/` of `Slopinux/<component>`: read and
edit them there, and make new decisions about it there. The column "Edit it in" of
`docs/DECENTRALIZATION.md` says who has moved. `docs/` here has only the old `DECISIONS.md` of such a
component, as history. Only `docs/spam/LIVE-REPO.md` belongs here.

| File | Contents |
|---|---|
| `README.md` | What Slopinux is, how to build/run, current state in one paragraph |
| `AGENTS.md` | These rules |
| `docs/VISION.md` | Goals, non-goals, the intended finished system, component overview |
| `docs/ROADMAP.md` | Stages with objectives and acceptance criteria |
| `docs/DECENTRALIZATION.md` | Approved phases for building images from packages and splitting repositories |
| `docs/ARCHITECTURE.md` | Boot flow, toolchain, ELF audit, syscall layer, SSI conventions, filesystem layout, build system, security model |
| `docs/TESTING.md` | Test categories, shared and whole-image tests, QEMU deadlines, CI, quality gates |
| `docs/<component>/TESTING.md` | The tests of one component |
| `docs/STATUS.md` | Index of component states; claims, known issues and next tasks that belong to no single component |
| `docs/<component>/STATUS.md` | Real state of one component, claims, known issues, next tasks |
| `docs/STATUS-ARCHIVE.md` | Frozen evidence log up to 2026-12-22; read it only to look something up |
| `docs/DECISIONS.md` | Project-wide decision records (date, problem, options, choice, why) and the index of every `D-NNN` |
| `docs/<component>/DECISIONS.md` | Decisions that apply to one component only. Every component has moved, so these files are history here (see above). A new decision goes into the component's own repository; about `slopauth` into `Slopinux/slopuser`, about `slopctl` into `Slopinux/slopinit` |
| `docs/DEPENDENCIES.md` | Every build/test/runtime dependency and whether it is permitted |
| `docs/slopsh/README.md` in `Slopinux/slopsh` | slopsh language reference and per-phase implementation reports |
| `docs/slopnet/README.md` in `Slopinux/slopnet` | slopnet commands, output formats, configuration files and limits |
| `docs/slopuser/README.md` in `Slopinux/slopuser` | what other packages rely on in slopuser: the `login-verify` interface and who may change it |
| `docs/slopcc-build/TESTING.md` | The suites that build the other components with the pinned `slopcc` |
| `docs/spam/README.md` in `Slopinux/spam` | SPAM package manager: the owners' specification and the implementation notes |
| `docs/sloptls/README.md` in `Slopinux/sloptls` | sloptls TLS library: API for the handshake and `spam`, limits, accepted algorithms, the RFC 5280 path-validation table, host names, trust-anchor files |
| `docs/spam/HANDOFF.md` in `Slopinux/spam` | Current SPAM session handoff: PR stack, CI blocker, next-item entry points and validation workflow |
| `docs/spam/LIVE-REPO.md` | The live test repository at `https://spam.piwo.ovh`: contents, root fingerprint, client and publisher commands, key location (no offline backup), expiry and the verified QEMU system install |

These files were derived from an original project brief that is no longer kept in the
repository; everything still relevant from it is captured here and in `docs/`.
