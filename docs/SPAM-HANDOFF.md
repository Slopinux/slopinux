# SPAM handoff — after Stage 8 #5

Updated 2026-12-06 for [PR #100](https://github.com/Slopinux/slopinux/pull/100).
This is the next-session entry point, not a second specification. The repository,
[STATUS.md](STATUS.md), [SPAM.md](SPAM.md) and [DECISIONS.md](DECISIONS.md) remain the
sources of truth. Refresh this handoff when the next milestone changes its facts.

## Start here

1. Read `AGENTS.md`, STATUS.md (top, claims, known issues and next tasks), and
   [ROADMAP.md](ROADMAP.md) Stage 8, including all 13 owner-confirmed criteria.
2. Read SPAM.md's implementation notes and unchanged owner specification, especially
   installation reasons (§3), dependency resolution (§9) and transactions (§10).
3. Read decisions D-064–D-067, D-086 and D-087. Do not re-ask settled choices below.
4. Check the actual branch, working tree, PRs and latest CI before starting. Claim
   one task in STATUS.md. **Resolve PR #100's host CI failure before starting #6.**

## Branches and review status

- Package format: [PR #98](https://github.com/Slopinux/slopinux/pull/98), branch
  `codex/spam-slpkg-format`, head `1b38bde`. It also includes the separate readiness
  test fix `bc8a1ea`; that is not a fix for an existing open issue.
- Core CLI: PR #100, branch `codex/spam-core`, implementation commit `af3cb1a`.
  It is stacked on PR #98, with base `codex/spam-slpkg-format`, so its review shows
  only item #5. Both PRs were open when this handoff was written.
- The owner merges protected `main`. Merge #98 first, then retarget #100 to `main`
  **before deleting its base branch**. Never rewrite pushed history; merge updates.
- This handoff is a documentation follow-up in #100; inspect its current head rather
  than assuming `af3cb1a` is still the branch tip.

## Immediate blocker: PR #100 host CI is red

Live result checked 2026-12-06 for
[run 47600656714](https://github.com/Slopinux/slopinux/actions/runs/47600656714):

- [`make check` job](https://github.com/Slopinux/slopinux/actions/runs/47600656714/job/145927858125):
  **FAILURE** at `spam-core-run`, first empty-state `list --json` check.
- [`make run-tests` job](https://github.com/Slopinux/slopinux/actions/runs/47600656714/job/145927858296):
  **SUCCESS**.

The failing command uses state under
`/__w/slopinux/slopinux/build/test/spam-core/state`. The CLI exits 1 with:

```json
{"error":{"code":"invalid","message":"unsafe state path ancestor"}}
```

This is the ancestor trust check in `spam/src/fs.rs::absolute`, reached by the host
runner `scripts/tests/spam-core-test.py`. The log does **not** identify which
ancestor or owner/mode caused the refusal; that root cause is not yet established.
Inspect every component's ownership and permissions inside the actual CI container,
and the workspace/user setup in `.github/workflows/ci.yml`. Do not guess, skip the
test, allowlist an unsafe UID/path, or weaken production trust checks to get green.
A safe test/workspace setup may be appropriate, but is not a decision already made.
Reproduce the observed condition, retain a regression, and rerun the failing job
and relevant checks before describing the PR as ready to merge.

The same run had already passed static analysis, clean-build reproducibility,
Rust probes, `spam-unit` (2,875), all eight fuzz parsers (12,000 inputs each), codec
checks (1,113) and archive/extraction checks (1,071). That does not make the overall
host job green. A copy of the fetched failure log is locally available at
`build/spam-core-ci-failure.log`; build artifacts are ignored and may be absent in
another checkout, so use the linked CI log as the durable evidence.

## What exists

| Item | Implementation | Location |
|---|---|---|
| #1 | Pinned no_std Rust build, C runtime FFI, allocator, panic handling, audits | `sloplibc/rust/`, Makefile, `scripts/elf-audit.py` |
| #2 | C SHA-512 and Ed25519; SHA-256 streaming API also public | `slopcrypto/` |
| #3 | TOML subset, JSON, versions and constraints | `spam/src/{toml,json,version}.rs` |
| #4 | Signed native indexed `.slpkg` v1, gzip/DEFLATE, verified safe extraction | `spam/src/{package,gzip,deflate,deflate_write,extract}.rs` |
| #5 | Real CLI, local install/update/remove, manifests, reasons/protection, queries, atomic generations | `spam/main.rs`, `spam/src/{cli,database,fs,store}.rs` |
| #6–#14 | Not implemented | ROADMAP.md |

CLI commands: `install FILE --key FILE`, `remove NAME`, `list`, `info NAME`,
`owns PATH`, `files NAME`, `verify NAME`, `check`, `mark-explicit NAME`,
`mark-dependency NAME`, `protect NAME`, `unprotect NAME`. JSON and mutation dry-run
are implemented. Local install requires an explicitly trusted Ed25519 public key.
Current scope is one active version per name and one default **user** profile.
Runtime dependencies, system/named scopes, version selection, repositories,
rollback/history and cleanup are not implemented. Unsupported operations fail;
there are no installation scripts. `info` currently reports core identity/state.

## Settled architecture and invariants

The owner has accepted:

- Stage 8 implements the whole SPAM specification, before deferred Stage 7.
- Rust uses original C sloplibc/slopcrypto, no second runtime; crypto stays in C.
- TOML subset plus JSON; gzip; Ed25519 package trust independent of transport;
  local directories, then HTTP, then HTTPS. The original compiler is #14, with
  its scope still requiring owner agreement before starting.
- A native indexed package container with separate per-file gzip streams (D-086).
- A store plus atomic generations, rather than in-place files and an undo journal.
- Initially reject owner-unreadable regular files and owner-unreadable/unsearchable
  directories for user-profile installation; preserve package modes (D-087).

State defaults to `$HOME/.local/share/spam`, or an explicit private absolute
`--root`. Active files are at `STATE/current/tree/`; ~/.local/bin integration is #8.
`store/<archive SHA-256>/` holds `package.slpkg` and extracted `root/`.
`generations/g-<32 hex digits>/` holds the complete `database.json` and `tree/`.
`current -> generations/g-...` is the sole activation pointer. Regular active
files link to the store; package symlinks keep their relative targets. SPAM does
not mutate a published store object's contents; user changes are detected.

Do not break these boundaries while adding the resolver:

- Verify archives before extraction. No input can make a package trust its own key.
- Audit old state and reject modified, missing or unmanaged data before mutation.
  Do not overwrite another package's file or silently hide user-created data.
- Validate the **merged** link graph, not just each package in isolation.
- Prepare/sync every store object, database and file tree before pointer rename;
  sync the parent afterwards. Post-rename errors are `commit-uncertain`, not an
  ordinary claim that the old state is still active.
- Hold the checked nonblocking state lock. Retry reads the actual pointer and
  removes only a checked pending pointer. Unpublished/old objects are retained;
  the core has no recursive cleanup or history/rollback UI.
- Protection is separate from the explicit/dependency base reason. Explicit
  reinstall promotes a dependency; replacement preserves protection. Explicit
  remove is allowed; future autoremove must preserve protected/explicit packages.
- Keep no-follow walks, ownership/mode checks, bounded regular-file reads and FIFO
  refusal. Same-uid hostile concurrent mutation is outside the private-state model.

Bounds and exact on-disk fields are documented in SPAM.md/D-087. The database is
version 1, at most 8 MiB, 256 active packages and 4,096 manifest entries across them.
The archive bounds are 128 MiB compressed, 256 MiB unpacked and a 1 MiB index.

## Next implementation: item #6

After the CI blocker is resolved, implement recursive dependencies, constraints,
virtual packages/capabilities, conflicts/cycles, `deps`, `rdeps`, `graph` and
`autoremove`, using a complete profile-aware graph. Preserve other profiles and
installation reasons; do not infer reachability from timestamps or flags alone.

Important starting points/gaps:

- `version.rs` already provides `Version` and `VersionReq` (D-067). Keep its total
  order and pre-release rules; do not invent a second comparator in the resolver.
- `package::VerifiedPackage::metadata()` contains the original TOML dependency
  arrays. `cli.rs::installable` currently **refuses nonempty runtime dependencies**.
  Replace that gate only when resolution and its negative/error cases work.
- `database::Record` currently has identity, archive/key, reason/protection and
  file manifests, **no persisted dependency graph**. Its parser requires exact
  object shapes. Plan a versioned schema/migration or a compatible reconstruction
  approach; do not silently make existing generation databases unreadable.
- `Store::plan_install` handles one record; `stage` prepares an object; `publish`
  atomically commits a complete `Database`. Plan/stage an entire dependency
  transaction and publish once, not once per package. Keep retry/failure semantics.
- No repository candidate catalogue exists yet (#9). Agree any unresolved candidate
  source/selection policy and metadata syntax with the owner before changing the
  specification. An in-memory resolver test catalogue is not a working repository.
- Extend database/argument fuzzing for new schema/commands. Add graph invariants,
  dependency conflicts, cycles, virtual providers, unsatisfiable constraints,
  reverse dependencies, explicit promotion, protected autoremove and failure/kill
  tests. Preserve the existing CLI and ownership regressions.

## Verification and workflow

Last **local** implementation validation, 2026-12-06 on `af3cb1a`:

- `make check BUILD="$PWD/build/core-final-host"`: PASS, including 186 C sources,
  Clippy on 12 crates, audits, two-clean-build reproducibility, 2,875 unit checks,
  12,000 inputs per parser (eight parsers), and 535 core fixture/CLI commands.
- `make run-tests BUILD="$PWD/build/core-regression-qemu"
  KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180`: PASS, all 20 suites;
  the core image performs 24 checks as uid/gid 1000 and executes an installed
  original Slopinux ELF. No kernel panic.
- Fault tests cover errors and self-SIGKILL at all 14 fresh-install and 9
  remove/reason checkpoints, plus a real EFBIG error. A deliberately broken
  premature-publication copy was caught. Do not reuse a baseline with a retained
  target object: it skips store creation; the suite now asserts all 14 checkpoints.

These earlier local passes do not resolve the CI failure above. Do not report them
as tests run in a new session. Logs are under `build/` and are not committed.
Useful targeted commands are `make spam-core-run`, `make spam-unit-run`,
`make spam-fuzz-run`, `make clippy-spam-library clippy-spam`, and
`make run-test-spam-core KERNEL=...`.

Use pinned rustc/Clippy 1.96.0 without Cargo or external crates. Make artifact targets
are absolute; prefer phony targets or `make "$PWD/build/..."`. Add audits, Clippy
roots and reproducibility comparisons for new binaries. The `spam` library and
program deliberately use different dep-info/log/Clippy paths; retain dependency
lookup for transitive rlibs. Keep FFI identical to C headers. Directory records
have variable lengths: never read 256 bytes unconditionally from `d_name`.

Run host mutation tests **only** through their BUILD-confined runners. Never run
the QEMU PID 1 selftest, mount/init/reboot or identity-changing components on the
host. Separate BUILD directories when running full host and QEMU jobs concurrently;
never overlap two runners using the same scratch directory. The exhaustive unit
image has `SPAM_UNIT_TIMEOUT=180`; the core image also has a 180-second budget.

## Other open follow-ups

STATUS.md records #79–#82 as non-blocking (not rechecked in this documentation
update): public Ed25519 result-buffer wipe/comment, clearer zero-padded SemVer
errors, `-N` packaging revisions being interpreted as pre-releases (a new revision
field needs owner approval), and cross-style pre-release constraint documentation.
PR #78's competing C sloppkg is closed without merging and was not reused. Networking
and resolver/TCP APIs from #67 are merged, as are #84–#88 fixes; do not duplicate
that work. HTTP must set its own I/O time limits and heap-allocate the 64 KiB
resolver buffer when #10 starts. Never close an issue merely because a different
component has a superficially similar regression.
