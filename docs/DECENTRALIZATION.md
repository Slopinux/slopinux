# Building from packages and splitting repositories

What agents may work on to build Slopinux images from SPAM packages and to move every
program, library and package into its own Git repository. It is a short version of a longer
plan by the owners. Merging this file records the owner's approval of phases 0 to 4 as
written here. Anything later needs a separate decision.

"Phase" means a step of this plan. "Stage" keeps its meaning from [ROADMAP.md](ROADMAP.md).

**Done on 2026-12-31: every phase meets its "Done when".** Every program and library has its repository and is
released from there. The images are built from the published packages, and the first ISOs are on the
[website](https://slopinux.github.io/download/). [The last copies](#copies-that-exist-only-for-the-move) that were
only for the move are gone. This file stays as the reference for how a component is made, changed and released.

Two things are not part of a "Done when" and stay open: `slopcc`'s own tests compile the other components at an
older commit ([phase 3C](#phase-3--tools-for-separate-projects-and-pilots)), and `sloptls` has no package yet, because
only the optional Rust package will need one.

## Why

- A program change should not need edits to files that every other change also edits.
- Every program in an image should come from a signed package with a known version.
- A program should be buildable and releasable without a copy of the whole distribution.

Measured on 2026-12-22 by repeating the 681 merges of the previous two weeks: 483 had
conflicts. 267 were only in shared documents, 150 of the others only in files of the
components themselves (some with the Makefile), 44 involved other shared code and 22 only
the Makefile. Separate repositories could avoid at most the last two groups, about 66.
So shared files are split first.

Measured again on 2026-12-23: the 14 merges from #468 to #483, after the documents were split
(phase 0); 10 of them came after the split of the Makefile (#472). GitHub made 11 of the 14, and
those never conflict, so only the merges made locally can be compared: about 480 of 611 had
conflicts before and 1 of 3 after, only in `docs/DECISIONS.md` (two branches had taken the same
number) and `docs/STATUS.md`. #475 and #476 edited no shared file. #476, a change of `slopsh`,
also edited `slopcc/vars.mk`, because `slopcc`'s build repeats how `slopsh`'s fault test is
linked. Joining the three branches of #484, which all changed the build itself, still gave
conflicts in the Makefile's target lists and the shared documents.

Measured once more on 2026-12-31, when everything had moved, with all merges in the same way: 409 of the 566
merges from 2026-12-08 to 2026-12-21 had conflicts, and 1 of the 11 since the old copies were removed on
2026-12-29, in `docs/DECISIONS.md`.

Counted on 2026-12-23, commits since 2026-12-08 that change a component's code or tests, and
how many of them also change another component: slopcc 525 and 2, spam 286 and 10, slopgfx
77 and 5, sloplibc 50 and 16, slopsh 23 and 4, slopbox 17 and 4, sloptls 6 and 1, slopnet 4
and 3, slopcrypto 1 and 1. These counts help to plan the order and the tests. They do not
decide whether a component moves (D-258).

## The target

Decided by the owners (D-258, [#522](https://github.com/Slopinux/slopinux/issues/522)): **one
program per repository, one package per repository, libraries included, `sloplibc` too.** No
component stays here for good. There are two exceptions, each one repository and one package: the
five programs of the compiler, `slopcc` (D-266), and the five account programs, `slopuser` (D-271).
Each group keeps the library that its programs share.

**The same code is never in two places** (D-266). This comes first: code that several repositories
need goes into `sloplibc`, into a library or into a public header with one owner, and the others
pin it.

**Every package is offered as a binary and as source** (D-266), so each gets a recipe beside its
binary.

**What this repository keeps:** building the images, the choice of packages and their locks,
tests of several components together, the SDK with the shared build rules, the ELF audit, the
release generator and the shared CI, and the documents about the whole system.

**What a component's repository has:** its source with the history, tests, documents, package
metadata and recipe, and references to the shared parts, pinned by version and SHA-256.

**Changes across repositories:** an agent makes linked pull requests and tests the candidate
files together, named by their SHA-256, before anything is released. Then the pins advance in the
order of the dependencies. Not every commit of a joint change needs a release.

**Publishing is separate.** A component's repository prepares unsigned release files and has no
script, credential or CI job for the official SPAM repository. An owner checks, signs and
publishes with the shared tools in [spam-tools](https://github.com/Slopinux/spam-tools)
([LIVE-REPO.md](spam/LIVE-REPO.md#publishing)). A release on GitHub does not put a package into a
channel. All base packages of an image come from one signed channel (D-256).

### The repository of each program

The name is that of the repository and of its package, if it has one. "Together with" names the
code that several programs compile in today. There must never be two copies of it that people
edit, so before the move it becomes a library or a public header of one of them. "Edit it in" is
the one place where the source is changed, also if there is already a copy elsewhere; "here" is
`Slopinux/slopinux`.

| Repository | Holds | Today in | Edit it in | Together with | Used by | State |
|---|---|---|---|---|---|---|
| `slophello` | program | its own repository | its own repository | nothing | Stage 1 image, the Rust package's test image, SDK, compiler and SPAM tests | moved: 1.0.2 is published in `dev`; the tree with the sources takes it from its pinned commit |
| `slopfetch` | program, only a SPAM package (D-268) | its own repository | its own repository | nothing | no image | moved: 0.1.6 is published in `dev` and `extra`; no files here any more |
| `slopmatrix` | program, only a SPAM package | its own repository | its own repository | nothing | no image | made there; 0.1.2 is published in `dev` |
| `sled` | program, only a SPAM package (console text editor) | its own repository | its own repository | nothing | no image | made there; 0.1.0 is published in `dev` and `extra` |
| `slopbox` | program; its commands are links to it | its own repository | its own repository | nothing | images, SDK | moved: 0.1.4 is published in `dev` and `core` |
| `slopsh` | program | its own repository | its own repository | nothing | images, SDK | moved: 0.1.2 is published in `dev` and `core` |
| `slopgfx` | program; `slopui` is a link to it | its own repository | its own repository | nothing; starts `login-verify` | images | moved: 0.1.2 is published in `dev` and `core`. `run-test-gfx` here boots the released program, so before a release it has to be run with the candidate in `releases/programs.lock` |
| `spam` | program | its own repository | its own repository | nothing; links `sloptls` | images, SDK | moved (D-254): 0.2.2 is published in `dev` and `core`, without a recipe (D-167) |
| `sloptls` | library (Rust) | its own repository | its own repository | nothing | `spam` | moved as source: 0.1.0 is [released](https://github.com/Slopinux/sloptls/releases/tag/v0.1.0), which `spam`'s repository pins. Its package follows together with the optional Rust package, because a compiled Rust library works only with the `rustc` that made it (D-266) |
| `slopcc` | the compiler: `slopcc`, `slopas`, `slopld`, `sloparc`, `cc` and the library that they share (D-266) | its own repository | its own repository | nothing | recipes, users; `slopcc-build/` here, which pins its release (D-278) | moved: 0.2.0 is published in `dev` and `core`; no files here any more. It takes the C library from the package `sloplibc` (D-261); the second package `slopcc-bootstrap` is transitional |
| `sloplibc` | library, `start.o`, headers, Rust interface | its own repository | its own repository | nothing | every program, SDK, the package `slopcc` | moved (D-260): 0.1.1 is published in `dev` and `core`, and its source is [released](https://github.com/Slopinux/sloplibc/releases/tag/v0.1.1) for programs that pin it. `slopcc` compiles its package with the recipe (sloplibc-001 there; D-266, items 8 and 9). `slopcc` uses its package since 0.2.0 ([D-261](DECISIONS.md), [#523](https://github.com/Slopinux/slopinux/issues/523)) |
| `slopcrypto` | library, header, Rust interface | its own repository | its own repository | nothing | `sloptls`, `spam`, the account programs, SDK | moved (D-263) on 2026-12-28. `slopcc` compiles its package with the recipe (slopcrypto-001 there; D-266, items 8 and 9): 0.1.0 is published in `dev`, and its source is [released](https://github.com/Slopinux/slopcrypto/releases/tag/v0.1.0) for programs that pin it |
| `slopnet` | program | its own repository | its own repository | nothing | images, SDK | moved: 0.1.2 is published in `dev` and `core` |
| `slopinit` | program | its own repository | its own repository | nothing but two headers: its own `slopinit/include/slopinit.h`, which `slopctl` uses, and `sloplogd.h`, which its repository pins (D-272) | images, SDK | moved (D-274): 0.1.2 is published in `dev` and `core` |
| `slopctl` | program | its own repository | its own repository | `slopinit`: `slopinit.h`, which its repository pins (D-272) | images, SDK | moved (D-274): 0.1.2 is published in `dev` and `core` |
| `sloplogd` | program | its own repository | its own repository | nothing but its own header `sloplogd/include/sloplogd.h`, which `slopinit`, `sloplog`, the account programs and `test-journal-record` use | images, SDK | moved (D-273): 0.1.2 is published in `dev` and `core`. What is built here takes the header from the pinned commit: `build/source/sloplogd/include/sloplogd.h` |
| `sloplog` | program | its own repository | its own repository | `sloplogd`: `sloplogd.h`, which its repository pins (D-272) | images | moved (D-273): 0.1.2 is published in `dev` and `core` |
| `slopuser` | the five account programs `getty`, `login`, `login-verify`, `passwd` and `slopuser`, and the library `slopauth` that they share: checking passwords and changing accounts (D-270, D-271) | its own repository | its own repository | `sloplogd`: `sloplogd.h`, which its repository pins (D-272) | images; `slopgfx` starts `login-verify` | moved (D-282) on 2026-12-28. 0.1.2 is published in `dev` and `core` |
| `slopsetup` | program, `/init` of a fresh disk; until 2026-12-28 `stage10-firstboot` (D-279) | its own repository | its own repository | nothing; starts `slopuser` and `passwd` | disk | moved (D-264) on 2026-12-28: 0.1.1 is published in `dev` and `core` |
| `slopinstall` | the `slopsh` script that installs a system from the packages on the medium (D-284); 0.1.0 was a program, `/init` of the first installer (D-228) | its own repository | its own repository | `slopdisk`, `spam` | installer | moved (D-264): 0.2.1 is published in `dev` and `core`. No files here any more. The media tests pin its release (D-286) |
| `slopdisk` | program: prepares an empty disk for `slopinstall` (D-284) | its own repository | its own repository | nothing | installer | made there; 0.1.1 is published in `dev` and `core` |
| `test-journal-record` | test program; never published in an official channel; until 2026-12-28 `stage6-journal-record` (D-279) | its own repository | its own repository | `sloplogd`: `sloplogd.h`, which its repository pins (D-272) | Stage 6 image, its tests | moved (D-265) on 2026-12-28: 0.1.1 is [released](https://github.com/Slopinux/test-journal-record/releases/tag/v0.1.1) |
| `test-crash-writer` | test program; never published in an official channel; until 2026-12-28 `stage6-crash-writer` (D-279) | its own repository | its own repository | nothing | Stage 6 image, its tests | moved (D-265) on 2026-12-28: 0.1.1 is [released](https://github.com/Slopinux/test-crash-writer/releases/tag/v0.1.1) |
| `kernel` | configuration and build scripts; no SPAM package | own repository | its own repository | nothing | images | exists (D-257); its release v7.4-2 is the kernel of the images and of the QEMU suites here (D-283) |
| `slopboot` | the boot loader; no SPAM package | own repository | its own repository | nothing | images | exists |

The two test programs of Stage 6 get a repository each too. `test-only` stays in their entries in
`packages/base.toml`, and their releases say it in the file `TEST-ONLY` (D-265): an owner never
publishes them officially, and the tests here install the pinned packages from a temporary channel.
The suites that boot the Stage 6 image stay here. The optional Rust package (`rust-port/`, D-167)
gets its repository when it becomes a package.

### The order

1. **The SDK, then the seven prepared components.** `slopfetch` was the first, as the pilot. Its
   recipe builds with `slopcc` 0.1.1. The twelve recipes that D-277 names, of programs here and in the
   items below, ask for 0.1.2, which is in `dev` since 2026-12-27. Their two releases and the images
   follow [the steps below](#moving-a-component). All seven have moved; `spam`, the last one, pins
   the first release of `sloptls`, 0.1.0.
2. **`sloplibc`, then `slopcrypto`.** The SDK is made from their pinned releases, not
   from files here (D-287). Both have moved, and neither needs a release of the other for a changed function of `slopcrypto` (D-263).
3. **`slopnet`**, which shares no code. It has moved.
4. **`sloplogd`, `sloplog`, `slopinit`, `slopctl`**, in this order: the program that listens before
   those that use its header. `sloplogd` and `slopinit` have a header each for their protocol
   (D-266, D-269), and `slop_write_all`, which they all use, is in `sloplibc`. Each has a directory
   and a package of its own already (D-271). Another repository pins the header at a release (D-272).
   All four have moved, and 0.1.1 of each is released. Each has a suite of its own; the test of the journal's programs together and
   the images that test `slopinit` stay here (D-273, D-274).
5. **`slopuser`.** The five account programs and their library `slopauth` move together, as one
   package (D-271). They have moved (D-282), and the move had a review of its own, because they check
   passwords. The recipe needs `slopcrypto`'s package, which is published.
6. **`slopsetup` and `slopinstall`, then `test-journal-record` and
   `test-crash-writer`.** None of the four has to wait for item 5. `test-journal-record` pins
   `sloplogd.h`, from the release 0.1.1 of `sloplogd` on (D-272); the other
   three wait for nothing in item 4. All four have moved.
7. **`slopcc-bootstrap`** is dropped when SPAM lets a recipe build with the published binary of its
   own package (D-266, proposed). The five programs of the compiler are not split.

An agent may change this order if a dependency asks for it, and says so in the pull request.

### Copies that exist only for the move

There are none any more. The images take released programs, and what needs sources gets them from the pinned
commits (D-287). The last ones went on 2026-12-31: `spam` and `slopcc` fetch what their tests need of `slophello`
from its release and check the SHA-256 (`slophello.sums`), and the tests here use the recipe of its repository.

On that day all files over 120 bytes of this repository and of the 24 of programs, libraries and tools were
compared by content. Equal in two of them are only:

- `LICENSE`, and what every repository needs of its own: its pins and the line that calls the shared CI;
- `as_elf.py`, `elfread.py` and `linkmap.py`, helpers of tests, in `slopcc` and in `tests/slopcc-build/` (D-255);
- two small test files for a guest, an account and the unit of the journal, in `slopnet` and here.

`Makefile`, `AGENTS.md`, `CLAUDE.md` and `CONTRIBUTING.md` of the components are written from
`scripts/component-repository/`, and each has its own names in them.

## Phase 0 — shared files and measurements

1. Split status, tests and decisions into one file per component.
2. Move each component's Makefile rules into its own included file. Target names, build
   output and tests stay the same.
3. Repeat the merge measurement on new pull requests and record it.
4. Build `slophello` releases with the same compiler and container as the main CI.
5. In slopsh, replace the private `slop_syscall.h` with the public `flock`, `memfd_create`
   and `ioctl`, keeping behaviour and error handling.

Done when: a normal change to one component edits no shared status, test or decision file,
and the new measurement is recorded.

## Phase 1 — packages inside this repository

1. A CI test packs the Stage 6 programs into six packages (`slopinit`, `sloplog`,
   `slopbox`, `slopsh`, `slopuser` and the test tools), publishes them to a temporary
   repository with throwaway keys, installs them, builds the ext4 image from the installed
   profile and compares it with the normal image.
2. The images must be byte-identical. A missing package and a changed byte must each stop
   the build without falling back to `build/bin` and without damaging the previous image.
   The existing QEMU suites cover the boot, since the image is the same.
3. Base package rules: a package must not hide a system command. Login `PATH` puts the
   system profile before `/bin`, so `passwd` goes under `libexec/` in its package and only
   the image build maps it to `/bin/passwd` with mode 4755. Test this in QEMU, including
   update and rollback.
4. Package the remaining programs, including the Stage 10 tools.

Phase 1 is complete (D-237, D-243, D-245). `scripts/release.py` refuses to write a package
that would hide a command of another; `make run-test-stage6-packages` is the QEMU test of item
3. `packages/base.toml` defines the packages, and `make packages` writes them unsigned. They
hold programs only; recipes that build them inside Slopinux are not part of this phase.

## Phase 2 — images from pinned packages

1. Run `run-test-stage10` and `run-test-live` in CI first. Today CI checks the disk layout
   but boots neither medium.
2. One shared function prepares the root tree for Stage 6, the disk, the installer and
   Live. Extend `scripts/stage10.py`; keep `make-disk-image.sh`, `mkcpio.py` and the target
   names.
3. Each image has a profile and a lock file with the exact version and SHA-256 of every
   package, kernel, loader and tool. A build never picks "the newest" version. Updating a
   lock is a reviewed change.
4. Each build writes a report outside the image: path, package, version, SHA-256, mode,
   audit result.

Item 1 is done: the CI job `make run-tests-media` boots the disk, the installer and Live
(D-244). Item 2 is done: `prepare_tree` in `scripts/stage10.py` writes the root tree of the
Stage 6 image, of the disk image and of Live (D-247), and `template` and `iso` there those of
the disk that the installer installs and of the installer, from the packages (D-284). The build of
item 3 exists and is tested with keys made by the test (D-250). Item 4 is done: every build
writes `IMAGE.report` beside the image, and that of the installer also a report of the disk
that it installs, `slopinux.iso.disk.report` (D-251). The first real locks are in
`packages/` since 2026-12-29, and the images are published since 2026-12-31. The next section has the steps.

Done when: every program in a released image comes from a verified package, all four images
pass their QEMU suites, and a missing package stops the build.

### The first released images

The twelve base packages 0.1.0 are in `core` since 2026-12-26, signed by ZBager (D-275), and
`sdk-2` is released, so step 2 is done for them. Images built from them passed the suites of step 6
as a trial with Arch's kernel. On 2026-12-28 `core` also got `slopsetup` and `slopinstall` 0.1.0 and the
nine packages 0.1.1 from the components' own repositories, and on 2026-12-29 five more, among them
`slopuser` 0.1.1; the same suites passed both times. Step 1 is done too: the kernel is Linux 7.4 (D-283).
`core` has had all that the installation from packages needs since that day, and the check of step 4 refuses none of the
packages any more. The same day the server signed the metadata for the installer (D-284), and `packages/` got the
three locks and that file, `packages/medium.tar`. They were written in a container with the package snapshot of CI.
On 2026-12-31 they were written again, after the round of releases made with SDK 5 (D-288) and with new metadata.
An installer from them installs until 2027-01-31. The website offers the installer and the Live ISO of these locks since
that day (D-289): first from the merge commit of #639, and since the evening from #643, with all licence texts (D-294).
`make image`, `iso` and `live-iso` make development images from the released programs in `build/bin/`. Only an owner signs, publishes and merges:

1. **Owner:** publish a release of [Slopinux/kernel](https://github.com/Slopinux/kernel) (D-257).
   **Agent:** then a pull request here that writes its SHA-256 and address into `scripts/kernel.lock`
   (D-283). **Owner:** merge it. Done for v7.4-1 and v7.4-2.
2. **Owner:** publish the packages of the images in `core`, each from its own release ([step
   4](#moving-a-component)), because all must be in the one repository that the images use (D-256). For a new
   version of `slopbase`, the only package made here, [set its tag](#the-tag-of-a-package-made-here) and check
   it. Only then sign what `make packages` writes on that commit, and publish it too
   ([LIVE-REPO.md](spam/LIVE-REPO.md#publishing)). A version never has two
   archives. The lock of the installer needs `slopinstall` 0.2.0 or later.
3. **Owner or agent:** on the system that will build the images, best the container and
   package snapshot of CI, write the locks. `HEX` is the fingerprint of `core` that a client gives
   to `spam repo add`, and `FILE` the CA file for `https`. `MEDIUM.tar` is the metadata for the
   installer, which `admin.py medium core MEDIUM.tar` signs on the server for 31 days (D-284). The
   installer cannot install after that time, and nobody can build the same one without this file.

   ```sh
   make image-locks SPAM_REPO=https://spam.piwo.ovh/core SPAM_REPO_NAME=core \
       SPAM_ROOT_SHA256=HEX SPAM_CA=FILE SPAM_METADATA=MEDIUM.tar
   git add -N packages/*.lock && git diff packages/
   ```

   Commit `MEDIUM.tar` with them as `packages/medium.tar`. It has only public metadata, which the medium
   contains too.

4. **Agent:** add a line to `packages/released.txt` for each new archive, with the commit that it
   was made from, which is that of its tag and is on `main` of its repository; for
   `slopcc-bootstrap` that is the lowest release of `slopcc` with its version.
   Add one also for each new release, made with the SDK in its own repository, of a package that
   is in no image (`sled`, `slopcc`, `slopcc-bootstrap`, `slophello`, `slopfetch`, `slopmatrix`,
   `sloplibc`, `slopcrypto`). Then
   check what the packages contain (D-259):

   ```sh
   python3 scripts/released_inputs.py
   ```

   Without `--sdk` it compares with the newest SDK, and today it then refuses every package made with
   SDK 2 ([known issue](STATUS.md#known-issues)). It prints the SDK and the libraries that it compared
   with. **Owner:** compare the three locks,
   the new lines and these sums with what was published, and merge the locks and lines in a pull
   request of their own.
5. **Owner or agent:** build the images from the locks, on the merged commit and the same
   system. They are written to `build/locked/`, each with its report, and with
   `slopinux.iso.disk.report` for the disk that the installer installs. Any difference stops
   the build and is named. If one image is refused or cannot be replaced, all files in
   `build/locked/` stay as they were.

   ```sh
   make locked-images SPAM_REPO=https://spam.piwo.ovh/core SPAM_CA=FILE SPAM_METADATA=packages/medium.tar
   ```

6. **Agent:** compare the reports with the images, for the installer also the report of the
   disk that it installs, then boot exactly these files with the suites of the media:

   ```sh
   (cd build/locked && python3 ../../scripts/tests/image_contents.py \
       slopinux.img slopinux.iso slopinux-live.iso)
   python3 scripts/tests/stage10-test.py build/locked /usr/share/edk2/x64/OVMF.4m.fd
   python3 scripts/tests/live-iso-test.py build/locked /usr/share/edk2/x64/OVMF.4m.fd
   ```

   `run-test-medium` makes its own installer, so install one system from this one by hand, on an
   empty disk in a virtual machine ([guide](../README.md#stage-10-install-in-a-disposable-uefi-vm)).

7. **Agent:** a pull request in [slopinux.github.io](https://github.com/Slopinux/slopinux.github.io) that pins the
   merged commit and the SHA-256 of the two ISOs. Its CI builds them again and publishes them only if they are the
   same (D-289). **Owner:** merge it, when no review of the inputs or of SlopBoot is open in [stage10](stage10/STATUS.md).
   The first ISOs were published on 2026-12-31 before these two reviews. ZBager confirmed both on the same day.

For an update, publish the new packages and repeat steps 3 to 7. A new kernel, loader or tool
and a changed file of `config/slop` or of the scripts in the locks need them too.

### The tag of a package made here

A package that is released from this repository, today only `slopbase`,
gets the tag `NAME-vX.Y.Z` (D-267). A component's own repository uses `vX.Y.Z`, and the
SDK `sdk-N`. Only an owner sets the tag, never an agent. `COMMIT` is the merged commit of `main` that
the package is built from, as its full ID, and `X.Y.Z` the version there. For several
packages, repeat the lines with `git tag` and `git push`, and give `--tag` once for each:

```sh
git fetch origin
git tag NAME-vX.Y.Z COMMIT
git push origin NAME-vX.Y.Z
python3 scripts/released_inputs.py --tag NAME-vX.Y.Z
```

Do this after the SDK is published and **before signing**. The last command needs only the tag, no
archive and no record. It refuses a tag that is missing or not on `main`, another version than the
one at that commit, and old libraries. Until the package is published, a wrong tag can be deleted
(`git push origin --delete NAME-vX.Y.Z` and `git tag -d NAME-vX.Y.Z`) and set again. A published
version can never be used again, so a mistake found later costs a new version. After publication
never move or delete the tag: the record in `packages/released.txt` must name its commit. Build the
package on exactly this commit, because no check can see what an archive was built from.

The tag starts no workflow: `ci.yml` runs for branches and pull requests, and `sdk-release.yml` only
for `sdk-*`.

## Phase 3 — tools for separate projects, and pilots

**3A.** A minimal SDK (headers, `start.o`, `libsloplibc.a`, build rules, ELF audit, test
image, all pinned), shared CI and one release generator, tried on `slophello`. Trial
releases use throwaway keys. Add no signing key to GitHub.

`make sdk-archive` writes the SDK as one versioned archive with a test image and `spam`,
which a component's repository pins by its SHA-256 (D-240). `make sdk-test` builds
components from it (D-238), and `make run-test-sdk` boots `slopbox` and `slophello` with
it. `scripts/release.py` is the release generator, and `make release-test` tries it on
`slophello` (D-241). Both are in the archive. `.github/workflows/component.yml` is the
shared CI, and the tag `sdk-N` publishes an archive that CI on `main` tested (D-242). The first
one is [`sdk-2`](https://github.com/Slopinux/slopinux/releases/tag/sdk-2), of 2026-12-26.
[`sdk-3`](https://github.com/Slopinux/slopinux/releases/tag/sdk-3), of 2026-12-27, has the `slopctl` that
refuses incomplete answers in its test image, and `sloplibc` with the debug allocator in `sdk/test/`, for
`sloplogd` (D-273). [`sdk-4`](https://github.com/Slopinux/slopinux/releases/tag/sdk-4), of
2026-12-28, makes a library's package with its recipe (D-280), knows programs in `libexec/` (D-281) and
takes a component that is only a `slopsh` script (D-285). The newest is
[`sdk-5`](https://github.com/Slopinux/slopinux/releases/tag/sdk-5), of 2026-12-31: it boots the pinned
kernel, has `sloplibc` 0.1.1 and started one round of releases (D-288). `slophello`'s own repository uses the
SDK, the generator and the shared CI too.

**3B, `slopfetch`.** It has its own repository with its history. Its first release from there,
0.1.3, was installed from `dev` and built from the recipe in QEMU. It is in no image (D-268), so its
files here were removed directly after that. Its later releases, 0.1.4 to 0.1.6, changed nothing here but the
record. Update and rollback were tried in QEMU with the published packages
([LIVE-REPO.md](spam/LIVE-REPO.md#contents-of-dev)). [Moving a component](#moving-a-component) has the steps.

**3C, `slopcc`.** Approved by the owner on 2026-12-23. It came before `slopfetch`'s second release,
because twelve recipes needed a new `slopcc` first (D-277). Every suite keeps running in one place,
and it is decided which (D-253): suites that test the compiler move, also those that take the
components' sources as input, from a pinned checkout of this repository. The suites and images of
the other components as compiled by `slopcc` stay here, in `slopcc-build/`, and run against a pinned
release ([the suites](slopcc-build/TESTING.md)). `slopcc` has its own repository since 2026-12-27 (D-255),
its releases there since 0.1.2 are published, and its files here are gone (D-278). A new release
gets here by a change of one line, `slopcc-build/slopcc.lock`: an owner adds `release.tar` from
CI's artifact to the release page of the tag, and an agent writes its SHA-256 and address there and
runs the suites.

Still open, in `slopcc`'s repository: its group B runs in a checkout of this repository
(`slopinux.commit`) and puts `slopcc`'s files over it. That commit can stay where it is, before the
removal. Before it is raised past the removal, `settings.mk` there has to add `slopcc` to
`COMPONENTS` on the command line and to bring what was only here: the rule of `slopcc-libc-stage2`,
`slopcc-build-check-test` and `slopcc-libc-compare-test` in `SLOPCC_STAGE2_SUITES`, and
`scripts/tests/stage2-suites-check.py`. Both sides then also have a rule for
`build/slopcc-packages/`, so one needs another directory. Until that is done, `slopcc` is not tested on newer
sources of the components there. What the components are as compiled by the released `slopcc` is
tested here with every change.

Done when: `slopfetch` builds, tests and makes a trial release without cloning this
repository, and its second release edits nothing here except the pinned version.

### Moving a component

Every component has moved. The history of its files is in its own repository and here. `scripts/split-component.py`,
which wrote these repositories, was removed with D-287; the steps are in the history of this file.

**A new program** starts in a repository of its own, whose name an owner confirms first. Copy the files of
`slopdisk`, the newest one: the files that all repositories have (they are also in
`scripts/component-repository/`), `settings.mk`, `recipe/`, `docs/NAME/` and `tests/NAME/boot.sl`, a
script that a booted Slopinux runs as root. Comments in `scripts/component.mk` describe the variables of
`settings.mk`. `sdk.lock` pins the SDK, `NAME.lock` the source of a library (D-254) and `NAME.header` the
header of another program at the tag of its release (D-272).

**A release.** Only an owner merges, tags, signs and publishes. In this order:

1. **Agent:** in the component's repository a pull request with a higher version: `RELEASE_VERSION` in
   `settings.mk`, for `slopfetch` `VERSION` in `slopfetch/main.c`, for `spam` also the one in
   `spam/src/cli.rs`, and for `slopcc` `VERSIONS` in `scripts/make-slopcc-packages.py`. **Owner:** merge it.
2. **Owner:** tag it. CI tests the tag and keeps the unsigned files as the artifact `release`. Check, sign
   and publish them to `dev` ([LIVE-REPO.md](spam/LIVE-REPO.md#publishing)).

   ```sh
   git tag vX.Y.Z RELEASE_COMMIT
   git push origin vX.Y.Z
   ```

3. **Agent:** in QEMU, install the package from `dev` and build it from the recipe. For the second release
   also update to it and roll back.
4. **Owner:** for a package of the images, publish the same signed files in `core` too, which the images use
   (D-256), and for `slopfetch` in `extra` instead (D-268). If this repository uses the component, add
   `release.tar` from CI's artifact to the tag's release page, for a library also its source archive.
5. **Agent:** a pull request here: the line in `packages/released.txt`, the new SHA-256 and address in
   `releases/programs.lock` (for `sloplibc` in `slopcc-build/sloplibc.lock`, for `slopcc` in
   `slopcc-build/slopcc.lock`) and the new commit in `releases/sources.lock`. All suites run with them. A
   change of `sloplibc` or `slopcrypto` also needs a higher number in `scripts/sdk-version`.

The suites here that use a component are listed in the `TESTING.md` of its repository, under "Suites that
stay in Slopinux/slopinux".

What differs:

- **Libraries.** Programs are built with the source archive of `sloptls`, `sloplibc` or `slopcrypto`,
  which they pin or which the SDK has (D-254, D-260, D-263). `make release` builds the library from the
  archive. The packages of `sloplibc` and `slopcrypto` are compiled by the `slopcc` that `slopcc.release`
  pins, with the recipe (sloplibc-001, slopcrypto-001, D-280). `slopcrypto`'s accepts only the `slopcc`
  whose output was compared. `sloptls` gets a package together with the optional Rust package (D-266).
  Any component can be tried with a candidate before its release: put the archive into `build/` there
  and its SHA-256 into `NAME.lock`, which replaces the library, headers and Rust crate of the SDK. Delete
  `build/` before such a lock is added or removed. Before `sloptls.lock` in `spam` advances, `spam`'s own
  suites have to pass with exactly that archive: they need the files in `sloptls/testing/`.
- **`spam`** has no recipe, so in step 3 only the package is installed. Its update replaces the `spam`
  that does it. Try that in QEMU before the package goes to the images.
- **`test-journal-record` and `test-crash-writer`** are only for tests (D-265): the owner publishes
  nothing in a channel. The tests here take them from their release pages.
- **`slopcc`** has two packages, `slopcc` and `slopcc-bootstrap` (D-255), until the second one is dropped
  (D-266). Sign the starting package only when its version is new.

## Phase 4 — the other components

Every component gets its own repository (D-258), and this one uses their signed packages at
pinned versions, not git submodules. It starts after phases 2 and 3. [The order](#the-order) has
all of them; `sloplibc`, `slopcrypto`, `sloptls`, `spam`, `slopbox`, `slopsh`, `slopgfx`, `slopnet`,
`slopsetup`, `slopinstall`, `test-journal-record`, `test-crash-writer`, `sloplogd`, `sloplog`,
`slopinit`, `slopctl` and `slopuser` have moved:

1. `spam`, which changes most often, with `sloptls` before it because `spam` links it.
   Building an image needs a `spam` to install packages with, so a pinned one has to come
   from outside the build.
2. `slopbox` and `slopsh` (D-249).
3. `slopgfx` (slopgfx-001). It starts `/bin/login-verify` (D-239), so the two packages must agree
   on [that interface](https://github.com/Slopinux/slopuser/blob/main/docs/slopuser/README.md#login-verify), wherever each of them is.
4. `slopnet` (slopnet-001).
5. `slopsetup` and `slopinstall` (D-264).
6. `test-journal-record` and `test-crash-writer` (D-265).
7. `slopuser` with `slopauth` (D-282).

They link `sloplibc`, and `sloptls`, `spam` and `slopuser` also `slopcrypto`. The SDK is made from the
pinned commits of these two (D-287). A
fix in either reaches a static program only when that program is released again:
[After a fix in a shared library](#after-a-fix-in-a-shared-library).

Suites that need several components stay here and run against the pinned releases.

Done when: every program, library and package in [the table](#the-repository-of-each-program) is
built and released from its own repository, the SDK is made from pinned releases, no copy with a
condition is left, and all four images pass their QEMU suites from pinned packages.

### After a fix in a shared library

Every program contains its own copy of `sloplibc`, and some of `slopcrypto` and `sloptls`. It
keeps the old code until it is released again with the new library (D-252). What has to be
released again:

| Fix in | Packages |
|---|---|
| `sloplibc` | all that have programs, `slopcc-bootstrap` too, and `sloplibc` itself for the programs that users build |
| `slopcrypto` | `slopuser`, `spam` |
| `sloptls` | `spam` |

The optional Rust package (`rust-port/`) contains `sloplibc` too, but is not published.

If it is not certain which programs use the faulty function, release all of them. In this order,
where again only an owner merges, tags, signs and publishes:

1. **Agent:** the fix with a regression test in the library's own repository and a release of it. Then here
   one pull request with the commit of that release in `releases/sources.lock` and, for `sloplibc` and `slopcrypto`,
   a higher number in `scripts/sdk-version`.
2. **Owner:** merge it. If the number is new, publish the SDK that CI on `main` built from the merged
   commit, `COMMIT`. **Agent:** then add its line to `scripts/sdk-published`, which `make sdk-test` prints
   (D-280).

   ```sh
   git fetch origin
   git tag sdk-N COMMIT
   git push origin sdk-N
   ```

3. **Agent:** in each affected component repository a pull request with a higher version and a
   new pin of what was fixed: `sdk.lock`, or for `sloptls` the `sloptls.lock` of `spam`. `slopcc`
   comes first, because the recipes of the others build with it; `slopcc-bootstrap` gets a higher
   version too, and `slopcc-build/slopcc.lock` here the new release. **Owner:** merge, tag, sign and
   publish each.
4. **Agent:** look for a component that was forgotten. This shows only what would be built
   today; whether it was also released is checked in step 5. Each line must name the new release:

   ```sh
   for name in sled slophello slopfetch slopmatrix slopcc spam slopbox slopsh slopgfx slopnet \
           sloplogd sloplog slopinit slopctl \
           slopsetup slopinstall test-journal-record test-crash-writer; do
       echo "$name $(curl -fsSL https://raw.githubusercontent.com/Slopinux/$name/main/sdk.lock)"
   done
   echo "spam $(curl -fsSL https://raw.githubusercontent.com/Slopinux/spam/main/sloptls.lock)"
   ```

5. **Owner or agent:** new locks and images ([above](#the-first-released-images), steps 3 to
   7). The check in step 4 there names every package that still contains the old library: those in
   the locks, and the newest one of each name in `packages/released.txt`, also `slopcc`. The fixed images have to be out before the next two steps, which tell users to take them.
6. **Owner:** when that check passes, withdraw the faulty versions in every channel that has them,
   so that `spam check` warns whoever installed one ([README](https://github.com/Slopinux/spam/blob/main/docs/spam/README.md)). `admin.py` and
   `publisher.py` are those of [spam-tools](https://github.com/Slopinux/spam-tools), `PIN` is the
   fingerprint of the channel and `KEY` your `targets` key for it. Each request withdraws one
   version and needs a new copy:

   ```sh
   python3 -IB publisher.py get dev COPY
   python3 -IB admin.py unpublish dev COPY PIN REQUEST.json KEY NAME@VERSION "REASON"
   python3 -IB publisher.py send REQUEST.json
   ```

   A version of `slopcc` is refused as long as a package in the channel names it as a build
   dependency, even if the fixed one is there. `spam repo unpublish` has `--ignore-dependents` for
   this, but `admin.py` cannot pass it on yet, so `spam-tools` needs a change first. Use the option
   only when the fixed version is published; then clients can still build the recipes, although
   the message says that they cannot.
7. **Owner:** say in the announcement who has to do what:
   - **A system installed from the ISO:** `spam update` and `spam upgrade` as `root`, then a restart. `/init` and the
     programs in `/bin` are links into the packages, and `/bin/passwd` is renewed at the next start (D-284). Until
     the restart PID 1 and the running services are still the old programs. The kernel is in no package.
   - **`slopinux.img` and Live** are fixed by a new image. Their programs are not installed packages,
     so `spam upgrade` does not change them and `spam check` does not warn about them. For
     logins, `spam install NAME` puts the fixed program before the one in `/bin`, with `--system`
     for all users; `/init`, the services, the login and `passwd` stay those of the image (D-243).
   - `spam update` and `spam upgrade` also fix the packages that users installed for themselves.
   - Programs that users compiled themselves must be compiled again with the new `slopcc`.

## What this repository takes from the components

- **Released programs** (`releases/programs.lock`): every image, the installer, and the `spam` that installs
  packages into the images.
- **Sources at the commits of these releases** (`releases/sources.lock`), in `build/source` (D-287):
  - the SDK: headers, libraries, `source/` and the programs of its test image. `make sdk-test` builds every
    component from its own directory and the SDK, and gets the bytes of the ordinary build;
  - the UBSan builds and their images, and `ubsan-trap-run`, a script of `sloplibc`;
  - the components as compiled by `slopcc`, with their suites (`slopcc-build/`);
  - the test programs of the images: `slopinit-selftest`, `slopinit-test-service`, `login-tty-survivor`,
    `passwd-lock-probe`, `stage6-disk-test` and `slophello`, and the scripts `smoke.sl` and `posix.sl`;
  - `rust-port/platform.c`, which includes `slop_syscall.h`, a private header of `sloplibc`;
  - the root-only parts of the components' suites (`make check-components`).
- **Interfaces between programs** that only a whole image can test: `slopgfx` starts `slopuser`'s
  `/bin/login-verify` (D-239, [the interface](https://github.com/Slopinux/slopuser/blob/main/docs/slopuser/README.md#login-verify)),
  `slopsetup` starts `slopuser` and `passwd` and moves `/bin/slopinit` to `/init`, and an image makes `passwd` set-user-ID
  root (D-243).

Group B of `slopcc`'s suites, in its repository, compiles the sources of every C component in a checkout of
this repository at `slopinux.commit`. That commit has to stay one that has the copies, until `settings.mk`
there calls `make source-tree` and works in `build/source`.

## Rules

- No component stays in this repository for good (D-258). A copy in two repositories is
  temporary and has [a condition for its removal](#copies-that-exist-only-for-the-move).
- A component's repository has no script, credential or CI job that publishes to the official
  SPAM repository.
- Dependency, audit and safety rules in [AGENTS.md](../AGENTS.md) apply in every
  repository. Never weaken the ELF audit to make a split work.
- Keep every existing test. A moved test keeps its cases and pass criteria.
- Agents hold no signing keys and publish nothing. ZBager signs for `core` (D-275).
- The ISOs are public since 2026-12-31, so there can be installed systems. Before a release, try `spam upgrade`
  and `spam rollback` on a system that was installed from the present ISO.
- Remove old sources only after every user of them has switched and a full build passes
  without them.
- Stop and ask the owner if a file's origin is unknown, a test would be lost, permissions
  would change without review, or there is no way back to the previous version.

## Order

Phase 0 items 1 and 2 come first because they touch files everyone edits. Phase 1 and 3A
can then run side by side. Phase 2 needs phase 1. Phase 4 comes last;
[its own order](#the-order) is above. Claim an item as AGENTS.md §1 describes before starting it.
