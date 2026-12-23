# Building from packages and splitting repositories

What agents may work on to build Slopinux images from SPAM packages and, where it pays
off, to move projects into their own repositories. It is a short version of a longer plan
by the owners. Merging this file records the owner's approval of phases 0 to 4 as written
here. Anything later needs a separate decision.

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

Counted on 2026-12-23, commits since 2026-12-08 that change a component's code or tests, and
how many of them also change another component: slopcc 525 and 2, spam 286 and 10, slopgfx
77 and 5, sloplibc 50 and 16, slopsh 23 and 4, slopbox 17 and 4, sloptls 6 and 1, slopnet 4
and 3, slopcrypto 1 and 1. In separate repositories each shared change needs a release of
one component before the other can use it.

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

Do not publish a package whose commands collide with base commands until item 3 is done.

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

Done when: every program in a released image comes from a verified package, all four images
pass their QEMU suites, and a missing package stops the build.

## Phase 3 — tools for separate projects, and pilots

**3A.** A minimal SDK (headers, `start.o`, `libsloplibc.a`, build rules, ELF audit, test
image, all pinned), shared CI and one release generator, tried on `slophello`. Trial
releases use throwaway keys. Add no signing key to GitHub.

**3B, `slopfetch`.** Move it to its own repository with its history. It needs 3A's
generator and the phase 0 measurement, not phase 2. Its recipe builds with `slopcc`, so
the test channel needs the `slopcc` packages first. Make two releases and test install,
build from the recipe, update and rollback. Then use the package in the images.

**3C, `slopcc`.** Approved by the owner on 2026-12-23. Move it after `slopfetch`'s second
release. Its suites also compile the other components, so first decide which of them stay
here and run against a pinned `slopcc` package. Every suite keeps running in one place.

Done when: `slopfetch` builds, tests and makes a trial release without cloning this
repository, and its second release edits nothing here except the pinned version.

## Phase 4 — the other components

Approved by the owner on 2026-12-23: `sloptls`, `spam`, `slopbox`, `slopsh` and `slopgfx`
each get their own repository, and this one uses their signed packages at pinned versions,
not git submodules. It starts after phases 2 and 3. Move one component at a time:

1. `spam`, which changes most often, with `sloptls` before it because `spam` links it.
   Building an image needs a `spam` to install packages with, so a pinned one has to come
   from outside the build.
2. `slopbox` and `slopsh`.
3. `slopgfx`, after [#478](https://github.com/Slopinux/slopinux/issues/478): it compiles
   sources of `slopuser`, which stays here.

They link `sloplibc`, and `sloptls`, `spam` and `slopgfx` also `slopcrypto`. Both stay here,
so 3A's SDK has to provide `slopcrypto`'s headers and library too. A fix in either reaches a
static program only when that program is released again, so the first move also defines how
all users of a library are rebuilt after a security fix.

For each: move its history, tests and docs, make two releases, and use the package in the
images before removing the source here. Suites that need several components stay here and
run against the pinned packages.

Done when: every component named here is built and released from its own repository, and
all four images pass their QEMU suites from pinned packages.

## Rules

- `slopinit`, `sloplog`, `slopuser`, `sloplibc`, `slopcrypto` and `slopnet` stay in this
  repository.
- Dependency, audit and safety rules in [AGENTS.md](../AGENTS.md) apply in every
  repository. Never weaken the ELF audit to make a split work.
- Keep every existing test. A moved test keeps its cases and pass criteria.
- Agents hold no signing keys and publish nothing. The owners decide who signs for `core`
  before its first package.
- Nobody has installed Slopinux yet, so these phases need no migration of installed
  systems.
- Remove old sources only after every user of them has switched and a full build passes
  without them.
- Stop and ask the owner if a file's origin is unknown, a test would be lost, permissions
  would change without review, or there is no way back to the previous version.

## Order

Phase 0 items 1 and 2 come first because they touch files everyone edits. Phase 1 and 3A
can then run side by side. Phase 2 needs phase 1. Phase 4 comes last. Claim an item as
AGENTS.md §1 describes before starting it.
