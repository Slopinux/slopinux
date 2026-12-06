# SPAM handoff — Stage 8 #6

Updated 2026-12-06 on `codex/spam-dependencies`, based on
[PR #100](https://github.com/Slopinux/slopinux/pull/100), head `4855fbf`.
Item #6 is implemented; its local validation is recorded in STATUS.md.
PR #100's CI is green and it is ready for review; that CI predates item #6.
This is the next-session entry point, not a second specification. The repository,
[STATUS.md](STATUS.md), [SPAM.md](SPAM.md) and [DECISIONS.md](DECISIONS.md) remain the
sources of truth. Refresh this handoff when the next milestone changes its facts.

## Start here

1. Read `AGENTS.md`, STATUS.md (top, claims, known issues and next tasks), and
   [ROADMAP.md](ROADMAP.md) Stage 8, including all 13 owner-confirmed criteria.
2. Read SPAM.md's implementation notes and unchanged owner specification, especially
   installation reasons (§3), dependency resolution (§9) and transactions (§10).
3. Read decisions D-064–D-067, D-088, D-089, D-096 and D-097. Do not re-ask settled choices below.
4. Check the actual branch, working tree, PRs and latest CI before starting. Claim
   one task in STATUS.md. PR #100's CI blocker is resolved on `4855fbf`; recheck
   the checks if its head changes. The next implementation item is #7.

## Branches and review status

- Package format: [PR #98](https://github.com/Slopinux/slopinux/pull/98), branch
  `codex/spam-slpkg-format`, head `1b38bde`. It also includes the separate readiness
  test fix `bc8a1ea`; that is not a fix for an existing open issue.
- Core CLI: PR #100, branch `codex/spam-core`, head `4855fbf`; implementation
  commit `af3cb1a`, diagnostic commit `61c5d9c`, CI fix `4855fbf` (D-088).
  It is stacked on PR #98, with base `codex/spam-slpkg-format`, so its review shows
  only item #5. Both PRs are open and ready for review; neither is merged.
- The owner merges protected `main`. Merge #98 first, then retarget #100 to `main`
  **before deleting its base branch**. Never rewrite pushed history; merge updates.
- Item #6 is [PR #102](https://github.com/Slopinux/slopinux/pull/102), branch
  `codex/spam-dependencies`, based on #100 (`codex/spam-core`), ready for review.
  CI is pending. After #100 merges, retarget #102 to `main` before deleting
  its base branch. Keep the existing PR stack intact.
- Check the current head rather than assuming these recorded SHAs remain the tips.

## PR #100 CI workspace fix (D-088)

The original host failure was `unsafe state path ancestor` on the first empty
`list --json` under `/__w/slopinux/slopinux/build/test/spam-core/state`.
[Diagnostic run 47612710533](https://github.com/Slopinux/slopinux/actions/runs/47612710533)
printed actual container ownership: `slop` has uid/gid 1000, the checkout was
chowned to 1000, but `/__w` and `/__w/slopinux` both belong to uid/gid 1001,
mode 0755. SPAM correctly refuses these foreign-owned ancestors.

CI now copies the repository to `/home/slop/slopinux`, owned by `slop`, then runs
both the build and tests there. Artifacts come from that checkout's `build/`.
It neither changes the shared mount's ancestors nor weakens production checks.
A real-CLI empty-state probe checks the new path before the longer suites.
Host tests retain writable-ancestor refusal; the QEMU selftest recreates the
uid-1001 ancestor above uid 1000's private leaf, checks state/key refusal without
state creation, then verifies ordinary installation on a trusted path.

**CI validation:** [run 47613751542](https://github.com/Slopinux/slopinux/actions/runs/47613751542)
on `4855fbf5bf49c862fab01a490a0db6fee82a5751` completed successfully:

- [`make check`](https://github.com/Slopinux/slopinux/actions/runs/47613751542/job/145969084162):
  SUCCESS, including 539 core commands and clean-build reproducibility.
- [`make run-tests`](https://github.com/Slopinux/slopinux/actions/runs/47613751542/job/145969083851):
  SUCCESS, all 20 QEMU suites, including the expanded core image.
- Both early workspace trust probes and both report/log artifact uploads passed.
  The host resolver foreign-owner case retains its root-only SKIP; QEMU covers
  foreign-owned resolver files. Do not describe that host case as having run.

Local validation on 2026-12-06: full `make check` PASS (539 core commands, 2,875
unit checks, previous analysis/audit/fuzz/codec/extraction suites); targeted
`run-test-spam-core` PASS (27 checks). Full `make run-tests` PASS (all 20 suites,
including the expanded core image), final `make repro-check` PASS (two clean
builds including the modified image), Clippy/ELF audit PASS. Logs are
`build/pr100-check.log`, `build/pr100-qemu.log` and `build/pr100-repro.log`.
The local sandbox maps `/home` to uid 65534 and denies socket binds/fakeroot
fixture ownership; these full checks passed outside it, still confined to BUILD.
The diagnostic run used the **old** workflow setup and is historical failure
evidence, not the current CI result. The owner has marked #100 ready for review.
Inspect the latest [PR #100 checks](https://github.com/Slopinux/slopinux/pull/100/checks)
again after any head/base change; a pass applies only to the commit it tested.

`main`, merged in on 2026-12-06, adds a third CI job: `make check` as root (D-087).
It copies the checkout to `/root/slopinux` (owned by root) and
builds and tests there the same way; the root-only host cases that report SKIP in
the ordinary-user job (such as the resolver foreign-owner case) run there. The local
and CI evidence above predates that merge.

## What exists

| Item | Implementation | Location |
|---|---|---|
| #1 | Pinned no_std Rust build, C runtime FFI, allocator, panic handling, audits | `sloplibc/rust/`, Makefile, `scripts/elf-audit.py` |
| #2 | C SHA-512 and Ed25519; SHA-256 streaming API also public | `slopcrypto/` |
| #3 | TOML subset, JSON, versions and constraints | `spam/src/{toml,json,version}.rs` |
| #4 | Signed native indexed `.slpkg` v1, gzip/DEFLATE, verified safe extraction | `spam/src/{package,gzip,deflate,deflate_write,extract}.rs` |
| #5 | Real CLI, local install/update/remove, manifests, reasons/protection, queries, atomic generations | `spam/main.rs`, `spam/src/{cli,database,fs,store}.rs` |
| #6 | Local-candidate dependency resolver, constraints/capabilities/conflicts/cycles, graph queries and autoremove | `spam/src/{resolver,install}.rs`, CLI/store |
| #7–#14 | Not implemented | ROADMAP.md |

CLI commands: `install FILE --key FILE [--with FILE ...] [--with-optional]`,
`remove NAME`, `list`, `info NAME`, `owns PATH`, `files NAME`, `verify NAME`, `check`,
`mark-explicit NAME`, `mark-dependency NAME`, `protect NAME`, `unprotect NAME`,
`deps NAME`, `rdeps NAME`, `graph NAME` and `autoremove`. JSON and mutation dry-run
are implemented. Local install requires an explicitly trusted Ed25519 public key;
all supplied candidates use it. Installed candidates retain their accepted keys.
Current scope remains one active version per name and one default **user** profile.
System/named scopes, version selection, repositories, rollback/history and cleanup
are not implemented. Unsupported operations fail; there are no installation scripts.

## Settled architecture and invariants

The owner has accepted:

- Stage 8 implements the whole SPAM specification, before deferred Stage 7.
- Rust uses original C sloplibc/slopcrypto, no second runtime; crypto stays in C.
- TOML subset plus JSON; gzip; Ed25519 package trust independent of transport;
  local directories, then HTTP, then HTTPS. The original compiler is #14, with
  its scope still requiring owner agreement before starting.
- A native indexed package container with separate per-file gzip streams (D-096).
- A store plus atomic generations, rather than in-place files and an undo journal.
- Initially reject owner-unreadable regular files and owner-unreadable/unsearchable
  directories for user-profile installation; preserve package modes (D-097).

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

Bounds and exact on-disk fields are documented in SPAM.md/D-097. The database writes
version 2 (v1 remains readable), at most 8 MiB, 256 active packages and 4,096 manifest entries across them.
The archive bounds are 128 MiB compressed, 256 MiB unpacked and a 1 MiB index.

## Item #6 contracts and next implementation: item #7

D-089/SPAM.md document the owner-approved metadata and local candidate policy:
`name` or `name@CONSTRAINT`, `[package] provides = ['cap@VERSION']` and
`conflicts = ['name@CONSTRAINT']`, repeatable `--with FILE.slpkg`, opt-in
`--with-optional`. Build arrays are validated but kept separate until #11.
Installed candidates are preferred, then descending existing Version order,
name/archive digest. The requested archive is fixed; other installed names remain.
Every supplied archive is verified, including unused candidates. There is no
repository catalogue or implicit filesystem/network discovery.

Graphs are reconstructed from the signed retained archives and each record's
`with_optional` boolean. New databases are v2; v1 loads with optional false and is
not rewritten by reads. Optional selection/reasons/protection survive replacement;
new automatic packages are dependencies and only an explicit request promotes one.
Do not silently remove old database support. Constraints must keep using
`version.rs::VersionReq` and its pre-release rules.

`resolver::solve` selects a complete candidate set; `resolver::graph` reconstructs
actual acyclic provider edges, and `Graph::closure/reachable` drive queries and
autoremove. Explicit/protected roots retain their transitive closure. Remove
validates the remaining graph and may choose another already active virtual
provider. `install::Prepared` validates the complete plan, stages all chosen
objects, then calls `Store::publish` once. Never publish once per dependency.
Catalogue bounds: 512 entries, 4,096 aggregate metadata entries, 100,000 shared
search/provider attempts; supplied archives total 128 MiB. Bounds fail explicitly.

Next is **#7: multiple selectable versions, aliases, version selection and pinning**.
The current record/database/store assumes one active version per package name;
name uniqueness and the resolver's one-version constraint are deliberate #6 limits.
Plan a compatible schema and explicit active-version model before changing these.
Preserve complete dependency graphs, reasons/protection, signed metadata checks,
file ownership/link validation, atomic activation and v1/v2 readability. Named/system
profiles and ~/.local/bin integration are #8; repositories/keyrings are #9–#10.
Extend the generated inputs and fault matrices with any changed schema/commands.
Do not turn version selection into an untested alias or a successful no-op.

## Verification and workflow

Item #6 local evidence (2026-12-06): `make check` PASS with 2,952 unit checks,
nine 12,000-input fuzz families, 1,046 core commands, 186 C/12 Rust analysis,
ELF audits and clean-build reproducibility. The isolated version-check mutant was
caught (19 unit failures). Core QEMU PASS (39 ordinary-user checks); full `make run-tests` PASS, all 20
suites including the unit/core images and UBSan persistent root, no panic. Final
current-build core rerun PASS (1,046 commands); its CLI matches the clean build.
The alternate-provider mutant also failed its dedicated regression (one failure). Logs are `build/item6-check.log`,
`build/item6-core-current.log`, `build/item6-run-tests.log` and
`build/item6-mutant.log` / `build/item6-provider-mutant.log`. The earlier sandboxed
full QEMU attempt stopped at denied host fixture sockets; the successful complete
run used the normal host environment, with all outputs still under BUILD.

Prior item #5 **local** implementation validation, 2026-12-06 for `4855fbf`
(the item #6 evidence is in STATUS.md):

- `make check BUILD="$PWD/build/core-final-host"`: PASS, including 186 C sources,
  Clippy on 12 crates, audits, two-clean-build reproducibility, 2,875 unit checks,
  12,000 inputs per parser (eight parsers), and 539 core fixture/CLI commands.
- `make run-tests BUILD="$PWD/build/core-regression-qemu"
  KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180`: PASS, all 20 suites;
  the core image performs 27 checks as uid/gid 1000, including foreign-ancestor
  regressions, and executes an installed original Slopinux ELF. No kernel panic.
- Final `make repro-check BUILD="$PWD/build/core-final-host"`: PASS, two clean
  builds including the modified core selftest and initramfs. Targeted Clippy and
  ELF audit of that selftest also pass.
- Fault tests cover errors and self-SIGKILL at all 14 fresh-install and 9
  remove/reason checkpoints, plus a real EFBIG error. A deliberately broken
  premature-publication copy was caught during the initial implementation
  (`af3cb1a`). Do not reuse a baseline with a retained
  target object: it skips store creation; the suite now asserts all 14 checkpoints.

The green fixed-head CI run is linked above. These recorded checks were run during
the implementation/CI-fix work; these historical results do not validate the item #6 branch.
Do not report them as tests run in a new session. Logs are under `build/` and are
not committed.
Useful targeted commands are `make spam-core-run`, `make spam-unit-run`,
`make spam-fuzz-run`, `make clippy-spam-library clippy-spam`, and
`make run-test-spam-core KERNEL=...`.

Use stable rustc 1.96.0 or newer with matching Clippy (D-099), without Cargo or external crates. Make artifact targets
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

#81 stays open and non-blocking: `-N` packaging revisions are interpreted as
pre-releases (a new revision field needs owner approval). #79 (Ed25519 local
signature wipe), #80 (`BadSemver` names its cause) and #82 (cross-style pre-release
constraints documented and pinned in `spam-unit`) were fixed on `main` and came in
when `main` was merged into this stack on 2026-12-06.
PR #78's competing C sloppkg is closed without merging and was not reused. Networking
and resolver/TCP APIs from #67 are merged, as are #84–#88 fixes; do not duplicate
that work. HTTP must set its own I/O time limits and heap-allocate the 64 KiB
resolver buffer when #10 starts. Never close an issue merely because a different
component has a superficially similar regression.
