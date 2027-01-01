# Status

This file holds the index and what belongs to no single component. Each component's
state, claims, known issues and next tasks are in `docs/<component>/STATUS.md` (D-234).
Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Evidence recorded before 2026-12-22, including the stage checklists, is in
[STATUS-ARCHIVE.md](STATUS-ARCHIVE.md).

## In progress

Only work on several components or on shared files. Claim work on one component in its
own file.

| Agent / model | Since | Task |
|---|---|---|
| Claude Opus 5.6 | 2026-12-28 | The installer from packages, D-284 ([#580](https://github.com/Slopinux/slopinux/issues/580)) |

## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

Edit a row only when a component's state changes.

| Component | State | Details |
|---|---|---|
| SlopBoot | SYSTEM-TESTED | [stage10](stage10/STATUS.md) |
| Slopinux Live | SYSTEM-TESTED | [stage10](stage10/STATUS.md) |
| Stage 10 media | SYSTEM-TESTED | [stage10](stage10/STATUS.md) |
| slopsetup | SYSTEM-TESTED | [slopsetup](https://github.com/Slopinux/slopsetup/blob/main/docs/slopsetup/STATUS.md) |
| slopinstall | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopinstall/blob/main/docs/slopinstall/STATUS.md) |
| test-journal-record | SYSTEM-TESTED | [test-journal-record](https://github.com/Slopinux/test-journal-record/blob/main/docs/test-journal-record/STATUS.md) |
| test-crash-writer | SYSTEM-TESTED | [test-crash-writer](https://github.com/Slopinux/test-crash-writer/blob/main/docs/test-crash-writer/STATUS.md) |
| build system | UNIT-TESTED | below |
| Stage 6 root image | SYSTEM-TESTED | below |
| ELF audit | UNIT-TESTED | below |
| sloplibc | UNIT-TESTED | [its own repository](https://github.com/Slopinux/sloplibc/blob/main/docs/sloplibc/STATUS.md) |
| sloplibc Rust interface | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/sloplibc/blob/main/docs/sloplibc/STATUS.md) |
| Native Rust toolchain package | SYSTEM-TESTED | [rust-port](rust-port/STATUS.md) |
| slophello | SYSTEM-TESTED | below |
| slopfetch | UNIT-TESTED | [its own repository](https://github.com/Slopinux/slopfetch/blob/main/docs/slopfetch/STATUS.md) |
| slopmatrix | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopmatrix/blob/main/docs/slopmatrix/STATUS.md) |
| sled | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/sled/blob/main/docs/sled/STATUS.md) |
| slopinit | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopinit/blob/main/docs/slopinit/STATUS.md) |
| slopctl | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopctl/blob/main/docs/slopctl/STATUS.md) |
| slopgfx | INTEGRATION-TESTED | [its own repository](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/STATUS.md) |
| sloplogd | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/sloplogd/blob/main/docs/sloplogd/STATUS.md) |
| sloplog | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/sloplog/blob/main/docs/sloplog/STATUS.md) |
| slopbox | INTEGRATION-TESTED | [its own repository](https://github.com/Slopinux/slopbox/blob/main/docs/slopbox/STATUS.md) |
| slopsh | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopsh/blob/main/docs/slopsh/STATUS.md) |
| slopsh editor | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopsh/blob/main/docs/slopsh/STATUS.md) |
| slopsh UBSan and lexer/parser suite | UNIT-TESTED | [its own repository](https://github.com/Slopinux/slopsh/blob/main/docs/slopsh/STATUS.md) |
| SPAM | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/spam/blob/main/docs/spam/STATUS.md); [the live repository](spam/LIVE-REPO.md) is described here |
| slopcrypto | UNIT-TESTED | [its own repository](https://github.com/Slopinux/slopcrypto/blob/main/docs/slopcrypto/STATUS.md) |
| sloptls | UNIT-TESTED | [its own repository](https://github.com/Slopinux/sloptls/blob/main/docs/sloptls/STATUS.md) |
| slopnet | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopnet/blob/main/docs/slopnet/STATUS.md) |
| slopcc | UNIT-TESTED | [its own repository](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/STATUS.md); 0.2.0 is pinned here ([tests](slopcc-build/TESTING.md)) |
| slopauth | SYSTEM-TESTED | [slopuser's repository](https://github.com/Slopinux/slopuser/blob/main/docs/slopauth/STATUS.md) |
| slopuser | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopuser/blob/main/docs/slopuser/STATUS.md) |
| getty/login | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopuser/blob/main/docs/slopuser/STATUS.md) |
| passwd | SYSTEM-TESTED | [its own repository](https://github.com/Slopinux/slopuser/blob/main/docs/slopuser/STATUS.md) |

## Shared infrastructure

"Builds" and "Tests" give the result of the last real run with its date, e.g.
`ok 2026-12-03` or `FAIL 2026-12-03 (see build/reports/…)`, never a guess.

### build system

- **State:** UNIT-TESTED
- **Implemented:** `Makefile`, `scripts/toolchain.mk`, the SDK, its test image and its archive (`scripts/make-sdk.py`, `scripts/make-sdk-image.py`, `scripts/make-sdk-archive.py`, `scripts/sdk.mk`, D-238, D-240, D-248), the release generator (`scripts/release.py`, D-241), which also writes a library's package (D-261) and refuses a package that hides a system command (D-243), the list of the images' packages (`packages/base.toml`, `scripts/base_packages.py`, D-245), the released programs and the tree with the components' sources (`releases/`, `sources/`, `scripts/released-programs.py`, `scripts/source-tree.py`, D-286, D-287), the build of images from a lock file (`scripts/locked_image.py`, D-250; the locks of the public images are in `packages/`), the report beside every image (`scripts/image_report.py`, D-251), the workflows for components (`component.yml`, `sdk-release.yml`, D-242) and what all these repositories share (`scripts/component-repository/`, `scripts/component.mk`, D-249) and each directory's `vars.mk` and `rules.mk` (D-235; the main targets are listed in [ARCHITECTURE.md](ARCHITECTURE.md) and [TESTING.md](TESTING.md), those of one component in its `docs/<component>/TESTING.md`, and all in `.PHONY` of the `Makefile` and each `rules.mk`), the pinned kernel (`scripts/kernel-pin.py`, `scripts/kernel.lock`, D-283), `scripts/kernel-module.py` (D-071), `scripts/qemu-accel.sh` (KVM or TCG per boot, D-081), `scripts/check-env.sh`, `scripts/build-step.sh` logging, per-suite reports
- **Missing:** none recorded
- **Builds:** n/a
- **Tests:** ok 2026-12-05 (`make check`; both Stage 6 disk images, ten initramfs archives, every UBSan component binary and every test binary compared and reproduced; the journal fuzz corpus passes in three builds; three UBSan QEMU suites PASS; missing-tool paths exit 1); 2026-12-10: `slopinit-test-run` 162 checks, `slopgfx-test-run` 71 checks (normal and UBSan), `run-qemu-test` 29 cases, `console-image-test` 6 cases, `vga-login-initramfs-test` 57 checks, `run-test-vga` 11 checks, `run-test-vga-shell` 8 checks and `run-test-gfx` 38 checks PASS; 2026-12-16: `run-qemu-test` 30 cases PASS (unexpected-pattern check), `slopinit-test-run` PASS; D-191 per-build limits verified on main
- **Known problems:** none recorded

### Stage 6 root image

- D-188 console tests use independent, unprivileged witnesses outside
  `login`'s process tree with bounded readiness and report waits.
  The launcher starts a witness only on request, leaving failed-login
  prompts clear. KVM, 2026-12-30: 174 checks passed on both the pinned image
  and its UBSan build. PID 1 confirmed
  status 0 for normal logout and status 9 for shell and leader SIGKILL.
  When the shell is a child of the login monitor, the shell SIGKILL
  round requires the monitor to propagate exit code 137 instead.

- **State:** SYSTEM-TESTED
- **Implemented:** `scripts/stage10.py stage6` (D-247), `scripts/make-disk-image.sh --tree`, `config/slop/services-stage6`, `config/slop/stage6-overlay`, the test programs [test-journal-record](https://github.com/Slopinux/test-journal-record/blob/main/docs/test-journal-record/STATUS.md) and [test-crash-writer](https://github.com/Slopinux/test-crash-writer/blob/main/docs/test-crash-writer/STATUS.md); 256 MiB ext4 with the ext4 journal and `errors=remount-ro` (D-080) on virtio with slopinit, slopuser, getty/login, sloplogd, slopbox/slopsh, alice/root fixtures and a per-user service; `--installed` builds the same image from an installed SPAM profile, with `passwd` from `libexec/` (D-237, D-243, `stage6-packages-test`)
- **Missing:** larger root, independent review, a Slopinux `fsck` (none: the kernel's journal replay is the only repair, D-080)
- **Builds:** ok 2026-12-05 (ELF audits; fixed UUID/hash seed and `SOURCE_DATE_EPOCH=0`; reproducible); journaled image and `test-crash-writer` ok 2026-12-06 in the dev container (ELF audit 7/7, two image builds identical)
- **Tests:** `run-test-stage6-system` 33 checks PASS 2026-12-05 across two boots, and the same suite PASS with the UBSan image; `repro-check` compares the normal image byte for byte; `run-test-stage6-crash` (D-080) 93 checks PASS 2026-12-06 in the dev container under TCG: three SIGKILLs mid-write, every next boot replayed the journal and kept every acknowledged record (96, 1,792 and 5,680); on x86_64 with KVM (CI runs 47644461746 and 47646208347, 2026-12-06) the crash suite (93), the 36-check two-boot suite and its UBSan build PASS; `run-test-stage6-packages` (D-243) 10 checks PASS 2026-12-23 with KVM and with TCG
- **Known problems:** fixture passwords/salts are public test data; the image is a test system, not a deployment recipe

### ELF audit

- **State:** UNIT-TESTED
- **Implemented:** `scripts/elf-audit.py` (seven checks of ARCHITECTURE.md §4.1; check 7 and `--rust-sysroot` added by Stage 8 #1, D-065), wired into `make`; audits slophello, libc-test, libc-test-debug, libc-test-ubsan, libc-test-ubsan-debug, malloc-debug, malloc-debug-ubsan, ubsan-trap, slopinit, slopctl, sloplogd, sloplog, journal-test, slopbox, slopbox-guard-test, slopbox-ps-race-test, slopgfx, slopgfx-ubsan, slopgfx-test, slopgfx-test-ubsan, slopsh, slopsh-fault-test, slopuser, slopuser-test, getty, login, login-verify, login-tty-survivor, passwd, passwd-test, slopuser-auth-test, slopcrypto-test, slopcrypto-test-ubsan, logfwd-test, slopinit-test, slopinit-selftest, slopinit-test-service, slopnet, slopnet-parser-test, resolv-test, stage6-disk-test, test-journal-record, test-crash-writer, journal-fuzz, journal-fuzz-debug, journal-fuzz-ubsan, slopinit-ubsan, slopctl-ubsan, sloplogd-ubsan, slopbox-ubsan, slopuser-ubsan, slopuser-test-ubsan, login-ubsan, login-verify-ubsan, passwd-ubsan, passwd-test-ubsan, rust-test, spam, spam-unit, spam-fuzz, spam-codec, spam-package, spam-core-fixture, spam-fault, spam-core-selftest, the C probe and the Rust probe; self-tests in `scripts/tests/`
- **Builds:** n/a
- **Tests:** ok 2026-12-05 (51 audit runs plus parser unit tests, including the Rust cases (std linked dynamically and statically, runtime rlib placement, look-alike/symlink/fake-sysroot paths) and check 7 (foreign, unlisted and file-local helpers, two-line map entries, a probe without `memcpy` must not link); including the two Stage 6 test binaries; dynamic, static-CRT/libgcc, missing/unreadable/no-LOAD map, dotted/double-slash, unrecognised/malformed LOAD, relocation and hex-size cases rejected)
- **Known problems:** linker scripts are outside the map check

### slophello

[Its own repository](https://github.com/Slopinux/slophello) has the program and its host test. Here is the Stage 1
image with it (`make run-test`).

- **State:** SYSTEM-TESTED
- **Implemented:** banner, `--fail` exit variant, PID 1 power-off
- **Builds:** ok 2026-12-02
- **Tests:** host exact-output/exit test ok; `make run-test` PASS 2026-12-02
- **Known problems:** Stage 1 fixture only

## Known issues

Shared build, test, CI and image issues. Component issues are in the component's file.

- The Stage 6 criterion 8 UBSan trap builds now exist for every named component and are
  wired into `make check`, `repro-check` and three UBSan QEMU suites (D-056). `passwd`
  still has no independent security review; D-057 records only a self-review.
- A UBSan trap reports nothing beyond SIGILL; find the check that fired with `objdump -d`
  at the faulting address (D-017).
- The kernel, Linux 7.4 (D-283), has run only in QEMU, not on real hardware. The components' own
  repositories test with it from SDK 5 on (D-288), and with the build host's kernel before.
- `scripts/released_inputs.py` refuses packages whose SDK has another `scripts/toolchain.mk`, `sloplibc` or `slopcrypto`
  than the newest one. With the releases of 2026-12-29 it refuses none for locks written from `core`. A new number of the
  SDK can change that again. `sloptls` 0.1.0 can stay with SDK 2: its release is only source, and the archive is the
  same with both.
- Nobody watches yet for the fixes of Linux 7.4 (7.4.1 and later), which the images need.
  The owners still have to decide who does (D-257).
- The initramfs is uncompressed. The Stage 1/2 test archives contain only `/init`; the
  slopinit archives (self-test variants, no-journal and `slopsh-initramfs.cpio`) contain
  slopinit, its tools, slopbox, slopsh, test services, units and `/dev/console`.
- `make run` runs the interactive development shell as root with no login; its output is
  not journaled, and the initramfs cannot keep history across boots. The Stage 6 #9 ext4
  image uses getty/login instead. An interactive shell ignores SIGTERM (POSIX), so the
  `shell` unit has `stop_timeout = 1` and is killed one second into a shutdown.
- GCC `-fanalyzer` cannot model `dup2` replacing descriptors 0–2; `setup_console` and
  `child_exec` carry a local `-Wanalyzer-fd-leak` exemption for that deliberate pattern.
  Every `dup2`, `setsid`/`setpgid`, `sigprocmask`, `open`, `close`, `chdir` and `execve`
  result in those paths is checked at runtime. It also cannot follow pointers stored in a
  reallocated array; `slopbox/fs.c` `collect_names` and `slopbox/sort.c` `merge`
  carry local `-Wanalyzer-malloc-leak` exemptions, and so does `slopsh/functions.c`
  `save_variable`, whose record goes into the caller's `local` frame list (D-028).
- `cppcheck` is not installed (optional); static analysis uses GCC `-fanalyzer`
  (`make analyze`, part of `make check`). `strace` 7.3 is available for debugging.
- The ELF audit resolves relative linker-map input paths from the repository root, so builds
  must run `make` from the repository root.
- Stage 9 was built and tested in the emulated x86_64 setup of D-070 (Docker on an
  arm64 Mac, host suites in a QEMU guest), not on a native x86_64 host. There,
  `slopsh-fuzz` is close to its fixed 90-second budget: one run on 2026-12-05 stopped
  after about 10,800 of its 12,288 inputs (no crash, trap or per-input timeout), the
  final run finished all of them in 67.45 s. `libc-test-debug` took about 82 s there
  (over the old fixed 60-second per-run limit, now D-191's 360 s). The guest's GCC cannot link,
  so `check-env`, `analyze`, `analyze-test` and `repro-check` run in the container
  instead (D-070). The dev image has no `fakeroot`, so the Stage 6 disk and root
  images, `run-test-stage6-disk`, `run-test-stage6-system` and its UBSan variant were
  not run on this branch, and it has rustc 1.100.1, not the pinned 1.96.0, so
  `check-env` fails there. The guest has no Rust toolchain: `clippy` and
  `toolchain-check`'s Rust check run in the container, and `rust-test-run`'s sysroot
  audit case cannot run in the guest (its other seven cases pass). Native x86_64
  `make check` and all QEMU suites have since passed (2026-12-06, *Next tasks* item 7);
  the slow host's libc debug builds now have D-191's measured per-run limits.
- `make check` as root is for the throwaway CI container only (D-087): never run it
  as root on a developer host (AGENTS.md §7).
- QEMU accelerator and deadlines (D-081): the KVM path runs in CI (since 2026-12-06)
  and on an x86_64 developer host (2026-12-10, e.g. `run-test-gfx` 12.12 s). QEMU's
  default CPU model is kept
  under KVM, so QEMU may print a "host doesn't support requested feature" warning into
  a captured serial log (none in the CI job logs; the serial logs were not checked); no
  suite matches on it. The Mac (D-070), the slowest host, has only whole-suite totals
  for the multi-boot suites, so their per-boot deadlines rest on those totals split by
  the per-boot shares measured on x86_64 (run 47648592442); a per-boot TCG run on the
  Mac would replace the estimate. The UBSan console-login suite booted the normal image
  until 2026-12-06 (D-056 correction); since the fix it has run on the Mac and in CI
  (KVM and TCG), and the UBSan setuid `passwd` runs in QEMU only in that suite.
  GitHub's runners vary from run to run (two TCG runs of the same binaries: normal code
  1.1-1.75x, UBSan code up to 2.7x), so a later, slower TCG run can raise a deadline
  again by the rule. `run-test-spam-unit` took 71-73 s under CI's TCG on two Stage 8
  branches; its deadline is now 180 s (`SPAM_UNIT_TIMEOUT`).
- The Stage 6 root image (D-080) relies on the kernel's ext4 journal replay; Slopinux
  has no `fsck`, so damage the journal cannot repair stays, and a corrupted journal
  makes the root unmountable. `run-test-stage6-crash` covers three cut points per run,
  with QEMU's `cache=writethrough`, not a real disk's write cache or media errors.
- Linker scripts, response files, version scripts and linker plugins are not listed on
  linker-map `LOAD` lines and are outside the audit's map check. None is used today; any
  future linker script must live in the repository (ARCHITECTURE.md §4.1).

## Next tasks (in priority order)

1. Display: [slopgfx](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/STATUS.md#next-tasks) (owner request 2026-12-10).
2. Stage 8, SPAM: [spam](https://github.com/Slopinux/spam/blob/main/docs/spam/STATUS.md#next-tasks).
3. Stage 8 #14, the compiler: [slopcc](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/STATUS.md#next-tasks).
4. Allocation-free PID 1 (owner rule, D-121): [slopinit](https://github.com/Slopinux/slopinit/blob/main/docs/slopinit/STATUS.md#next-tasks).
5. Stage 7 (bugs and known issues, D-032), deferred until after Stage 8 (D-064). It
   collects the *Known issues* here and in the component files; its proposed criteria
   need the owner's confirmation before it starts. A bug that blocks current work is
   still fixed in that work.
6. Independent review of `passwd`: [slopuser](https://github.com/Slopinux/slopuser/blob/main/docs/slopuser/STATUS.md#next-tasks).
7. The installer from packages (D-284): [stage10](stage10/STATUS.md#next-tasks). When a `spam` with
   spam-004 is used here, `stage6-packages-test` can install `slopbase` too. An installed system also
   needs a way to update its kernel, which is in no package.
8. CI (D-085): the owners can make the `make check` and `make run-tests` jobs required
   checks for merging; only they can change repository settings. Re-derive a deadline by
   D-081's rule when a suite changes much, from a TCG run's `qemu-timing:` lines.
9. Port `scripts/dev-container/` to `main` so the emulated setup of D-070 is reproducible.
10. Stage 10 media: [stage10](stage10/STATUS.md#next-tasks).
11. A repository for every program and library (D-258): every component has moved and is released from its
    own repository. This one uses the released programs and the pinned sources (D-287). The first ISOs, from the
    locks in `packages/`, are on the [website](https://slopinux.github.io/download/) since 2026-12-31. The installer
    works until 2027-01-31, so new metadata, locks and ISOs are needed before that day
    ([steps](DECENTRALIZATION.md#the-first-released-images)).

Separate track, owner request 2026-12-14: [Rust host](rust-port/STATUS.md#next-tasks).
