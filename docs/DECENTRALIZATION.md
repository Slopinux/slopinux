# Building from packages and splitting repositories

What agents may work on to build Slopinux images from SPAM packages and, where it pays
off, to move projects into their own repositories. It is a short version of a longer plan
by the owners. Merging this file records the owner's approval of phases 0 to 3 as written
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
So shared files are split first, and a new repository has to show its own benefit.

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

**3C, `slopcc`.** Not approved yet. The owner decides after phase 0's new measurement
whether a separate repository would still help.

Done when: `slopfetch` builds, tests and makes a trial release without cloning this
repository, and its second release edits nothing here except the pinned version.

## Rules

- `slopinit`, `sloplog` and `slopuser` stay in this repository.
- Dependency, audit and safety rules in [AGENTS.md](../AGENTS.md) apply in every
  repository. Never weaken the ELF audit to make a split work.
- Keep every existing test. A moved test keeps its cases and pass criteria.
- Agents hold no signing keys and publish nothing. The owners decide who signs for `core`
  before its first package.
- Nobody has installed Slopinux yet, so phases 0 to 3 need no migration of installed
  systems.
- Remove old sources only after every user of them has switched and a full build passes
  without them.
- Stop and ask the owner if a file's origin is unknown, a test would be lost, permissions
  would change without review, or there is no way back to the previous version.

## Order

Phase 0 items 1 and 2 come first because they touch files everyone edits. Phase 1 and
3A can then run side by side. Phase 2 needs phase 1. Claim an item as AGENTS.md §1
describes before starting it.
