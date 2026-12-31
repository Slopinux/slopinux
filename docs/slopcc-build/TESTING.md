# slopcc build tests

`slopcc-build/` is no component. It has the rules for the other components as compiled by
`slopcc`, which has [its own repository](https://github.com/Slopinux/slopcc) and is pinned here
(D-253, D-278). `slopcc`'s own suites, groups A and B of D-253, run there. The suites below are
group C: the components, their suites and images, and one `slopcc`. Shared rules, deadlines and
quality gates: [TESTING.md](../TESTING.md). "README" below is
[`docs/slopcc/README.md`](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md) in
`slopcc`'s repository.

## The compiler

`slopcc-build/slopcc.lock` has the SHA-256 and the address of the `release.tar` of a release. Make
downloads it once to `build/downloads/`, checks it and unpacks it to `build/slopcc-packages/`. For
**a new release** change this one line, then run the suites below. Tools of your own are tried with
`make SLOPB_TOOLS=/path/to/bin slopcc-components-test`. To try a candidate of `release.tar` before
it is on the release page, put it at `build/downloads/SHA256` and its line in the lock:
make fetches nothing when that file has the right sum.

## The suites

- `make slopcc-pin-test` (part of `make check`; D-278, `tests/slopcc-build/pin_test.py`) — the pin,
  with a stand-in for `curl` that gives the pinned file or one made by the test. The release must be
  unpacked with its files and modes and used by the build. A second run must neither fetch nor write.
  Another line in the lock must give the other release's tools to the build. A wrong sum, a truncated
  or failed download, a damaged kept file, a lock that is not one https line, a release whose lists do
  not name exactly its files and any change of what was unpacked must be noticed, and the next make
  must work when the cause is gone. A directory that it did not make must stay, also one with a file
  `slopcc.lock` like `slopcc-build/`. An update is stopped at each of its changes, and the next run
  must go on. About 20 seconds.
- `make recipe-compiler-test` (part of `make check`; D-261, D-277,
  `tests/slopcc-build/recipe_compiler_test.py`) — the recipe of every component that builds with
  `slopcc`, as its release has it. With a local repository that has only stand-ins for 0.1.0 and
  0.1.1, `spam build` must refuse it before anything is fetched or run. With the pinned
  package and a 0.2.0 beside them, which is that package without the C library, SPAM must take 0.2.0 and the
  released `sloplibc`, and `slopsh` must build the recipe with the files that SPAM unpacked. With the pinned
  `slopcc` it must give the same programs. A recipe without the limit must get
  0.1.1, so the test can fail. `spam
  build` runs without its sandbox here. About 5 s. As root only the build of the recipes is
  tested, because `spam build` refuses root.
- `make slopcc-pinned-test` (part of `make check`; D-253, `tests/slopcc-build/pinned_test.py`) —
  `SLOPB_TOOLS`, with copies of the pinned tools in another directory. In an empty build
  directory the slopcc build, `slophello-test-slopcc` and the image of `run-test-slopcc` must be
  made without unpacking the pinned package, and the build and the image must have the ordinary
  bytes. A changed tool with an old file time must cause a new build. Each missing tool, another
  program in place of `slopas` and a slopcc that writes wrong code must make it fail. About 2.5
  minutes.
- `make run-test-libc-slopcc`, `make run-test-libc-slopcc-debug` (Stage 8 #14i, D-145)
  — the same inside QEMU for the libc-test built by slopcc, slopas, sloparc and slopld
  (`make slopcc-libc`), default and debug allocator, also with `QEMU_SMP=2`.
- `make run-test-slopcc`, `make run-test-slopinit-slopcc`, `make run-test-login-slopcc`,
  `make run-test-slopnet-slopcc`, `make run-test-stage6-system-slopcc` (part of `make
  run-tests`; Stage 8 #14j, D-149) — `run-test`, `run-test-slopinit`, `run-test-login`,
  `run-test-slopnet` and `run-test-stage6-system` on images made by the same scripts
  (for slopnet an image of `make-slopinit-initramfs.sh` with the same units, slopnet-001) from
  the slopcc-built programs in `build/slop/bin`. They run after
  every default-build suite of `make run-tests` (D-149 choice 11), so a slopcc failure
  cannot hide a GCC result.
- `make run-test-libc-ubsan-slopcc`, `make run-test-slopinit-ubsan-slopcc`,
  `make run-test-login-ubsan-slopcc`, `make run-test-stage6-system-ubsan-slopcc` (part
  of `make run-tests`; Stage 8 #14k, D-150 choice 17) — the GCC
  build's UBSan QEMU suites, with deadlines of their own ("QEMU accelerator and deadlines"
  below), on images made by the same scripts
  from the slopcc build's UBSan programs (`build/slop-bin-ubsan/`).
- `make run-test-slopcc-package` (part of `make run-tests`, its last suite; Stage 8 #14n,
  D-219, README §20) — `spam-build-selftest` as PID 1, on an image that
  holds the packages and recipes of the pinned release and `slophello`'s, which `make
  slophello-package` makes with the pinned tools. As uid 1000, with the real sandbox and a local
  test repository: `spam build` builds slopcc from source with the starting package, the
  result is published, and a second recipe builds `slophello` with it, which is installed
  and run. Every entry of both packages must be that of the prepared ones, byte for byte, and
  a changed byte in each of the six required files must be found. The published starting
  tools end with one zero byte more than the released ones, so a recipe that copies them fails;
  one that does is built too and must be told apart. Last, `slopcc` is installed and its
  `cc` builds a C program (slopcc-001): it runs, nothing else is left behind, and it is
  byte for byte what the installed `slopcc` and `slopld` make. Then the same files are
  published as two packages, `sloplibc` and a `slopcc` 0.2.0 that needs it (D-261): `sloplibc` is
  refused beside the old `slopcc`, a recipe builds with `cc` in the sandbox, and after an upgrade
  and after the rollback `cc` gives the same program. A recipe
  that asks for `slopcc@>=0.1.2,<0.2.0` still builds with the older one (D-277). The same follows
  with the package of `sloplibc`'s release, in which GCC's build takes the place of the library, because the released
  one is the same as that in `slopcc`'s package: a recipe with `cc` and one
  with the paths of D-261's step 3 must give the `slophello` that the same compiler and library
  give outside, after the upgrade `cc` must link the new library, and after the rollback the old
  one. All of these programs run. 105 checks. It has no default-build twin (`NO_TWIN` in
  `run-test-images-test.py`).
- `make slopcc-libc`, `make slopcc-build-check-test`, `make slopcc-libc-test`,
  `make slopcc-libc-compare`, `make slopcc-libc-compare-test` (all part of `make check`;
  Stage 8 #14i, D-145, README §15) — sloplibc and libc-test built by
  slopcc's tools alone. `slopcc-libc` has `scripts/slopcc-build.py` run
  `scripts/slopcc-libc.mk` (`slopcc -S` or `slopcc -E -P`, `slopas`, `sloparc`,
  `slopld`) into `build/slop/` with `env -i`, a `PATH` of `mkdir` and the four tools
  only, every command recorded by `SHELL=scripts/slopcc-record.sh`; it then fails if
  a file below the source directories (`SLOPB_SOURCE_DIRS`) or a tool changed during
  the build, if that `PATH` finds a compiler,
  preprocessor, assembler, linker or archiver name (D-145 choice 5), if a recorded
  command is not one of six fixed forms (read as shell words, no shell syntax, outputs
  below `build/slop/`, inputs made by earlier commands), or if any file below
  `build/slop/` differs from what the driver's own replay of the recorded commands
  makes in a fresh directory, from a copy of the source directories alone, so that a
  read anywhere else fails (an extra or missing file fails too); the ELF audit of
  the two programs runs outside. Every later use first runs `slopcc-build.py verify`
  against the hashes in `build/slop/.built`. `slopcc-build-check-test`
  (`tests/slopcc-build/slopcc_build_check_test.py`) runs 52 small builds of
  `tests/slopcc-build/buildcheck/` through the same driver, each in a source tree of its own
  below `build/` (the fixtures are `NAME.c.in` and `s.S.in`, copied there as `.c` and
  `.S`): the honest ones must pass, every
  attempt to beat the check (among them each of PR #212's review) must fail with the
  message meant for it, and each test checks the attempt really ran.
  `slopcc_libc_target_test.py` (in the same target's recipe, issue #389) runs the real
  `make slopcc-libc` target against a stand-in build with current stamps: a missing
  `libsloplibc.a` and a changed `bin/libc-test` must fail, and restoring them must let
  the target succeed and leave a tree `slopcc-build.py verify` accepts.
  `slopcc-libc-test` runs `scripts/tests/libc-test.sh` with `LIBC_TEST_SUITES` naming
  the two slopcc-built programs (every run the GCC builds get).
  `slopcc-libc-compare` (`tests/slopcc-build/libc_compare.py`) assembles slopcc's assembly of
  every object again with GNU `as` (`as_elf.py`'s structural comparison with slopas's
  object) and compares each object with the GCC build's: global symbols and their
  kinds, undefined symbols (the one `memset` call GCC adds is listed in `GCC_CALLS`), the
  sizes of global and block-scope static objects, thread-local ones included,
  file-scope statics by section kind and size, the initial contents of named objects
  (`.bss` as zeros, over both sides' names) with relocation targets resolved,
  local functions each accounted for; the archives' members and per-member indexes;
  the programs' linked members and global symbols (README §15 lists what is not
  compared and why). `slopcc-libc-compare-test` (`tests/slopcc-build/libc_compare_test.py`)
  runs it on 23 pairs of small builds of `tests/slopcc-build/libccompare/NAME.c.in` with one
  difference each and requires a FAIL naming it (and no traceback).
  `slopcc-libc-repro` (`scripts/tests/slopcc-repro-test.sh`) builds the slopcc build
  twice from clean directories and compares `start.o`, both libraries, both programs
  and both initramfs images byte for byte; it is apart from `repro-check` and these
  targets are the last of `make check`, so that a failure of the slopcc build stops no
  default-build target (D-145 choice 13). Since Stage 8 #14n (D-219) it also compares the
  `SHA256SUMS` of `slophello`'s package and recipe, and the program that the two commands of its recipe
  give with the library of this build with `build/slop/bin/slophello`. The `slopld` form takes `--wrap=NAME`
  (a C identifier) between `-Map=FILE.map` and `-o` only; 12 of the 48 cases cover it.
  Since Stage 8 #14j (D-149, README §17) the same build, check,
  comparison and `slopcc-libc-repro` cover every other C component and the components'
  C test programs, but not `malloc-debug`, `malloc-test`, `sandbox-probe`, the C parts of
  the Rust tests and the four tools, which GCC alone builds (D-149 choice 15;
  `slopsh-fault-test` with the `--wrap` form; `slopcc-libc-repro` also the five slopcc
  component images, so it needs `fakeroot`; rules in
  `scripts/slopcc-libc.mk`; the ELF audits and, for `slopuser`, `login` and `passwd`,
  `scripts/check-no-test-hooks.sh` run outside the restricted build, D-149 choice 7).
  14j's negative cases: `slopcc-build-check-test` has 56 with 14i's 52 (a GCC object linked into a
  program, a link naming a GCC-made archive, a GCC archive and a GCC-linked program
  copied into the tree), `slopcc-libc-compare-test` 37 with 14i's 23 (a test program
  copied into `bin/`; one for each of the comparison's named GCC `-O2` lists, built from
  `tests/slopcc-build/libccompare/o2.c.in`: an effect outside its list must fail; and 8 for
  `FOLDED_GLOBAL`, whose statics only in slopcc's object the initial-contents check
  leaves out and counts apart, D-149 choice 8: a listed static passes, counted apart,
  and must fail as an unlisted one on GCC's side only, in another object, of another
  section kind or size, on both sides, on GCC's side only or missing). Since the merge
  of 14i's source directories, `SLOPB_SOURCE_DIRS` names every directory the components'
  recorded commands read (D-149 choice 10).
  Since Stage 8 #14k (D-150 choices 12-20) the build also makes the UBSan builds, and:
  the `-S` form takes `UBSAN_FLAGS` directly after `-S` and writes below
  `build/slop/obj/ubsan/` exactly when it does, also with the replay from the copy of
  the source directories (`ubsan-read-outside`: a UBSan compile reading a header
  outside them fails; `slopcc-build-check-test` 71 cases);
  the comparison requires a `ud2` in slopcc's assembly of every UBSan object whose GCC
  build has one and the same linked objects (map `LOAD` lines) in every program
  (`slopcc-libc-compare-test` 43 cases: a UBSan pair that passes, an object compiled
  without the flags, a program linking the plain object, and `FOLDED_GLOBAL`'s entries
  copied to the UBSan twin of their object: listed passes, another section kind or size
  fails); `slopcc-libc-repro` requires
  the programs of `build/slop/bin` to be exactly the Makefile's `SLOPB_ALL_PROGRAMS`.
- `make slopcc-components-test` (a CI job of its own, not part of `make check`: about 16
  minutes one at a time in the emulated dev container; Stage 8 #14j, owners' decision of
  2026-12-19, D-149 choice 1) — every component's host suite run unchanged on the slopcc-built programs, with `BUILD=build/slop-run` (its `bin/`, `lib/`
  and `obj/` are links into `build/slop/`, so the suites' own files stay out of the
  checked tree), one target each:
  `slophello-test-slopcc`, `thread-fault-test-slopcc`,
  `slopbox-test-slopcc`, `slopsh-test-slopcc`, `sloplogd-test-slopcc`,
  `sloplog-test-slopcc`, `journal-chain-test-slopcc`, `slopinit-test-slopcc`, `slopctl-test-slopcc`, `logfwd-test-slopcc`,
  `journal-fuzz-slopcc`, `slopcrypto-test-slopcc`, `slopuser-test-slopcc`,
  `slopuser-auth-test-slopcc`, `passwd-test-slopcc`, `slopnet-test-slopcc`,
  `slopnet-unit-slopcc`, `slopnet-fuzz-slopcc`, `resolv-unit-slopcc`,
  `resolv-fuzz-slopcc`, `resolv-host-test-slopcc`, `slopgfx-test-slopcc`. Each first
  runs `slopcc-build.py verify`; `slopsh-test-slopcc` runs alone after the others, as in
  `make check`. **Left out**, by name in `SLOPSH_SLOPCC_LEFT_OUT` (`slopcc-build/rules.mk`) and printed
  as `LEFT OUT` by the suite: `test_deep_recursion_through_nested_bodies`,
  `test_eval_and_dot_nesting_with_a_small_stack` and
  `test_nesting_limits_with_a_small_stack` (a 1 MiB stack, D-149 open question A).
  The suite refuses `SLOPSH_LEFT_OUT` for any other test, on any other build (the GCC
  build, its UBSan suites and the `-O1` slopcc build) or when it would leave no test to
  run; `make slopsh-left-out-test` (in `make check`) checks this (#393).
  **On the `-O1` build** (Stage 8 #14l, owners' decision of 2026-12-19, D-151 choice 28) the
  job's last step, `make slopcc-slopsh-opt-test`, runs `slopsh-test-slopcc` and
  `slopsh-test-ubsan-slopcc` with no test left out (`build/slop-O1`, `build/slop-O1-run`,
  `build/slop-O1-ubsan`; their `suite-time:` lines end in `-O1`). They keep the limits of
  the two tables below: `slopsh-test` on the `-O1` build needs at most 0.81 s (plain) and
  1.09 s (UBSan) for a run of the shell on the D-070 host, and 0.25 s of 20 s for one with
  a 1 MiB stack (D-151 choice 30). `slopcrypto-test-slopcc` runs the branch audit of
  `slopcrypto-test-run` with a list of its own,
  `scripts/tests/slopcrypto-branches-slopcc.txt` (`SLOPCRYPTO_BRANCH_LIST`): for each
  function the number of conditional jumps, their instructions and their reviewed
  conditions. It is a review of the jumps in today's output, not a statement about timing
  (D-149 choice 4). Six suites have longer time limits than on GCC's builds, because
  slopcc's code is not optimised (D-081's rule on the D-070 host, per build as in D-191;
  D-149 question C). `NAME=N` (command line or environment) overrides each:

  | Limit | GCC's builds | Slowest on the D-070 host with slopcc | slopcc's build |
  |---|---|---|---|
  | `JOURNAL_FUZZ_TIMEOUT` (one run) | 90 s | 142.6 s | 600 s |
  | `SLOPCRYPTO_TEST_TIMEOUT` (one run) | 120 s | 296.9 s | 1,200 s |
  | `SLOPUSER_TEST_STEP_LIMIT` (one password hash) | 15 s | 81.6 s | 330 s |
  | `PASSWD_TEST_STEP_LIMIT` (one password hash) | 15 s | 81.7 s | 330 s |
  | `PASSWD_TEST_STOP_LIMIT` (two, until `passwd` stops under the lock) | 20 s | 125.8 s | 505 s |
  | `SLOPLOG_TEST_POLL_LIMIT` (a poll for a record) | 10 s | 4.0 s | 20 s |
  | `SLOPLOG_TEST_QUERY_LIMIT` (one `sloplog`) | 5 s | 1.32 s | 10 s |
  | `SLOPSH_TEST_RUN_LIMIT` (one run of the shell) | 5 s | 3.73 s | 15 s |
- `make component-limits-test` (part of `make check`; Stage 8 #14j, #14k) — pins that table
  and the one of the UBSan programs below. From make's database: each `*-slopcc` and
  `*-ubsan-slopcc` target passes its limits, with the override, and no target of GCC's
  builds passes one (`journal-fuzz-ubsan-slopcc` keeps the default too). Then each script
  runs with stand-ins for `timeout`, `sleep`, `python3` and the programs that only write
  down what they are given: with its defaults and with other limits, every limited step must
  get the right one (the three suites in Python are loaded, not run, and their limited
  functions called, `slopsh-fuzz`'s with a clock that stands still). A limit of
  `0`, `-5`, `1.5` or `abc` is refused (not checked for the older `JOURNAL_FUZZ_TIMEOUT`).
  Against the scripts and the Makefile before the change 46 of the 74 checks of then fail
  (92 since 14k). The
  stand-in for `python3` starts late on purpose and the one for `sleep` waits for it: the
  first version counted the polls of a loop that waits for a stand-in to start when there
  were more than 50, which happened only on CI's loaded runners.
- `make component-selectors-test` (part of `make check`; issue #392) — checks the
  build/archive selectors of `journal-fuzz-test.sh`, `slopcrypto-test.sh` and
  `slopuser-auth-test.sh` in an isolated fake build tree, with stand-ins for the test
  programs, `objdump` and `nm`: whitespace-only `JOURNAL_FUZZ_BINS`,
  `SLOPCRYPTO_TEST_BINS`, `SLOPCRYPTO_TEST_ARCHIVES` and `SLOPUSER_AUTH_TEST_BUILDS`
  values each fail with the variable's "at least one" diagnostic and run no entries for
  that selector; unset selectors run their defaults and the explicit slopcc subsets run
  exactly the named entries. All eight whitespace cases passed before the fix (each
  skipped its selected loop); 17 checks now pass.
- `make slopcc-components-ubsan-test` (not part of `make check`; part of the CI job
  `make slopcc-components-test` since 2026-12-20; about 21 minutes one at a time in the
  emulated dev container; Stage 8 #14k, D-150 choice 16) — the UBSan host suites run
  the same way on the slopcc build's UBSan programs, with `BUILD=build/slop-ubsan` (a
  suite and its UBSan twin may use the same work files), one target each:
  `ubsan-trap-slopcc`, `libc-test-ubsan-slopcc`, `malloc-debug-ubsan-slopcc`,
  `slopctl-test-ubsan-slopcc`, `sloplogd-test-ubsan-slopcc`, `journal-chain-test-ubsan-slopcc`, `slopbox-test-ubsan-slopcc`, `slopsh-test-ubsan-slopcc`,
  `slopuser-test-ubsan-slopcc`, `passwd-test-ubsan-slopcc`,
  `slopuser-auth-test-ubsan-slopcc`, `slopcrypto-test-ubsan-slopcc`,
  `journal-fuzz-ubsan-slopcc`, `slopgfx-test-ubsan-slopcc`, `slopsh-fuzz-ubsan-slopcc`,
  `userdb-fuzz-ubsan-slopcc`, `config-fuzz-ubsan-slopcc` (slopnet's UBSan programs,
  the parser and resolver tests, run in 14j's targets above). `MALLOC_DEBUG_BUILDS`
  (`plain ubsan` by default) selects the builds `malloc-debug-test.sh` runs;
  `USERDB_FUZZ_BINS` and `CONFIG_FUZZ_BINS` (by default `libc-test-debug
  libc-test-ubsan libc-test`) those of `userdb-fuzz-test.sh` and `config-fuzz-test.sh`,
  whose slopcc targets run only `libc-test-ubsan` (D-150 choice 20).
  `slopsh-test-ubsan-slopcc` leaves out the same three tests as `slopsh-test-slopcc`,
  and `slopcrypto-test-ubsan-slopcc` uses the same list of jumps (choice 27). Six suites
  have longer time limits than on GCC's builds, by the rule and with the overrides of 14j's
  table above (D-150's second open question; README §16 "The time limits" has every
  measurement); the other suites keep theirs:

  | Limit | GCC's builds | Slowest on the D-070 host | slopcc's UBSan build |
  |---|---|---|---|
  | `SLOPCRYPTO_TEST_TIMEOUT` | 120 s | 482.0 s | 1,950 s |
  | `SLOPUSER_TEST_STEP_LIMIT` | 15 s | 88.3 s | 355 s |
  | `PASSWD_TEST_STEP_LIMIT` | 15 s | 87.9 s | 355 s |
  | `PASSWD_TEST_STOP_LIMIT` | 20 s | 172.6 s | 695 s |
  | `SLOPLOG_TEST_POLL_LIMIT` | 10 s | 4.0 s (plain build; 2.3 s here) | 20 s |
  | `SLOPLOG_TEST_QUERY_LIMIT` | 5 s | 1.32 s (plain build; 0.76 s here) | 10 s |
  | `SLOPSH_TEST_RUN_LIMIT` | 5 s | 6.36 s | 30 s |
  | `SLOPSH_FUZZ_TOTAL_LIMIT` (all inputs) | 90 s | 69.5 s | 300 s |
