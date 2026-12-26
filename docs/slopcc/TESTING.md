# slopcc tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## Where each suite runs after the move

`slopcc/` moves to its own repository (D-253, D-255, [phase 3C](../DECENTRALIZATION.md)). Until
then every suite runs here. There, group A is `make check`, and group B `make system-check`,
`make system-stage2` and `make system-stage2-opt`, in a checkout of this repository at the commit
in `slopinux.commit` (`slopcc/repository/settings.mk`). The three fuzzers and the two
`slopcc-packages` suites, which need little of the rest, run in `make check` there; the fuzzers
once more in `make system-check`, with all seeds.

| Group | Suites | Needs | After the move |
|---|---|---|---|
| A | `slopcc-test`, `slopcc-parse-test`, `slopcc-sema-test`, `slopcc-sema-diff`, `slopcc-run-test`, `slopcc-codegen-test`, `slopcc-codegen-fuzz` and `-opt`, `slopcc-float-consts`, `slopcc-abi-matrix`, `slopas-test`, `slopas-fuzz`, `slopld-test`, `slopld-fuzz`, `slopcc-cc-test`, `slopcc-ubsan-test`, `slopcc-ubsan-fuzz`, `slopcc-opt-test`, `slopcc-opt-gain`, `qemu-insn-count-test`, `slopcc-stage2`, `slopcc-stage3`, `slopcc-selfhost`, `slopcc-selfhost-compare-test`, `slopcc-stage-ir`, `slopcc-limits-test` | the SDK, with `sloplibc`'s source | slopcc's repository |
| B | `slopcc-diff`, `slopcc-parse`, `slopcc-sema`, `slopcc-codegen-sources`, `slopcc-ubsan-sources`, `slopas-diff`, `slopld-diff`, `sloparc-test`, `slopcc-libc-math`, `slopcc-ubsan-libc` | the components' sources, build rules and GCC-built files, as test input: a checkout of this repository at a pinned commit | slopcc's repository |
| B | `slopcc-fuzz`, `slopcc-parse-fuzz`, `slopcc-sema-fuzz` | the same sources as seeds; they also pass without them, with fewer seeds | slopcc's repository |
| B | `slopcc-packages`, `slopcc-packages-test` | `scripts/make-slopcc-packages.py`, `spam/recipes/`, `slophello.c` | slopcc's repository |
| B | `slopcc-libc-stage2`; `slopcc-opt-suites`, the two stage 2 jobs and `slopcc-stage2-suites-check` | the slopcc build in that checkout; the suites they run | slopcc's repository |
| C | `slopcc-libc`, `slopcc-libc-test`, `slopcc-libc-compare`, `slopcc-libc-compare-test`, `slopcc-build-check-test`, `slopcc-pinned-test`, `recipe-compiler-test`, `slopcc-libc-repro`, `slopcc-libc-opt`, `slopcc-slopsh-opt-test`, `slopcc-components-test` and `-ubsan-test` with every `*-slopcc` host suite, every `run-test-*-slopcc`, `run-test-slopcc-package`, `slopsh-spam-path-test`, `slopsh-left-out-test` | the components, their suites and images, and one slopcc | this repository, with a pinned `slopcc` package |

The rules of group C, and of `slopcc-libc-stage2`, are in `slopcc-build/`, their own scripts in
`tests/slopcc-build/`. `SLOPB_TOOLS` names the compiler they use: `make
SLOPB_TOOLS=/path/to/slopcc-package/bin slopcc-components-test`. `slopcc/` and `tests/slopcc/`
have the rest.

- `make recipe-compiler-test` (part of `make check`; D-277,
  `tests/slopcc-build/recipe_compiler_test.py`) — the recipe of every component that builds with
  `slopcc`, as its release has it. With a local repository that has only stand-ins for 0.1.0 and
  0.1.1, `spam build` must refuse it before anything is fetched or run. With the package of `make
  slopcc-packages` and a stand-in for 0.2.0 beside them SPAM must take that package, and `slopsh`
  must build the recipe with the files that SPAM unpacked. A recipe without the limit must get
  0.1.1, so the test can fail. `slopfetch`'s recipe asks for any `slopcc` and is only built. `spam
  build` runs without its sandbox here. About 5 s. As root only the build of the recipes is
  tested, because `spam build` refuses root.
- `make slopcc-pinned-test` (part of `make check`; D-253,
  `tests/slopcc-build/pinned_test.py`) — group C with a slopcc that this tree did not build.
  In an empty build directory make gets only copies of the tools in the package that
  `make slopcc-packages` prepared. The slopcc build, `slophello-test-slopcc` and the image of
  `run-test-slopcc` must be made without building a slopcc, and the build and the image must
  have the ordinary bytes. A changed tool with an old file time must cause a new build. Each
  missing tool, another program in place of `slopas` and a slopcc that writes wrong code must
  make it fail. About 2.5 minutes.

## The suites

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
  D-219, docs/slopcc/README.md §20) — `spam-build-selftest` as PID 1, on an image that
  holds what `make slopcc-packages` made. As uid 1000, with the real sandbox and a local
  test repository: `spam build` builds slopcc from source with the starting package, the
  result is published, and a second recipe builds `slophello` with it, which is installed
  and run. Every entry of both packages must be the ordinary build's, byte for byte, and
  a changed byte in each of the six required files must be found. The published starting
  tools end with one zero byte more than stage 2's, so a recipe that copies them fails;
  one that does is built too and must be told apart. Last, `slopcc` is installed and its
  `cc` builds a C program (slopcc-001): it runs, nothing else is left behind, and it is
  byte for byte what the installed `slopcc` and `slopld` make. Then the same files are
  published as two packages, `sloplibc` and a `slopcc` 0.2.0 that needs it (D-261): `sloplibc` is
  refused beside the old `slopcc`, a recipe builds with `cc` in the sandbox, and after an upgrade
  and after the rollback `cc` gives the same program. A recipe
  that asks for `slopcc@>=0.1.2,<0.2.0` still builds with the older one (D-277). The same follows
  with the package that `sloplibc`'s own repository prepares, whose library GCC compiled: a recipe with `cc` and one
  with the paths of D-261's step 3 must give the `slophello` that the same compiler and library
  give outside, after the upgrade `cc` must link the new library, and after the rollback the old
  one. All of these programs run. 105 checks. It has no default-build twin (`NO_TWIN` in
  `run-test-images-test.py`).
- `make slopcc-packages-test` (part of `make check`; issue #402,
  `tests/slopcc/slopcc_packages_test.py`) — builds a synthetic prepared tree with
  `scripts/make-slopcc-packages.py`, requires `--verify` to accept it, plants 14 defects
  (missing and changed payloads/headers/recipes, an unexpected path, wrong
  executable/data/directory modes, missing or tampered `SHA256SUMS` entries and a
  missing `SHA256SUMS`), requires verification to fail naming the path and to pass after
  restoration, and runs `make slopcc-packages` on synthetic trees with the stamp rule
  suppressed for missing and changed payloads, an unexpected path, a wrong mode, and a
  tree that is a symbolic link or not readable by others. With stand-ins for the tools it
  requires that a `slophello` whose audit failed is made again. 45 checks.
- `make slopcc-test`, `make slopcc-diff`, `make slopcc-fuzz` (all part of `make check`;
  Stage 8 #14a, docs/slopcc/README.md §6) — the slopcc preprocessor. `slopcc-test` runs every
  `tests/slopcc/cases/*.c.in` and `*.S` (assembly source, D-214) through `slopcc -E` and its UBSan trap build
  `slopcc-ubsan` against exact expected output (`.out`), the standard's expected
  tokens (`.tok`, the C17 6.10.3.3/6.10.3.4/6.10.3.5/6.10.9 examples) or exact
  diagnostics with exit status 1 (`.err`), reads the output of every accepted case
  back (its `-E` output preprocessed again must give the same tokens), compares the lines
  of every accepted `*.S` case with `$(CC) -E -P`, checks that the
  `-E` output of the `trigraph-splice` and `trigraph-file-name` cases (the latter has every
  trigraph a line splice can leave in a `#line` file name and `__FILE__`) preprocessed again
  by slopcc and by `$(CC) -E` with the build's `CFLAGS` keeps every literal's value and the
  `#line` file names, and adds
  generated cases: usage errors (status 2), `-o`, phase 1-2 bytes (NUL, lone CR, CR
  LF, backslash-new-line and backslash at end of file), the limits (16 MiB file,
  `#include` depth 64, 4096 `#include`s, `#if` depth 256, 256 macro parameters,
  argument nesting 256, expression depth 256, runaway expansion against the 256 MiB
  arena, 20 errors; the expansion limit is tested in `slopcc-fuzz`, and the
  replacement-list overflow guard cannot be reached, docs/slopcc/README.md §4) and a FIFO and a
  directory as include files. docs/slopcc/README.md §6 maps every paragraph of C17 6.10 to its
  cases. `slopcc-diff` takes its runs from the real build: `make -n -B` (a dry run) of
  every ELF-audit stamp gives the compile command of every C and `.S` object of every audited
  binary; each source is preprocessed by `$(CC) -E` with that command's options and
  by `slopcc -E` with its `-I`/`-D`/`-U` options, and the token sequences must be
  equal (white space and line markers ignored); a `.S` file must also give the same object,
  byte for byte, after `slopcc -E -P` as without it. It fails if a C or `.S` source of a
  component is compiled by no audited binary (five listed exceptions), or if there are fewer
  runs than `MIN_RUNS`. `slopcc-fuzz` runs `slopcc-pp-fuzz` (UBSan traps, preprocessor
  in-process): interface checks (nesting limit of the push functions, the expansion
  limit with a 1 GiB arena), the sources unchanged without error, then 12,000
  generated inputs (token soup, splices that leave a trigraph in a literal, runaway
  expansions, deep nesting, mutated sources; half of the token soup is assembly source)
  under an 8 MiB arena. For each input it checks that `pp_write_text()` fails exactly
  when errors were reported, that every diagnostic is `FILE:LINE: error: ...` and
  their number equals the error count, a 30 s per-input budget, that the `-E` output
  reads back as the same tokens (all accepted token soup, every 4th accepted mutated
  source), that every 97th input gives the same result again, and for every 40th
  input that the real `slopcc` binary gives the same output, status and
  diagnostics. A crash is a UBSan trap; a hang fails by `timeout 600`. On the arm64 Mac
  of D-070 the slopcc suites run in the x86-64 `slopinux-dev:latest` dev container
  (Docker's emulation runs slopcc; all of them ran there on 2026-12-12) or in the test
  VM, with the same results. C files that
  are test data (cases, parser and code-generator inputs) are named `NAME.c.in`, never
  `NAME.c`: `make analyze` compiles every `*.c` as a program source, and `slopcc-test`
  fails on a `*.c` under `tests/slopcc/cases/`.
- `make slopcc-parse-test`, `make slopcc-parse`, `make slopcc-parse-fuzz` (all part of
  `make check`; Stage 8 #14b, docs/slopcc/README.md §5-§6) — the slopcc parser.
  `slopcc-parse-test` runs every `tests/slopcc/parse/*.c.in` through
  `slopcc --dump-tree` and `slopcc-ubsan` against the exact tree (`.tree`, status 0) or
  diagnostics (`.err`, status 1), every malformed translation unit of
  `tests/slopcc/parse/malformed.cases` against its exact diagnostics (status 1, no
  output), and generated cases: the parse mode's command line (a `.S` file is refused, D-214), `-o`, and every parser
  limit (nesting of expressions, statements, declarators, parameter lists,
  initializers and struct definitions; expression and type tree depth; parameters,
  arguments, members, enumerators; a translation unit over the 256 MiB arena); 38
  recursive constructs each 200,000 levels deep (one located "nested too deeply"
  error, no crash); `else if` chains, `case` labels and labels 100,000 long (accepted,
  flat in the tree); the tree-depth boundary (accepted at 1024, refused at 1025) for
  every kind of tree; 200,000-item `_Alignas` and attribute lists in linear time.
  Before any binary runs it reads the call graph of the parser's sources and fails if
  a cycle of calls does not pass through a counted nesting level (docs/slopcc/README.md §5,
  Limits).
  `slopcc-parse` parses every C source of every component and test program with the
  `-I`/`-D`/`-U` options of its real compile command (the runs of `slopcc-diff` without the
  assembly sources, plus the four C sources no audited binary compiles, with their own
  options); every run must exit 0 without diagnostics, no "not supported yet" diagnostic is
  allowed, and the run count has the floor `MIN_RUNS` + 4, less the assembly runs left out.
  GCC is the oracle for the declarations: the type slopcc read for every file-scope
  declaration and typedef and every member of a file-scope tagged struct or union is written
  back as C and checked with `_Static_assert(__builtin_types_compatible_p(__typeof__(NAME)
  *, CTYPE *))` on the preprocessed source, so qualifiers and array element types are
  compared too;
  anonymous structs are reached through their typedef or parent (at least
  `MIN_ORACLE` checks; every declaration the oracle cannot check is counted by class
  and printed). `slopcc-parse-fuzz` runs `slopcc-parse-fuzz` (UBSan traps,
  preprocessor and parser in-process): the C sources unchanged without error, then
  12,000 generated inputs (grammar-directed random programs, a quarter of them damaged;
  C token soup with deep nesting; mutated sources) under a 64 MiB arena, checking that
  `cc_parse()` fails exactly when errors were reported, an accepted input dumps, every
  diagnostic is `FILE:LINE: error: ...` and their number equals the error count, a
  30 s per-input budget, and that every 97th input gives the same tree and diagnostics
  again; a hang fails by `timeout 900`. A quarter of the inputs are well-formed
  standard C programs (typedef names hidden in inner blocks, every statement kind,
  labels, expressions) that slopcc must accept, parser and (from 14c) semantic
  analysis both; every fourth of them is saved and
  `tests/slopcc/fuzz_gcc_check.py` requires `gcc -std=c17 -pedantic-errors
  -fsyntax-only` to accept it too (at least 500), so a wrong acceptance is found.
- `make slopcc-sema-test`, `make slopcc-sema`, `make slopcc-sema-diff`, `make
  slopcc-sema-fuzz` (all part of `make check`; Stage 8 #14c, D-113, docs/slopcc/README.md §6
  and §9) — slopcc's semantic analysis. `slopcc-sema-test` runs every
  `tests/slopcc/sema/*.c.in` through `slopcc --dump-types` and `slopcc-ubsan` against the
  exact analysed tree (`.types`), every case of `sema/constraints.cases` against its exact
  diagnostics (status 1), and generated cases: command line (a `.S` file is refused), `-o`, the 1024-level
  aggregate nesting limit, size overflows, and every input-controlled sequence the
  analysis walks with 200,000 items (cases, case and label runs, `else if` arms,
  labels and gotos, typedef chains, redeclarations, statements, tentative definitions,
  initializer elements; 50,000 overriding initializers in scattered order) or at the
  parser's lower limit (16,384 enumerators and members, 1024 parameters). `slopcc-sema` analyses every C source of every
  component and test program with its build's options (the `slopcc-diff` runs without
  those of `.S` files, plus the four C sources of `NOT_BUILT`), requiring no diagnostic and no node typed `<error>` or
  `<none>` in the dump (a listed exception would have to give exactly its listed
  diagnostics; there is none); GCC (`tests/slopcc/oracle.py`)
  checks on the preprocessed sources the layout of every file-scope struct and union
  (sizes, alignments, offsets, bit-field positions read from an object file with
  `objcopy`/`readelf`), every enumerator, every enum's compatible type, every
  file-scope declaration's type and the value of every `sizeof`, `_Alignof` and
  `offsetof` of a type name file scope can name (at least 5,400 checks), the same for
  the case files, and every program of
  `sema/wrong.cases` must be rejected by `gcc -std=c17 -pedantic-errors` and by slopcc on
  the given line, every program of `sema/valid.cases` (mostly regression cases of wrong
  rejections) accepted by both, and every program of `sema/gcc-differences.cases` (where
  slopcc differs from GCC by the owner's decisions of 2026-12-07, D-095 items 20-22)
  given slopcc's stated verdict and the opposite one by GCC. `slopcc-sema-diff` generates (fixed seed) 3,000
  expressions, 3,000 integer constant expressions, 600 structs and unions, 1,500
  combinations of function declarator forms (prototypes, `()`, old-style definitions,
  calls and function pointers) and 1,200 static objects of nested struct, union, array
  and bit-field types with initializers that override one another (designators into
  what braced lists, strings or scalars initialized, braced lists and strings over
  designated members, other union members, brace elision, positional items after
  array designators whose index expressions analyse compound literals nested up to 100
  levels). Each object's bytes,
  computed from slopcc's flattened initializer, must equal the bytes GCC puts in its
  object file. GCC must also agree on which lines are rejected
  (except the two named classes the owner decided against GCC, counted: a prototype
  pointer to a function defined without one, a `...` prototype after an old-style
  definition), on
  every type (`__builtin_types_compatible_p`), every constant value and every
  undefined evaluation (each compiled on its own and rejected by GCC with overflow and
  shift warnings as errors), and on every layout item that file scope can name; what it
  does not compare is counted in its output: values GCC gives a bit-field type of its
  own (docs/slopcc/README.md §9) and layout items of anonymous tags no file-scope name reaches.
  `slopcc-sema-fuzz` runs `slopcc-sema-fuzz` (UBSan traps; preprocessor, parser,
  analysis and dump in-process): the C sources unchanged without error, then 12,000
  generated inputs (two thirds type-directed random programs, every other one with a
  deliberately ill-typed choice in about one place in twelve; one third mutated sources)
  under a 64 MiB arena, with the checks of `slopcc-parse-fuzz`; a hang fails by
  `timeout 900`. Every fourth type-directed program is saved with slopcc's verdict, and
  `tests/slopcc/sema_fuzz_gcc_check.py` requires `gcc -std=c17 -pedantic-errors` to give
  the same verdict (at least 2,000 programs), except where slopcc is strict by the
  owner's decision (a bit-field of another integer type, an evaluated out-of-range
  floating conversion in a constant expression, a static initializer that 6.6 does not
  make constant but GCC folds), where the owner decided against GCC (D-095 items 20 and
  22) or GCC is stricter than C17 (an integer constant expression with an out-of-range
  conversion, or an undefined shift under a unary operator, in an operand that is not
  evaluated); those are counted by class in its
  output.
- `make slopcc-run-test`, `make slopcc-codegen-test`, `make slopcc-codegen-fuzz`, `make
  slopcc-codegen-sources` (all part of `make check`; Stage 8 #14d, D-140,
  docs/slopcc/README.md §10) — slopcc's code generator for integer and pointer code.
  `slopcc-run-test` builds every program of `tests/slopcc/run/` twice, by `slopcc -S`
  (slopcc-ubsan must give the same text) with GNU `as`, and by GCC with the project's
  CFLAGS, links both against sloplibc and passes both through the ELF audit; both must
  print exactly `NAME.out` and exit with the status its first line states. Every child runs
  with core-size limit 0, and a program that does not end in 120 s is reported as timed out,
  not with a status (`tests/slopcc/childrun.py`; a self-test, `test_run_selftest.py`, checks
  both). `abi.c.in`
  calls and is called by `abi.gcc.c.in`, always compiled by GCC: 1 to 12 arguments of
  every integer and pointer type, extension of narrow arguments and return values,
  callee-saved registers, and the stack alignment at calls, read directly by functions
  written in assembly (Rosetta 2 does not fault on a misaligned `movaps`). slopcc
  compiles with `RUNTEST_SLOPCC` defined, so a program can check a result where
  slopcc's documented behaviour differs from GCC's against each compiler's own rule.
  `slopcc-codegen-test` checks the IR dump cases (`tests/slopcc/codegen/ir-*.c.in`
  against the hand-checked `.ir`; their `-S` output must assemble), every refusal of
  `refused.cases` with its exact diagnostics (with `-S` and `--dump-ir`; a refusal
  creates no output file and leaves an existing one alone), the driver (default output
  name and directory, `-o`, `-o -`, the output equal to the input by any
  name, a `.S` file refused, unwritable output, a symbolic link, a write error part way through under
  `RLIMIT_FSIZE`), `-c` (D-145 choice 2: the object equal to slopas's of the `-S` output,
  the slopas of slopcc's own directory through a symbolic link, `PATH` and a relative name
  with another slopas in reach, a missing, not executable, failing, killed and silent
  slopas, each leaving an existing output as it was and no new file, `SIGCHLD` ignored, the
  refusals), the frame limit (found before anything reaches a pipe), the agent's
  observable choices of D-140 ("choices"), the assembly of thread-local and atomic objects (D-200) and deterministic output, on both builds. `slopcc-codegen-fuzz` generates 10,000 programs (seed 14,
  `FUZZ_PROGRAMS`, `FUZZ_SEED`, `FUZZ_JOBS`) free of undefined behaviour by construction,
  100 per translation unit, builds them with slopcc and slopcc-ubsan (same text) and
  with GCC `-O2`, and requires the same output. `slopcc-codegen-sources` compiles every
  run of the `slopcc-diff` set but the `.S` files, and the four C sources of `NOT_BUILT`,
  with `slopcc -S` and its real options: each must compile
  (same text from both builds, accepted by GNU `as`, and `slopcc -c` giving byte for byte
  the object slopas makes of it) or be refused with "not supported
  yet" only; the refusals are counted by reason. Since 14e (D-143, docs/slopcc/README.md
  §13) the run tests include `float`, `floatabi` (with `floatabi.gcc.c.in`: floating
  arguments and results in both directions), `floatinit` and `libcfloat` (sloplibc's
  `printf-float.c` and `difftime` compiled by slopcc in the slopcc build),
  `slopcc-codegen-test` the `ir-float` case and an assembly check of `%al` before calls
  without a prototype, and the fuzzer floating code, kept sound under Annex F: floating
  values reach the output only through a hash of their bits in which every NaN counts
  as one value (zeros keep their sign), a division by zero and an out-of-range
  conversion to an integer type are guarded against, `signbit` is asked only of
  values that are not NaNs, and GCC runs with `-frounding-math` (without it GCC 16.2.1
  turns `0.0 - x` and `0.0 + -x` into `-x`, which gives the wrong zero; D-143 choice 13;
  `float` checks these forms with the sign stated in the test). When slopcc and GCC `-O2` differ, the unit is
  built again by GCC `-O0` with the undefined-behaviour sanitizer trapping: if it agrees
  with slopcc in every line and every differing program is in the fuzzer's table of
  known GCC `-O2` disagreements (empty since 2026-12-19), the unit passes and they are
  printed; any other disagreement fails it (D-143 choice 12). A self-test (`tests/slopcc/codegen_fuzz_selftest.py`, run first)
  checks that rule with scripted results, and that a timed-out generated program fails
  its unit with the three-value result and a `FAIL` line naming the programs and seed
  (issue #383).
- `make slopcc-float-consts` (part of `make check`; Stage 8 #14e, D-143,
  docs/slopcc/README.md §13) — slopcc's exact floating constant expressions against
  GCC's. `tests/slopcc/float_consts.py` generates 100 translation units (`FLOAT_UNITS`,
  seed 14 or `FLOAT_SEED`) of static `float`, `double` and `long double` objects —
  halfway points between adjacent values written exactly in decimal and just beside
  them (in the first unit also halfway points padded past the 12,000 digits slopcc
  keeps), random decimal and hexadecimal constants of every range, constant expressions
  of every operator, conversion and floating builtin — compiles them with `slopcc -S` and
  GNU `as` and with `gcc -c`, and requires every object's bytes to be equal.
- `make slopcc-abi-matrix` and `make slopcc-libc-math` (both part of `make check`;
  Stage 8 #14f, D-144, docs/slopcc/README.md §14). `slopcc-abi-matrix`
  (`tests/slopcc/abi_matrix.py`) generates two translation units of calls covering
  every argument and result class of the System V x86-64 ABI, by value and through
  `...` (every scalar type and 164 structures and unions chosen to reach each
  classification rule, among them INTEGER merged with X87 and X87UP and packed
  structures nested in other types, alone, after the integer and the vector registers are used up,
  and in random signatures of up to 16 arguments), each signature called in both
  directions, every argument and result member checked at run time (of a union, the
  member that covers every byte but a `long double`'s padding); the pair is linked
  with A by slopcc and B by GCC, the reverse, both by GCC and both by slopcc, and every
  build must run every call without a mismatch. `slopcc-libc-math`
  (`tests/slopcc/libc_math.py`, 14e's second acceptance test) compiles sloplibc's
  maths and number formatting (`sloplibc/src/math*.c`, `intmath.c`, `printf.c`,
  `printf-float.c`) with slopcc into a copy of `libsloplibc.a`, links libc-test
  against it (once with libc-test's own objects from GCC, once with its float, math,
  mtrans and printf parts also compiled by slopcc) and requires the default run of
  `scripts/tests/libc-test.sh` to pass (status 0, no standard error, the exact
  standard output). `slopcc-codegen-test` refuses a narrow register operand used as
  an `__asm__` address register (the owners' decision of 2026-12-13) and checks the
  accepted neighbours. The run tests gain `int128` (with `switch` on `__int128` and a
  zero divisor faulting in a child process), `gnubuiltins` (with every constant copy
  size from 0 to 17 at odd alignments), `variadic`, `structval` and `asm`, and
  `slopcc-codegen-fuzz` an ABI section per program (structures by value, variadic
  calls, `__int128`). For the thread features (D-200) the run tests gain `atomics` (every
  `__atomic_*` builtin, width and accepted order, then four contending threads, two of them
  in GCC's code), `threadabi` (thread-local and atomic objects in calls, builtins and
  `__asm__`, and `__asm__` outside functions) and `trap`; `slopcc-codegen-test` the exact
  instruction of every builtin, width and order; and the fuzzer an atomic section per
  program. A missing `lock` before `cmpxchg` shows only in the instruction check when the
  x86-64 code is emulated. Locally on the arm64 Mac,
  libc-test (also the plain GCC build) crashes under Rosetta; under `qemu-x86_64` the
  slopcc builds give exactly the GCC build's output.
- `make slopas-test`, `make slopas-diff`, `make slopas-fuzz` (all part of `make check`;
  Stage 8 #14g, D-142, docs/slopcc/README.md §11) — the assembler `slopas`.
  `slopas-test` runs, on `slopas` and `slopas-ubsan`, the instructions of
  `tests/slopcc/as/encode.txt` against their exact bytes (written from the Intel and AMD
  manuals), the whole objects of `tests/slopcc/as/obj/*.s` against hand-checked dumps,
  the diagnostics of `tests/slopcc/as/err/*.s` with exact text and line, every row of
  the instruction table with the bytes and `.note.gnu.property` bits GNU `as` gave once
  (`tests/slopcc/as/rows.txt`, written by `tests/slopcc/slopas_rows_gen.py` after a
  table change), generated limit cases, bounds on the time of relaxing chains of
  jumps and of switching among many sections (as ratios of two runs), inputs inside
  the limits that must not reach the memory limit, operands with a 60,000-byte name,
  lines of any length up to the 64 MiB input limit (long names compared with GNU's
  object, 1 MiB lines of every kind, one line that is the whole input),
  the option parser and the output file rules (`-o` naming the input, what a failed
  run leaves, modes under three umasks); `SLOPAS_TEST_GAS=1` also checks every
  encoding and object against GNU `as`. The output of code generator branches (14l) that are not merged
  yet is checked by hand: every assembly their suites write (an `AS` wrapper keeps
  a copy) through slopas and GNU `as`, refused lines blanked and retried so that one
  refusal does not hide the next (docs/slopcc/README.md §11, handoff). `slopas-diff` assembles `gcc -S` of every compile command of
  the build (the runs of `slopcc-diff`) and sloplibc's `.S` files (through
  `slopcc -E -P`) with GNU `as` and with `slopas` and compares the objects
  (`tests/slopcc/as_elf.py`: headers, sections, contents, symbols and relocations in
  order; not file offsets and string-table layout); the code generator's run-test
  programs (`tests/slopcc/run/`, through `slopcc -S`) are included. `slopas-fuzz` compares 10,000
  grammar-directed programs built from the instruction table with GNU `as` (every table
  row and addressing form must be used), then runs `slopas-fuzz` (UBSan traps, slopas
  in-process, 64 MiB arena) on 12,000 generated, mutated and garbage inputs: success
  exactly when no error was reported, a well-formed ELF object, every diagnostic
  located, their number equal to the error count, 20 s per input, a repeat every 97th
  input and every 40th through the real binary; a hang fails by `timeout`.
- `make slopcc-cc-test` (part of `make check`; slopcc-001, docs/slopcc/README.md §21,
  `tests/slopcc/test_cc.py`) — `cc` and its UBSan trap build in a tree laid out like the
  `slopcc` package, started through a link elsewhere with an empty environment. Programs
  from one and several files (C, `.S`, object, archive, two files of one name) are byte
  for byte those of the separate commands, pass the ELF audit and run. `-c`, compile,
  assembly and link errors, missing and broken tools, unknown options, usage errors and
  outputs that are inputs: exact status, messages, and the files there afterwards, so a
  leftover file fails. Then the C library in a package of its own (D-261): found in the
  profile and beside the package with the same result, in that order; not used when `cc`'s own
  package has a library or a part of one, or when others can write to the directory, its `lib/` or
  its `include/`; and a note when there is none, or that names the directory not used and why.
  Then the build tree's own `cc`.
- `make slopld-test`, `make slopld-diff`, `make sloparc-test`, `make slopld-fuzz` (all
  part of `make check`; Stage 8 #14h, D-141, docs/slopcc/README.md §12) — the static
  linker `slopld` and the archiver `sloparc`. `slopld-test` runs the hand-written cases
  of `tests/slopcc/ld/*.cases` (objects from GNU `as` and `$(CC)`, C test data named
  `NAME.c.in`) against exact expected results (diagnostics, or headers, symbols, values
  and the whole map), checks every successful link with the ELF audit, the psABI
  relocation model and a second link, runs the linked programs that only compute and
  exit next to the same link made by GNU ld (a case's result must not depend on an
  address, since the two layouts differ; without running, GNU ld must also have linked
  the same archive members and defined the same global symbols, and the same `PT_TLS` and
  thread-local offsets; a GNU-linked program
  that cannot run here, under Rosetta one whose writable segment holds only `.bss`, is
  a counted `SKIP` naming the case, and only CI compares that run; as root the
  unreadable-input case is a counted `SKIP` for both tools, 846 checks and 2 skipped
  instead of 848), and adds generated malformed objects and
  archives (`tests/slopcc/elfwrite.py`), command-line, file and limit cases (among them
  output or map naming an input or each other, a write failing under a file-size limit,
  and a time bound on archive rescans); all on
  `slopld` and `slopld-ubsan`, which must agree byte for byte. `slopld-diff` links every
  C program of the build (from `make -n -B` of every audit stamp, at least `MIN_LINKS`)
  with GNU ld and with slopld: both audited, the same archive members, input sections and
  symbols, every byte checked against the relocation model for each output's layout,
  and harmless programs run from both binaries with the same output and status (under
  Rosetta a GNU-linked binary with a `.bss`-only segment does not start and is a counted
  `SKIP` line naming the run; only CI compares it). `sloparc-test` makes the build's archives again with sloparc and
  requires the bytes of `ar rcsD`, reads hand-made archives back with `ar t`, `nm -s`,
  GNU ld and slopld, checks determinism and every diagnostic, on `sloparc` and
  `sloparc-ubsan`. `slopld-fuzz` runs `build/bin/slopld-fuzz` (UBSan traps, slopld's and
  sloparc's code in-process): an interface check that `ar_parse` reads nothing past the
  size it is given, then 12,000 generated, damaged, mutated-seed and garbage
  objects and archives, no crash, trap or hang (`timeout 900`), success exactly without
  errors, every accepted output a well-formed static executable, archives read back;
  `tests/slopcc/ld_fuzz_check.py` checks 400 saved accepted links with the relocation
  model, `readelf` and the ELF audit (the seed is fixed: the same 400 links every run, a
  regression corpus).
- `make slopcc-libc`, `make slopcc-build-check-test`, `make slopcc-libc-test`,
  `make slopcc-libc-compare`, `make slopcc-libc-compare-test` (all part of `make check`;
  Stage 8 #14i, D-145, docs/slopcc/README.md §15) — sloplibc and libc-test built by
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
  `SHA256SUMS` of two `slopcc-packages`. The `slopld` form takes `--wrap=NAME`
  (a C identifier) between `-Map=FILE.map` and `-o` only; 12 of the 48 cases cover it.
  Since Stage 8 #14j (D-149, docs/slopcc/README.md §17) the same build, check,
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
  It also checks `slopcc-packages` across default → `SLOPB_OPT=-O1` → default
  without cleaning. Each `slophello` must match one built with the packaged
  tools, headers, start object and library using the recipe's options.
  The package-order test runs with `-B` appended to `PYTHON` to exercise the
  ELF audit with a multi-word interpreter command.
- `make slopcc-components-test` (a CI job of its own, not part of `make check`: about 16
  minutes one at a time in the emulated dev container; Stage 8 #14j, owners' decision of
  2026-12-19, D-149 choice 1) — every component's host suite run unchanged on the slopcc-built programs, with `BUILD=build/slop-run` (its `bin/`, `lib/`
  and `obj/` are links into `build/slop/`, so the suites' own files stay out of the
  checked tree), one target each:
  `slophello-test-slopcc`, `slopfetch-test-slopcc`, `thread-fault-test-slopcc`,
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
- `make slopcc-ubsan-test`, `slopcc-ubsan-fuzz`, `slopcc-ubsan-sources` and
  `slopcc-ubsan-libc` (all part of `make check`; Stage 8 #14k, D-150,
  docs/slopcc/README.md §16) — slopcc's trap-on-undefined-behaviour instrumentation
  (`UBSAN_FLAGS`). `slopcc-ubsan-test` (`tests/slopcc/test_ubsan.py`): the accepted and
  refused sanitizer options, five IR dump cases, one case program per check and one for
  the thread features
  (`tests/slopcc/ubsan/*.c.in`: `CASE(name, slopcc, gcc, plain)` gives each case's
  outcome with the checks, GCC's with `UBSAN_FLAGS` — the oracle — and slopcc's without
  them) and a generated one of every exact float-to-integer bound, each case run in its
  own process in all three builds. `slopcc-ubsan-fuzz`
  (`tests/slopcc/ubsan_fuzz.py`): generated cases whose undefined behaviour is known by
  construction (computed in Python from the operand values), slopcc's and GCC's builds
  must trap exactly on those (seed 1 and 24 programs by default; `FUZZ_SEED`,
  `FUZZ_PROGRAMS`, `FUZZ_CASES`). `slopcc-ubsan-sources`
  (`tests/slopcc/ubsan_sources.py`): every real source compiled with and without the
  flags and assembled, with the size cost printed. `slopcc-ubsan-libc`
  (`tests/slopcc/ubsan_libc.py`): libc-test's UBSan build compiled by slopcc, linked
  against GCC's UBSan sloplibc and against one whose C members are slopcc's too, run by
  `scripts/tests/libc-test.sh` beside GCC's UBSan builds; every run's standard output and
  error must be byte for byte GCC's (`RUNNER=qemu-x86_64` runs the binaries through an
  emulator on hosts that cannot run them). The programs meant to trap run without core
  dumps, as the shell suites' `ulimit -c 0` does (`tests/slopcc/childrun.py`: the case
  programs make themselves non-dumpable, the child gets `RLIMIT_CORE` 0), with a
  per-run timeout reported as a timeout with its elapsed time; each suite prints its
  number of runs, their time and the host's `core_pattern`.
- `make slopcc-opt-test`, `slopcc-codegen-fuzz-opt`, `slopcc-opt-suites`,
  `qemu-insn-count-test` and `slopcc-opt-gain` (all part of `make check`; Stage 8 #14l,
  D-151, docs/slopcc/README.md §18) — slopcc's `-O1`. `slopcc-opt-test`
  (`tests/slopcc/test_opt.py`): case programs (`tests/slopcc/opt/*.c.in`) built with
  `-O0`, `-O1` and each `--opt-passes=` subset, assembled by GNU `as` and by slopas
  (objects compared through `tests/slopcc/as_elf.py`) and run (output and status fixed
  by the case), `ir`/`asm` directives on the IR dump and assembly of single functions, golden
  IR dumps before and after each transformation, the negative cases (volatile,
  address-taken, live across calls, `__asm__`, variadic, x87, `__int128`, bit-fields,
  14k's traps), atomic and thread-local objects, traps and file-scope `__asm__`, 1,820
  generated atomic accesses of every width, order and kind of object, what `-O1` may not
  touch in every case program (`tests/slopcc/optkeep.py`, whose assembly comparison has
  its own 21-case self-test), the options, a table of 6,535 integer expressions folded at `-O1` and
  compared with `-O0`, and floating expressions that must and must not fold
  (`RUNNER=qemu-x86_64` runs the case programs on hosts that cannot run them).
  `slopcc-codegen-fuzz-opt`: 10,000 generated programs built at `-O0` and `-O1`, which
  must agree and keep the same accesses (`optkeep.py`), and slopcc-ubsan `-O1` must give
  slopcc `-O1`'s text. `slopcc-opt-suites`:
  eleven slopcc suites again with `SLOPCC_OPT=-O1` (golden files stay `-O0`).
  `qemu-insn-count-test` (`tests/slopcc/insn_count_test.py`): the instruction counter
  (`scripts/count-insns.sh` with the plugin `scripts/qemu-insn-count.c`) on a probe of
  known count, status passthrough, errors and determinism, and a bound on the work of
  liveness (a 2,000-block backward jump chain: `-O1` under 4 times `-O0`'s
  instructions); a wrapper emulator (`QEMU_USER`) runs every counted phase of the test
  and of `opt_gain.py`'s compile and assemble runs, and is not passed to the guest.
  `slopcc-opt-gain`
  (`tests/slopcc/opt_gain.py`): criterion 12.6 on the two stage-2 builds of
  `make slopcc-stage2`; fails if the `-O1` build does not execute at least 2 times
  fewer instructions on the workload or its slopcc `.text` is not at least 25% smaller,
  or if any output of the four builds differs. `SLOPB_OPT=-O1` (not in `make check`; CI runs slopsh's suites on it)
  builds the slopcc build of 14i and 14j at `-O1` in `build/slop-O1`, so that
  `slopcc-components-test` and every `*-slopcc` suite can run on optimised code. The fixed
  time limits that runs with `-O1` meet were checked against D-081's rule on the D-070 host
  on 2026-12-20; none was changed. docs/slopcc/README.md §18 has the table, what was not
  measured there, and the four limits of older suites that GCC's own compiles do not meet
  4 times over.
- `make slopcc-stage3`, `slopcc-selfhost`, `slopcc-selfhost-compare-test`,
  `slopcc-libc-stage2`, `slopcc-stage2-suites-check` and `slopcc-limits-test` (all part of
  `make check`), `slopcc-stage2-suites` and `slopcc-stage2-opt-suites` (a CI job each;
  Stage 8 #14m, D-152,
  docs/slopcc/README.md §19) — self-hosting. `slopcc-stage3` builds stage
  3 (`build/slop-stage3-O0`, `-O1`) with stage 2's slopcc, slopas, slopld and sloparc
  through 14i's driver and the stage-2 makefile. `slopcc-selfhost` verifies the stage-2
  and stage-3 trees, runs the ELF audit on their 20 program binaries and runs
  `scripts/slopcc-build.py compare` on each level: every file byte for byte (link maps
  after each tree's own path), the same recorded commands, stage 3's tools the links
  to stage 2's. `slopcc-selfhost-compare-test` (`tests/slopcc/selfhost_compare_test.py`)
  plants 25 differences in copies of the `-O0` trees (each tool, archive, `start.o`,
  object and assembly of slopcc and of sloplibc, map, extra and missing files, changed,
  dropped and swapped commands, paired empty and truncated records, whitespace-only
  commands alone or after another command in both records, a missing record,
  the wrong tools, a tree changed after its build) and requires each to fail and to pass
  once removed. `slopcc-libc-stage2` remakes the build of `build/slop` with stage
  2's tools (`SLOPB_TOOLS`) in `build/slop-by-stage2` and requires it to equal stage
  1's (with `SLOPB_OPT=-O1`, both at `-O1`). `slopcc-stage-ir`, a part of it, compares
  the UBSan IR dumps of stage 1 and stage 2 for `tests/slopcc/stage-ir.c.in`, which has
  a function for each place in slopcc where the order of evaluation changes the IR.
  `slopcc-stage2-suites` runs 30 slopcc suites with stage 2's tools
  (`SLOPCC_TOOLS=build/slop-stage2-O0/bin`; their UBSan builds stay `build/bin`'s), and
  `slopcc-stage2-opt-suites` the 31st, `slopcc-codegen-fuzz`, then the eleven of
  `slopcc-opt-suites` with `SLOPCC_OPT=-O1` on stage 2 too, each as a
  target (`stage2-NAME`, `stage2-opt-NAME`) with a `suite-time:` line; before the first,
  `stage2-no-tools-NAME` requires each suite to fail without the tools `SLOPCC_TOOLS`
  names. `slopcc-stage2-suites-check` (`scripts/tests/stage2-suites-check.py`) fails if a
  compiler suite of `make check` is neither in one of those jobs nor listed with the
  reason why not, if a run is in both, and if a suite names the GCC build's tools.
  Time of the two jobs: 23 and 32 minutes in their first run (50599417993, 2026-12-20);
  up to 49 and 58 are expected on a slow runner (estimated from two runs of the single job
  they replace, 59 min and 1 h 42 min).
  The suites' time limits on stage 2 follow D-081's rule (4 times the slowest measured,
  rounded up to 30 s) from one run of each step in the D-070 test VM on 2026-12-20; with
  the GCC-built tools the shared GCC and program runs use the same limits (#395).
  `tests/slopcc/limits.py` has both, chosen by
  `SLOPCC_LIMITS` (unset or `stage2`), and `slopcc-limits-test` pins them:

  | Limit | GCC-built tools | Slowest measured | Stage 2 |
  |---|---|---|---|
  | `slopas-test`, one command | 120 s | 345.4 s | 1,410 s |
  | `slopcc-codegen-test`, one command | 300 s | 225.9 s | 930 s |
  | `slopcc-codegen-fuzz` and `-opt`, one command | 1,530 s | 381.4 s | 1,530 s |
  | `slopcc-abi-matrix`, one command | 1,560 s | 382.9 s | 1,560 s |
  | `slopcc-run-test`, one command | 150 s | 31.0 s | 150 s |
  | `slopcc-ubsan-test`, one build command | 210 s | 49.9 s | 210 s |
  | `slopcc-opt-test`, one command | 120 s | 30.5 s | 150 s |
  | `slopld-test`, the rescan link | 60 s | 15.9 s | 90 s |
  | `slopld-diff`, one program's run | 150 s | 37.0 s | 150 s |
  | `slopcc-fuzz`, the whole fuzzer | 600 s | 164.2 s | 660 s |
  | `slopas-fuzz`, the comparison with GNU as | 1,200 s | 635.7 s | 2,550 s |

  `slopcc-ubsan-libc` has 14k's limits on both (900 s a command, 5,190 s one
  `libc-test.sh`, its tags' limits a program), which the test pins too. A hang is therefore
  reported after up to 86.5 minutes in `slopcc-ubsan-libc`, 42.5 in `slopas-fuzz` and 23.5 in
  `slopas-test` (20 and 2 for the last two with the GCC-built tools). README §19
  "Time limits on stage 2" has the arithmetic and how the other limits were checked.
