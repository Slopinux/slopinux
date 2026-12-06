# Status

Last updated: 2026-12-06. Only verified facts go here (see AGENTS.md §5).

**Stage 8 (SPAM, D-064):** work item #1 (Rust in the build, D-065) is done:
`make check` PASS 2026-12-05 (with Clippy on 3 crates, `rust-test-run` 8 cases, the
ELF audit self-test now 51 runs with the Rust cases and check 7, and `repro-check`
including `rust-test` and its initramfs) and `make run-tests
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS 2026-12-05 — all
sixteen QEMU suites, including `run-test-rust` (`rust-test: PASS (8 checks)` as PID 1,
then poweroff), no kernel panic. Work item #2 (SHA-512 and Ed25519 in slopcrypto,
D-066) is done: `make check` PASS 2026-12-05 (`slopcrypto-test-run` with the RFC 8032
and OpenSSL vectors in both builds, `make analyze` over 156 C sources, `repro-check`)
and `make run-tests` PASS 2026-12-05 (all sixteen QEMU suites, no kernel panic). Work
item #3 (TOML subset, JSON, versions and constraints, D-067) is done: `make check` PASS
2026-12-05 (`spam-unit-run` 543 checks, `spam-fuzz-run` 12,000 inputs per parser,
Clippy on 6 crates, `make analyze`, `repro-check` with `spam-unit`, `spam-fuzz` and the
`spam-unit` initramfs, `libc-test` with the new `bcmp`) and `make run-tests` PASS
2026-12-05 (all seventeen QEMU suites, including `run-test-spam-unit`; no kernel panic).
**Stage 8 #4 (D-086, 2026-12-06):** the owner chose a native indexed container.
`spam/` now implements the documented `.slpkg` v1 reader/writer, original bounded
Rust gzip/DEFLATE, whole-archive Ed25519 verification, per-file SHA-256 checksums,
and extraction into a fresh private directory through no-follow directory fds.
The library foundation now supports the #5 CLI described below. `make check` PASS this session:
`spam-unit` 2,848 checks; `spam-fuzz` 12,000 inputs each for JSON, TOML, versions,
constraints, gzip/DEFLATE and signed/unsigned packages; Python codec cross-checks
1,113; full extraction/layout tests 1,071 (single-bit mutation of every archive
byte changes no destination files). All test binaries pass the ELF audit, Clippy
covers 8 crates, C analysis covers 186 sources. A final `make repro-check` PASS
(two clean builds, including all four SPAM test binaries and the unit image).
`run-test-spam-unit` PASS in QEMU (2,848 checks, no panic, about 82 s under TCG);
its separate `SPAM_UNIT_TIMEOUT` defaults to 180 s. `make run-tests BUILD="$PWD/build/spam-qemu"
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS: all nineteen
QEMU suites, including regular/UBSan libc, all readiness/shutdown variants, both
network suites, login, both persistent-root suites and the SPAM unit image; no
kernel panic. Full logs: `build/spam-check.log`, `build/spam-qemu.log` and
`build/spam-repro-final.log`. Deliberately disabling gzip data CRC
or signature rejection in an isolated source copy made `spam-unit` fail as intended
(`build/reports/spam-mutants.txt`). Reusable SPAM handoff guidance is now in SPAM.md;
the outdated handoff was retired after #4. At the owner's request a current
[SPAM-HANDOFF.md](SPAM-HANDOFF.md) is restored in #100 for the next session.
#79–#82 remain open in *Known issues*.
**Stage 8 #5 (D-087, 2026-12-06):** the `spam` command is implemented on
`codex/spam-core`, based on still-open PR #98. The owner selected store objects
and atomic generation switching, and initially rejecting unreadable entries.
Commands: signed local install/update/remove, list/info, owns/files, verify/check,
mark-explicit/mark-dependency, protect/unprotect, JSON and dry-run. Database and
active files share a generation; the only commit point is renaming its pointer.
Mutations refuse dirty/unmanaged data and never delete old objects/generations.
`make check BUILD="$PWD/build/core-final-host"` PASS: `spam-unit` 2,875 checks,
`spam-fuzz` 12,000 inputs each for eight parsers (including database/arguments),
`spam-core` 535 fixture/CLI commands, 14 fresh-install and 9 remove/reason
checkpoints with errors and self-SIGKILL at each, actual EFBIG error, trusted-key
parent and merged-link regressions, plus every prior host suite. ELF audit
self-test 51 runs PASS; C analysis 186 sources and Clippy 12 crates PASS. Two clean
builds reproduce the CLI, fault/fixture/selftest binaries and core initramfs.
`make run-tests BUILD="$PWD/build/core-regression-qemu"
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS: all 20 QEMU
suites, no kernel panic. The new real-CLI integration has 24 checks as uid/gid
1000, including execution of an installed original ELF and absence of system
package state. An isolated premature-publication mutant was detected by the
install fault matrix (`build/core-atomic-mutant-result.txt`); working sources were
unchanged. Final logs:
`build/spam-core-check-final.log`, `build/spam-core-run-tests-final.log`;
reports under `build/core-final-host/reports/` and
`build/core-regression-qemu/reports/`. Dependency resolution/autoremove is implemented below (#6); version
selection (#7), system/named scopes and executable integration (#8), repositories
(#9–#10), build system and history/rollback/cleanup (#11–#12) remain unimplemented.
**PR #100 CI fix (2026-12-06, D-088):** diagnostic run
[47612710533](https://github.com/Slopinux/slopinux/actions/runs/47612710533)
confirmed that `/__w` and `/__w/slopinux` belong to uid/gid 1001, mode 0755,
while the test caller `slop` is uid/gid 1000. Chowning just the checkout cannot
satisfy SPAM's ancestor ownership checks. CI now copies the repository beneath
`/home/slop`, builds/tests there, and uploads reports from that checkout. A quick
real-CLI probe checks state-path trust before the long suites. Production trust
rules are unchanged. Host regressions cover writable ancestors above private
leaves; the QEMU selftest recreates the foreign-owned 0755 ancestor for both state
and keys, confirms refusal without creating state, then exercises normal installs.
Local `make check BUILD="$PWD/build/core-final-host"` PASS this session (539 core
commands, 2,875 unit checks, all prior suites); the targeted core QEMU image PASS
with 27 checks. Full `make run-tests BUILD="$PWD/build/core-regression-qemu"
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS: all 20 suites,
including the expanded core image, no panic. A final `make repro-check` PASS
(two clean builds, including the expanded core image); Clippy/ELF audit PASS.
Logs: `build/pr100-check.log`, `build/pr100-core-regression.log`,
`build/pr100-core-qemu-regression.log`, `build/pr100-qemu.log`,
`build/pr100-repro.log`. Local host/QEMU/repro checks need execution outside this
session's filesystem sandbox: it maps `/home` to foreign uid 65534, prevents
fakeroot fixture ownership, and blocks the network tests' localhost binds.
The fixed-head CI run [47613751542](https://github.com/Slopinux/slopinux/actions/runs/47613751542)
on `4855fbf` passed both jobs; #100 is ready for review. The diagnostic run above
is historical failure evidence. Check again if the PR head/base changes.
**Stage 8 #6 (D-089, 2026-12-06):** implemented on `codex/spam-dependencies`,
[PR #102](https://github.com/Slopinux/slopinux/pull/102), based on #100 (`4855fbf`);
CI is pending. The owner approved explicit
`--with FILE.slpkg` candidates and `name@CONSTRAINT` metadata, versioned
capabilities/conflicts, opt-in optional dependencies, and separate build requirements.
The bounded resolver prefers installed candidates and backtracks over supplied
versions/providers; it detects missing/incompatible dependencies, conflicts and
cycles. Signed retained archives reconstruct the complete per-state graph.
`deps`, `rdeps`, `graph`, safe explicit removal and reachability-based `autoremove`
are implemented. Explicit/protected roots retain their full dependency closure;
installs stage all chosen objects before one generation switch. Database v2 adds
only `with_optional`; v1 reads remain supported and do not rewrite old generations.
`make check` PASS this session: 2,952 unit checks; 12,000 generated inputs in each
of nine fuzz families, including an independent small resolver oracle; 1,046 core
fixture/CLI commands; prior codec/extraction suites; 186 C sources and 12 Rust
crates analysed; ELF audit self-tests (51); two clean builds byte-identical.
Fault tests include error and self-SIGKILL at all 24 three-package-install and
9 autoremove checkpoints, plus the original install/remove/reason matrices.
An isolated resolver with identity version checks deliberately disabled failed
19 unit checks, including the independent constraint oracle. Disabling alternate
provider expansion reproduced its specific cyclic-self-provider regression
(one unit failure). Both mutations were isolated; working sources were unchanged. Targeted ordinary-user core QEMU PASS, 39 checks, no panic. Full
`make run-tests BUILD="$PWD/build/item6-qemu"
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS: all 20 suites,
including the 2,952-check unit image, 39-check core image and final UBSan two-boot
persistent root; no kernel panic. Final current-build `make spam-core-run` also
PASS (1,046 commands); its CLI is byte-identical to the clean reproducibility build. Logs: `build/item6-check.log`,
`build/item6-core-current.log`, `build/item6-core-qemu.log`,
`build/item6-run-tests.log`, `build/item6-mutant.log`,
`build/item6-provider-mutant.log`. Current limits: one active
version per name/default user profile; no repository discovery or network fetch;
build arrays are validated but build-environment resolution remains #11. Next #7.
**Stage 8 #7 (D-090, 2026-12-06):** implemented on branch `stage8-7-versions`,
[PR #106](https://github.com/Slopinux/slopinux/pull/106), based on #102 (`c9b29bc`); CI is pending. The owner answered the version questions on 2026-12-06
(D-090). Several versions of one package are installed side by side; only each
name's default is merged into `current/tree/`, and a per-generation
`current/aliases/` directory of symlinks reaches every version (`xyz`, `xyz@1`,
`xyz@1.2`, `xyz@1.2.3`), published with the same single pointer rename and audited
like the tree. New commands `versions`, `current`, `use`, `pin`, `unpin`,
`list NAME`, `install NAME[@SERIES]` (installed and `--with` archives only);
every NAME argument accepts `NAME@SPEC`. Install adds instead of replacing;
dependencies may use any matching version, and installing a dependency never
moves an existing default, but `autoremove` can remove a default whose reason is
`dependency` (an unreachable dependency, or a newer installed version serves the
requirement) and then promotes the newest remaining version, as its plan says
(owner answer A in D-090: kept); database
format 3 is the only format read (formats 1/2 give an explicit error, superseding
D-089's v1 readability); deps/rdeps/graph print `name@version`.
**Local evidence only (this Mac, test VM under TCG; full `make check`/`make
run-tests` are left to CI on the PR):** `make -j6 all` and Clippy for the `spam`
library, `spam`, `spam-unit`, `spam-fuzz` and `spam-core-selftest` PASS;
`spam-unit` PASS 3,040 checks; `spam-fuzz` PASS, 12,000 inputs in each of twelve
families (new: `NAME@SPEC`, alias selection against a brute-force oracle,
multi-version resolver against a subset-enumeration oracle); `spam-core` PASS,
2,485 commands, including error and self-SIGKILL at all 15 checkpoints of
installing a second version and all 10 of `use`, `pin` and removing one of two
versions, plus the earlier matrices with the new `aliases-written` checkpoint
(install 15, dependency install 25, remove/reason/autoremove 10);
`run-test-spam-core` PASS, 60 checks as uid/gid 1000 (two versions run through
alias paths, `use` changes `current/tree/bin/hello`, pin, removal of both), no
panic. Isolated mutants outside the repository: dropping the release preference
in series selection failed 5 unit checks and the alias fuzz oracle; letting a
dependency install steal the default failed 2 unit checks and `spam-core`.
Not run locally: `make check`, `make run-tests`, `make repro-check`, `make
analyze` (owner's rule for this machine); no new binaries were added, so the
audit/repro lists are unchanged.
**PR #106 review fixes (2026-12-06, D-090 "Review fixes"):** a pinned version is
refused for removal also when it is its name's only version (before, `remove`
dropped it and its pin); refused mutations of installed records (`remove`, `use`,
`pin`, `unpin`, marks, protection) no longer create a missing state directory;
`versions`/`current`/`files`/transaction paths use the normalised state path.
Fail-before in the test VM: `spam-unit` FAIL 1 of 3,041 (pinned only version),
`spam-core` FAIL on the `--root DIR//state/` path case, and a direct reproduction
showed `pin xyz` + `remove xyz` exit 0 and a refused `use xyz@1` creating
`.lock`, `generations/`, `store/`. **Local results after the fixes** (this Mac,
test VM under TCG): `make -j4 all` and Clippy for the `spam` library, `spam`,
`spam-unit` and `spam-core-selftest` PASS; `spam-unit` PASS 3,041 checks;
`spam-core` PASS 2,548 commands (remove and reason matrices now asserted at
exactly 10 checkpoints each, install 15); `run-test-spam-core` PASS, 64 checks,
no panic. `spam-fuzz` was not rerun. D, F, G and H were confirmed as implemented
on 2026-12-06 (D-090).
**Owner answers A, B, C, E (2026-12-06, D-090):** A, C and E keep the behaviour;
B changes `remove`: a series matching more than one installed version
(`remove xyz@1` with 1.1.0 and 1.2.3) is refused `ambiguous` with the matching
versions listed and no change, also under `--dry-run`; a series matching one
version, an exact version, or an exact version equal to the series key (generic
`1`) still removes it. No open questions remain for #7. Fail-before in the test
VM (new tests, old code): `spam-unit` FAIL 1 of 3,045 (series remove not
ambiguous), `spam-core` FAIL (`remove xyz@1` exit 0, removed 1.2.3). **Local
results after the change** (this Mac, test VM under TCG): `make -j4 all` and
Clippy for the `spam` library, `spam` and `spam-unit` PASS; `spam-unit` PASS
3,045 checks; `spam-core` PASS 2,569 commands. Not rerun: `spam-fuzz` (no fuzz
family covers the remove rule; `select` is unchanged), `run-test-spam-core`,
`make check`, `make run-tests`. Next #8.
**PR #106 CI (read 2026-12-06 with `gh pr checks 106`):** the original head `95ddef3` passed
both jobs (run 47669804966). The current head `41fe185` (run 47671844813) was still
running when read: `make check` and `make run-tests` both pending; not waited for.
**Stage 8 #8 (D-093, 2026-12-06):** implemented on branch `stage8-8-profiles`, based
on PR #106 (merged up to `1e3c1be`; `main` was not yet merged into #106 at that
point). The owner answered the scope/profile questions (D-093 decisions 1–13).
User scope `~/.local/share/spam` with `~/.local/bin` links SPAM records and never
uses for foreign entries; system scope `/var/lib/spam` (root, 0755/0644), root's
default without a flag; `--system` as a user is `permission`; named profiles
(`profile list/create/remove`, `--profile`) with their own database, defaults,
pins, reasons and aliases over one shared store per scope and one scope-wide lock;
the layout of #5–#7 is refused (`unsupported-layout`); decision 10 refuses system
packages not readable by all (and anything group/other-writable); `login`'s `PATH`
is `~/.local/bin:/var/lib/spam/profiles/default/current/tree/bin:/bin`, slopinit's
is unchanged. **Local evidence only** (this Mac, test VM under TCG; full `make
check`/`make run-tests` are left to CI): `make -j4 all` and Clippy for the `spam`
library, `spam`, `spam-unit`, `spam-fuzz`, `spam-fault`, `spam-core-fixture` and
`spam-core-selftest` PASS; after merging #106's head: `spam-unit` PASS 3,131
checks as `slop` and as root; `spam-core` PASS 3,506 commands as `slop` (new
matrices with an error and a self-SIGKILL at every checkpoint: install into a named
profile 15, install adding a link 19, remove deleting a link 14, `profile create`
6, `profile remove` 4) and 3,084 as root (HOME/`~/.local/bin` cases reported as
SKIP, `/var/lib/spam` unchanged); `run-test-spam-core` PASS 112 checks, no panic;
`slopuser-auth-test` PASS 45 checks (before the merge; unchanged by it).
`spam-fuzz` PASS, fifteen families × 12,000 inputs, before the merge (runner,
115 s) and after it (binary run directly, 126 s under TCG): under emulation the
runner's 120 s limit is too short and it timed out twice after the merge; CI runs
natively. New families: profile names 2,765 accepted, link plans 2,597, link
records 3,064. Isolated mutants outside the repository: link
creation overwriting a foreign entry failed `spam-unit` (3 checks), the link-plan
fuzz oracle and `spam-core`; every profile collapsing into `default` failed
`spam-core` (criterion 6). Not run locally: `make check`, `make run-tests`,
`make repro-check`, `make analyze`, `run-test-login`.
**Latest completed stage:** 6 — System management. Items #1–#9 are implemented and tested,
including the real ext4 root image and the two-boot integration suite, and acceptance
criteria 1–9 are met with the evidence below. Criterion 8's UBSan trap builds now exist for
`libc-test`, `slopcrypto`, `slopinit`, `slopctl`, `slopbox`, `slopuser`, `passwd`, `login`,
Slopsh and `sloplogd`; they pass the ELF audit, the host suites and the UBSan QEMU images
(D-056). The owner declared Stages 2, 3, 4 and 6 complete on 2026-12-05 (D-063).
`passwd` has an attributed partial independent review (D-059); D-048 still requires a
full independent review before `passwd` is called production-ready, which is not a
Stage 6 criterion. Stages 1–5 remain complete (see the Stage 3–5 checklists and
[SLOPSH.md](SLOPSH.md)).
**Stage 9 (networking)** was started early at the owner's request (D-068) and meets its
criteria on branch `claude/stage-9-implementation-2b5f80`. `slopnet` provides interfaces,
addresses, routes, the boot configuration, a resolver, ping, connect, check and a DHCPv4
client ([SLOPNET.md](SLOPNET.md)), and two new QEMU suites boot it with a virtio card.
After the PR #67 review (D-074), name resolution and a TCP connect with a time limit are
a re-entrant sloplibc API (`slopresolv.h`) that `slopnet` and Stage 8's `spam` share, and
they are tested as an ordinary user. The owners declare a stage complete (D-063); these
results come from the emulated setup of D-070; see the Stage 9 checklist.
**Issues #84–#88** (follow-ups to the PR #67 re-review, D-084) are fixed on branch
`claude/issues-84-88-resolution-c977ce`: host cases that expect `EPERM` are skipped when
the user is root or holds the capability; the system's `/etc/resolv.conf` and
`/etc/hosts` may belong to a service account; `slopnet` writes `resolv.conf` with an
explicit mode and `fsync`; `slopresolv.h` documents the missing I/O time limit. Evidence
is in the Stage 9 checklist.
**CI (D-085):** `.github/workflows/ci.yml` runs `make check` and `make run-tests` on
every PR and push to `main` in an Arch container pinned to the Arch Linux Archive
snapshot 2026/12/05. First GitHub runner result, 2026-12-05, commit `587c721`, run
https://github.com/diffiii/slopinux/actions/runs/47577471456 (on the PR author's fork;
PR #92 itself got no run on `Slopinux/slopinux`, cause not established; pull requests
from forks pushed after the workflow reached `main` do get runs here, e.g. #91's runs
47580298124 and 47581240349, both PASS): `make check` PASS in 9 min 39 s (the job
11 min 7 s, with 45 s of uncached package install), including `slopsh-fuzz`
with all 12,288 inputs, `analyze` over 184 C sources and 6 crates, and the 51-run ELF
audit self-test; `make run-tests TIMEOUT=300` PASS in 6 min 3 s (job 7 min 30 s), all
nineteen QEMU suites on kernel 7.3.6-zen1-2-zen, TCG (the runner offers `/dev/kvm`,
which `main`'s QEMU scripts do not use yet), no kernel panic. The only SKIPs are the
ones an ordinary user gets locally: the `resolv-host-test` foreign-owner case (needs
root) and the PID 1 pseudo-terminal checks inside `libc-test` in QEMU. Second run,
commit `f69f714` (`TIMEOUT=120`, cached packages), run
https://github.com/diffiii/slopinux/actions/runs/47578626963: both jobs PASS, `make
check` 7 min 14 s (job 8 min 2 s), `make run-tests` 5 min 28 s (job 6 min 25 s), the
slowest suite (UBSan console login) about 45 s from its start including the image
build, so every boot stays well inside 120 s. **First run on `Slopinux/slopinux`:**
the push of the #92 merge (commit `b35cab0`), run
https://github.com/Slopinux/slopinux/actions/runs/47579883604, 2026-12-05: both jobs
PASS, `make check` printed `check: PASS` (job 8 min 17 s, only SKIP the
`resolv-host-test` root-only case), `make run-tests` with `TIMEOUT=120` under TCG
(job 9 min 3 s).
**Builds:** `make check` PASS 2026-12-05 (environment, slophello, the libc test suite with
the default and debug allocator, each with and without UBSan traps, including 16,962
generated maths cases, UBSan trap probes now scanning every `*-ubsan` binary,
maths constants regenerated and compared, initramfs and its newc/symlink/device
checks, reproducibility of every test binary, both Stage 6 disk images, the UBSan
component binaries and all ten initramfs archives, allocator debug mode, `-fanalyzer`
over 150 sources, ELF audit and its 19 self-tests, the 117-check slopinit
parser/reconciliation suite, the shared configuration parser and its 10,000-input fuzz
suite, `journal-test`, the journal-record fuzz corpus (10,000 inputs, three builds),
`sloplog-test` (47 checks in the regular and UBSan builds), the logfwd partial-record
test, the Slopbox (208 checks in the regular and UBSan builds) and
Slopsh host suites (160 tests each on the regular and UBSan builds), the slopuser/account,
hash/lock and scratch-root `passwd` suites (regular and UBSan builds), the 55-check
login initramfs check, and the Slopsh lexer/parser corpus (12,288 inputs, 12,122
distinct, no crash, trap or timeout)). Reports are under `build/reports/`.
**Boots:** `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180`
PASS 2026-12-05 — all fifteen QEMU suites: slophello, libc-test, libc-test-ubsan, the
five slopinit images (normal poweroff, `slopctl reboot`, SIGTERM poweroff, SIGINT
reboot, no journal daemon), the interactive Slopsh image (49 checks), the console-login
image (35 checks), the Stage 6 #1 ext4 disk probe, the Stage 6 #9 two-boot root
integration (33 checks), and the three UBSan images: `run-test-slopinit-ubsan` (144
selftest checks), `run-test-login-ubsan` (35 checks) and `run-test-stage6-system-ubsan`
(33 checks, two boots). Every suite prints on `ttyS0`, ends the VM through `reboot(2)`
or the requested reboot, and has no `Kernel panic`. The slopinit suite exercises mounts,
console, environment, service ordering, restart, stop timeout, `slopctl`, enable/disable,
notify readiness and timeout, reload, required-unit failure, `enable --now`, per-service
identity and environment, the journal, orphan reaping, Slopbox smoke, Slopsh `-c`, kernel
shebang execution and text pipes and redirections (also in the `nolog` image), and
shutdown.
**Stage 6 #1:** `make run-test-stage6-disk KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`
PASS 2026-12-04 — two boots of a 64 MiB ext4 image on virtio; the first wrote
`/persist/marker`, the second verified it, both powered down with no kernel panic; report
`build/reports/stage6-disk-20261204T212955Z-1124686.txt` (D-046). The image and probe
binary are part of `repro-check`; the real slopinit root image is #9.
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
**Stage 6 #3:** `make slopuser-test-run` PASS 2026-12-05 — add/delete users and
groups, lock/unlock, PBKDF2 password set, duplicate names/UIDs/GIDs (including a
second uid/gid 0), root and primary-group deletion refusal, a held `flock` (a second
writer blocked until release), modes 0644/0644/0600, the 0600 lock file, a read-only
database failure with no partial entry, exact 4 KiB line acceptance and over-4 KiB
rejection, and best-effort rollback after an injected `ENOSPC` on each of the three
writes for both add and delete. The production binary's non-root refusal checks the
exact diagnostic. `make libc-test-run` PASS 2026-12-05 also covers the exact 4 KiB
parser boundary and the 256/257-group list limit. `make check` PASS 2026-12-05
(host suites; the QEMU runner skipped its cases because
`/boot/vmlinuz-linux-zen` is absent on this host), and `make analyze` PASS
2026-12-05 (136 sources). Rollback cannot repair a process kill or power loss between the
three renames, or a rollback write that itself fails; the home directory is not
removed (D-051).
**Stage 6 #4:** `make slopinit-test-run` PASS 2026-12-05 (117 checks include `user`/
`group` parsing, `getpwnam`/`getgrnam` resolution, the passwd home/shell fields, missing
and duplicate accounts, invalid names and the group-without-user rule); `make
slopinit-initramfs-test` PASS 2026-12-05 (104 checks include mode 0644 `/etc/passwd` and
`/etc/group`, the fixed test accounts and the mode 0600 root-only fixture); `make
run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz` PASS 2026-12-05 — all fifteen
suites, including `run-test-slopinit`, whose service runs as uid 1000 with gid 1002 and
supplementary group 1001, gets `HOME`/`USER`/`LOGNAME`/`SHELL` from the passwd entry,
cannot read the root-only file or regain root, and whose missing-user, missing-group and
256-group `initgroups` failure units fail without ending PID 1. The Stage 6 #9 service
runs as alice (uid 1000) on the ext4 root. Reports in `build/reports/`.
**Stage 6 #5a:** `make slopcrypto-test-run` PASS 2026-12-04 — SHA-256 (empty, `abc`,
two-block and one-million-`a` vectors), HMAC-SHA256 (RFC 4231 cases 1–4 and 6),
PBKDF2-HMAC-SHA256 (RFC 6070-derived SHA-256 vectors, c=1/2/4096, 40-byte output, embedded NUL and error paths),
`getrandom` and the constant-time comparison, in the normal and UBSan-trap builds
(`slopcrypto-test` and `slopcrypto-test-ubsan` pass the ELF audit). `make analyze`
PASS 2026-12-04 (133 sources).
**Stage 6 #5b:** `getty`, `login`, the setuid-root `passwd` and the passwd-backed
`id`/`whoami` are implemented (D-048). `make check` PASS 2026-12-05: 150 analysed
sources, `slopuser-auth-test` 31 hash/lock checks, the scratch-root `passwd` suite in its
regular and UBSan-trap builds, Slopbox 208 checks (regular and UBSan), Slopsh 160 tests,
`sloplog-test` 49 checks (regular and UBSan, including a second ingest writer, `/dev/log`
credentials, rate limiting and persistence), the 55-check login archive, and `repro-check`
comparing ten initramfs archives, the UBSan binaries and both Stage 6 disk images.
`passwd` has an attributed partial independent review (D-059); a full one is still
required before calling it production-ready (D-048). `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz` PASS
2026-12-05: all fifteen QEMU suites, including the 35-check console-login suite (also in
the UBSan image; unknown/wrong/locked logins, 2-second delay, no password echo, environment,
passwd-backed `id`/`whoami`, `pwd`, terminal, setuid `passwd` cross-user and
old-password refusals, password change, logout, root login, failure journal and clean
poweroff), with no `Kernel panic`.
**Stage 6 #6:** `make libc-test-run` PASS 2026-12-04 (all four host builds, including the
parser syntax, limit, diagnostic and callback-stop tests), `make slopinit-test-run`
PASS 2026-12-04 (including `file:line` unit diagnostics and CRLF units) and
`make config-fuzz` PASS 2026-12-04 — 10,000 generated configuration inputs (seed
`0x6C0F`), parsed in the debug, UBSan-trap and default builds under 90 s each (30,000
parses, no crash, trap or timeout; report in `build/reports/config-fuzz-*.txt`). The
unit parser now uses sloplibc's shared `key = value` parser (D-049). `sloplogd` also
uses it for `/etc/slop/sloplog.conf`; the host suite still checks both a value error and
a syntax error with `file:line`.
**Stage 6 #7:** `make sloplog-test` PASS 2026-12-05 (47 checks: filters, tail, follow,
a malformed managed record, two ingest writers, a daemon restart, truncated-tail
recovery, rotation, `/dev/log` uid/gid and ident sanitization, spoofing, oversized
datagrams, per-uid rate limiting, injected write/fsync failures and config diagnostics);
`journal-test` PASS in the same suite (record format, CRC32C, recovery, rotation,
injected `ENOSPC`/`EIO`). `make journal-fuzz` PASS 2026-12-05: 10,000 generated record
files (seed `0x6A11`, 1,424 valid records decoded) in the debug, UBSan-trap and default
builds, with no crash, trap or timeout (D-058). `run-test-slopinit` PASS 2026-12-05 checks `/dev/log` mode
0666 root:root, the 0600 journal file, a `/dev/log` record's uid/gid, and records that
survive a `sloplogd` restart. `run-test-stage6-system` PASS 2026-12-05 returns a boot-1
record from `sloplog` in boot 2, proving the on-disk journal survives a reboot (D-053).
**Stage 6 #8:** `make slopinit-test-run` PASS 2026-12-05 (117 checks include `type =
notify`, `ready_timeout`, definition equality and the reconciliation plan) and
`make run-test-slopinit KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`
PASS 2026-12-05 — readiness and its timeout, the 0600 socket owned by the service,
cross-session readiness rejection, full/named reload, the required-unit failure cascade,
`enable --now`, and the rest of the suite with no kernel panic. The journal query in the
cascade check now reads the last 20 `slopinit` records so the 4 KiB capture cannot hide
the message (D-052).
**Stage 6 #8 (UBSan builds):** implemented 2026-12-05 (D-056). `slopinit-ubsan`,
`slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan`, `slopuser-ubsan`, `login-ubsan`,
`passwd-ubsan`, `slopuser-test-ubsan` and `passwd-test-ubsan` compile every component
object with `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`, link the
UBSan sloplibc and the original `_start` and pass the ELF audit; `ubsan-trap-run` now
scans every `build/bin/*-ubsan` for traps, sanitizer-runtime symbols and a UBSan
sloplibc (and no plain sloplibc/slopcrypto). `make check` PASS 2026-12-05 ran the
Slopbox (208 checks), slopuser, scratch-root passwd and sloplogd (47 checks) suites
against the UBSan builds; reports `build/reports/slopbox-20261205T022730Z-2444538.txt`,
`slopuser-20261205T022812Z-2470576.txt`, `passwd-20261205T022834Z-2474295.txt` and
`sloplog-20261205T022730Z-2443802.txt`. `make repro-check` PASS
`build/reports/repro-20261205T022856Z-2478131.txt` compares every UBSan and journal-fuzz binary between
two clean builds. The UBSan QEMU runs are `run-test-slopinit-ubsan` (144 selftest checks,
log `build/logs/qemu-test-20261205T014405Z-2317214.log`), `run-test-login-ubsan` (35
checks, report `build/reports/login-console-20261205T014426Z-2317487.txt`) and
`run-test-stage6-system-ubsan` (33 checks on the ext4 root, report
`build/reports/stage6-system-20261205T014533Z-2318360.txt`); none trapped and none had a
kernel panic. The UBSan build is slower because the dummy PBKDF2 work on a failed login is
instrumented; the UBSan stage6 suite uses 60 s for the failure and 90 s for a login
prompt, while the normal suite keeps 15 s/30 s.
**Stage 6 #9:** `make run-test-stage6-system KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz
TIMEOUT=180` PASS 2026-12-05 (33 checks; report
`build/reports/stage6-system-20261205T005641Z-2215287.txt`). The image is the real
256 MiB ext4 root on virtio (`build/stage6-root.img`, SHA-256
`e6f1189b11078721d55c020edb27bac0823e247289042ea7c18563c49cc8d4de`), built with a fixed
UUID and hash seed and `SOURCE_DATE_EPOCH=0`; two clean builds are byte-identical.
Boot 1 logs in as root, creates bob (uid 1001, gid 1001), sets his password through a
pipe and writes a managed `stage6boot` record. Boot 2 proves the console is a login
prompt (a typed command is a user name and fails), logs in as bob and then as alice,
checks passwd-backed `id`/`whoami`, reads the per-user service's alice identity file,
then logs in as root and returns the boot-1 record with `sloplog -u stage6boot` and the
service record with `sloplog -u userdemo`. Both boots power off cleanly with no kernel
panic. The test-only `stage6-journal-record` writer is audited and in `repro-check`.

## In progress

| Agent / model | Since | Task |
|---|---|---|
| — | — | no active claim |

## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

| Component | State | Implemented | Missing | Builds | Tests | Known problems | Next task |
|---|---|---|---|---|---|---|---|
| build system | UNIT-TESTED | `Makefile` (`all`, `check`, `check-env`, `slophello-test`, `libc-test-run`, `libc-test-debug`, `malloc-debug`, `malloc-debug-run`, `libc-test-ubsan`, `libc-test-ubsan-debug`, `malloc-debug-ubsan`, `ubsan-trap`, `ubsan-trap-run`, `ubsan-components`, `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan`, `slopuser-ubsan`, `slopuser-test-ubsan`, `login-ubsan`, `passwd-ubsan`, `passwd-test-ubsan`, `libc-test-ubsan-initramfs`, `run-test-libc-ubsan`, `run-qemu-test`, `math-consts-check`, `analyze`, `analyze-test`, `mkcpio-test`, `hostcaps-test`, `slopinit`, `slopctl`, `sloplogd`, `sloplog`, `journal-test`, `journal-fuzz`, `journal-fuzz-run`, `slopinit-test`, `slopinit-selftest`, `slopinit-test-service`, `logfwd-test`, `logfwd-test-run`, `slopbox`, `slopbox-test`, `slopbox-guard-test`, `slopbox-ps-race-test`, `slopsh`, `slopsh-test`, `slopsh-bench`, `userdb-fuzz`, `config-fuzz`, `slopcrypto-test`, `slopcrypto-test-ubsan`, `slopcrypto-test-run`, `slopuser`, `slopuser-test`, `slopuser-test-run`, `getty`, `login`, `passwd`, `passwd-test`, `slopuser-auth-test`, `slopuser-auth-test-run`, `passwd-test-run`, `login-initramfs[-test]`, `slopinit-initramfs[-test]`, `slopinit-reboot/sigterm/sigint-initramfs`, `slopinit-nolog-initramfs`, `slopsh-initramfs`, `slopinit-test-run`, `sloplog-test`, `sloplog-test-ubsan`, `slopbox-test-ubsan`, `slopuser-test-ubsan-run`, `passwd-test-ubsan-run`, `stage6-disk-test`, `stage6-disk-image`, `run-test-stage6-disk`, `stage6-journal-record`, `stage6-root-image`, `stage6-root-image-ubsan`, `slopinit-ubsan-initramfs`, `login-ubsan-initramfs`, `run-test-stage6-system`, `run-test-slopinit-ubsan`, `run-test-login-ubsan`, `run-test-stage6-system-ubsan`, `initramfs`, `libc-test-initramfs`, `run`, `run-login`, `run-slophello`, `run-slopsh`, `run-test`, `run-test-libc`, `run-test-slopinit[-reboot\|-sigterm\|-sigint\|-nolog]`, `run-test-slopsh`, `run-test-login`, `run-tests`, `repro-check`, `clean`; Stage 9: `slopnet`, `slopnet-test`, `slopnet-parser-test`, `slopnet-unit`, `slopnet-fuzz`, `slopnet-initramfs`, `slopnet-dhcp-initramfs`, `run-test-slopnet`, `run-test-slopnet-dhcp`), `scripts/kernel-module.py` (D-071), `scripts/check-env.sh`, `scripts/build-step.sh` logging, per-suite reports | image/ISO targets (Stage 10) | n/a | ok 2026-12-05 (`make check`; both Stage 6 disk images, ten initramfs archives, every UBSan component binary and every test binary compared and reproduced; the journal fuzz corpus passes in three builds; three UBSan QEMU suites PASS; missing-tool paths exit 1) | kernel default is Arch `linux-zen` specific (`KERNEL=` elsewhere, D-010) | keep audit coverage |
| Stage 6 root image | SYSTEM-TESTED | `scripts/make-stage6-root-image.sh`, `scripts/make-disk-image.sh --tree`, `config/slop/services-stage6`, `config/slop/stage6-overlay`, `tests/stage6/journal-record.c`; 256 MiB ext4 on virtio with slopinit, slopuser, getty/login, sloplogd, Slopbox/Slopsh, alice/root fixtures and a per-user service | larger root, independent review | ok 2026-12-05 (ELF audits; fixed UUID/hash seed and `SOURCE_DATE_EPOCH=0`; reproducible) | `run-test-stage6-system` 33 checks PASS 2026-12-05 across two boots, and the same suite PASS with the UBSan image; `repro-check` compares the normal image byte for byte | fixture passwords/salts are public test data; the image is a test system, not a deployment recipe | Stage 7; an independent review of the setuid tools |
| ELF audit | UNIT-TESTED | `scripts/elf-audit.py` (seven checks of ARCHITECTURE.md §4.1; check 7 and `--rust-sysroot` added by Stage 8 #1, D-065), wired into `make`; audits slophello, libc-test, libc-test-debug, libc-test-ubsan, libc-test-ubsan-debug, malloc-debug, malloc-debug-ubsan, ubsan-trap, slopinit, slopctl, sloplogd, sloplog, journal-test, slopbox, slopbox-guard-test, slopbox-ps-race-test, slopsh, slopsh-fault-test, slopuser, slopuser-test, getty, login, passwd, passwd-test, slopuser-auth-test, slopcrypto-test, slopcrypto-test-ubsan, logfwd-test, slopinit-test, slopinit-selftest, slopinit-test-service, slopnet, slopnet-parser-test, resolv-test, stage6-disk-test, stage6-journal-record, journal-fuzz, journal-fuzz-debug, journal-fuzz-ubsan, slopinit-ubsan, slopctl-ubsan, sloplogd-ubsan, slopbox-ubsan, slopuser-ubsan, slopuser-test-ubsan, login-ubsan, passwd-ubsan, passwd-test-ubsan, rust-test, spam, spam-unit, spam-fuzz, spam-codec, spam-package, spam-core-fixture, spam-fault, spam-core-selftest, the C probe and the Rust probe; self-tests in `scripts/tests/` | — | n/a | ok 2026-12-05 (51 audit runs plus parser unit tests, including the Rust cases (std linked dynamically and statically, runtime rlib placement, look-alike/symlink/fake-sysroot paths) and check 7 (foreign, unlisted and file-local helpers, two-line map entries, a probe without `memcpy` must not link); including the two Stage 6 test binaries; dynamic, static-CRT/libgcc, missing/unreadable/no-LOAD map, dotted/double-slash, unrecognised/malformed LOAD, relocation and hex-size cases rejected) | linker scripts are outside the map check | audit every new binary |
| sloplibc | UNIT-TESTED | x86_64 `_start` (argc/argv/envp), C startup (environ, auxv, `main(argc, argv, envp)`), raw syscall entry and range check, `write`, `getpid` (`pid_t`), `_exit`, `slop_reboot`, `brk`; `access`; process control (`fork` `execve` `waitpid` `wait4` `dup2` `pipe` `pipe2` `setsid` `setpgid` `getpgrp`), signals (`sigemptyset` `sigfillset` `sigaddset` `sigdelset` `sigismember` `sigprocmask` `signalfd` `kill`, `sigaction` for SIG_DFL/SIG_IGN only, D-030), terminals (`tcgetattr` `tcsetattr` `tcgetpgrp` `tcsetpgrp`), `times`; filesystem (`chdir` `getcwd` `mkdir` `rmdir` `mknod` `chmod` `chown` `rename` `link` `symlink` `readlink` `utimensat` `umask` `sync` `mount` `umount2` `statfs` `fstatfs` `ftruncate`), `getuid`/`getgid`/`geteuid`/`getegid`, the `setuid`/`setgid`/`setreuid`/`setregid`/`setresuid`/`setresgid` family with `seteuid`/`setegid`, `getgroups`/`setgroups`/`initgroups`, `ioctl`/`isatty` (`sys/ioctl.h`, Stage 6 #2b), `uname`, `klogctl`, Unix sockets and `poll`, `setsockopt`/`getsockopt`/`recvmsg` with `SO_PASSCRED`, `SO_PEERCRED`, `SCM_CREDENTIALS` and `struct ucred` (Stage 6 #7/#8), `opendir`/`readdir`/`closedir`; user/group/shadow database (`getpwnam` `getpwuid` `getgrnam` `getgrgid` `getspnam`, bounded `/etc/passwd` `/etc/group` `/etc/shadow` parsers, headers `pwd.h` `grp.h` `shadow.h`, Stage 6 #2a, parser limits D-047); shared `key = value` configuration parser (`slopconfig.h`, bounded file/line, `file:line` diagnostics, Stage 6 #6, D-049); file wrappers (`open` `read` `close` `lseek` `unlink` `stat` `fstat` `lstat`); stdio streams and the printf family (integers, strings, pointers, exact floating point; D-015) with flush after `main`; environment (`getenv` `setenv` `unsetenv`), `exit`/`atexit`/`abort`, exact maths basics and integer arithmetic, transcendental maths in `float`/`double`/`long double` with error below 1 ulp (`exp exp2 expm1 log log2 log10 log1p pow sin cos tan asin acos atan atan2 sinh cosh tanh hypot cbrt` and the exact helpers `frexp ldexp scalbn modf`; D-018), `<time.h>` with time zones (POSIX TZ strings and TZif files; D-016); `memcpy`/`memmove`/`memset`/`memcmp`/`bcmp`/`memchr`; string functions (`strlen` `strcpy` `strncpy` `strcmp` `strncmp` `strcat` `strchr` `strrchr` `strstr` `strtok` `strtok_r` `strdup` `strerror`); `<ctype.h>` (C locale, D-014); `malloc`/`calloc`/`realloc`/`free` (brk, first-fit, coalescing) with an opt-in debug mode (canaries from the requested size, poison, double-free/realloc-freed detection); `errno` with the values these functions report; `stddef`/`stdarg`/`errno`/`stdlib`/`string`/`ctype`/`stdio`/`fcntl`/`unistd`/`math`/`time`/`signal`/`poll`/`dirent`/`sys/types`/`sys/stat`/`sys/reboot`/`sys/wait`/`sys/signalfd`/`sys/socket`/`sys/un`/`sys/mount`/`sys/utsname`/`sys/statfs`/`sys/klog`/`sys/ioctl` headers | other C17 maths functions (`erf`, `tgamma`, `asinh`, `fma`, …) and `float`/`long double` variants of the D-016 basics (outside the agreed scope, D-018); `mount`/`umount2` are exercised by slopinit and slopbox in QEMU | ok 2026-12-05 | `libc-test` checks startup/envp/auxv, syscalls, memory functions, string functions, ctype (every value from EOF to 255 against reference lists), file wrappers, user/group/shadow parsers (valid, missing, malformed, over-long, embedded NUL, members and shadow fields; all four host builds and the default/UBSan builds in QEMU), identity syscalls (every set*id family, getresuid/getresgid, forked setuid/setgroups/initgroups, fail-closed initgroups on a missing/untrusted group file, group-list bounds, PTY isatty/TIOCGWINSZ/TIOCSWINSZ/TIOCSCTTY and non-terminal ioctl errors), `ftruncate`, `getsockopt(SO_PEERCRED)`, the shared parser's syntax/limit/diagnostic/callback tests and a 10,000-input configuration fuzz corpus in the debug, UBSan and default builds, a 10,000-file identity-database fuzz corpus in the same three builds, printf formatting (10,561 generated floating-point cases), stdio streams, environment, maths (5,282 generated cases for the D-016 basics; 16,962 for the D-018 functions in all three types), time (gmtime, strftime, localtime and mktime against 24 zones, hostile and fuzzed TZif files) and the heap (split adjacency, odd-size alignment, forced realloc move and shrink, zeroing, ENOMEM including PTRDIFF_MAX and a low RLIMIT_AS, coalescing) on the host and in QEMU; `libc-test-debug` runs the same suite against the debug allocator; `libc-test-ubsan` and `libc-test-ubsan-debug` run it with sloplibc and the tests built with UBSan traps (D-017; default allocator on the host and in QEMU, debug allocator on the host), with no trap hit; `ubsan-trap` proves eight kinds of undefined behaviour trap with SIGILL, plus an overflow inside sloplibc's `abs` (nine probes); `malloc-debug` proves canary overflow (including alignment slack), double free, write-after-free and realloc-after-free detection; `make analyze` covers all C sources and both allocator builds | default build has no canaries (debug mode is opt-in); no thread safety (`strtok`, stdio, the environment, time zones and userdb keep static state); `EINTR` paths untested until signals exist; the error tests' deliberate fd misuse is exempt from three `-fanalyzer` fd checks (`DELIBERATE_FD_MISUSE_BEGIN/END` in `libc-test-file.c`); the D-018 maths functions take about 0.6–1.4 µs per call | add helpers as later components need them |
| sloplibc Rust interface (`sloplibc/rust/`) | SYSTEM-TESTED | crate `sloplibc` (D-065): hand-written C declarations (`ffi`), global allocator over `malloc`/`realloc`/`free` with over-aligned blocks, panic handler (one line, SIGABRT), aborting `rust_eh_personality`/`_Unwind_Resume`, `write_all`, `outln!`/`errln!` returning `Result<(), Errno>`, byte-string `args`, `entry!` | further socket/build declarations as later items need them; #4 added extraction/crypto, #5 stat/dirent, directory, process and identity FFI | ok 2026-12-05 (`rust-test` and the Rust probe pass the ELF audit with `--rust-sysroot`, 7/7 checks) | `rust-test-run` (8 cases: checks, raw-byte arguments, panic/overflow/out-of-memory abort lines at exact source positions, closed stdout exit 1, usage, no host paths), `run-test-rust` as PID 1 in QEMU, Clippy with `undocumented_unsafe_blocks`, `repro-check` | allocation failure in infallible APIs is a panic (abort), by design (D-065) | Stage 8 #2 onward |
| slophello | SYSTEM-TESTED | banner, `--fail` exit variant, PID 1 power-off | — | ok 2026-12-02 | host exact-output/exit test ok; `make run-test` PASS 2026-12-02 | Stage 1 fixture only | replaced by slopinit in Stage 3 |
| slopinit | SYSTEM-TESTED | PID 1 mounts `/proc` `/sys` `/dev` `/run` `/tmp`, opens `/dev/console` for fds 0–2, sets `PATH`/`HOME`/`USER`/`SHELL`/`TERM`/`PWD`, blocks signals and reads them through `signalfd`, reaps children and orphans, loads units through sloplibc's shared parser from available/ and enabled/ symlinks (D-049), orders `after`/`requires`, starts `simple`/`oneshot`/`notify` units, restarts per policy with backoff, enforces `start_timeout` (oneshot default 30 s, 0 disables) and `ready_timeout` (notify default 30 s, 1–3600 s; a missed deadline is final, D-052, D-061), abandons a start wait when SIGTERM/SIGINT is pending (D-061), drains every service while waiting, stops process groups with SIGTERM then SIGKILL after `stop_timeout`, forwards stdout/stderr to sloplogd through a bounded non-blocking buffer, serves `/run/slop/control.sock` (`slopctl list/status/start/stop/restart/enable/disable/poweroff/reboot/reload/--now`), hands `console = interactive` units the console's tty as stdin/stdout/stderr and controlling terminal (D-025), resolves per-unit `user`/`group` names through `getpwnam`/`getgrnam` at load, sets the child's `HOME`/`USER`/`LOGNAME`/`SHELL` from the passwd entry and drops identity with `initgroups`/`setgroups`, `setgid`, `setuid` before `exec` (Stage 6 #4, D-050), stops a running dependent when its required unit fails after boot (D-052), and powers off/reboots on command or SIGTERM/SIGINT | socket activation, targets, cgroups | ok 2026-12-05 (ELF audit) | `slopinit-test` 118 host checks (console/user/group parsing, resolution, missing accounts, duplicate keys, invalid names, `type = notify`, `ready_timeout`, definition equality and the reload plan); `logfwd-test` 4 checks; QEMU `run-test-slopinit` (poweroff), `-reboot`, `-sigterm`, `-sigint`, `-nolog` and `run-test-slopsh` PASS 2026-12-05, including start times out, busy-output drain, restart cancellation, Slopbox smoke, `sloplog -f`, notify readiness/timeout, cross-session rejection, reload, required-unit failure, `enable --now`, the 0600 readiness socket, and service identity/environment checks; `run-test-slopinit-ubsan` PASS 2026-12-05 (144 selftest checks); the Stage 6 #9 ext4 image runs logger, getty and a per-user service PASS 2026-12-05; reports in `build/reports/` | root-only control/journal sockets; no cgroups | Stage 7 |
| sloplog | SYSTEM-TESTED | `sloplogd`: checksummed append-only journal in `/var/log/slop/` with `fsync`, truncated-tail recovery, rotation (`max_file_size` 1 MiB, `keep_files` 4), sequence continuation, up to four root-only ingest clients and the query socket (0600), `/dev/log` datagram socket root:root 0666 with `SO_PASSCRED`/`SCM_CREDENTIALS`, sanitized idents, 4 KiB datagram limit, per-uid token bucket (100/s, burst 200), spoof/oversize/rate/credential counters, root-owned config through the shared parser (D-053); `sloplog`: `-u`, `-i`, `-n`, `-f`, cursor queries; `login` failure records use the fixed service name `login` (D-048) | kernel log capture, structured priorities, independent review | ok 2026-12-05 (ELF audit) | host `sloplog-test` 49 checks in the regular and UBSan builds (filters, tail, follow, malformed records, a second ingest writer not displacing PID 1, restart, truncated tail, rotation, `/dev/log` credentials/ident/spoofing/oversize/rate, write-failure accounting, config diagnostics, no daemon) plus `journal-test` (record format, CRC32C, recovery, rotation, injected `ENOSPC`/`EIO`); QEMU journal checks in `run-test-slopinit`; the Stage 6 #9 suite returns a boot-1 record after reboot | query responses block the daemon while being written; no kernel log capture | Stage 7 (kernel log capture, priorities) |
| slopbox | INTEGRATION-TESTED | multi-call `slopbox` dispatcher; `ls mkdir rmdir rm cp mv ln readlink stat touch chmod chown echo cat head tail wc printf uname env date id whoami find grep sort ps kill df mount umount dmesg insmod sleep` (`insmod` and `sleep` added in Stage 9, D-071/D-072); command symlinks in the image; libc `getcwd`/`rename`/`link`/`chown`/`getuid`/`getgid`/`uname`/`utimensat`/`strrchr`/`strerror`/`statfs`/`fstatfs`/`klogctl`; passwd/group-backed `id`/`whoami` (Stage 6 #5b) | recursive `cp`, symbolic `chmod`, regex `grep`, `kill` process groups, `mount` fstab/listing, richer `ps` options | ok 2026-12-05 (ELF audit) | host `slopbox-test` 208 checks in the regular and UBSan builds (2026-12-05) plus `slopbox-guard-test` (18 path cases) plus `slopbox-ps-race-test` (deterministic ps exit race, 7 checks), including the PR #16 regressions, the issue #26 regression (empty and all-hidden `ls` directories succeed silently; `ls -a` shows the hidden entry; a missing path still reports its real error) and success/error paths for every new command; QEMU slopinit selftest runs `find`, `grep`, `sort -n`, `ps`, `kill -0`, `df`, a real tmpfs `mount`/`umount` pair and `dmesg`, plus the earlier command smoke checks; the login suite resolves `uid=1000(alice)` and `whoami` -> `alice` | `grep` is fixed-string; a pattern with BRE metacharacters needs `-F`; `sort -n` compares a decimal numeric prefix (no exponent); `ps` prints the kernel `comm`; `df` uses the path as the filesystem name; `dmesg` needs CAP_SYSLOG; `mount`/`umount` host tests cover usage only (QEMU mounts tmpfs) | Stage 7 for the remaining subsets |
| Slopsh | SYSTEM-TESTED (implemented subset) | shared script/prompt parser, quoting and parameters, local/exported variables, command lists, PATH lookup, foreground execution, kernel shebang, language version marker, concurrent text pipes, ordered file and fd redirections, `&&`/`\|\|`, `$(...)` command substitution, pathname expansion (`*` `?` `[...]`, classes), commands spanning lines with a `> ` continuation prompt (Stage 5 #4, D-027), `if`/`while`/`until`/`for`/`case`, `!`, subshells, `{ ...; }`, functions with `return` and `local`, `break`/`continue`, `cd`, here-documents (Stage 5 #5, D-028), `true`, `false`, `test` and `[` (Stage 5 #12, D-029), background lists and `$!`, `wait`, `trap` (EXIT and signals), job control with `jobs`, `fg`, `bg`, Ctrl-C and Ctrl-Z (Stage 5 #6, D-030), `"$@"`/`$*` (Stage 5 #7, D-031); prefix assignments (`x=1 cmd`), `readonly`, `exec` and `command` with `-p`/`-v`/`-V` (Stage 5 #13 PR 1, D-034), `set --` and the variable listing, `shift`, `eval`, `.` and `times` (PR 2, D-035), the `set` options `-abCefhmnuvx`, `-o` names with `ignoreeof`, `nolog`, `pipefail`, `set -o`/`+o` listings, `$-`, `>|` and the same options at invocation (PR 3, D-036), the `${...}` operators `:-` `-` `:=` `=` `:?` `?` `:+` `+` `%` `%%` `#` `##` and `${#x}`, tilde expansion with `~NAME` from `/etc/passwd` (PR 4, D-037), arithmetic `$((...))` on signed 64-bit integers with overflow errors (PR 5, D-038), `read` (`-r`, `-d`), `umask` (octal, symbolic, `-S`), `getopts` and `OPTIND` (PR 6, D-039), and `logout [STATUS]` as an extension synonym for `exit` (Stage 6 #5b, D-048); POSIX table and deviations in SLOPSH.md | rest of Phase 2 and Phase 5 (Stage 5), Phases 3, 4 and 6 (Stage 11); see [SLOPSH.md](SLOPSH.md) and [ROADMAP.md](ROADMAP.md#stage-5--slopsh) | ok 2026-12-05 (ELF audit, reproducibility) | 160 host tests (with the regression tests for the findings of three rounds of 2026-12-04 reviews of #31–#36; third round: `command exec` keeping prefix assignments temporary, a backslash-newline inside a tilde-prefix, Ctrl-C in `read` after a backslash on a byte-at-a-time terminal; second round: comment-only `.` files, a loop condition's status when it unwinds (also `while return 3`), `set -x` lines written with one write (a stress test of 200 traced pipeline stages), tilde expansion across a backslash-newline, `$(($x))` with the lowest 64-bit value, `read` escapes of newline and NUL; first round: `exec` redirections all or nothing, `$?` at the start of a `.` file, `set -e` on a compound command's own redirection, a 100-level budget for nested `${...}`/`$((...))` that ended a stack overflow, tilde only after the first `=`, the lowest 64-bit value in arithmetic variables, `read`'s terminator, `getopts` resets) including `read` (splitting, escapes, continuation, end of file, byte-by-byte input, Ctrl-C at the prompt), `umask` (octal, symbolic, `-S`, a new file's mode), `getopts` (grouped options, arguments, silent mode, `OPTIND` reset) with their errors, and the criterion-10 script `posix.sl`, which the QEMU self-test also runs through its `#!` line in all five slopinit images; arithmetic (every operator and base, variables, assignment operators, short-circuiting, nested expansions, 26 error cases including overflow, division by zero, shifts and nesting, `set -u`, in loops, here-documents, `case` and operator words; also run once on a UBSan-trap build of Slopsh with no trap); also every `${...}` operator with and without `:` (only the needed word expanded, words with blanks, quotes, newlines and `}`), assignments and errors through them (readonly, positional, interactive recovery), lengths and pattern removal (bytes, quoted and expanded pattern parts), `set -u` with operators, operator syntax errors, operators in here-documents and `case`, tilde expansion (assignments, quoting, `HOME` unset, `~NAME`); also every `set` option (the `-e` exemptions, `-u` errors in each kind of word, `-x` trace format and `PS4`, `-C` with `>|` and devices, `-a`, `pipefail`, `-v` and `-n` scripts), the option listings read back, `$-`, invocation options and their errors, a shebang option, and on a pseudo-terminal `set +m`/`-m`, `set -b`, `ignoreeof`, `-n`, `-u` and `-e`; also `set` operands and the listing read back, `shift`, `eval` (joining, `break` and `exit` through it, syntax errors ending a script), `.` (PATH search, `return`, nesting, syntax errors with file positions, unreadable and missing files), `times` format, `eval`/`.` nesting under a 1 MiB stack and interactive recovery from their syntax errors, prefix assignments for programs, functions, regular and special builtins and with no command name, readonly variables (listing read back, every refusal, assignment errors ending a script, interactive recovery), `exec` with and without a command (126/127, kept descriptors, failed exec restoring descriptors and the signal mask on a pseudo-terminal), `command` and its `-v`/`-V`/`-p` errors, and malformed pipe/redirection input, injected close/restore failures, and success and error paths for globbing, substitution, `&&`/`\|\|`, multiline input, every compound command, functions, `local`, `cd`, here-documents and every `test`/`[` operator and usage error, background lists, `wait`, `jobs`, traps (EXIT, ignore, reset, listing, errors, `trap '' CHLD`, a CHLD action with a command, a job ending during a CHLD action), the 1,024-job limit and, on a pseudo-terminal, Ctrl-C, Ctrl-Z, `fg`, `bg`, job specs and terminal modes, plus nesting limits and deep recursion through nested bodies under a 1 MiB stack; all five slopinit QEMU suites run Slopsh and Slopbox together, including a two-line glob/substitution/`&&` command and a multi-line function with `local`, `cd`, `for`, `case`, a subshell and a here-document, and `test` device, directory and root permission checks; `run-test-slopsh` types into an interactive prompt on the QEMU console, including a two-line command, Ctrl-C at the prompt and on `cat`, an INT trap, `cat &`, `jobs`, `fg` and Ctrl-Z | 256 words and redirections per simple command; user fds 0–9; no backquotes (full list in SLOPSH.md, "Deviations from POSIX"); `set -o vi` waits for the line editor, `-h` and `nolog` have no effect, `PS4` is not expanded, and `set -u` errors in a program's own redirections fail only that command (D-036); `export` of an unset readonly name is an error (D-034); `.` takes one operand (D-035); physical `cd` only; no `kill` builtin or job listing in subshells (D-030); no field splitting (by design, D-027) or structured pipes; `test` takes at most four arguments (no `-a`/`-o`) and checks `-r`/`-w`/`-x` with the real IDs (D-029) | Stage 7 (bugs and known issues, D-032) |
| Slopsh editor (Stage 5 #8/#9) | SYSTEM-TESTED | inline and multiline editing, searchable session history and private bounded snapshots, `PATH` and file completion, `TERM=dumb` fallback (D-040); lexical highlighting, explicit history-suggestion acceptance and `$HOME/.slopsh.conf` (D-042); UTF-8 letters shown and edited whole, NUL keystrokes ignored, only the visible suggestion accepted, unusable config reported (D-044) | — | ok 2026-12-04 (ELF audit, reproducibility) | PTY editor cases in both host suites; new cases cover colours, suggestions and config, including script output/status parity; D-044 regression tests (NUL keystroke, visible suggestion on a 30-column terminal, UTF-8 editing and escapes, untrusted config diagnostics) failed before the fix; serial history recall, multiline and job-control checks in QEMU | only narrow Latin/Greek/Cyrillic/currency UTF-8 is shown as text (others `\xNN`); the prompt-width guard has no test while prompts are fixed; literal-word completion and lexical colouring; see [editing reference](SLOPSH.md#interactive-editing-and-history) | Stage 5 #11 |
| Slopsh UBSan and lexer/parser suite (Stage 5 #10) | UNIT-TESTED | `slopsh-ubsan`, `slopsh-test-ubsan`, `slopsh-fuzz` (D-041) | — | ok 2026-12-04 (ELF audits) | 149 host tests including instrumented fault injection; 12,288 generated syntax-only inputs (12,122 distinct, seed `0x5a10`) in 5.08 s, plus line/word limits and NUL checks; scratch checks confirmed the runner rejects SIGILL, SIGSEGV and expiry of the per-input timeout | — | keep both test targets in `make check` |
| SPAM (`spam`) | SYSTEM-TESTED (local subset; #7 and #8 by targeted local suites, full CI pending) | library/CLI (D-064, D-067, D-086, D-087, D-089, D-090, D-093), signed packages, gzip, local dependency transactions, atomic generations, reasons/protection, deps/rdeps/graph, autoremove, ownership and verification, several versions per name with aliases, use/current/versions, pin/unpin, user and system scopes, named profiles (`profile list/create/remove`, `--profile`), `~/.local/bin` links, system profile on the login `PATH` | work items #9–#14 | ok 2026-12-06 (#6: audits, Clippy, clean-build reproducibility; #7: build and Clippy of the SPAM crates locally) | #8 local (after merging #106's head `1e3c1be`): unit 3,131 (as `slop` and as root); fifteen fuzz families × 12,000 PASS (binary 126 s under TCG); core 3,506 commands as `slop`, 3,084 as root with two explicit SKIPs; core QEMU 112 checks PASS (system scope as root, uid 1000 through the login `PATH`). #7 local: unit 3,040; core 2,485 commands; core QEMU 60 checks PASS. #6: codec 1,113; extraction 1,071; all 20 QEMU suites PASS | bounded in-memory parsing/search; no repositories; old objects/generations and removed profiles retained (cleanup #12); `--user` refused for root and `--system` queries refused for users until D-093 questions I/J are answered | #9 part 2: repository integration |
| slopcrypto | UNIT-TESTED | SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256, `getrandom`, constant-time comparison (Stage 6 #5a), public streaming SHA-256 (D-086); SHA-512 and Ed25519 key derivation, signing and strict verification (Stage 8 #2, D-066: cofactorless, rejects S >= L, non-canonical encodings and small-order keys and R); `slopcrypto-test` and its UBSan-trap build pass the ELF audit | TLS primitives (Stage 8 #13) | ok 2026-12-05 (ELF audits) | `slopcrypto-test` vectors: FIPS 180-4 SHA-256 (empty, abc, two-block, one-million-a), RFC 4231 HMAC cases 1-4/6 with the official case 4 message, RFC 7914 §11 PBKDF2-HMAC-SHA256 (c=1 and c=80000, dkLen=64), hashlib-computed PBKDF2 c=1/2/4096 and empty-salt, 40-byte and embedded-NUL outputs, error paths, getrandom and constant-time compare; FIPS 180-4 SHA-512 examples and padding boundaries; RFC 8032 §7.1 Ed25519 vectors (TEST 1, 2, 3, 1024, SHA(abc)), 64 OpenSSL cross-check vectors and the rejection cases of D-066; streaming SHA-512 in 1-, 63-, 127-, 129- and 1000-byte chunks; the curve constants against their definitions; signing into an overlapping buffer; the abort on an over-long reduction input; a disassembly check that the field select is branch-free and the scalar multiplication branches only on its loop; normal and UBSan-trap builds (0.16 s / 0.28 s); `make analyze` clean; report in `build/reports/slopcrypto-*.txt` | not independently reviewed; PBKDF2 reuses the HMAC key state (D-060: 600,000 iterations 0.23 s on the host) and `slop_wipe` clears key material; Ed25519 timing independence is by construction (no secret-dependent branch or index) and branch-checked in the disassembly, not measured | Stage 8: SPAM signature use (#4, #9) |
| slopnet | SYSTEM-TESTED | `slopnet link`/`addr`/`route` over rtnetlink (IPv4 and IPv6), `up` (boot configuration from `/etc/slop/slopnet/IFACE.conf`, D-072), `ping` (ICMP/ICMPv6, ping or raw socket), `connect` (TCP over every address, sloplibc `slop_tcp_connect`), `lookup` (sloplibc `slop_resolve`: `/etc/hosts`, then DNS A/AAAA over UDP with retries and TCP fallback, D-073, D-074), `check`, `dhcp` (DHCPv4 client: select, request, renew, rebind, expiry, NAK; D-073); bounds-checked cursor parsers for netlink and DHCP (the cursor and the DNS parser are in sloplibc, D-069, D-074); interface files parsed by the shared configuration parser (D-049); `network` and `dhcp` units in the test images; reference in [SLOPNET.md](SLOPNET.md) | IPv6 autoconfiguration of our own, DHCPv6, search domains, EDNS, DNSSEC, DHCP INIT-REBOOT/DECLINE/relays, firewall, network-listening services (out of Stage 9 scope) | ok 2026-12-05 (ELF audit, reproducibility) | 2026-12-05 after merging `main` (Stage 8 #1), emulated setup of D-070: `slopnet-test` 136 host checks (every subcommand's success, usage-error and failure paths, the `lookup` command line against a scripted DNS server, the shared parser's limits); `slopnet-unit` 85 hand-made netlink/DHCP cases including the DHCP client on a simulated clock, with UBSan traps; `slopnet-fuzz` 12,000 inputs per parser (24,000 checks; 6,562 netlink and 3,862 DHCP inputs rejected, no trap or timeout); the resolver's own suites `resolv-unit` (115 checks), `resolv-fuzz` (12,000 DNS replies, 4,367 malformed) and `resolv-host-test` (72 checks, as an ordinary user); QEMU `run-test-slopnet` 59 guest checks and `run-test-slopnet-dhcp` 28, each including 9 run as `sloptest` (uid 1000): DNS and `/etc/hosts` lookups, two TCP connections, and a refused `addr add`; the host side saw 6 and 4 TCP connections and 13 DNS queries over UDP and TCP; both PASS; 2026-12-05 after the fixes for #84–#88 (D-084): `slopnet-test` 150 checks (with the `resolv.conf` writer cases and the capability guard), `hostcaps-test` 164, `run-test-slopnet` 84 and `run-test-slopnet-dhcp` 47 guest checks (with the `resolv.conf` owner and umask checks), all PASS | built and tested only in the emulated setup of D-070; the network images need the booting kernel's modules (D-071) | Stage 10 |
| slopuser | SYSTEM-TESTED | `slopuser` add/del users and groups, lock/unlock, PBKDF2 password set; atomic `fsync`+rename writes under `flock`; snapshots and best-effort rollback of multi-file edits; duplicate UID/GID and primary-group protections; test binary with `--root` and write-fault injection | a real disk-full run | ok 2026-12-05 (ELF audits) | `slopuser-test` host suite in the regular and UBSan-trap test builds: users, groups, password hash, lock/unlock, duplicate names/UIDs/GIDs and a second uid/gid 0, root/primary-gid/group-gid-0 deletion refusal, held-`flock` contention, modes, read-only `/etc`, exact 4 KiB line and rejection above it, injected-`ENOSPC` rollback for add and delete, missing-user `passwd`/lock/unlock, exact production non-root diagnostic; `libc-test` also covers the 4 KiB parser boundary and 256/257-group lists; the Stage 6 #9 boot-1 root session creates bob (uid 1001) and sets his password on ext4; reports in `build/reports/` | rollback cannot repair a kill or power loss between renames or a failed restore write, and a created home directory is not removed (D-051); `ENOSPC` is injected, not a full disk; test build only for `--root` | Stage 7 for the real disk-full case |
| getty/login | SYSTEM-TESTED (RAM initramfs and ext4 root) | `getty` ttyS0 prompt, `login` strict PBKDF2 verification with constant-time compare, unknown/locked/malformed failures with dummy work and a two-second delay, root-only `login` journal records, fresh `HOME`/`SHELL`/`USER`/`LOGNAME`/`PATH`/`TERM`/`PWD` (`PATH` = `~/.local/bin`, the system SPAM profile's bin, `/bin`; D-093), `setgroups`/`setgid`/`setuid`, home chdir, controlling-terminal shell exec, getty restart after logout (D-048); the ext4 root image boots the same getty/login and requires credentials before any shell | successful-session journal records, login accounting/expiry, independent review | ok 2026-12-05 (ELF audits) | `slopuser-auth-test` 45 checks (31 file/hash, 14 login `PATH`; local 2026-12-06 in the test VM); the new `run-test-login` `PATH` check is left to CI; `run-test-login` 35 QEMU checks (unknown/wrong/locked, timing, no echo, environment, passwd-backed `id`/`whoami`, `pwd`, `/dev/ttyS0`, setuid `passwd`, password change, logout, root login, `sloplog -u login`, clean poweroff), and `run-test-login-ubsan` repeats all 35 with the UBSan login/passwd/shell; `run-test-stage6-system` 33 checks on ext4: login prompt before any shell, a typed command is refused, bob (created in boot 1) and alice both log in, `id`/`whoami`, and root-only journal queries after reboot | test accounts/salts are public test data; no `su`, PAM or session accounting | Stage 7; independent review |
| passwd | SYSTEM-TESTED (RAM initramfs and ext4 root) | only setuid-root binary, mode 4755; real-uid target selection, old-password re-authentication for non-root, root any-account changes, locked refusal, safe `/etc`/passwd/shadow metadata checks, whole-database validation, `flock`, random-suffix temp with checked `fchown`/`fchmod`, `fsync`+rename+directory `fsync`, privilege drop and ID verification, no external commands (D-048, D-057); installed 4755 in the Stage 6 #9 ext4 image | non-blocking residuals from the independent review (conditional supplementary-group test, no QEMU `%u:%g` assertion, SIGKILL temp); no password-quality/length policy | ok 2026-12-05 (ELF audit) | `passwd-test` scratch-root suite (regular and UBSan-trap test builds): setuid refusal, wrong/correct old password, cross-user refusal, root change, locked account, symlink/hard-link/writable/unreadable/corrupt shadow, mode 0600/no temp file, injected `setgroups`/`setgid`/`setuid` failures; `run-test-login` and `run-test-login-ubsan` exercise the real 4755 path and password change; `run-test-stage6-system-ubsan` changes bob's password as root | test build relaxes the root-owner checks for its scratch files (D-051 integration note); production successful drop is checked by `auth_check_privileges`; closed fds 0–2 are filled with `/dev/null` first (D-059); attributed partial independent review D-059; a full review is required before calling it production-ready (D-048) | Stage 7 for the residuals |

"Builds" and "Tests" give the result of the last real run with its date, e.g.
`ok 2026-12-03` or `FAIL 2026-12-03 (see build/reports/…)`, never a guess.

### sloplibc functions

Stage 8 #5 also adds C `fdopendir` (adopt fd on success, retain caller ownership
on error), with success/EOF/close/bad-fd/non-directory cases in libc-test-fs, all
four host builds and both QEMU builds. Rust stat/dirent ABI offsets are checked at
compile time; variable getdents records are bounded in Rust before reading names.

Directory-relative filesystem calls added for Stage 8 #4 (D-086): `openat`,
`mkdirat`, `fstatat`, `unlinkat`, `renameat`, `symlinkat`, `readlinkat`. The
`libc-test-fs` cases cover relative descriptors, AT_FDCWD, no-follow links, rename,
removal and invalid descriptors in all four host builds and both QEMU builds.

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
| `getrandom` (`sys/random.h`) | implemented (Stage 9 #4); the only getrandom wrapper: slopcrypto's `slop_getrandom` loops over it (D-074) | `libc-test-inet.c`: full-length reads, two reads differ, zero length, non-blocking read, EFAULT and EINVAL (bad flags); mutation-checked; host and QEMU; `slopcrypto-test` checks the fill loop (4,096 bytes, NULL) |
| `slop_resolve` `slop_resolve_text` `slop_resolv_conf_read` `slop_tcp_connect` `slop_tcp_connect_addrs` (`slopresolv.h`); `slop_cur_*` (`slopcursor.h`) | implemented (review of PR #67, D-074): re-entrant, caller buffers, overall time limit, eight distinct statuses with fixed texts; hosts/resolv.conf refused unless regular, ≤ 64 KiB, owned by root or the caller and not group/world-writable; TCP over every address with an equal share of the time; blocking close-on-exec socket returned | `resolv-test unit` (DNS names, queries and replies, argument checks, status texts) and `fuzz` (12,000 replies) with UBSan traps; `resolv-host-test` (scripted DNS server and loopback TCP servers, as an ordinary user); `slopnet` uses them in its host and QEMU suites, where the `usercheck` unit repeats lookup and TCP as uid 1000 |
| `finit_module` (`sys/module.h`) | implemented (Stage 9, D-071) | `libc-test-fs.c`: `finit_module` EPERM unprivileged, EBADF, EINVAL for an unknown flag, ENOEXEC for a non-module as root; `slopbox insmod` loads the virtio network modules in the QEMU network suites |
| `strrchr` `strerror` | implemented | `libc-test-string.c` (last separator, NUL, absent; known and unknown errno text) on the host and in QEMU |
| `mount` `umount2` | implemented | slopinit mounts and unmounts `/proc` `/sys` `/dev` `/run` `/tmp` in every slopinit QEMU suite; no host test |
| `socket` `socketpair` `bind` `listen` `accept` `accept4` `connect` `shutdown` `send` `recv` `poll` | implemented | `libc-test-socket.c` (pair I/O, poll, shutdown/EOF, named socket, EADDRINUSE, missing path) on the host and in QEMU; slopinit's control and journal sockets in QEMU |
| `setsockopt` `recvmsg` (`msghdr`, `cmsghdr`, `ucred`, `CMSG_*`) | implemented | `libc-test-socket.c`: `SO_PASSCRED` on a datagram pair, `SCM_CREDENTIALS` pid/uid/gid, EBADF on both wrappers; used by `/dev/log` in QEMU |
| `fsync` `fdatasync` `ftruncate` | implemented | `libc-test-file.c`: shrink, grow with a zero-filled hole, EINVAL and EBADF; `fsync`/`fdatasync` are used by the journal and identity writers |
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
| `errno` (storage and the values the functions above report) | partial, accepted by the owner (D-062): defines the codes sloplibc functions report (37 on 2026-12-05); more are added with the first function that reports them | `libc-test` |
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
  2026-12-03; D-018 maths scope, 2026-12-03; D-062 `errno` subset, 2026-12-05)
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
- [x] 6. UBSan shell and fault-injection variant pass ELF audits and all 160 tests; 12,288
  lexer/parser inputs (12,122 distinct) produced no crash, trap or timeout.
- [x] 7. `run-test-slopsh` drives `make run` through 49 serial checks including redirection,
  globbing, a function with a here-document, history and job control, then `slopctl poweroff`
  with no kernel panic. The same driver rejects the previous default (`make run` with the
  service self-test image).
- [x] 8. `make slopsh-bench` ran on 2026-12-04; results are in the [implementation reports](SLOPSH.md#implementation-reports).
- [x] 9. `make check` and all QEMU suites (ten on 2026-12-05) passed; the Stage 5 runs passed on 2026-12-04.
- [x] 10. The Stage 5 #13 features are in the host suite and the POSIX table; the
  criterion-10 script passes in the five slopinit self-test images (D-039).

## Stage 6 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Real Stage 6 ext4 root on virtio: `run-test-stage6-system` PASS 2026-12-05
  boots the 256 MiB writable root twice; boot 1 creates bob and a journal record, boot 2
  logs him in and returns the record with `sloplog`. The earlier #1 marker probe
  (`run-test-stage6-disk`) also PASS 2026-12-04 (D-046).
- [x] 2. User/group/shadow database (2a), identity syscalls (2b) and the 10,000-input
  fuzz suite (2c) PASS 2026-12-04; `slopuser` writers, modes, atomicity, rollback,
  lock contention and injected `ENOSPC` PASS 2026-12-05 (D-051).
- [x] 3. Per-service `user`/`group`, passwd-derived environment, no path back to root,
  privilege-drop failure fails only the unit (2026-12-05, D-050; host parser tests and
  `run-test-slopinit` identity checks PASS). The QEMU service proves it runs as uid 1000
  with the configured gid and supplementary group, receives `HOME`/`USER`/`LOGNAME`/
  `SHELL` from the passwd entry, cannot read a 0600 root-only file and cannot
  `setuid(0)`/`setgid(0)`; units with a missing user or group fail while PID 1 keeps
  serving the control socket. A user in 256 supplementary groups makes `initgroups` fail
  with `E2BIG`; the child exits 127 before `exec`, only that unit is failed, and the
  journal records `initgroups failed: errno 7`.
- [x] 4. `login`/`passwd` on `ttyS0`, PBKDF2 vectors, locked accounts, correct
  environment and controlling terminal, 2-second failure delay and journal record:
  PASS 2026-12-05 (D-048; `run-test-login` 35 checks and the scratch-root/hash host
  suites; `passwd` is the only 4755 file in the login image).
- [x] 5. Persistent journal with recovery, rotation, credential-checked `/dev/log`
  and rate limiting PASS 2026-12-05 (D-053); `run-test-stage6-system` returns a boot-1
  record after a reboot, closing the post-reboot query criterion.
- [x] 6. One shared parser used by slopinit units and `/etc/slop/sloplog.conf`, with
  `file:line` diagnostics and a 10,000-input fuzz suite PASS 2026-12-05 (D-049; the
  journal's local parser was replaced in #9). Parser tests pass on the host and in QEMU.
- [x] 7. Readiness, `slopctl reload`, required-unit failure policy and `enable --now`:
  PASS 2026-12-05 (D-052; host parser/reconciliation checks and `run-test-slopinit`
  readiness, timeout, reload and required-failure checks)
- [x] 8. `make check`, `make run-tests` (fifteen QEMU suites), `make analyze`, the ELF
  audit, `repro-check`, the userdb/config fuzz suites, `journal-fuzz` (10,000 cases,
  1,424 valid records, three builds; D-058), `slopsh-fuzz` and the UBSan trap builds of
  `libc-test`, `slopcrypto`, `slopinit`, `slopctl`, `slopbox`, `slopuser`, `passwd`,
  `login`, Slopsh and `sloplogd` PASS 2026-12-05 (D-056). The UBSan binaries are
  exercised by the host suites and by `run-test-slopinit-ubsan`, `run-test-login-ubsan`
  and `run-test-stage6-system-ubsan`; `repro-check` compares all of them. `passwd` has an
  attributed partial independent review (D-059); a full review is a D-048
  production-readiness requirement, not a criterion-8 gate.
- [x] 9. Two-user integration boot PASS 2026-12-05 (33 checks): boot-1 bob logs in on
  boot 2, a service runs as alice, the boot-1 journal record is returned by `sloplog`,
  `id`/`whoami` resolve both users, and no root shell is reachable without credentials.

## Stage 9 checklist (criteria in docs/ROADMAP.md)

Evidence from 2026-12-05 in the emulated x86_64 setup of D-070 (Docker on an arm64
Mac). The build side and `make run-tests` ran in the container. The host suites ran in a
QEMU guest booted from the same image. Kernel 7.3.6-zen1-2-zen.

- [x] 1. `make` builds `build/bin/slopnet`, a static binary that passes the ELF audit.
  `repro-check` now compares `slopnet`, `slopnet-parser-test` and `resolv-test` too;
  two clean builds were byte-identical.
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
- [x] 4. The resolver (now sloplibc's `slop_resolve`, D-074) ran against
  `tests/sloplibc/dnsserver.py` on loopback. Cases:
  answers, CNAME chains, NXDOMAIN, SERVFAIL, wrong ID, source port and question
  (ignored), compression and CNAME loops, timeouts moving to the next server, TC
  completed over TCP, and `/etc/hosts` winning with no DNS query sent.
- [x] 5. `slopnet-test` (168 checks) covers success, exit 2 and exit 1 for every
  subcommand. Output formats are in [SLOPNET.md](SLOPNET.md).
- [x] 6. `run-test-slopnet` (50 guest checks). The `network` unit brings up `lo` and the
  virtio card from `/etc/slop/slopnet/eth0.conf` (D-072). The suite then checks:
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

- [x] Review of PR #67 (D-074, 2026-12-05, after merging `main` up to Stage 8 #3, #83):
  the resolver and `slop_tcp_connect` are in sloplibc (`slopresolv.h`), slopcrypto
  uses sloplibc's `getrandom`, and `slopnet up` uses the shared parser. Evidence, in
  the same emulated setup:
  - container: `analyze` PASS (184 C sources, 6 Rust crates), `analyze-test` PASS,
    `clippy` PASS (6 crates), `toolchain-check` PASS; a copy of `repro-check` without the two `fakeroot` images PASS
    (every other binary and archive byte-identical, `resolv-test` included);
  - guest (as the unprivileged user `slop`): `resolv-unit` 115, `resolv-fuzz` 12,000,
    `resolv-host-test` 72, `slopnet-test` 136, `slopnet-unit` 85 and `slopnet-fuzz`
    24,000 checks PASS, with every other host suite (`spam-unit` 543, `spam-fuzz`
    12,000 inputs per parser); `libc-test-debug` and `slopsh-fuzz`
    hit their time limits there and PASS with longer limits (*Known issues*);
  - QEMU: `run-test-slopnet` (59) and `run-test-slopnet-dhcp` (28) PASS, 9 of each
    run as `sloptest` (uid 1000); every other suite that needs no `fakeroot` PASS too:
    slophello, libc, libc UBSan, the five slopinit images, the Slopsh console (49
    checks), the console login (35), `run-test-rust`, `run-test-spam-unit`,
    `run-test-slopinit-ubsan` and `run-test-login-ubsan` (35). The three `fakeroot` suites (`run-test-stage6-disk`,
    `run-test-stage6-system` and its UBSan variant) were not run.

- [x] Issues #84–#88 (D-084, 2026-12-05), in the same emulated setup. Each suite ran
  in the QEMU test guest or, for the boot suites, in the container:
  - #84: `hostcaps-test` 164 checks PASS. `slopnet-test` and `slopbox-test` as the
    unprivileged user `slop`: the permission cases ran (150 and 223 checks PASS). As
    root: both suites wrote a SKIP line ("running as root"; 149 and 221 checks PASS).
    As `slop` with `CAP_NET_ADMIN` and `CAP_SYS_MODULE` in the effective and ambient
    sets (`setpriv`): both wrote a SKIP line naming the capability (144 and 221
    checks PASS) and nothing in the guest's network changed. With `CAP_NET_ADMIN`
    only, `slopnet-test` skipped and the `insmod` case ran and got `EPERM` (223).
  - #85: systemd-resolved 262.2 in a throwaway container wrote `stub-resolv.conf` as
    `systemd-resolve` (uid 973), mode 0644, which the old rule refused.
    `run-test-slopnet` (84 guest checks) and `run-test-slopnet-dhcp` (47) PASS: root
    and `sloptest` resolve through an `/etc/resolv.conf` that leads to a file owned
    by uid 1001, both are refused that file when it is named with `-c`, and a
    group-writable one is refused. With the old owner rule in a scratch copy, exactly
    the three new lookups through the system file failed (81 other checks passed).
    `resolv-host-test` PASS as `slop` (72 checks) and as root (73, a named file of
    another owner is refused).
  - #86: `slopnet-test`'s writer cases PASS (mode 0644 under umask 000, 022, 077 and
    777, stale and symlinked temporary files, error clean-up). With the old writer
    in a scratch copy, "a writer killed in the middle leaves a temporary file of mode
    0644" failed (the file was 0666) and the other 149 checks passed. In QEMU,
    `slopnet up` under umask 000 and 077 left a root-owned 0644 `/etc/resolv.conf`
    and no temporary file. The `fsync` itself is not observable by a test.
  - #87, #88: comments only; the example in SLOPNET.md compiles against sloplibc's
    headers with the project's warning flags.
  - `make run-tests TIMEOUT=300` in the container: PASS, all 19 QEMU suites
    (slophello, libc, libc UBSan, the five slopinit images, the Slopsh console 49
    checks, the console login 35, slopnet static and DHCP, the Stage 6 disk probe,
    `run-test-stage6-system` 33, `run-test-rust`, `run-test-spam-unit`, and the UBSan
    slopinit, login 35 and Stage 6 system 33 images), no kernel panic.
  - `make -k check` in the guest as the unprivileged user `slop` (the `:issues` dev
    image, whose guest has the compilers, the pinned Rust and `fakeroot`): every
    target PASS except three that fail there for reasons of the setup, each then
    passed another way. Passed in the guest: `check-env`, `toolchain-check`,
    `clippy`, `analyze` (185 C sources, 6 Rust crates; `slopnet/resolvfile.c` is
    new), `hostcaps-test` 164, `slopnet-test` 150, `slopnet-unit` 85, `slopnet-fuzz`
    24,000, `resolv-unit` 115, `resolv-fuzz` 12,000, `resolv-host-test` 72,
    `slopbox-test` 223 (regular and UBSan), `slopsh-test` 160 (regular and UBSan),
    `sloplog-test` 49 (both), the slopuser, passwd, slopcrypto, slopinit and fuzz
    suites, the initramfs checks, `repro-check` (two clean builds byte-identical,
    disk images included), `rust-test-run` 8, `spam-unit` 543, `spam-fuzz` and
    `elf-audit-test` (51 runs). The three: `libc-test-run`'s debug builds hit the
    script's 60-second limit and `slopsh-fuzz` its 90-second budget (both in *Known
    issues*); with the limits raised to 300 s in the guest's scratch copy both PASS
    (all four libc builds; 12,288 fuzz inputs). `analyze-test` needs `git`, and the
    guest's copy of the tree has no `.git`; it PASS in the container.
  - Native x86_64 (GitHub runner, the CI workflow of D-085 started by hand on the
    fork for commit `75c74c4`, this branch merged with `main`), run
    https://github.com/diffiii/slopinux/actions/runs/47580304151: `make check` PASS
    with no target failing, as an ordinary user, including `hostcaps-test` 164,
    `slopnet-test` 155 (the six permission cases ran and got `EPERM`; the writer
    cases PASS), `slopbox-test` 223, `resolv-host-test` 72, `libc-test` in all four
    builds, `slopsh-fuzz` with all 12,288 inputs, `analyze` (185 C sources),
    `analyze-test` and `repro-check`; `make run-tests` PASS, all nineteen QEMU
    suites, both slopnet suites included.

## Known issues

- SPAM core (D-087, D-090): one default user profile; several versions per name
  with aliases (#7); named/system scopes and ~/.local/bin integration are #8.
  Generic (non-SemVer) versions have only exact aliases. Database formats 1/2
  from development builds are refused, not converted (D-090). The owner accepted initially refusing owner-unreadable files
  and owner-unreadable/unsearchable directories. State/database are bounded and
  inactive data is retained until #12 cleanup policy. Mutations refuse dirty or
  unmanaged data rather than merging it. UTF-8 paths, safe ownership/modes and
  no-follow directory walks are required for state and trusted key paths.
  A failure after the pointer rename reports commit uncertainty; reopen/check the
  actual generation before retrying. Crypto remains without independent review.
- SPAM development regressions fixed 2026-12-06: random generation-name bytes are
  explicitly u8 (the new shape test failed before the fix); trusted key ancestors
  are checked (the writable-parent regression observed acceptance before the fix).
  The initial fault-test baseline reused a retained object and missed fresh-store
  checkpoints; it now starts fresh and asserts all 14 install checkpoints. An
  early-publication mutant is caught. The final normal core suite passes 535
  fixture/CLI commands including both real write errors and callback/kill cuts.

- Readiness test race fixed 2026-12-06: the first full QEMU run failed
  `a process outside the unit can reach the socket path` although PID 1's log showed
  correct peer rejection. The peer can close between connect and write. The spoof
  helper now delays after connect (regression ordering), uses MSG_NOSIGNAL and
  distinguishes successful send from EPIPE/ECONNRESET after a proven connection.
  The selftest additionally requires the rejection journal record, polling recent
  records because forwarding is asynchronous. Production readiness logic is unchanged.
  Initial/new assertion failures are preserved in `build/spam-qemu/reports/`;
  the corrected normal/reboot/SIGTERM/SIGINT and UBSan slopinit boots pass in the
  final run (fix commit `bc8a1ea`).

- SPAM #4 limits (D-086): in-memory archive/verified-file storage, 128 MiB archive,
  256 MiB unpacked, 1 MiB index and 4,096 entries. Low-level extraction is
  into a fresh private staging directory only. A disk/permission error can leave
  that unpublished directory. #5 now provides atomic activation and retry recovery;
  inactive objects/generations are retained until cleanup is designed in #12.
- SPAM follow-ups #79–#82 are still open (GitHub checked 2026-12-06), non-blocking:
  #79 document/wipe Ed25519's public result buffer; #80 explain zero-padded SemVer
  failures more clearly; #81 `-N` is a SemVer pre-release, not a package revision
  (adding a separate revision field needs an owner decision); #82 cross-style
  pre-release constraints follow D-067's existing total order, documentation only.
  PR #78 is closed without merging; its C implementation was not reused for #4.

- **#66 review follow-ups (2026-12-05, D-059–D-061):** fixed: PBKDF2 key-state reuse,
  RFC 7914 vectors and `slop_wipe` (D-060); `passwd` closed-fd guard (D-059); shutdown
  during a start wait and `ready_timeout = 0` (D-061). Evidence: `make check` PASS,
  `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS
  (all suites), and `run-test-login`, `run-test-login-ubsan` and
  `run-test-stage6-system` PASS again after the final `passwd` change. Filed, not
  fixed: #68 (`make check -j` race and missing `passwd-test-run` prerequisites), #69
  (`sloplogd` rate-limit slots never freed), #70 (wipe password buffers in
  login/passwd), #71 (`passwd`/`slopuser` residuals).
- **sloplogd SIGPIPE (fixed 2026-12-05 while merging #66):** a query client that hung
  up before reading its answer killed `sloplogd` with SIGPIPE (slopinit: "logger exited
  (status 13)"), which intermittently failed the `/dev/log` checks in
  `run-test-slopinit-reboot`. `sloplogd` now ignores SIGPIPE; `sloplog-test` checks a
  hung-up client (failed with exit -13 before, passes after).

- PR #42 review (2026-12-04, `0f65339`, merged as `0836b8b`): a dangling or
  unreadable `.slopsh.conf` symbolic link is still ignored silently: `open()`
  reports `ENOENT` for a broken link and the new `errno` check treats it as
  missing, while a link to an unreadable file reaches the generic read-error
  branch. The editor otherwise shows and edits soft-hyphen and Cyrillic
  combining code points as escapes, and flushes an interrupted UTF-8 keystroke
  before the next key. Reported in the PR review comment.
- Stage 6 #5b `passwd` is security-sensitive and has not had an independent review
  (D-048, D-057). A rigorous self-review on 2026-12-05 covered real-uid target selection,
  old-password reauthentication, symlink/hard-link/owner/mode checks, atomic shadow
  replacement, privilege drop, external commands, environment/argv, error paths and
  TOCTOU; it found no privilege-escalation defect and recorded low-severity residuals
  (a user can hold the password-database lock while being prompted; no rate limit on
  old-password guesses against one's own account; some password buffers are not zeroed;
  a shadow line longer than the 1 KiB replacement buffer cannot be edited but fails
  safely). The host suite runs `passwd` from a scratch root with simulated IDs and
  injected privilege-drop failures, including a UBSan-trap test build; the QEMU login
  image exercises the real 4755 setuid path and password change, but the successful
  post-write drop itself is only observed indirectly (the process exits). The test build
  relaxes the root-owner check for scratch files and must never be installed. An
  independent review is still required.
- The Stage 6 #5b login image is an initramfs and loses `/etc` and home changes at
  poweroff; the Stage 6 #9 ext4 image and the two-boot suite now exercise the same
  getty/login path on a persistent root. Both images use public test salts
  (`config/slop/login-overlay`, `config/slop/stage6-overlay`). Login journals failures
  only; there is no successful-session accounting, attempt counter, account-expiry
  check, `su`, PAM or password-quality policy.
- `sloplogd` accepts at most four concurrent root-only ingest clients (PID 1, login and
  two spare slots); a fifth connection is closed without a drop counter. The socket is
  protected only by its 0600 mode and the root-owned `/run/slop` directory.
- `slopuser`'s lock-contention and `ENOSPC` paths use a held `flock` and an injected
  write failure, not a real competing process or a full filesystem. `passwd` covers the
  shared lock and read-only/unsafe-file paths. The Stage 6 #3 rollback cannot repair a
  process kill or power loss between renames (D-051).
- The Stage 6 criterion 8 UBSan trap builds now exist for every named component and are
  wired into `make check`, `repro-check` and three UBSan QEMU suites (D-056). `passwd`
  still has no independent security review; D-057 records only a self-review.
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
- At shutdown slopinit logs `umount /dev failed: errno 16` (EBUSY) in every slopinit
  boot, including the ext4 root, because PID 1 still holds `/dev/console` open. The
  filesystem is synced and powers off cleanly in every suite; the message should still be
  handled explicitly.
- Slopsh `$(...)` costs one fork per substitution and its output is never split into
  fields, so `for f in $(ls)`-style scripts need rewriting (D-027); glob results are
  sorted by insertion sort, bounded by the 4,096-argument limit. Backquotes and
  `$((...))` are syntax errors.
- Slopsh here-documents use `memfd_create(2)`; a project-built kernel must keep
  `CONFIG_MEMFD_CREATE` (D-028). `cd` is physical only (no `-L`, no `CDPATH`), and
  case patterns treat expansion results literally, and a here-document inside
  `$(...)` must have its body before the `)`; all go into the POSIX deviation
  table (Stage 5 #7).
- `make run` runs the interactive development shell as root with no login; its output is
  not journaled, and the initramfs cannot keep history across boots. The Stage 6 #9 ext4
  image uses getty/login instead. An interactive shell ignores SIGTERM (POSIX), so the
  `shell` unit has `stop_timeout = 1` and is killed one second into a shutdown.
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
- The journal is disk-backed (D-053): `/var/log/slop/journal.log` plus rotated
  `journal.log.N` files, mode 0600, 1 MiB and four files by default. It accepts four
  root-only ingest connections and a query blocks the daemon while its response is
  written. The rate table and the END counters reset when `sloplogd` restarts. `/dev/log`
  records carry no priority and no kernel-log capture exists; the first line of a datagram
  is the self-declared ident. The Stage 6 #9 suite returns a boot-1 record after a reboot;
  host and QEMU tests prove survival of a daemon restart, truncated/corrupt-tail recovery,
  rotation, filters and every `/dev/log` rejection/counter path.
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
- Slopinit runs units without `user` as root, exposes control and journal sockets only
  to root (mode 0600), and stops a service tree by process group, not a cgroup.
  Per-service users (Stage 6 #4, D-050) resolve their IDs at unit load, so a database
  change needs the Stage 6 #8 reload; cgroups wait for a later stage. The self-test
  image's fixed test accounts are fixtures, not the Stage 6 #9 system database.
- A `oneshot` is waited for during boot and is killed after `start_timeout` (default
  30 s; `0` disables the timeout). A `notify` unit is waited for up to `ready_timeout`
  (default 30 s; `0` disables) and a missed deadline is final: it is not retried by the
  restart policy, and its running dependents are stopped and failed (D-052). While PID 1
  waits for a oneshot or notify readiness, it drains service output but does not serve the
  control socket or `signalfd`; a `slopctl start` of such a unit can wait up to that
  timeout. Socket activation and targets are not implemented; reload and `enable --now`
  are (D-052). A failed reload action is reported but not retried automatically.
- The notify readiness socket is owned by the unit's uid/gid, but until Stage 6 #4 all
  units still run as root, so all readiness sockets are root-owned; the session check is
  what prevents cross-unit readiness. `/run/slop/notify/` is root-owned 0711 so an
  unprivileged unit can reach its own socket without listing the directory.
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
- Stage 9 was built and tested in the emulated x86_64 setup of D-070 (Docker on an
  arm64 Mac, host suites in a QEMU guest), not on a native x86_64 host. There,
  `slopsh-fuzz` is close to its fixed 90-second budget: one run on 2026-12-05 stopped
  after about 10,800 of its 12,288 inputs (no crash, trap or per-input timeout), the
  final run finished all of them in 67.45 s. `libc-test-debug` needs about 82 s
  there, over the libc script's 60-second per-run limit. The guest's GCC cannot link,
  so `check-env`, `analyze`, `analyze-test` and `repro-check` run in the container
  instead (D-070). The dev image has no `fakeroot`, so the Stage 6 disk and root
  images, `run-test-stage6-disk`, `run-test-stage6-system` and its UBSan variant were
  not run on this branch, and it has rustc 1.100.1, not the pinned 1.96.0, so
  `check-env` fails there. The guest has no Rust toolchain: `clippy` and
  `toolchain-check`'s Rust check run in the container, and `rust-test-run`'s sysroot
  audit case cannot run in the guest (its other seven cases pass). A native run
  should confirm `make check` and `make run-tests`.
- The slopnet network images contain the booting kernel's `virtio_net`, `failover`
  and `net_failover` modules (D-071), so they are built only by `make run-tests`, not
  by `make check`, and are reproducible only for one kernel. There is no module
  autoloading.
- slopnet limits (SLOPNET.md): no search domains, cache, EDNS or DNSSEC; the DHCP
  client uses no jitter, no ARP probe or DECLINE, no INIT-REBOOT, no option overload
  or relays, takes the first router only, and needs a server that honours the
  broadcast flag; no DHCPv6 or IPv6 autoconfiguration of our own. Commands that
  change the network are tested only in QEMU; on the host only their refusal paths
  are checked, and only when the user is not root and holds no `CAP_NET_ADMIN`
  (`scripts/tests/hostcaps.py`, D-084; AGENTS.md §7). sloplibc has no `struct timeval`,
  so a C caller of `SO_RCVTIMEO`/`SO_SNDTIMEO` declares it itself (SLOPNET.md shows
  `poll` instead).
- The `slopnet dhcp` QEMU test runs against QEMU's built-in DHCP server only; renewal,
  rebinding, NAK and expiry are covered by the simulated-clock host test, not by a
  real server.
- Linker scripts, response files, version scripts and linker plugins are not listed on
  linker-map `LOAD` lines and are outside the audit's map check. None is used today; any
  future linker script must live in the repository (ARCHITECTURE.md §4.1).

## Next tasks (in priority order)

1. Stage 8 — SPAM (D-064): item #8 is implemented (D-093) on `stage8-8-profiles`,
   based on PR #106; record its CI result, then carry `main` (merged into #106)
   into it. D-093 questions I–N await the owner. Next on this chain: #9 part 2,
   repository integration, once the metadata library PR (D-091) lands. Start with
   [SPAM-HANDOFF.md](SPAM-HANDOFF.md); SPAM.md/D-090/D-093 describe the contracts.
   #98/#100 remain open, #100 CI green on `4855fbf`; merge #98 first, retarget
   #100 before deleting its base branch. #6 is PR #102, based on #100; #7 is PR #106. #10 uses the merged resolver/TCP API
   with its own I/O limits. Agree #14's compiler scope before starting.
   #79–#82 remain non-blocking follow-ups.
2. Stage 7 (bugs and known issues, D-032), deferred until after Stage 8 (D-064). It
   collects the Slopbox issues (`wc` options,
   `printf` exit status on write errors, `cat` buffering on a terminal), the low-severity
   `passwd` residuals recorded in D-057 and the other *Known issues*; its proposed
   criteria need the owner's confirmation before it starts. A bug that blocks current
   work is still fixed in that work.
3. Harden the non-blocking `passwd` residuals (D-057, D-059): SIGKILL temp cleanup,
   unconditional ownership regression, QEMU `root:root` assertion, lock-hold/echo/
   dir-fsync limits, and a full independent review before `passwd` is called
   production-ready (D-048, D-059).
4. Record a kernel config once a project-built kernel is approved (D-010).
5. CI (D-085): Actions is enabled and has passed on `Slopinux/slopinux`; the owners
   can make `make check` and `make run-tests` required checks for merging. Required
   checks are repository settings only they can change.
   Once #90's `scripts/qemu-accel.sh` is on `main` and a CI run shows `kvm`, remove
   the `TIMEOUT=120` override from `ci.yml` so CI uses the 60 s default. A root
   `make check` job: #93.
6. Stage 9 follow-ups: native x86_64 `make check` and all nineteen QEMU suites
   passed again on 2026-12-06 (evidence above). Port `scripts/dev-container/` to
   `main` so the emulated setup is reproducible; consider a card for `make run`.
