# Building from packages and splitting repositories

What agents may work on to build Slopinux images from SPAM packages and to move every
program, library and package into its own Git repository. It is a short version of a longer
plan by the owners. Merging this file records the owner's approval of phases 0 to 4 as
written here. Anything later needs a separate decision.

"Phase" means a step of this plan. "Stage" keeps its meaning from [ROADMAP.md](ROADMAP.md).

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
conflicts in the Makefile's target lists and the shared documents. Three merges are few, so
measure once more when the components have moved.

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
`Slopinux/slopinux`. Step 4 of [the move](#moving-a-component) changes it.

| Repository | Holds | Today in | Edit it in | Together with | Used by | State |
|---|---|---|---|---|---|---|
| `slophello` | program | `slophello/` | its own repository | nothing | Stage 1 image, the Rust package's test image, SDK, compiler and SPAM tests | has its repository, which uses the SDK (3A) |
| `slopfetch` | program, only a SPAM package (D-268) | its own repository | its own repository | nothing | no image | moved: 0.1.3 is published in `dev`; no files here any more |
| `slopmatrix` | program, only a SPAM package | its own repository | its own repository | nothing | no image | made there; 0.1.1 is published in `dev` |
| `slopbox` | program; its commands are links to it | its own repository; a copy in `slopbox/` | its own repository | nothing | images, SDK | moved: 0.1.1 is published in `dev` and `core`, 0.1.2 in `dev` |
| `slopsh` | program | its own repository; a copy in `slopsh/` | its own repository | nothing | images, SDK | moved: 0.1.1 is published in `dev` and `core` |
| `slopgfx` | program; `slopui` is a link to it | its own repository; a copy in `slopgfx/` | its own repository | nothing; starts `login-verify` | images | moved: 0.1.1 is published in `dev` and `core`. `run-test-gfx` here builds the copy, so before a change of the program is released it has to be run with the files from there |
| `spam` | program | its own repository; a copy in `spam/` | its own repository | nothing; links `sloptls` | images, SDK | moved (D-254): 0.1.1 is published in `dev` and `core`, 0.2.0 in `dev`, without a recipe (D-167) |
| `sloptls` | library (Rust) | its own repository; a copy in `sloptls/` | its own repository | nothing | `spam` | moved as source: 0.1.0 is [released](https://github.com/Slopinux/sloptls/releases/tag/v0.1.0), which `spam`'s repository pins. Its package follows together with the optional Rust package, because a compiled Rust library works only with the `rustc` that made it (D-266) |
| `slopcc` | the compiler: `slopcc`, `slopas`, `slopld`, `sloparc`, `cc` and the library that they share (D-266) | its own repository | its own repository | nothing | recipes, users; `slopcc-build/` here, which pins its release (D-278) | moved: 0.1.2 is published in `dev`; no files here any more; `sloplibc`'s files in its package and the second package `slopcc-bootstrap` are transitional |
| `sloplibc` | library, `start.o`, headers, Rust interface | its own repository; a copy in `sloplibc/` | its own repository | nothing | every program, SDK, `slopcc`'s package | moved (D-260): 0.1.0 is published in `dev`, and its source is [released](https://github.com/Slopinux/sloplibc/releases/tag/v0.1.0) for programs that pin it. `slopcc` compiles its package with the recipe (sloplibc-001 there; D-266, items 8 and 9). [D-261](DECISIONS.md) has the order in which `slopcc` starts to use its package ([#523](https://github.com/Slopinux/slopinux/issues/523)) |
| `slopcrypto` | library, header, Rust interface | its own repository; a copy in `slopcrypto/` | its own repository | nothing | `sloptls`, `spam`, the account programs, SDK | moved (D-263) on 2026-12-28. `slopcc` compiles its package with the recipe (slopcrypto-001 there; D-266, items 8 and 9): 0.1.0 is published in `dev`, and its source is [released](https://github.com/Slopinux/slopcrypto/releases/tag/v0.1.0) for programs that pin it |
| `slopnet` | program | its own repository; a copy in `slopnet/` | its own repository | nothing | images, SDK | moved: 0.1.1 is published in `dev` and `core` |
| `slopinit` | program | its own repository; a copy in `slopinit/` | its own repository | nothing but two headers: its own `slopinit/include/slopinit.h`, which `slopctl` uses, and `sloplogd.h`, which its repository pins (D-272) | images, SDK | moved (D-274): 0.1.1 is published in `dev` and `core` |
| `slopctl` | program | its own repository; a copy in `slopctl/` | its own repository | `slopinit`: `slopinit.h`, which its repository pins (D-272) | images, SDK | moved (D-274): 0.1.1 is published in `dev` and `core` |
| `sloplogd` | program | its own repository; a copy in `sloplogd/` | its own repository | nothing but its own header `sloplogd/include/sloplogd.h`, which `slopinit`, `sloplog`, the account programs and `test-journal-record` use | images, SDK | moved (D-273): 0.1.1 is published in `dev` and `core`. Programs here use the copy of the header |
| `sloplog` | program | its own repository; a copy in `sloplog/` | its own repository | `sloplogd`: `sloplogd.h`, which its repository pins (D-272) | images | moved (D-273): 0.1.1 is published in `dev` and `core` |
| `slopuser` | the five account programs `getty`, `login`, `login-verify`, `passwd` and `slopuser`, and the library `slopauth` that they share: checking passwords and changing accounts (D-270, D-271) | its own repository; copies in `slopuser/` and `slopauth/` | its own repository | `sloplogd`: `sloplogd.h`, which its repository pins (D-272) | images; `slopgfx` starts `login-verify` | moved (D-282) on 2026-12-28. Its first release there, 0.1.1, is published in `dev`; `core` has 0.1.0, made here |
| `slopsetup` | program, `/init` of a fresh disk; until 2026-12-28 `stage10-firstboot` (D-279) | its own repository; a copy in `slopsetup/` | its own repository | nothing; starts `slopuser` and `passwd` | disk | moved (D-264) on 2026-12-28: 0.1.0 is published in `dev` and `core` |
| `slopinstall` | program, `/init` of the installer; until 2026-12-28 `stage10-install` (D-279) | its own repository; a copy in `slopinstall/` | its own repository | nothing | installer | moved (D-264) on 2026-12-28: 0.1.0 is published in `dev` and `core`. Version 0.2.0 is a `slopsh` script that installs from packages, published in `dev` only: the installer image here still needs 0.1.0 ([#580](https://github.com/Slopinux/slopinux/issues/580)) |
| `slopdisk` | program: prepares an empty disk for `slopinstall` (D-284) | its own repository | its own repository | nothing | the installation medium from packages | made there; 0.1.0 is published in `dev` |
| `test-journal-record` | test program; never published in an official channel; until 2026-12-28 `stage6-journal-record` (D-279) | its own repository; a copy in `test-journal-record/` | its own repository | `sloplogd`: `sloplogd.h`, which its repository pins (D-272) | Stage 6 image, its tests | moved (D-265) on 2026-12-28: 0.1.0 is [released](https://github.com/Slopinux/test-journal-record/releases/tag/v0.1.0) |
| `test-crash-writer` | test program; never published in an official channel; until 2026-12-28 `stage6-crash-writer` (D-279) | its own repository; a copy in `test-crash-writer/` | its own repository | nothing | Stage 6 image, its tests | moved (D-265) on 2026-12-28: 0.1.0 is [released](https://github.com/Slopinux/test-crash-writer/releases/tag/v0.1.0) |
| `kernel` | configuration and build scripts; no SPAM package | own repository | its own repository | nothing | images | exists (D-257); its release v7.4-1 of 2026-12-28 is the kernel of the images and of the QEMU suites here (D-283) |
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
2. **`sloplibc`, then `slopcrypto`.** After that the SDK is made from their pinned releases, not
   from files here. The work can be prepared side by side with item 1. Both
   have moved, and neither needs a release of the other for a changed function of `slopcrypto` (D-263).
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

A file under `copies` in a `split.toml` is in two repositories. `LICENSE` stays so. Every other
copy goes when its condition is met:

| Copy | In | Goes when |
|---|---|---|
| `tests/slopsh/posix.sl`, `config/slop/slopsh-root.conf` | `slopsh`; here for `slopinit`'s self-test, and as the example of a root configuration | the images take `slopsh` from its package, and both files come from the same release. It does not have them yet; how they get here is open |
| `slophello/` here, which only follows its own repository | `slophello` | the Stage 1 image, the Rust package's test image and the tests here take it from a pinned release |
| `slophello/slophello.c`, `spam/recipes/slophello` | `spam`, `slopcc` | `slophello` has a release made with the SDK: then they pin that |
| `scripts/tests/slopcrypto-branches-slopcc.txt` | `slopcrypto`, where it is edited; here for `slopcc-build/` | `slopcc-build/` takes `slopcrypto` from its pinned release |
| the files of `sloplibc` in `slopcc`'s package | `slopcc` | `slopcc` depends on the package `sloplibc`: step 4 of D-261 ([#523](https://github.com/Slopinux/slopinux/issues/523)) |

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
that it installs, `slopinux.iso.disk.report` (D-251). Still open for phase 2: the first real locks. The next
section has the steps.

Done when: every program in a released image comes from a verified package, all four images
pass their QEMU suites, and a missing package stops the build.

### The first released images

The twelve base packages 0.1.0 are in `core` since 2026-12-26, signed by ZBager (D-275), and
`sdk-2` is released, so step 2 is done for them. Images built from them passed the suites of step 6
as a trial with Arch's kernel. On 2026-12-28 `core` also got `slopsetup` and `slopinstall` 0.1.0 and the
nine packages 0.1.1 from the components' own repositories, and on 2026-12-29 five more, among them
`slopuser` 0.1.1; the same suites passed both times. Step 1 is done too: the kernel is Linux 7.4 (D-283).
There is no lock in this repository yet, because the check of step 4 still refuses `slopcc` 0.1.2,
`slopcc-bootstrap` 0.1.0 and `slopfetch` 0.1.3, which were made with SDK 2 and are in no image. Until then
every image is a development image, built from this tree. Only an owner signs, publishes and merges:

1. **Owner:** publish a release of [Slopinux/kernel](https://github.com/Slopinux/kernel) (D-257).
   **Agent:** then a pull request here that writes its SHA-256 and address into `scripts/kernel.lock`
   (D-283). **Owner:** merge it. Done for v7.4-1.
2. **Owner:** publish the SDK of the merged commit if its number has no release yet ([step
   2](#moving-a-component)), because the checks here and in step 4 compare with its libraries. Then
   [tag each package](#the-tag-of-a-package-made-here) on the same commit and check the tags. Only
   then sign the packages that `make packages` writes on it, and publish them in `core`
   ([LIVE-REPO.md](spam/LIVE-REPO.md#publishing)). All base packages must be in the one repository
   that the images use (D-256). Leave out a component that has moved: its
   package comes from its own release ([step 8](#moving-a-component)). A version never has two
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

4. **Agent:** add a line to `packages/released.txt` for each new archive, with the commit that it
   was made from, which is that of its tag and is on `main` of its repository; for
   `slopcc-bootstrap` that is the lowest release of `slopcc` with its version.
   Add one also for each new release, made with the SDK in its own repository, of a package that
   is in no image (`slopcc`, `slopcc-bootstrap`, `slophello`, `slopfetch`, `slopmatrix`,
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
   make locked-images SPAM_REPO=https://spam.piwo.ovh/core SPAM_CA=FILE SPAM_METADATA=MEDIUM.tar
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

7. **Open:** nobody has decided yet who publishes the images, where, and how a user checks
   them. An owner does it, after the two reviews that [stage10](stage10/STATUS.md) still names.

For an update, publish the new packages and repeat steps 3 to 7. A new kernel, loader or tool
and a changed file of `config/slop` or of the scripts in the locks need them too.

### The tag of a package made here

A package that is released from this repository, one of `packages/base.toml`,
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
`sloplogd` (D-273). The newest is [`sdk-4`](https://github.com/Slopinux/slopinux/releases/tag/sdk-4), of
2026-12-28: it makes a library's package with its recipe (D-280), knows programs in `libexec/` (D-281) and
takes a component that is only a `slopsh` script (D-285). `slophello`'s own repository uses the SDK, the
generator and the shared CI too.

**3B, `slopfetch`.** It has its own repository with its history. Its first release from there,
0.1.3, was installed from `dev` and built from the recipe in QEMU. It is in no image (D-268), so its
files here were removed directly after that. Still open: the second release, which tests update and
rollback, as for every component.
[Moving a component](#moving-a-component) has the state and the steps.

**3C, `slopcc`.** Approved by the owner on 2026-12-23. It came before `slopfetch`'s second release,
because twelve recipes needed a new `slopcc` first (D-277). Every suite keeps running in one place,
and it is decided which (D-253): suites that test the compiler move, also those that take the
components' sources as input, from a pinned checkout of this repository. The suites and images of
the other components as compiled by `slopcc` stay here, in `slopcc-build/`, and run against a pinned
release ([the suites](slopcc-build/TESTING.md)). `slopcc` has its own repository since 2026-12-27 (D-255),
its first release there, 0.1.2, is published, and its files here are gone (D-278). A new release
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

The steps are the same for every component; `NAME` is its name, and the table below has what
differs. Everything that can be prepared here is done for the components in that table. `sdk-2`,
`sdk-3` and `sdk-4` are published, and the base packages 0.1.0 were made here (D-275). `slopfetch` has
moved, as the first.

`NAME/repository/` holds what only the new repository needs and only this component has: the
recipe, the README, `settings.mk` and the list of its files, `split.toml`. The Makefile, CI, agent
rules and build instructions are the same for all and are in `scripts/component-repository/`.
`scripts/split-component.py` writes the repository with two branches: `main`, the commits that
`git log` lists for the component's files, also at the paths that they had before (`former` in
`split.toml`, D-264), and `build/slopinux-sdk`, one commit that makes it
build on its own.
`make split-test-NAME` tests and releases it there, and `make run-test-sdk` boots it.

**Prepare (agents), in a pull request here:**

1. Cut the ties that [the last table](#what-still-ties-the-components-to-this-repository)
   names. The rules in `NAME/rules.mk` must work in both places: `$(SCRIPTS)` is the directory of shared scripts, `scripts` here
   and `sdk` there. Rules that need other components move to the top `Makefile` or to those
   components.
2. Write `NAME/repository/`: `split.toml`, `settings.mk`, `README.md`, `recipe/build.sh.in` and
   `recipe/package.toml.in`. Copy slopbox's and change them. Comments in `split-component.py`,
   `split-test.py` and `scripts/component.mk` describe the keys and variables. With `former`, look
   at the files in the exported history: no script can tell whose an old path was.
3. Write `tests/NAME/boot.sl`, a script that a booted Slopinux runs as root.
4. Run `make split-test-NAME` and `make run-test-sdk`. No list has to be edited for that. Then
   run `make check` and `make run-tests` once in `build/test/split/NAME/repository`, where the
   first test left the SDK and has already run `make release`.
5. List the suites that stay here in `docs/NAME/TESTING.md`, and add a row to the table below.

**Move.** Only an owner merges, tags, signs and publishes. In this order:

1. **Owner:** merge the pull requests here. CI on `main` must pass on the merged commit, called
   `COMMIT` here (its full ID).
2. **Owner:** publish the SDK that CI built from it. `N` is the number in
   `scripts/sdk-version` of that commit. The release page shows the archive's SHA-256, called
   `SUM` here. One SDK serves every component that was ready in that commit.

   ```sh
   git fetch origin
   git tag sdk-N COMMIT
   git push origin sdk-N
   ```

   **Agent:** then add its line to `scripts/sdk-published`, which `make sdk-test` prints (D-280).

3. **Agent**, once the owner has made an empty repository `Slopinux/NAME`: in a checkout of
   `COMMIT`, write the repository, push both branches and open a pull request from
   `build/slopinux-sdk` there.

   ```sh
   python3 scripts/split-component.py NAME build/split/NAME \
       --sdk-url https://github.com/Slopinux/slopinux/releases/download/sdk-N/slopinux-sdk-N.tar.gz \
       --sdk-sha256 SUM --workflow COMMIT
   cd build/split/NAME
   git push https://github.com/Slopinux/NAME.git main build/slopinux-sdk
   ```

   If `split.toml` has `headers`, add for each
   `--header https://raw.githubusercontent.com/Slopinux/OTHER/vX.Y.Z/OTHER/include/OTHER.h SHA256`,
   with the newest release of the program `OTHER` (D-272).

   Both branches can be pushed before steps 1 and 2, but then CI there fails until a commit
   puts the published SDK into `sdk.lock` and a commit of `main` into
   `.github/workflows/ci.yml`.

   If the repository has these branches already, run the script again with a new directory and
   `--published https://github.com/Slopinux/NAME.git`, and push both branches as above, never with
   force. They then contain the published ones, also if the history written now does not (D-262).
   Changes made only in the pull request there stay. The script stops if the published `main` has
   changes that were not made here, or if the pull request and the new files changed the same lines.
   Look at these changes and merge them there by hand.

   Before the next step, compare the moved files with those of `COMMIT`, and require a new CI run
   with exactly the published SDK. The shared files in a component's repository are older than those
   here until this is done.
4. **Owner:** merge that pull request when its CI passes. From then on the component changes only
   in its own repository, and the copy here stays as it is. Only the copy of a library follows
   its releases: until step 9 the SDK and the packages made here contain the copy, so each
   release is copied here and never edited here: from its tag, all files that `moves` in
   `NAME/repository/split.toml` lists, because the build here names the tests too.
   `NAME/repository/` itself stays as it is. **Agent:** a pull request here that changes "Edit it
   in" and "State" in [the table](#the-repository-of-each-program).
5. **Agent:** if the first version in the table is not the one in the files, a pull request
   there that raises it. If a package with that version was already published from here, take the
   next one. **Owner:** merge it.
6. **Owner:** tag the release there, `X.Y.Z` being the version. CI tests it and keeps the
   unsigned files as the artifact `release`. Check, sign and publish them to `dev`
   ([LIVE-REPO.md](spam/LIVE-REPO.md#publishing)). The recipes need the package
   `slopcc` in one of the channels that the user has added: any version for `slopfetch` and
   `slophello`, 0.1.2 for the twelve that D-277 names. `dev` has 0.1.2.

   ```sh
   git tag vX.Y.Z RELEASE_COMMIT
   git push origin vX.Y.Z
   ```

7. **Agent:** in QEMU, install the package from `dev` and build it from the recipe.
8. Steps 5 to 7 again for a second release, then update to it and roll back. **Owner:** for a
   package of the images, then publish the same signed files in `core` too, which the images use
   (D-256); for `slopfetch` in `extra` instead (D-268), after `slopcc`, which its recipe needs.
9. **Agent**, after phase 2: a pull request here that takes the pinned package into the images
   and removes the files under `moves` in `split.toml`, except `docs/NAME/DECISIONS.md` if the
   index in [DECISIONS.md](DECISIONS.md) has entries of it. Files under `copies` stay until
   [their condition](#copies-that-exist-only-for-the-move) is met. It also changes what else names
   the component: `COMPONENTS` in the `Makefile`, its entry in `packages/base.toml`, links to its
   documents, and what the tables say. Before the first of these pull requests `locked_image.py`
   and `stage10.py` need another list of the images' packages and programs: today they read it from
   `packages/base.toml`. `slopfetch` is in no image, so its files went directly after step 7, without
   waiting for phase 2 or for the second release (D-268).

|  | `sloplibc` | `slopfetch` | `slopbox` | `sloptls` | `slopgfx` | `slopsh` | `spam` | `slopcc` | `slopnet` | `slopsetup`, `slopinstall` | `test-journal-record`, `test-crash-writer` | `sloplogd`, `sloplog` | `slopinit`, `slopctl` | `slopuser` |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Version | `RELEASE_VERSION` in `settings.mk` | `VERSION` in `slopfetch/main.c` | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` | `VERSIONS` in `scripts/make-slopcc-packages.py` there | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` | `RELEASE_VERSION` in `settings.mk` |
| First version | 0.1.0 | 0.1.3; 0.1.2 was published in the retired `main` channel | 0.1.1; 0.1.0 is in `core` | 0.1.0 | 0.1.1; 0.1.0 is in `core` | 0.1.1; 0.1.0 is in `core` | 0.1.1; 0.1.0 is in `core`, and `spam/src/cli.rs` has the version too | 0.1.2; 0.1.1 is in the channel `dev` | 0.1.1; 0.1.0 is in `core` | 0.1.0; `core` has 0.1.0 of both under their old names (D-279) | 0.1.0 | 0.1.1; 0.1.0 is the package made here | 0.1.1; 0.1.0 is the package made here | 0.1.1; 0.1.0 is the package made here |
| Copied, also stays here | `LICENSE` | `LICENSE` | `LICENSE` | `LICENSE` | `LICENSE` | `LICENSE`, `config/slop/slopsh-root.conf`, `tests/slopsh/posix.sl` (`slopinit`'s self-test runs it) | `LICENSE`, `slophello/slophello.c` | `LICENSE`, `slophello/slophello.c`, `spam/recipes/slophello` | `LICENSE` | `LICENSE` | `LICENSE` | `LICENSE` | `LICENSE` | `LICENSE` |
| Boot tests there | `run-test-libc`, `run-test-libc-ubsan`, `run-test-rust` | `boot.sl` | `boot.sl`, the find race | `boot.sl` | `boot.sl`, which can only show that `slopgfx` refuses cleanly: the SDK's test image has no graphics driver | `boot.sl` | `boot.sl` and the eight `run-test-spam-*` | `boot.sl` | `boot.sl`, `run-test-slopnet`, `run-test-slopnet-dhcp` | the program alone as `/init`, which gives up, and `boot.sl` | `boot.sl` | `boot.sl` | `boot.sl`; `slopinit` also `run-test-reboot` | `boot.sl` |
| Suites that stay here | none of its own; `slopcc-build/` runs its suites on the build by `slopcc` | none; the suite on the build by `slopcc` went with the files | those listed in [its TESTING.md](slopbox/TESTING.md#suites-that-stay-in-slopinuxslopinux) | none | those listed in [its TESTING.md](slopgfx/TESTING.md#suites-that-stay-in-slopinuxslopinux), `run-test-gfx` above all. Step 9 moves their descriptions from that file to [TESTING.md](TESTING.md) | those listed in [its TESTING.md](slopsh/TESTING.md#suites-that-stay-in-slopinuxslopinux) | those listed in [its TESTING.md](spam/TESTING.md#suites-that-stay-in-slopinuxslopinux) | group C, in [slopcc-build](slopcc-build/TESTING.md) | those listed in [its TESTING.md](slopnet/TESTING.md#suites-that-stay-in-slopinuxslopinux) | those listed in their TESTING.md ([first boot](slopsetup/TESTING.md#suites-that-stay-in-slopinuxslopinux), [installer](slopinstall/TESTING.md#suites-that-stay-in-slopinuxslopinux)), `run-test-stage10` above all | those listed in their TESTING.md ([journal](test-journal-record/TESTING.md#suites-that-stay-in-slopinuxslopinux), [crash](test-crash-writer/TESTING.md#suites-that-stay-in-slopinuxslopinux)): the suites of the Stage 6 image | those listed in their TESTING.md ([daemon](sloplogd/TESTING.md#suites-that-stay-in-slopinuxslopinux), [client](sloplog/TESTING.md#suites-that-stay-in-slopinuxslopinux)), `journal-chain-test` above all | those listed in their TESTING.md ([PID 1](slopinit/TESTING.md#suites-that-stay-in-slopinuxslopinux), [client](slopctl/TESTING.md#suites-that-stay-in-slopinuxslopinux)), `run-test-slopinit` above all. Step 9 moves the descriptions of those boots from `slopinit`'s file to [TESTING.md](TESTING.md) | those listed in [its TESTING.md](slopuser/TESTING.md#suites-that-stay-in-slopinuxslopinux), `run-test-login` and `run-test-passwd-lock` above all. Step 9 moves their descriptions from that file to [TESTING.md](TESTING.md) |
| Step 9 also changes, for the images | [what is listed below](#what-still-ties-sloplibc) | nothing, it is in none (D-268) | every image and initramfs, which take `build/bin/slopbox`: the scripts `make-*initramfs*` and `stage10.py` and the rules that call them, `SDK_IMAGE_PROGRAMS` and the `UBSAN` and `BASE_PACKAGES` lists in the `Makefile` | nothing; its files are removed together with `spam`'s | `$(GFX_INITRAMFS)` and the `UBSAN` and `BASE_PACKAGES` lists in the `Makefile`, `scripts/make-slopinit-initramfs.sh` (the link `slopui`), `scripts/stage10.py`, `stage10/rules.mk`; `config/slop/gfx/` stays | every image and initramfs, which take `build/bin/slopsh`: the scripts `make-*initramfs*` and `stage10.py` and the rules that call them, `SDK_IMAGE_PROGRAMS` and the `UBSAN` and `BASE_PACKAGES` lists in the `Makefile` | every image that takes `build/bin/spam` (`UBSAN` and `BASE_PACKAGES` lists in the `Makefile`, `stage10/`, `rust-port/rules.mk`), and `SDK_SPAM` | nothing, it is in none | `make run`'s image, `SDK_IMAGE_PROGRAMS` and `BASE_PACKAGES_AUDITS` in the `Makefile`, which also gets the rules and variables of `NET_KMODS`; `stage10/vars.mk`, `scripts/stage10.py`; `spam/rules.mk` as long as it is here. `config/slop/run/` stays | `stage10/rules.mk`, `scripts/stage10.py`, `BASE_PACKAGES_AUDITS` in the `Makefile` | `stage6-root-image` and the `UBSAN` list in the `Makefile`, `scripts/stage10.py` | every image with a journal: `scripts/make-slopinit-initramfs.sh`, `scripts/stage10.py` and the rules that call them, `SDK_IMAGE_PROGRAMS` and the `UBSAN` and `BASE_PACKAGES` lists in the `Makefile`. `config/slop/sloplog.conf` stays | every image and initramfs: the scripts `make-*initramfs*`, `make-sdk-image.py` and `stage10.py` and the rules that call them, `SDK_IMAGE_PROGRAMS` and the `UBSAN` and `BASE_PACKAGES` lists in the `Makefile` | every image with a login: `scripts/make-slopinit-initramfs.sh`, which makes `passwd` set-user-ID root, `scripts/stage10.py`, `login-images/`, `stage10/rules.mk` and the `UBSAN` and `BASE_PACKAGES` lists in the `Makefile` |
| ... for tests | the same list | done | `sdk-test.py`, `sdk-boot-test.py` and `split-test.py` (`FULL`, `test_consumer`), which need another example, `repro-test.sh`, `SDK_TEST_PROGRAMS` in the `Makefile`, `scripts/analyze.sh` | `sdk-test.py`, `repro-test.sh`, `BUILD_FILES` and `SDK_TEST_PROGRAMS` in the `Makefile` | `sdk-test.py`, `SDK_TEST_PROGRAMS` and `SDK_TEST_COMPONENTS` in the `Makefile`, `scripts/analyze.sh` | `sdk-test.py`, `split-test.py` (it runs recipes with `build/bin/slopsh`), `component-limits-test.py`, `repro-test.sh`, `SDK_TEST_PROGRAMS`, `CHECK_LAST` and `SPLIT_TESTS_LAST` in the `Makefile` | `sdk-test.py`, `release-test.py`, `repro-test.sh`, `run-test-images-test.py`, `BUILD_FILES`, `CHECK_LAST` and `SDK_TEST_PROGRAMS` in the `Makefile`, `ubsan-trap-run` in the `Makefile`, `slopsh/rules.mk` | done (D-278) | `sdk-test.py`, `repro-test.sh`, `kernel-module-test.py`, `SDK_TEST_PROGRAMS`, `SDK_TEST_COMPONENTS` and `ubsan-trap-run` in the `Makefile`, `scripts/analyze.sh` | `sdk-test.py`, `sdk-boot-test.py` (`RUN`), `SDK_TEST_PROGRAMS` and `SDK_TEST_COMPONENTS` in the `Makefile`, `stage10/rules.mk` | `sdk-test.py`, `repro-test.sh`, `SDK_TEST_PROGRAMS` and `SDK_TEST_COMPONENTS` in the `Makefile`, `stage6-packages-test.py` and `locked-image-test.py`, which make other versions of the packages | `sdk-test.py`, `repro-test.sh`, `component-limits-test.py`, `journal-chain-test`, `SDK_TEST_PROGRAMS` and `SDK_TEST_COMPONENTS` in the `Makefile`; what still includes `sloplogd.h` here | `sdk-test.py`, `sdk-boot-test.py`, `repro-test.sh`, `journal-chain-test` (it needs `logfwd-test`), `SDK_TEST_PROGRAMS` and `SDK_TEST_COMPONENTS` in the `Makefile`; the self-test, which links `control-messages.c` | `sdk-test.py`, `component-selectors-test.py`, `component-limits-test.py`, `repro-test.sh`, `SDK_TEST_PROGRAMS`, `SDK_TEST_COMPONENTS` and `ubsan-trap-run` in the `Makefile`, `scripts/analyze.sh`; what still includes `sloplogd.h` here |
| ... for `slopcc` (3C) | the same list | done | `slopcc-build/vars.mk`, `slopcc-build/rules.mk`, `scripts/slopcc-libc.mk` and `tests/slopcc-build/libc_compare.py`; in `slopcc`'s repository `tests/slopcc/diff_gcc.py` | nothing | the same files as for `slopbox` without `diff_gcc.py` | the same files as for `slopbox`, `slopcc`'s slopsh suites and the two tests of them, `slopsh-left-out-test` and `slopsh-spam-path-test` | `slopcc-build/rules.mk`: `run-test-slopcc-package` boots a test program that links `spam`'s library (see below) | the same list | the same files as for `slopbox`; `run-test-slopnet-slopcc` reads the units and guest scripts that move | nothing | `slopcc-build/vars.mk`, `slopcc-build/rules.mk`, `scripts/slopcc-libc.mk` | the same files as for `slopbox`, `journal-fuzz-slopcc` and the suites named in their TESTING.md | the same files as for `slopbox` and the suites named in their TESTING.md | the same files as for `slopbox` and the suites named in its TESTING.md |

`sloptls` is a library. Programs are built with its source archive, which they pin (D-254). In
step 6 an owner checks the archive in CI's artifact and adds it to the tag's release page on
GitHub. `make release` builds the library from the archive. A library with `RELEASE_PACKAGE` in its
`settings.mk` also gets a SPAM package (D-261). `sloptls` has none yet: it comes together with the
optional Rust package (D-266), so steps 7 and 8 wait for that. Before `sloptls.lock` in
`spam` advances, `spam`'s own suites have to pass with exactly that archive: they need the files
in `sloptls/testing/`, which the build of the library does not. A candidate can be tried before its
release: put the archive into `build/` there and its SHA-256 into `sloptls.lock`.

`sloplibc` is a library too (D-260). Its archive has the C and Rust source; `make release` builds
`start.o`, `libsloplibc.a`, the UBSan build and the Rust crate from it. The SDK in its repository
has an older `sloplibc`, which nothing there uses. Any component can be tried with a candidate
before its release: `sloplibc.lock` replaces the SDK's library, headers and Rust crate. Delete
`build/` before the lock is added or removed. Step 9 has to wait for
[the list below](#what-still-ties-sloplibc). The release also has the SPAM package with the
headers, `start.o` and `libsloplibc.a`. There `slopcc` compiles these with the recipe (sloplibc-001); from `sdk-4` on the SDK has the rules for
that (D-280). The
copy in `sloplibc/repository/` here still has the package without a recipe, compiled by GCC, and
`run-test-slopcc-package` tests that one until the pinned release takes its place.
[D-261](DECISIONS.md) has the order in which the package and `slopcc` are published.

`slopcrypto` is the third library and works like `sloplibc` (D-263), so it has no column of its own
in the table. Its first version is 0.1.0, `RELEASE_VERSION` in `settings.mk`; only `LICENSE` is
copied; its boot test is `boot.sl`. The archive has the C source and the crate with the Rust
declarations, the package `include/slopcrypto.h` and `lib/libslopcrypto.a`. The recipe there builds the
package with `-O1` and accepts only the `slopcc` whose output was compared (slopcrypto-001). A
`slopcrypto.lock` tries a candidate in any component. Its suites on the build by `slopcc` stay here.
Step 9 has to wait for [its own list](#what-still-ties-slopcrypto).

`spam` moves directly after `sloptls`, because until step 9 each release of the library has to
be copied here for it. What differs:

- Step 3 also needs the release of `sloptls`, `X.Y.Z` with the SHA-256 `LIBRARY_SUM`:
  `--library https://github.com/Slopinux/sloptls/releases/download/vX.Y.Z/sloptls-X.Y.Z.tar.gz
  LIBRARY_SUM`.
- Its package has no recipe, so in step 7 only the package is installed.
- Step 8 replaces the `spam` that does the update. Try it in QEMU before the package goes to
  the images.
- Before step 9, a `spam` from outside the build is needed: the SDK, the images' packages and
  the suites here run `build/bin/spam`. A lock file pins the signed `spam` package by its
  SHA-256, a rule unpacks its program, and `SDK_SPAM` names that. This is not written yet.
- Before step 9, `run-test-slopcc-package` has to do without `spam`'s source. Its test
  (`tests/spam/slopcc-package.rs` in `spam-build-selftest`) calls `spam`'s library to read a
  package and its SHA-256. `spam info --json` prints the SHA-256 of an installed package, and
  its files are in the profile.

`test-journal-record` and `test-crash-writer` are only for tests (D-265). In step 6 the owner
publishes nothing in a channel, so steps 7 and 8 do not apply: the recipe can be built from the
release's own files. Before step 9 the tests here need a pinned file to install from a temporary
channel. Proposed: `release.tar` from CI's artifact on the tag's release page, pinned by its SHA-256
as `slopcc-build/slopcc.lock` does it for `slopcc` (D-278). That is not
written yet.

`slopcc` has two packages, `slopcc` and `slopcc-bootstrap`, in two directories of the release
(D-255), until the second one is dropped (D-266). Only `scripts/make-slopcc-packages.py` there says which
version `make release` gives `slopcc`; nothing given to make changes it. In step 6 sign the starting package only when its
version is new. After step 3, a commit
of `main` here must be in `slopinux.commit` too; the script puts `COMMIT` there.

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
   on [that interface](slopuser/README.md#login-verify), wherever each of them is.
4. `slopnet` (slopnet-001).
5. `slopsetup` and `slopinstall` (D-264).
6. `test-journal-record` and `test-crash-writer` (D-265).
7. `slopuser` with `slopauth` (D-282).

They link `sloplibc`, and `sloptls`, `spam` and `slopuser` also `slopcrypto`. Until the files of these two are
removed here, the SDK is made from them; after that from their pinned releases. A
fix in either reaches a static program only when that program is released again:
[After a fix in a shared library](#after-a-fix-in-a-shared-library).

For each: move its history, tests and docs as [above](#moving-a-component), make two
releases, and use the package in the images before removing the source here. Suites that need
several components stay here and run against the pinned packages.

Done when: every program, library and package in [the table](#the-repository-of-each-program) is
built and released from its own repository, the SDK is made from pinned releases, no copy with a
condition is left, and all four images pass their QEMU suites from pinned packages.

### After a fix in a shared library

Every program contains its own copy of `sloplibc`, and some of `slopcrypto` and `sloptls`. It
keeps the old code until it is released again with the new library (D-252). What has to be
released again:

| Fix in | Packages of this repository | Packages with a repository of their own |
|---|---|---|
| `sloplibc` | all in `packages/base.toml` that have not moved | all, `slopcc-bootstrap` too; `slopcc` also carries the library for the programs it builds |
| `slopcrypto` | `slopuser`, and `spam` as long as it is here | `spam` |
| `sloptls` | `spam` as long as it is here | `spam` |

A component that has moved is released from its own repository only, although `packages/base.toml`
has it until the last step of its move. The versions of the others are in `packages/base.toml`,
those of `slopcc` and `slopcc-bootstrap` in `scripts/make-slopcc-packages.py` and
`spam/recipes/slopcc-bootstrap/package.toml` of `slopcc`'s repository. The optional Rust package (`rust-port/`) contains
`sloplibc` too, but is not published.

If it is not certain which programs use the faulty function, release all of them. In this order,
where again only an owner merges, tags, signs and publishes:

1. **Agent:** the fix with a regression test in the library's own repository and a release of it,
   once that is where it is edited ([the table](#the-repository-of-each-program)); until then the
   fix is made here. Then here one pull request: the copy of that release ([step
   4](#moving-a-component)), without which the SDK and the packages made here keep the faulty
   code (after step 9 of its move the new pin instead); for `sloplibc` and `slopcrypto` a higher
   number in `scripts/sdk-version`; and higher versions of the affected packages of this
   repository.
2. **Owner:** merge it and publish the SDK (the tag `sdk-N`) if its number is new. Then
   [tag each package](#the-tag-of-a-package-made-here) of this repository with a new version on this
   commit and check the tags. Only then sign and publish these packages, as `make packages`
   writes them on this commit.
3. **Agent:** in each affected component repository a pull request with a higher version and a
   new pin of what was fixed: `sdk.lock`, or for `sloptls` the `sloptls.lock` of `spam`. `slopcc`
   comes first, because the recipes of the others build with it; `slopcc-bootstrap` gets a higher
   version too, and `slopcc-build/slopcc.lock` here the new release. **Owner:** merge, tag, sign and
   publish each.
4. **Agent:** look for a component that was forgotten. This shows only what would be built
   today; whether it was also released is checked in step 5. Each line must name the new release:

   ```sh
   for name in slophello slopfetch slopmatrix slopcc spam slopbox slopsh slopgfx slopnet \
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
   so that `spam check` warns whoever installed one ([README](spam/README.md)). `admin.py` and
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
   - The programs of an installed image are fixed by a new image. They are not installed packages,
     so `spam upgrade` does not change them and `spam check` does not warn about them. For
     logins, `spam install NAME` puts the fixed program before the one in `/bin`, with `--system`
     for all users; `/init`, the services, the login and `passwd` stay those of the image (D-243).
   - `spam update` and `spam upgrade` fix the packages that somebody installed.
   - Programs that users compiled themselves must be compiled again with the new `slopcc`.

## What still ties the components to this repository

`make sdk-test` builds `sloplibc`, `slopcrypto`, `slophello`, `slopbox`, `slopsh`, `slopnet`,
`slopgfx`, `sloptls`, `spam`, `slopinit`, `slopctl`, `sloplogd`, `sloplog`, `slopsetup`, `slopinstall`,
`test-journal-record`, `test-crash-writer` and `slopuser` from their own directory and the SDK, and gets the
bytes of the ordinary build. Beside it `spam` has `sloptls`, a component that uses the header of another one
has that header, and `slopuser` has `slopauth/` and `scripts/check-no-test-hooks.sh`. It also builds test programs that way.
In brackets: what removes the tie.

All of them:

- **Build rules:** `rules.mk` finds the sources below `<component>/` (keep that directory in
  the new repository). The main targets are in the SDK's `component.mk` (D-249). A rule that
  names a shared script by `scripts/` does not work there (use `$(SCRIPTS)`).
- **Tests:** they are in `tests/<component>/` and `scripts/tests/`, the documents in
  `docs/<component>/` (`split.toml` lists them). Their programs, the UBSan builds
  included, build from the component, its tests and the SDK (D-248). QEMU suites use the image scripts here (move
  those that need only the base system and the component's programs to the SDK's test image, D-240; the
  others are in the table). The images here take programs from `build/bin` (phase 2).
  Some of `slopcc`'s suites, in its repository, compile the sources of the C components (D-253).

| Component | Production code | Build rules | Tests |
|---|---|---|---|
| `sloplibc` | none | none | none. What needs its files here is listed below |
| `slopcrypto` | none; it calls `sloplibc`, which it takes from the SDK | none | none; its second list of branches, for the build by `slopcc`, is edited there, and `slopcc-build/` here uses a copy until step 9. What needs its files here is listed below |
| `slophello` | none | its rules also make the Stage 1 image (leave that here) | none |
| `slopbox` | none | none | none; the guard `hostcaps.py` is in the SDK (slopnet-001) |
| `slopsh` | none | none | the main suite runs `slopbox` and `spam` (it takes both from the SDK, slopsh-001); the console suite boots the `make run` image (it stays here) |
| `slopcc` | none | none; the self-build and the package compile all of `sloplibc` from the SDK's `source/`, which `settings.mk` copies to `sloplibc/` (D-255) | group B compiles the sources of every C component (a pinned checkout of this repository, `slopinux.commit`); the suites and images of the components as compiled by `slopcc` stay here, in `slopcc-build/` |
| `sloptls` | the crate with the `slopcrypto` declarations is in the SDK (stays so; a new function needs a new SDK, or a `slopcrypto.lock` until then) | none | none |
| `spam` | links `sloptls` (its source at a pinned version, D-254) | none | its suites use `slopsh`, `slopbox` and `slopnet` from the SDK's test image, the SDK's `dnsserver.py` and a copy of `slophello`'s source; the suite of the `slopcc` package stays here and links `spam`'s library |
| `slopnet` | none | none; the rule for the network modules (`NET_KMODS`) is also used by `make run`'s image, `spam` and `slopcc-build/` here (step 9 moves it) | the network images are the SDK's test image with slopnet's units, here and there (slopnet-001) |
| `slopsetup` | starts `/bin/slopuser add NAME` and `/bin/passwd NAME` and moves `/bin/slopinit` to `/init` (stays so) | none | the whole setup needs a disk with the other programs (`run-test-stage10` stays here) |
| `slopinstall` | the disk image is `/disk.img` and has exactly 321 MiB, as `scripts/stage10.py` makes it (stays so; a new size is a change in both) | none | the installation needs the medium and a virtual disk (`run-test-stage10` stays here) |
| `slopinit` | takes the protocol of the journal from `sloplogd`'s header (its repository pins it, D-272); `slopctl` takes the control protocol from its header | none | the self-test image stays here, in `slopinit-selftest/` (D-274); `journal-chain-test` needs `logfwd-test` |
| `slopctl` | takes the protocol from `slopinit`'s header (its repository pins it, D-272) | none | none |
| `sloplogd` | none; `slopinit`, `sloplog`, the account programs and `test-journal-record` take the protocol from its header (stays so, D-272) | none | `journal-fuzz-debug` needs `sloplibc` with the debug allocator, which is in the SDK from `sdk-3` on (D-273); `journal-chain-test` stays here |
| `sloplog` | takes the protocol from `sloplogd`'s header (its repository pins it, D-272) | none | `journal-chain-test` stays here |
| `test-journal-record` | takes the protocol from `sloplogd`'s header `sloplogd/include/sloplogd.h` (its repository pins it, D-272) | none | the suites of the Stage 6 image stay here; two of them wait for `sloplogd` by the exact text of the program's errors (`scripts/tests/stage6_journal.py`) |
| `test-crash-writer` | none | none | the power cuts need the Stage 6 image (`run-test-stage6-crash` stays here) and read the lines that the program prints |
| `slopuser` | links `slopcrypto`, from the SDK as `sloplibc`; takes the protocol of the journal from `sloplogd`'s header (its repository pins it, D-272); an image makes `passwd` set-user-ID root (stays so, D-243) | none | `passwd-test` includes `sloplibc`'s private `userdb.h`, there from the SDK's `source/`; the images with the console login stay here, in `login-images/` (D-282) |
| `slopgfx` | starts `slopuser`'s `/bin/login-verify` (stays so, D-239; [the interface](slopuser/README.md#login-verify) and who may change it are written down) | none | none; the QEMU suites that show it on a screen boot images of other components and stay here |

### What still ties `sloplibc`

`sloplibc`'s repository needs nothing from here. But these need its files here, so each has to
change before they are removed (step 9):

- **The programs that are still here:** the top `Makefile` includes `sloplibc/`'s rules and every
  program links `$(SLOPLIBC_LIB)`. They need the source at a pinned version, unpacked as a
  `sloplibc.lock` does in a component's repository.
- **The SDK:** `make-sdk.py` takes the headers, the Rust crate and `source/` from `sloplibc/`, and
  the libraries from the ordinary build. It has to take them from the pinned release. The rule of
  `libsloplibc-debug.a`, which `sdk-3` has, is in `sloplibc/rules.mk` and so in no release: it moves
  to `library.mk` first.
- **The build by `slopcc`:** `slopcc-build/` and `scripts/slopcc-libc.mk` compile `sloplibc/`,
  `libc-test`, `resolv-test` and the allocator and trap probes from `sloplibc/` and
  `tests/sloplibc/`, and run the suites in `scripts/tests/` on them. The release has no tests, so
  these suites need a pinned checkout of `sloplibc`'s repository, or move there and take a pinned
  `slopcc`.
- **`slopcc`'s repository:** group B compiles the same files in the checkout that
  `slopinux.commit` names. `slopcc`'s package contains the library until it depends on the package
  `sloplibc`.
- **Private headers:** `rust-port/platform.c` and `tests/rust/optional-init.c` include
  `slop_syscall.h`, and the test build of `passwd` includes `sloplibc/src/userdb.h`. A release has
  both files, but they are no public interface.
- **Tests of the build:** `initramfs-test`, `repro-test.sh`, `run-test-images-test.py`,
  `sdk-test.py`, `analyze.sh` and `analyze-test.sh` name `sloplibc`'s programs or files, and
  `ubsan-trap-run`, which also checks the other components' UBSan builds, is a script of
  `sloplibc`. `ubsan-check.sh` does that check without it.
- **`released_inputs.py`** compares `sloplibc/`, `slopcrypto/` and `scripts/toolchain.mk` here with
  the SDK's commit for each package made here (D-259). Then it has to compare the pin of
  `sloplibc` instead of its directory.

### What still ties `slopcrypto`

`slopcrypto`'s repository needs nothing from here either. These need its files here:

- **The programs that are still here:** `slopuser/`, `sloptls/` and `spam/` link
  `$(SLOPCRYPTO_LIB)` and use its header or its crate. They need the source at a pinned version, as
  with `sloplibc`.
- **The SDK:** `make-sdk.py` takes the header and the crate from `slopcrypto/`, and the library, its
  UBSan build and the RSA test entry from the ordinary build.
- **The build by `slopcc`:** `slopcc-build/`, `scripts/slopcc-libc.mk` and
  `tests/slopcc-build/libc_compare.py` compile `slopcrypto/` and `tests/slopcrypto/` and run
  `slopcrypto-test.sh` with `scripts/tests/slopcrypto-branches-slopcc.txt`, a copy of the list there. So does group B in
  `slopcc`'s repository.
- **Tests of the build:** `repro-test.sh`, `slopcc-repro-test.sh`, `sdk-test.py`, `split-test.py`,
  `ubsan-trap-run`, `component-selectors-test.py`, `component-limits-test.py`,
  and `analyze.sh` name its programs or files, and in `slopcc`'s repository `diff_gcc.py`,
  `ld_diff.py` and `test_arc.py`. `ubsan-check.sh` refuses a UBSan program that links the plain `libslopcrypto.a`, by that
  name.
- **`released_inputs.py`** compares `slopcrypto/` here with the SDK's commit, and that commit with the newest
  release of `slopcrypto`, as for `sloplibc` (D-259). Then it has to compare the pin of `slopcrypto`
  instead of its directory.

## Rules

- No component stays in this repository for good (D-258). A copy in two repositories is
  temporary and has [a condition for its removal](#copies-that-exist-only-for-the-move).
- A component's repository has no script, credential or CI job that publishes to the official
  SPAM repository.
- Dependency, audit and safety rules in [AGENTS.md](../AGENTS.md) apply in every
  repository. Never weaken the ELF audit to make a split work.
- Keep every existing test. A moved test keeps its cases and pass criteria.
- Agents hold no signing keys and publish nothing. ZBager signs for `core` (D-275).
- Nobody has installed Slopinux yet, so these phases need no migration of installed
  systems.
- Remove old sources only after every user of them has switched and a full build passes
  without them.
- Stop and ask the owner if a file's origin is unknown, a test would be lost, permissions
  would change without review, or there is no way back to the previous version.

## Order

Phase 0 items 1 and 2 come first because they touch files everyone edits. Phase 1 and 3A
can then run side by side. Phase 2 needs phase 1. Phase 4 comes last;
[its own order](#the-order) is above. Claim an item as AGENTS.md §1 describes before starting it.
